//! JXL1 wire format: line + binary-frame splitter and small helpers.
//!
//! The device prints ESP-IDF log lines and tagged protocol lines on the same
//! serial stream. Only lines that start with `#<tag> ` are protocol traffic;
//! everything else is ignored here. After a reply `#<tag> ok bin <n> <crc> ...`
//! exactly `n` raw bytes follow, which the splitter collects as one frame.

use serde::Serialize;

#[derive(Debug, Clone, PartialEq)]
pub enum Msg {
    /// `#tag + <json>` data line.
    Plus(String),
    /// `#tag ok <text>` final reply (not a binary one).
    Ok(String),
    /// `#tag err <code> <message>`.
    Err { code: String, msg: String },
    /// `#tag ack <bytes-so-far>` during an upload.
    Ack(u64),
    /// `#tag ok bin <n> <crc> [extra]` followed by `n` raw bytes.
    Bin { crc: u32, extra: String, data: Vec<u8> },
}

#[derive(Debug, Clone, PartialEq)]
pub struct Event {
    pub tag: u32,
    pub msg: Msg,
}

struct BinState {
    tag: u32,
    n: usize,
    crc: u32,
    extra: String,
    buf: Vec<u8>,
}

#[derive(Default)]
pub struct Splitter {
    line: Vec<u8>,
    bin: Option<BinState>,
}

const MAX_LINE: usize = 8192;
/// Sanity cap for a binary frame (the protocol maximum is 32768; a shot is 64800).
const MAX_FRAME: usize = 1 << 20;

impl Splitter {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn feed(&mut self, mut bytes: &[u8], out: &mut Vec<Event>) {
        while !bytes.is_empty() {
            if let Some(b) = self.bin.as_mut() {
                let need = b.n - b.buf.len();
                let take = need.min(bytes.len());
                b.buf.extend_from_slice(&bytes[..take]);
                bytes = &bytes[take..];
                if b.buf.len() == b.n {
                    let b = self.bin.take().unwrap();
                    out.push(Event {
                        tag: b.tag,
                        msg: Msg::Bin { crc: b.crc, extra: b.extra, data: b.buf },
                    });
                }
                continue;
            }
            // Line mode: consume up to and including the next '\n'.
            match bytes.iter().position(|&c| c == b'\n') {
                Some(i) => {
                    self.line.extend_from_slice(&bytes[..i]);
                    bytes = &bytes[i + 1..];
                    let line = std::mem::take(&mut self.line);
                    self.handle_line(&line, out);
                }
                None => {
                    self.line.extend_from_slice(bytes);
                    bytes = &[];
                    if self.line.len() > MAX_LINE {
                        self.line.clear(); // garbage without a newline
                    }
                }
            }
        }
    }

    fn handle_line(&mut self, raw: &[u8], out: &mut Vec<Event>) {
        let raw = match raw.last() {
            Some(b'\r') => &raw[..raw.len() - 1],
            _ => raw,
        };
        if raw.first() != Some(&b'#') {
            return;
        }
        let text = String::from_utf8_lossy(raw);
        let Some((tag, rest)) = parse_tag(&text) else { return };
        let (word, tail) = match rest.split_once(' ') {
            Some((w, t)) => (w, t),
            None => (rest, ""),
        };
        match word {
            "+" => out.push(Event { tag, msg: Msg::Plus(tail.to_string()) }),
            "ack" => {
                if let Ok(n) = tail.trim().parse::<u64>() {
                    out.push(Event { tag, msg: Msg::Ack(n) });
                }
            }
            "err" => {
                let (code, msg) = tail.split_once(' ').unwrap_or((tail, ""));
                out.push(Event {
                    tag,
                    msg: Msg::Err { code: code.to_string(), msg: msg.to_string() },
                });
            }
            "ok" => {
                if let Some(bin) = tail.strip_prefix("bin ") {
                    let mut it = bin.splitn(3, ' ');
                    let n = it.next().and_then(|s| s.parse::<usize>().ok());
                    let crc = it.next().and_then(|s| u32::from_str_radix(s, 16).ok());
                    let extra = it.next().unwrap_or("").trim().to_string();
                    if let (Some(n), Some(crc)) = (n, crc) {
                        if n > MAX_FRAME {
                            return;
                        }
                        if n == 0 {
                            out.push(Event {
                                tag,
                                msg: Msg::Bin { crc, extra, data: Vec::new() },
                            });
                        } else {
                            self.bin = Some(BinState {
                                tag,
                                n,
                                crc,
                                extra,
                                buf: Vec::with_capacity(n),
                            });
                        }
                    }
                } else {
                    out.push(Event { tag, msg: Msg::Ok(tail.to_string()) });
                }
            }
            _ => {}
        }
    }
}

fn parse_tag(line: &str) -> Option<(u32, &str)> {
    let body = line.strip_prefix('#')?;
    let end = body.find(' ').unwrap_or(body.len());
    let tag: u32 = body[..end].parse().ok()?;
    if !(1..=99999).contains(&tag) {
        return None;
    }
    Some((tag, body.get(end + 1..).unwrap_or("")))
}

