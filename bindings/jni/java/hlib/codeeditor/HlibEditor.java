package hlib.codeeditor;

public final class HlibEditor implements AutoCloseable {
    static {
        System.loadLibrary("hlib_editor_jni");
    }

    private long handle;

    public HlibEditor() {
        this.handle = nativeCreate();
        if (this.handle == 0L) {
            throw new IllegalStateException("Failed to create HLIB CodeEditor native instance");
        }
    }

    public void setText(String text) {
        nativeSetText(handle, text);
    }

    public String getText() {
        return nativeGetText(handle);
    }

    public int getLineCount() {
        return nativeLineCount(handle);
    }

    @Override
    public void close() {
        if (handle != 0L) {
            nativeDestroy(handle);
            handle = 0L;
        }
    }

    private static native long nativeCreate();
    private static native void nativeDestroy(long handle);
    private static native int nativeSetText(long handle, String text);
    private static native String nativeGetText(long handle);
    private static native int nativeLineCount(long handle);

    public static void main(String[] args) {
        try (HlibEditor ed = new HlibEditor()) {
            ed.setText("int main() {\n    return 0;\n}\n");
            if (ed.getLineCount() != 4 || !ed.getText().contains("return 0;")) {
                throw new AssertionError("JNI smoke check failed");
            }
            System.out.println("HLIB JNI smoke test passed (lines=" + ed.getLineCount() + ")");
        }
    }
}
