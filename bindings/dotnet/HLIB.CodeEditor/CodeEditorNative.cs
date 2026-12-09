using System.Runtime.InteropServices;
using System.Text;

namespace HLIB.CodeEditor;

[StructLayout(LayoutKind.Sequential)]
public struct EditorToken
{
    public int Start;
    public int Length;
    public byte Kind;
    private byte _r0, _r1, _r2;
}

public sealed class NativeCodeEditor : IDisposable
{
    public const uint AbiVersion = (0u << 16) | 1u;
    private const string LibName = "hlib_editor_c";

    private nint _handle;

    public NativeCodeEditor()
    {
        var st = hlib_editor_create(AbiVersion, out _handle);
        if (st != 0 || _handle == 0)
            throw new InvalidOperationException($"hlib_editor_create failed with status {st}");
    }

    public void SetLanguage(string languageId) => Check(hlib_editor_set_language(_handle, languageId));

    public void SetText(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        Check(hlib_editor_set_text(_handle, bytes, bytes.Length));
    }

    public string GetText()
    {
        Check(hlib_editor_get_text(_handle, null, 0, out var len));
        if (len <= 0) return string.Empty;
        var buf = new byte[len + 1];
        Check(hlib_editor_get_text(_handle, buf, buf.Length, out _));
        return Encoding.UTF8.GetString(buf, 0, len);
    }

    public int LineCount => hlib_editor_get_line_count(_handle);

    public void SetSelection(int start, int end) => Check(hlib_editor_set_selection(_handle, start, end));

    public void Insert(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        Check(hlib_editor_insert(_handle, bytes, bytes.Length));
    }

    public void Undo() => Check(hlib_editor_undo(_handle));
    public void Redo() => Check(hlib_editor_redo(_handle));

    public EditorToken[] TokenizeLine(int line)
    {
        Check(hlib_editor_tokenize_line(_handle, line, null, 0, out var count));
        if (count <= 0) return Array.Empty<EditorToken>();
        var tokens = new EditorToken[count];
        Check(hlib_editor_tokenize_line(_handle, line, tokens, count, out _));
        return tokens;
    }

    public void Dispose()
    {
        if (_handle != 0)
        {
            hlib_editor_destroy(_handle);
            _handle = 0;
        }
    }

    private static void Check(int status)
    {
        if (status != 0) throw new InvalidOperationException($"HLIB.CodeEditor error status {status}");
    }

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_create(uint abiVersion, out nint outEditor);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern void hlib_editor_destroy(nint editor);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_set_language(nint editor, [MarshalAs(UnmanagedType.LPUTF8Str)] string languageId);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_set_text(nint editor, byte[] utf8Text, int length);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_get_text(nint editor, byte[]? outBuf, int capacity, out int outLength);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_get_line_count(nint editor);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_set_selection(nint editor, int start, int end);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_insert(nint editor, byte[] utf8Text, int length);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_undo(nint editor);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_redo(nint editor);

    [DllImport(LibName, CallingConvention = CallingConvention.Cdecl)]
    private static extern int hlib_editor_tokenize_line(nint editor, int line, [Out] EditorToken[]? outTokens, int capacity, out int outCount);
}
