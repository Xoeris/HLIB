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
}
