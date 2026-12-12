package hlib.audio;

/** HLIB.Audio: resampling to the 48 kHz stereo mix format, time stretching, mixing, limiting and peaks. */
public final class HlibAudio {
    public static final int MIX_RATE = 48000;
    public static final int MIX_CHANNELS = 2;

    static {
        System.loadLibrary("hlib_audio_jni");
    }

    private HlibAudio() {
    }

    /** Converts one source's 16-bit PCM to the mix format, block by block. */
    public static final class Resampler implements AutoCloseable {
        private long handle;

        public Resampler(int sampleRate, int channels) {
            handle = nativeResamplerCreate(sampleRate, channels);
        }

        /** Converts the first {@code samples} values of {@code in}; returns interleaved stereo at {@link #MIX_RATE}. */
        public short[] process(short[] in, int samples) {
            if (handle == 0L) throw new IllegalStateException("Resampler is closed");
            return nativeResamplerProcess(handle, in, samples);
        }

        @Override
        public void close() {
            if (handle != 0L) {
                nativeResamplerDestroy(handle);
                handle = 0L;
            }
        }
    }

    /** Changes the speed of mix-format sound without changing its pitch. */
    public static final class Stretcher implements AutoCloseable {
        private long handle;

        /** @param speed 2 plays twice as fast, 0.5 half as fast */
        public Stretcher(float speed) {
            handle = nativeStretcherCreate(speed);
        }

        /** Takes the first {@code samples} values of {@code in}; returns the output that is ready, possibly none. */
        public short[] process(short[] in, int samples) {
            if (handle == 0L) throw new IllegalStateException("Stretcher is closed");
            return nativeStretcherProcess(handle, in, samples);
        }

        @Override
        public void close() {
            if (handle != 0L) {
                nativeStretcherDestroy(handle);
                handle = 0L;
            }
        }
    }

    /** Adds {@code count} samples from {@code src} onto {@code bus}, scaled by {@code gain}. */
    public static void mixAdd(float[] bus, int busOffset, short[] src, int srcOffset, int count, float gain) {
        nativeMixAdd(bus, busOffset, src, srcOffset, count, gain);
    }

    private static native void nativeVoice(int mode, float[] state, short[] pcm, int count);

    private static native int nativeVoiceCount();

    private static native String nativeVoiceName(int mode);

    public static final int VOICE_STATE = 16;

    /** Voice tools (1 reduce noise, 2 enhance, 3 loudness, 4 isolate) applied in place to stereo samples. */
    public static void voice(int mode, float[] state, short[] pcm, int count) {
        nativeVoice(mode, state, pcm, count);
    }

    public static int voiceCount() {
        return nativeVoiceCount();
    }

    public static String voiceName(int mode) {
        return nativeVoiceName(mode);
    }

    /** Converts the bus to 16-bit with a soft limiter. */
    public static void limit(float[] bus, short[] out, int count) {
        nativeLimit(bus, out, count);
    }

    /** Largest absolute sample of a range, 0..1. */
    public static float peak(short[] src, int offset, int count) {
        return nativePeak(src, offset, count);
    }

    private static native long nativeResamplerCreate(int sampleRate, int channels);
    private static native void nativeResamplerDestroy(long handle);
    private static native short[] nativeResamplerProcess(long handle, short[] in, int samples);
    private static native long nativeStretcherCreate(float speed);
    private static native void nativeStretcherDestroy(long handle);
    private static native short[] nativeStretcherProcess(long handle, short[] in, int samples);
    private static native void nativeMixAdd(float[] bus, int busOffset, short[] src, int srcOffset, int count, float gain);
    private static native void nativeLimit(float[] bus, short[] out, int count);
    private static native float nativePeak(short[] src, int offset, int count);
}
