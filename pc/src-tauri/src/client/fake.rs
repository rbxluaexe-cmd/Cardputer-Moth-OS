//! In-memory fake device + pipe transport for tests. Speaks enough JXL1 to exercise the client.

use crate::proto::{crc32, crc_hex};
use std::collections::BTreeMap;
use std::io::{Read, Write};
use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::Duration;

pub struct PipeReader {
    rx: Receiver<Vec<u8>>,
    buf: Vec<u8>,
    pos: usize,
}
impl Read for PipeReader {
    fn read(&mut self, out: &mut [u8]) -> std::io::Result<usize> {
        if self.pos >= self.buf.len() {
            match self.rx.recv_timeout(Duration::from_millis(20)) {
                Ok(v) => {
                    self.buf = v;
                    self.pos = 0;
                }
                Err(RecvTimeoutError::Timeout) => return Err(std::io::ErrorKind::TimedOut.into()),
                Err(RecvTimeoutError::Disconnected) => return Ok(0),
            }
        }
        let n = out.len().min(self.buf.len() - self.pos);
        out[..n].copy_from_slice(&self.buf[self.pos..self.pos + n]);
        self.pos += n;
        Ok(n)
    }
}

pub struct PipeWriter(pub Sender<Vec<u8>>);
impl Write for PipeWriter {
    fn write(&mut self, data: &[u8]) -> std::io::Result<usize> {
        self.0
            .send(data.to_vec())
            .map(|_| data.len())
            .map_err(|_| std::io::ErrorKind::BrokenPipe.into())
    }
    fn flush(&mut self) -> std::io::Result<()> {
        Ok(())
    }
}

pub fn pipe() -> (PipeWriter, PipeReader) {
    let (tx, rx) = channel();
    (PipeWriter(tx), PipeReader { rx, buf: Vec::new(), pos: 0 })
}

#[derive(Default)]
pub struct FakeState {
    pub files: BTreeMap<String, Vec<u8>>,
    pub dirs: Vec<String>,
    pub time: Option<(i64, Option<String>)>,
    /// Corrupt the CRC of the next N `get` replies.
    pub bad_get_crc: u32,
    /// Chatter (log lines) is injected between protocol lines.
    pub chatter: bool,
}


/// Starts a fake device. Returns (client reader, client writer, state).
pub fn spawn() -> (PipeReader, PipeWriter, Arc<Mutex<FakeState>>) {
    let (dev_out, client_in) = pipe(); // device -> client
    let (client_out, mut dev_in) = pipe(); // client -> device
    let state = Arc::new(Mutex::new(FakeState {
        chatter: true,
        dirs: vec!["/sd".into(), "/data".into()],
        ..Default::default()
    }));
    let st = state.clone();
    thread::spawn(move || {
        let mut out = dev_out;
        let mut line: Vec<u8> = Vec::new();
        let mut put: Option<PutState> = None;
        let mut b = [0u8; 8192];
        loop {
            let n = match dev_in.read(&mut b) {
                Ok(0) => return,
                Ok(n) => n,
                Err(e) if e.kind() == std::io::ErrorKind::TimedOut => continue,
                Err(_) => return,
            };
            let mut i = 0;
            while i < n {
                if let Some(p) = put.as_mut() {
                    let take = (n - i).min(p.chunk_left);
                    p.data.extend_from_slice(&b[i..i + take]);
                    p.chunk_left -= take;
                    i += take;
                    if p.chunk_left == 0 || p.data.len() as u64 == p.size {
                        let got = p.data.len() as u64;
                        let tag = p.tag;
                        if got == p.size {
                            let ok = crc_hex(crc32(&p.data)) == p.crc;
                            let p = put.take().unwrap();
                            let mut s = st.lock().unwrap();
                            if ok {
                                s.files.insert(p.path, p.data);
                                let _ = out.write_all(
                                    format!("#{tag} ack {got}\n#{tag} ok {{\"size\":{got}}}\n").as_bytes(),
                                );
                            } else {
                                let _ = out.write_all(format!("#{tag} err crc checksum mismatch\n").as_bytes());
                            }
                        } else {
                            p.chunk_left = 4096.min((p.size - got) as usize);
                            let _ = out.write_all(format!("#{tag} ack {got}\n").as_bytes());
                        }
                    }
                    continue;
                }
                let c = b[i];
                i += 1;
                if c != b'\n' {
                    line.push(c);
                    continue;
                }
                let text = String::from_utf8_lossy(&line).trim_end_matches('\r').to_string();
                line.clear();
                handle(&text, &st, &mut out, &mut put);
            }
        }
    });
    (client_in, client_out, state)
}

struct PutState {
    tag: u32,
    path: String,
    size: u64,
    crc: String,
    data: Vec<u8>,
    chunk_left: usize,
}

fn args(rest: &str) -> Vec<String> {
    // quoted paths with \" and \\ escapes, or bare words
    let mut v = Vec::new();
    let mut cur = String::new();
    let mut inq = false;
    let mut has = false;
    let mut it = rest.chars().peekable();
    while let Some(c) = it.next() {
        match c {
            '"' => {
                inq = !inq;
                has = true;
            }
            '\\' if inq => {
                if let Some(n) = it.next() {
                    cur.push(n);
                }
            }
            ' ' if !inq => {
                if has || !cur.is_empty() {
                    v.push(std::mem::take(&mut cur));
                    has = false;
                }
            }
            _ => cur.push(c),
        }
    }
    if has || !cur.is_empty() {
        v.push(cur);
    }
    v
}

