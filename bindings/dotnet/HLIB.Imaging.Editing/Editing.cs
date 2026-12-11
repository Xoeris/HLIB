using System.Runtime.InteropServices;

namespace HLIB.Imaging;

/// <summary>HLIB.Imaging.Editing: trimming clips on a timeline, and what an export setting means.</summary>
public static class Editing
{
    private const string Library = "hlib_imaging_editing";

    /// <summary>Resolution, frame rate and bitrate each have this many steps.</summary>
    public const int Steps = 5;

    [DllImport(Library)] private static extern void hlib_trim(int left, long deltaMs, long sourceMs, double speed, int ripple, [In, Out] long[] io);
    [DllImport(Library)] private static extern int hlib_export_resolution(int step);
    [DllImport(Library)] private static extern int hlib_export_frame_rate(int step);
    [DllImport(Library)] private static extern int hlib_export_mbps(int step);
    [DllImport(Library)] private static extern void hlib_export_size(int shortSide, int portrait, [Out] int[] size);
    [DllImport(Library)] private static extern int hlib_export_recommended_mbps_step(int shortSide, int frameRate);
    [DllImport(Library)] private static extern long hlib_export_bytes(long durationMs, int mbps);

    /// <summary>Drags one end of an item. See Editing.h.</summary>
    public static (long Start, long Duration, long SourceIn) Trim(bool left, long deltaMs, long sourceMs, double speed, bool ripple,
        long start, long duration, long sourceIn)
    {
        var io = new[] { start, duration, sourceIn };
        hlib_trim(left ? 1 : 0, deltaMs, sourceMs, speed, ripple ? 1 : 0, io);
        return (io[0], io[1], io[2]);
    }

    public static int Resolution(int step) => hlib_export_resolution(step);
    public static int FrameRate(int step) => hlib_export_frame_rate(step);
    public static int Mbps(int step) => hlib_export_mbps(step);

    public static (int Width, int Height) Size(int shortSide, bool portrait)
    {
        var size = new int[2];
        hlib_export_size(shortSide, portrait ? 1 : 0, size);
        return (size[0], size[1]);
    }

    public static int RecommendedMbpsStep(int shortSide, int frameRate) => hlib_export_recommended_mbps_step(shortSide, frameRate);
    public static long Bytes(long durationMs, int mbps) => hlib_export_bytes(durationMs, mbps);
}
