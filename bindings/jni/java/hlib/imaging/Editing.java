package hlib.imaging;

/** HLIB.Imaging.Editing: trimming clips on a timeline, and what an export setting means. */
public final class Editing {
    static {
        System.loadLibrary("hlib_imaging_editing_jni");
    }

    /** Resolution, frame rate and bitrate each have this many steps. */
    public static final int STEPS = 5;

    private Editing() {
    }

    /** Drags one end of an item; {@code io} is {start, duration, sourceIn} in ms. See Editing.h. */
    public static native void trim(boolean left, long deltaMs, long sourceMs, double speed, boolean ripple, long[] io);

    public static native int resolution(int step);

    public static native int frameRate(int step);

    public static native int mbps(int step);

    /** {width, height}. */
    public static native int[] size(int shortSide, boolean portrait);

    public static native int recommendedMbpsStep(int shortSide, int frameRate);

    public static native long bytes(long durationMs, int mbps);

    public static native String scaleGlsl();

    /** How many numbers make an adjustment: brightness, contrast, saturation, temperature, tint, hue, fade, sepia. */
    public static final int ADJUSTMENTS = 8;

    /** The shared look shader body; see HLIB's Look.cpp for what the host defines above it. */
    public static native String lookGlsl();

    /** Video repair on packed I420 frames: average luma, motion of cur against prev, and a shifted/zoomed/gained copy. */
    public static native float videoMean(byte[] frame, int w, int h);

    public static native float[] videoMotion(byte[] prev, byte[] cur, int w, int h);

    public static native void videoTransform(byte[] src, byte[] dst, int w, int h, float dx, float dy, float zoom,
                                             float gain);

    public static native int comboCount();

    public static native String comboName(int kind);

    /** {dx, dy, scale multiplier, extra degrees, opacity multiplier} [ms] into a looping combo animation. */
    public static native float[] comboAt(int kind, long ms);

    /** Numbers in a look: mask kind, feather, invert, size, x, y, turn, sharpen, denoise, motion blur. */
    public static final int LOOK = 10;

    public static native int maskCount();

    public static native String maskName(int kind);

    public static native int aspectCount();

    public static native String aspectName(int index);

    /** Width / height; 0 for "Original". */
    public static native float aspectRatio(int index);

    /** Even size for any ratio, the shorter side being [shortSide]. */
    public static native int[] sizeFor(int shortSide, float ratio);

    public static native String adjustName(int which);

    /** {lowest, highest}. */
    public static native float[] adjustRange(int which);

    /** The 4x5 colour matrix, in 0..1 units, for an adjustment. */
    public static native float[] adjustMatrix(float[] values);

    public static native int filterCount();

    public static native String filterName(int filter);

    /** The adjustment of a look at a strength from 0 to 1. */
    public static native float[] filterValues(int filter, float strength);
}