fn handle(text: &str, st: &Arc<Mutex<FakeState>>, out: &mut PipeWriter, put: &mut Option<PutState>) {
    let Some(body) = text.strip_prefix('#') else { return };
    let Some((tag_s, rest)) = body.split_once(' ') else { return };
    let Ok(tag) = tag_s.parse::<u32>() else { return };
    let (cmd, tail) = rest.split_once(' ').unwrap_or((rest, ""));
    let a = args(tail);
    let mut s = st.lock().unwrap();
    if s.chatter {
        let _ = out.write_all(b"I (1234) link: noise before reply\r\n");
    }
    let mut send = |t: String| {
        let _ = out.write_all(t.as_bytes());
    };
    let path_ok = |p: &str| (p.starts_with("/sd") || p.starts_with("/data") || p == "/") && !p.contains("..");
    match cmd {
        "hello" => send(format!(
            "#{tag} ok {{\"proto\":1,\"app\":\"SCHOOL\",\"ver\":\"test\",\"heap\":100000,\"bat_mv\":4000,\"bat_pct\":80,\"usb\":1,\"sd\":1,\"time\":1700000000,\"time_valid\":1,\"tz\":\"UTC0\"}}\n"
        )),
        "df" => send(format!(
            "#{tag} ok {{\"data\":{{\"free\":1000,\"total\":2000}},\"sd\":{{\"free\":5000,\"total\":9000}}}}\n"
        )),
        "ls" => {
            let dir = a.first().cloned().unwrap_or_default();
            if !path_ok(&dir) {
                send(format!("#{tag} err denied path\n"));
                return;
            }
            if dir == "/" {
                send(format!("#{tag} + {{\"n\":\"data\",\"d\":1,\"s\":0,\"t\":0}}\n"));
                send(format!("#{tag} + {{\"n\":\"sd\",\"d\":1,\"s\":0,\"t\":0}}\n"));
                send(format!("#{tag} ok {{\"count\":2}}\n"));
                return;
            }
            let prefix = format!("{}/", dir.trim_end_matches('/'));
            let mut count = 0;
            for (p, data) in s.files.iter() {
                if let Some(r) = p.strip_prefix(&prefix) {
                    if !r.contains('/') {
                        let name = r.replace('\\', "\\\\").replace('"', "\\\"");
                        send(format!("#{tag} + {{\"n\":\"{name}\",\"d\":0,\"s\":{},\"t\":1700000000}}\n", data.len()));
                        count += 1;
                    }
                }
            }
            send(format!("#{tag} ok {{\"count\":{count}}}\n"));
        }
        "get" => {
            let p = a.first().cloned().unwrap_or_default();
            let off: usize = a.get(1).and_then(|x| x.parse().ok()).unwrap_or(0);
            let len: usize = a.get(2).and_then(|x| x.parse().ok()).unwrap_or(0);
            match s.files.get(&p) {
                None => send(format!("#{tag} err notfound no such file\n")),
                Some(d) => {
                    let end = (off + len.min(32768)).min(d.len());
                    let chunk: Vec<u8> = if off >= d.len() { vec![] } else { d[off..end].to_vec() };
                    let mut crc = crc32(&chunk);
                    if s.bad_get_crc > 0 && !chunk.is_empty() {
                        s.bad_get_crc -= 1;
                        crc ^= 1;
                    }
                    let mut frame = format!("#{tag} ok bin {} {}\n", chunk.len(), crc_hex(crc)).into_bytes();
                    frame.extend_from_slice(&chunk);
                    let _ = out.write_all(&frame);
                }
            }
        }
        "put" => {
            let p = a.first().cloned().unwrap_or_default();
            let size: u64 = a.get(1).and_then(|x| x.parse().ok()).unwrap_or(0);
            let crc = a.get(2).cloned().unwrap_or_default();
            if !path_ok(&p) {
                send(format!("#{tag} err denied path\n"));
                return;
            }
            send(format!("#{tag} ok ready 4096\n"));
            if size == 0 {
                s.files.insert(p, vec![]);
                send(format!("#{tag} ok {{\"size\":0}}\n"));
            } else {
                *put = Some(PutState {
                    tag,
                    path: p,
                    size,
                    crc,
                    data: Vec::new(),
                    chunk_left: 4096.min(size as usize),
                });
            }
        }
        "rm" => {
            let p = a.first().cloned().unwrap_or_default();
            if s.files.remove(&p).is_some() {
                send(format!("#{tag} ok\n"));
            } else {
                send(format!("#{tag} err notfound missing\n"));
            }
        }
        "mv" => {
            let (f, t) = (a.first().cloned().unwrap_or_default(), a.get(1).cloned().unwrap_or_default());
            if s.files.contains_key(&t) {
                send(format!("#{tag} err exists target exists\n"));
            } else if let Some(d) = s.files.remove(&f) {
                s.files.insert(t, d);
                send(format!("#{tag} ok\n"));
            } else {
                send(format!("#{tag} err notfound missing\n"));
            }
        }
        "mkdir" => {
            s.dirs.push(a.first().cloned().unwrap_or_default());
            send(format!("#{tag} ok\n"));
        }
        "time" => {
            let e: i64 = a.first().and_then(|x| x.parse().ok()).unwrap_or(0);
            s.time = Some((e, a.get(1).cloned()));
            send(format!("#{tag} ok\n"));
        }
        "shot" => {
            let px = vec![0x1Fu8; 240 * 135 * 2];
            let mut frame = format!("#{tag} ok bin {} {} 240 135\n", px.len(), crc_hex(crc32(&px))).into_bytes();
            frame.extend_from_slice(&px);
            let _ = out.write_all(&frame);
        }
        "ring" => {
            send(format!("#{tag} + {{\"key\":\"built-in:dawn\",\"name\":\"Dawn\"}}\n"));
            send(format!("#{tag} ok\n"));
        }
        "play" | "stop" | "drive" => send(format!("#{tag} ok\n")),
        _ => send(format!("#{tag} err unknown no such command\n")),
    }
}
