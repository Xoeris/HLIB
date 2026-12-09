package hlib.imaging;

public final class HlibImaging implements AutoCloseable {
    static {
        System.loadLibrary("hlib_imaging_jni");
    }

    private long handle;

    public HlibImaging(int width, int height, double fps) {
        this.handle = nativeCreate(width, height, fps);
        if (this.handle == 0L) {
            throw new IllegalStateException("Failed to create HLIB.Imaging composition");
        }
    }

    public int addTrack(String name, int kind) { return nativeAddTrack(handle, name, kind); }
    public int addClip(int trackId, String name, String uri, double startSec, double durSec, int accentRgba) {
        return nativeAddClip(handle, trackId, name, uri, startSec, durSec, accentRgba);
    }
    public int splitClip(int trackId, int clipId, double timeSec) { return nativeSplitClip(handle, trackId, clipId, timeSec); }
    public int renderFrame(double timeSec, int w, int h, byte[] rgbaOut) { return nativeRenderFrame(handle, timeSec, w, h, rgbaOut); }

    @Override
    public void close() {
        if (handle != 0L) {
            nativeDestroy(handle);
            handle = 0L;
        }
    }

    private static native long nativeCreate(int width, int height, double fps);
    private static native void nativeDestroy(long handle);
    private static native int nativeAddTrack(long handle, String name, int kind);
    private static native int nativeAddClip(long handle, int trackId, String name, String uri, double startSec, double durSec, int accentRgba);
    private static native int nativeSplitClip(long handle, int trackId, int clipId, double timeSec);
    private static native int nativeRenderFrame(long handle, double timeSec, int w, int h, byte[] rgbaOut);
}
