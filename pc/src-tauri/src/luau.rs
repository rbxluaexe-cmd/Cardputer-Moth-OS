//! Luau compiler (built from ref/luau by build.rs, the same commit as the device VM).
//! `compile` turns source text into bytecode, or into errors with line numbers.

use serde::Serialize;
use std::os::raw::{c_char, c_int};

extern "C" {
    fn janus_luau_compile(source: *const c_char, size: usize, optimization: c_int, debug: c_int, out_size: *mut usize) -> *mut c_char;
    fn janus_luau_free(p: *mut c_char);
}

/// Same defaults as `luau-compile --binary -O1 -g1` (tools/luau/build.ps1): line numbers kept for runtime errors.
pub const OPTIMIZATION: i32 = 1;
pub const DEBUG_LEVEL: i32 = 1;

#[derive(Debug, Clone, Serialize, PartialEq, Eq)]
pub struct CompileIssue {
    /// 1-based line (0 when the compiler gave none)
    pub line: u32,
    pub message: String,
}

/// Bytecode (first byte = bytecode version, never 0) or the list of errors.
pub fn compile(source: &str) -> Result<Vec<u8>, Vec<CompileIssue>> {
    let mut size: usize = 0;
    // SAFETY: the shim copies nothing from `source` past the call; the returned buffer is owned by us until freed.
    let ptr = unsafe { janus_luau_compile(source.as_ptr() as *const c_char, source.len(), OPTIMIZATION, DEBUG_LEVEL, &mut size) };
    if ptr.is_null() || size == 0 {
        return Err(vec![CompileIssue { line: 0, message: "The Luau compiler returned nothing".into() }]);
    }
    let bytes = unsafe { std::slice::from_raw_parts(ptr as *const u8, size) }.to_vec();
    unsafe { janus_luau_free(ptr) };
    if bytes[0] == 0 {
        Err(parse_errors(&String::from_utf8_lossy(&bytes[1..])))
    } else {
        Ok(bytes)
    }
}

/// The compiler's error text is "<chunk>:<line>: <message>", several errors separated by newlines.
fn parse_errors(text: &str) -> Vec<CompileIssue> {
    let mut out: Vec<CompileIssue> = Vec::new();
    for raw in text.lines() {
        let raw = raw.trim_end();
        if raw.is_empty() {
            continue;
        }
        if let Some(issue) = parse_line(raw) {
            out.push(issue);
        } else if let Some(last) = out.last_mut() {
            // continuation of the previous message
            last.message.push(' ');
            last.message.push_str(raw.trim());
        } else {
            out.push(CompileIssue { line: 0, message: raw.to_string() });
        }
    }
    if out.is_empty() {
        out.push(CompileIssue { line: 0, message: text.trim().to_string() });
    }
    out
}

fn parse_line(raw: &str) -> Option<CompileIssue> {
    // find ":<digits>:" (the chunk name itself may contain colons, e.g. a drive letter)
    let b = raw.as_bytes();
    let mut i = 0;
    while i < b.len() {
        if b[i] == b':' {
            let mut j = i + 1;
            while j < b.len() && b[j].is_ascii_digit() {
                j += 1;
            }
            if j > i + 1 && j < b.len() && b[j] == b':' {
                let line: u32 = raw[i + 1..j].parse().ok()?;
                return Some(CompileIssue { line, message: raw[j + 1..].trim().to_string() });
            }
        }
        i += 1;
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn valid_script_compiles() {
        let src = "local function fib(n) if n < 2 then return n end return fib(n-1) + fib(n-2) end\nprint(fib(10))\n";
        let bc = compile(src).expect("compiles");
        assert!(bc[0] != 0, "first byte is the bytecode version");
        assert!((3..=14).contains(&bc[0]), "version {} in the supported range", bc[0]);
        assert!(bc.len() > 20);
    }

    #[test]
    fn luau_syntax_compiles() {
        let src = "local x: number = 3\nx += 2\nfor i = 1, 3 do if i == 2 then continue end end\nlocal t = {a = 1}\nprint(`v{x}`, t.a)\n";
        compile(src).expect("Luau extensions compile");
    }

    #[test]
    fn syntax_error_reports_line() {
        let err = compile("local a = 1\nlocal b = = 2\nprint(a)\n").unwrap_err();
        assert!(!err.is_empty());
        assert_eq!(err[0].line, 2, "{:?}", err);
        assert!(!err[0].message.is_empty());
    }

    #[test]
    fn unfinished_block_reports_line() {
        let err = compile("function f()\n  return 1\n").unwrap_err();
        assert!(err[0].line >= 2, "{:?}", err);
    }

    #[test]
    fn empty_source_is_fine() {
        let bc = compile("").expect("empty script compiles");
        assert!(bc[0] != 0);
    }

    #[test]
    fn parses_error_text() {
        let v = parse_errors("main:7: Expected identifier when parsing expression, got ')'");
        assert_eq!(v, vec![CompileIssue { line: 7, message: "Expected identifier when parsing expression, got ')'".into() }]);
        let v = parse_errors("C:\\x\\main:3: bad\nsecond line");
        assert_eq!(v[0].line, 3);
        assert!(v[0].message.contains("second line"));
    }
}