/// Quotes a path for the wire: `"..."` with `\"` and `\\` escapes.
pub fn quote(path: &str) -> String {
    let mut s = String::with_capacity(path.len() + 2);
    s.push('"');
    for c in path.chars() {
        if c == '"' || c == '\\' {
            s.push('\\');
        }
        s.push(c);
    }
    s.push('"');
    s
}

pub fn crc32(data: &[u8]) -> u32 {
    crc32fast::hash(data)
}

pub fn crc_hex(crc: u32) -> String {
    format!("{crc:08x}")
}

/// Error returned to the front end as `{ code, message }`.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct LinkError {
    pub code: String,
    pub message: String,
}

impl LinkError {
    pub fn new(code: &str, message: impl Into<String>) -> Self {
        LinkError { code: code.to_string(), message: message.into() }
    }
    pub fn disconnected() -> Self {
        Self::new("disconnected", "The device is not connected")
    }
    pub fn timeout() -> Self {
        Self::new("timeout", "The device did not answer in time")
    }
    pub fn cancelled() -> Self {
        Self::new("cancelled", "Cancelled")
    }
    pub fn badarg(m: impl Into<String>) -> Self {
        Self::new("badarg", m)
    }
}

impl std::fmt::Display for LinkError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(f, "{}: {}", self.code, self.message)
    }
}

impl std::error::Error for LinkError {}

impl From<std::io::Error> for LinkError {
    fn from(e: std::io::Error) -> Self {
        LinkError::new("io", e.to_string())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn feed_all(s: &mut Splitter, data: &[u8]) -> Vec<Event> {
        let mut out = Vec::new();
        s.feed(data, &mut out);
        out
    }

    #[test]
    fn ignores_log_lines_and_junk() {
        let mut s = Splitter::new();
        let ev = feed_all(&mut s, b"I (123) wifi: hello\r\n#abc ok x\n#0 ok x\n#100000 ok x\nplain\n");
        assert!(ev.is_empty());
    }

    #[test]
    fn splits_lines_across_chunks() {
        let mut s = Splitter::new();
        assert!(feed_all(&mut s, b"#7 + {\"n\":\"a").is_empty());
        let ev = feed_all(&mut s, b"\"}\r\n#7 ok {\"count\":1}\n");
        assert_eq!(
            ev,
            vec![
                Event { tag: 7, msg: Msg::Plus("{\"n\":\"a\"}".into()) },
                Event { tag: 7, msg: Msg::Ok("{\"count\":1}".into()) },
            ]
        );
    }

    #[test]
    fn err_and_ack() {
        let mut s = Splitter::new();
        let ev = feed_all(&mut s, b"#5 ack 4096\n#5 err crc bad checksum here\n#6 err denied\n");
        assert_eq!(ev[0].msg, Msg::Ack(4096));
        assert_eq!(ev[1].msg, Msg::Err { code: "crc".into(), msg: "bad checksum here".into() });
        assert_eq!(ev[2].msg, Msg::Err { code: "denied".into(), msg: String::new() });
    }

    #[test]
    fn binary_frame_with_embedded_newlines_and_hashes() {
        let mut s = Splitter::new();
        let payload: Vec<u8> = b"\n#4 ok bin 3 00000000\n\r\x00\xff".to_vec();
        let crc = crc32(&payload);
        let mut wire = format!("#4 ok bin {} {}\n", payload.len(), crc_hex(crc)).into_bytes();
        wire.extend_from_slice(&payload);
        wire.extend_from_slice(b"#4 + after\n");
        // feed one byte at a time to stress the state machine
        let mut ev = Vec::new();
        for b in &wire {
            s.feed(std::slice::from_ref(b), &mut ev);
        }
        assert_eq!(ev.len(), 2);
        match &ev[0].msg {
            Msg::Bin { crc: c, data, extra } => {
                assert_eq!(*c, crc);
                assert_eq!(data, &payload);
                assert!(extra.is_empty());
            }
            m => panic!("unexpected {m:?}"),
        }
        assert_eq!(ev[1].msg, Msg::Plus("after".into()));
    }

    #[test]
    fn zero_length_frame_and_extra() {
        let mut s = Splitter::new();
        let ev = feed_all(&mut s, b"#4 ok bin 0 00000000\n#12 ok bin 2 0000abcd 240 135\nxy");
        assert_eq!(ev[0].msg, Msg::Bin { crc: 0, extra: String::new(), data: vec![] });
        assert_eq!(
            ev[1].msg,
            Msg::Bin { crc: 0xabcd, extra: "240 135".into(), data: b"xy".to_vec() }
        );
    }

    #[test]
    fn quote_escapes() {
        assert_eq!(quote("/sd/a b/\"x\\y\".txt"), "\"/sd/a b/\\\"x\\\\y\\\".txt\"");
    }

    #[test]
    fn crc_matches_zlib() {
        assert_eq!(crc32(b"123456789"), 0xCBF43926);
    }
}
