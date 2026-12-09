using System.Runtime.InteropServices;
using System.Text;

namespace HLIB.Imaging;

public enum TrackKind : byte
{
    Video = 0,
    Audio = 1,
    Text = 2,
    Effect = 3,
    Adjustment = 4
}

public enum EasingKind : byte
{
    Linear = 0,
    EaseIn = 1,
    EaseOut = 2,
    EaseInOut = 3,
    Bezier = 4
}

[StructLayout(LayoutKind.Sequential)]
public struct ColorGradeParams
{
    public float Exposure;
    public float Contrast;
    public float Saturation;
    public float Temperature;
    public float LiftR, LiftG, LiftB;
    public float GammaR, GammaG, GammaB;
    public float GainR, GainG, GainB;
    public float Vignette;

    public static ColorGradeParams Default => new()
    {
        Exposure = 0f,
        Contrast = 1f,
        Saturation = 1f,
        Temperature = 0f,
        GammaR = 1f, GammaG = 1f, GammaB = 1f,
        GainR = 1f, GainG = 1f, GainB = 1f,
        Vignette = 0f
    };
}

public sealed class NativeComposition : IDisposable
{
    public const uint AbiVersion = (0u << 16) | 1u;
    private const string LibName = "hlib_imaging_c";
    private nint _handle;

    public NativeComposition(int width = 1920, int height = 1080, double fps = 60.0)
    {
        var st = hlib_imaging_create(AbiVersion, width, height, fps, out _handle);
        if (st != 0 || _handle == 0)
            throw new InvalidOperationException($"hlib_imaging_create failed with status {st}");
    }

    public double DurationSeconds => hlib_imaging_duration(_handle);

    public int AddTrack(string name, TrackKind kind) => hlib_imaging_add_track(_handle, name, (byte)kind);

    public int AddClip(int trackId, string name, string sourceUri, double startSec, double durationSec, uint accentRgba = 0xFFFFC94Au) =>
        hlib_imaging_add_clip(_handle, trackId, name, sourceUri, startSec, durationSec, accentRgba);

    public int SplitClip(int trackId, int clipId, double timeSec) =>
        hlib_imaging_split_clip(_handle, trackId, clipId, timeSec);

    public void SetKeyframe(int trackId, int clipId, string property, double timeSec, float value, EasingKind easing = EasingKind.EaseInOut) =>
        Check(hlib_imaging_set_keyframe(_handle, trackId, clipId, property, timeSec, value, (byte)easing));

    public float EvaluateProperty(int trackId, int clipId, string property, double timeSec, float fallback = 0f) =>
        hlib_imaging_eval_property(_handle, trackId, clipId, property, timeSec, fallback);

    public void SetGrade(int trackId, int clipId, in ColorGradeParams grade) =>
        Check(hlib_imaging_set_grade(_handle, trackId, clipId, in grade));

    public void SetTrackMuted(int trackId, bool muted) =>
        Check(hlib_imaging_set_track_muted(_handle, trackId, muted ? 1 : 0));

    public void RenderFrame(double timeSec, int width, int height, byte[] rgbaBuffer)
    {
        if (rgbaBuffer.Length < width * height * 4)
            throw new ArgumentException("RGBA buffer too small", nameof(rgbaBuffer));
        Check(hlib_imaging_render_frame(_handle, timeSec, width, height, rgbaBuffer));
    }

    public string ExportJson()
    {
        Check(hlib_imaging_export_json(_handle, null, 0, out var len));
        if (len <= 0) return "{}";
        var buf = new byte[len + 1];
        Check(hlib_imaging_export_json(_handle, buf, buf.Length, out _));
        return Encoding.UTF8.GetString(buf, 0, len);
    }

    public void Dispose()
    {
        if (_handle != 0)
        {
            hlib_imaging_destroy(_handle);
            _handle = 0;
        }
    }

    private static void Check(int status)
    {
        if (status != 0) throw new InvalidOperationException($"HLIB.Imaging error status {status}");
    }

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_create(uint abiVersion, int width, int height, double fps, out nint outComp);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern void hlib_imaging_destroy(nint comp);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern double hlib_imaging_duration(nint comp);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_add_track(nint comp, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, byte trackKind);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_add_clip(
        nint comp, int trackId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string name,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string sourceUri,
        double startSec, double durationSec, uint accentRgba);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_split_clip(nint comp, int trackId, int clipId, double timeSec);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_set_keyframe(
        nint comp, int trackId, int clipId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string property,
        double timeSec, float value, byte easingKind);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern float hlib_imaging_eval_property(
        nint comp, int trackId, int clipId,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string property,
        double timeSec, float fallback);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_set_grade(nint comp, int trackId, int clipId, in ColorGradeParams grade);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_set_track_muted(nint comp, int trackId, int muted);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_render_frame(nint comp, double timeSec, int outWidth, int outHeight, byte[] outRgba);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_imaging_export_json(nint comp, byte[]? outBuf, int capacity, out int outLength);
}
