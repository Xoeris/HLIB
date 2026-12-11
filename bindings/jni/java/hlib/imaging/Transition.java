package hlib.imaging;

/** HLIB.Imaging.Transition: video and layer transitions, shared with the desktop. */
public final class Transition {
    public static final int NONE = 0, FADE = 1, SLIDE = 2, BLUR = 3, ZOOM = 4, BLACKHOLE = 5, SLICER = 6;
    public static final int ROLE_NONE = 0, ROLE_BETWEEN = 1, ROLE_IN = 2, ROLE_OUT = 3, ROLE_BETWEEN_NEXT = 4;
    public static final int UNIFORMS = 10;

    static {
        System.loadLibrary("hlib_imaging_transition_jni");
    }

    private Transition() {
    }

    public static native String glsl();

    public static native String agsl();

    public static native int defaultMs(int effect);

    /** [0] uEffect, [1] uProgress, [2..5] uHole, [6] uTime, [7..9] uTint. */
    public static native void uniforms(int effect, float progress, float width, float height, float[] out);

    /** Returns the role running at this offset; writes the effect and its progress into {@code result}. */
    public static native int at(long offsetMs, long lengthMs, int between, long prevLengthMs, int in, int inMs,
                                int out, int outMs, int next, long nextLengthMs, float[] result);

    /** SVG path data on a 24 x 24 grid: the stroked part, or the filled part. */
    public static native String icon(int effect, boolean filled);
}
