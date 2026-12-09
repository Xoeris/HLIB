using HLIB.CodeEditor;

using var editor = new NativeCodeEditor();
editor.SetLanguage("cpp");
editor.SetText("int value = 10;\n");
if (editor.LineCount != 2) throw new Exception($"Expected 2 lines, got {editor.LineCount}");

editor.SetSelection(12, 14);
editor.Insert("99");
if (editor.GetText() != "int value = 99;\n") throw new Exception($"Insert failed: {editor.GetText()}");

editor.Undo();
if (editor.GetText() != "int value = 10;\n") throw new Exception($"Undo failed: {editor.GetText()}");

var tokens = editor.TokenizeLine(0);
if (tokens.Length < 4 || tokens[0].Kind != 2) throw new Exception("TokenizeLine failed");

Console.WriteLine($"HLIB.CodeEditor .NET P/Invoke test passed (tokens={tokens.Length}).");
