using System.Runtime.InteropServices;

namespace HLIB.Imaging;

/// <summary>HLIB.Imaging.Transition: video and layer transitions, shared with Android.</summary>
public static class Transition
{
    public const int None = 0, Fade = 1, Slide = 2, Blur = 3, Zoom = 4, Blackhole = 5;
    public const int RoleNone = 0, RoleBetween = 1, RoleIn = 2, RoleOut = 3;
    public const int UniformCount = 10;

    private const string Library = "hlib_imaging_transition";

    [DllImport(Library)] private static extern IntPtr hlib_transition_sksl_for(int effect);
    [DllImport(Library, EntryPoint = "hlib_transition_default_ms")] public static extern int DefaultMs(int effect);
    [DllImport(Library)] private static extern void hlib_transition_uniforms(int effect, float progress, float width, float height, [Out] float[] values);
    [DllImport(Library)] private static extern int hlib_transition_at(long offsetMs, long lengthMs, int between, int betweenMs,
        int @in, int inMs, int @out, int outMs, out int effect, out float progress);

    /// <summary>One effect as an SkSL shader with children uFrom and uTo.</summary>
    public static string Sksl(int effect) => Marshal.PtrToStringUTF8(hlib_transition_sksl_for(effect))!;

    /// <summary>[0] uEffect, [1] uProgress, [2..5] uHole, [6] uTime, [7..9] uTint.</summary>
    public static float[] Uniforms(int effect, float progress, float width, float height)
    {
        var values = new float[UniformCount];
        hlib_transition_uniforms(effect, progress, width, height, values);
        return values;
    }

    /// <summary>What runs this far into an item that has these effects, at their default lengths.</summary>
    public static (int Role, int Effect, float Progress) At(long offsetMs, long lengthMs, int between, int enter, int exit)
    {
        var role = hlib_transition_at(offsetMs, lengthMs, between, DefaultMs(between), enter, DefaultMs(enter),
            exit, DefaultMs(exit), out var effect, out var progress);
        return (role, effect, progress);
    }
}
