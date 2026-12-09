use std::ffi::CString;
use std::ptr;

pub const HLIB_ABI_VERSION: u32 = (0 << 16) | 1;

#[repr(C)]
pub struct HlibEditor {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct EditorToken {
    pub start: i32,
    pub length: i32,
    pub kind: u8,
    _reserved: [u8; 3],
}

extern "C" {
    fn hlib_editor_create(abi_version: u32, out_editor: *mut *mut HlibEditor) -> i32;
    fn hlib_editor_destroy(editor: *mut HlibEditor);
    fn hlib_editor_set_language(editor: *mut HlibEditor, language_id: *const std::os::raw::c_char) -> i32;
    fn hlib_editor_set_text(editor: *mut HlibEditor, utf8_text: *const u8, length: i32) -> i32;
    fn hlib_editor_get_text(editor: *const HlibEditor, out_buf: *mut u8, capacity: i32, out_length: *mut i32) -> i32;
    fn hlib_editor_get_line_count(editor: *const HlibEditor) -> i32;
    fn hlib_editor_tokenize_line(
        editor: *const HlibEditor,
        line: i32,
        out_tokens: *mut EditorToken,
        capacity: i32,
        out_count: *mut i32,
    ) -> i32;
}

pub struct CodeEditor {
    ptr: *mut HlibEditor,
}

impl CodeEditor {
    pub fn new() -> Result<Self, i32> {
        let mut ptr = ptr::null_mut();
        let st = unsafe { hlib_editor_create(HLIB_ABI_VERSION, &mut ptr) };
        if st != 0 || ptr.is_null() {
            return Err(st);
        }
        Ok(Self { ptr })
    }

    pub fn set_language(&mut self, lang: &str) -> Result<(), i32> {
        let c = CString::new(lang).map_err(|_| 1)?;
        let st = unsafe { hlib_editor_set_language(self.ptr, c.as_ptr()) };
        if st == 0 { Ok(()) } else { Err(st) }
    }

    pub fn set_text(&mut self, text: &str) -> Result<(), i32> {
        let st = unsafe { hlib_editor_set_text(self.ptr, text.as_ptr(), text.len() as i32) };
        if st == 0 { Ok(()) } else { Err(st) }
    }

    pub fn text(&self) -> Result<String, i32> {
        let mut len = 0i32;
        let st = unsafe { hlib_editor_get_text(self.ptr, ptr::null_mut(), 0, &mut len) };
        if st != 0 { return Err(st); }
        let mut buf = vec![0u8; (len + 1) as usize];
        let st = unsafe { hlib_editor_get_text(self.ptr, buf.as_mut_ptr(), buf.len() as i32, &mut len) };
        if st != 0 { return Err(st); }
        buf.truncate(len as usize);
        Ok(String::from_utf8_lossy(&buf).into_owned())
    }

    pub fn line_count(&self) -> i32 {
        unsafe { hlib_editor_get_line_count(self.ptr) }
    }

    pub fn tokenize_line(&self, line: i32) -> Result<Vec<EditorToken>, i32> {
        let mut count = 0i32;
        let st = unsafe { hlib_editor_tokenize_line(self.ptr, line, ptr::null_mut(), 0, &mut count) };
        if st != 0 { return Err(st); }
        let mut toks = vec![EditorToken::default(); count.max(0) as usize];
        let st = unsafe { hlib_editor_tokenize_line(self.ptr, line, toks.as_mut_ptr(), count, &mut count) };
        if st != 0 { return Err(st); }
        Ok(toks)
    }
}

impl Drop for CodeEditor {
    fn drop(&mut self) {
        unsafe { hlib_editor_destroy(self.ptr) };
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip_and_tokens() {
        let mut ed = CodeEditor::new().expect("create");
        ed.set_language("rust").unwrap();
        ed.set_text("fn main() {\n    let x = 7;\n}\n").unwrap();
        assert_eq!(ed.line_count(), 4);
        assert!(ed.text().unwrap().contains("let x = 7;"));
        let toks = ed.tokenize_line(0).unwrap();
        assert!(!toks.is_empty());
        assert_eq!(toks[0].kind, 1); // Keyword "fn"
    }
}
