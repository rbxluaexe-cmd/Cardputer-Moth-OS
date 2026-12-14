//! JXL1 client: a reader thread routes tagged replies to waiting callers; the
//! typed operations (ls, get, put, ...) are built on top of `request`.
//!
//! One command is in flight at a time (`op` lock), except that a download takes
//! the lock per chunk so listings can interleave with it. An upload holds the
//! lock for its whole duration because the device is reading raw bytes.

use crate::proto::{crc32, crc_hex, quote, Event, LinkError, Msg, Splitter};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::io::{ErrorKind, Read, Seek, SeekFrom, Write};
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

pub const GET_CHUNK: usize = 32768;
pub const PUT_CHUNK: usize = 4096;
const T_CMD: Duration = Duration::from_secs(5);
const T_FINISH: Duration = Duration::from_secs(20);

type Pending = Arc<Mutex<HashMap<u32, Sender<Msg>>>>;

pub struct Client {
    writer: Mutex<Box<dyn Write + Send>>,
    pending: Pending,
    next_tag: AtomicU32,
    op: Mutex<()>,
    alive: Arc<AtomicBool>,
    stop: Arc<AtomicBool>,
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq)]
pub struct Entry {
    pub n: String,
    pub d: u8,
    pub s: u64,
    pub t: i64,
}

#[derive(Debug, Clone)]
pub struct Reply {
    pub plus: Vec<String>,
    pub ok: String,
}

struct CallGuard<'a> {
    pending: &'a Pending,
    tag: u32,
}
impl Drop for CallGuard<'_> {
    fn drop(&mut self) {
        self.pending.lock().unwrap().remove(&self.tag);
    }
}

impl Client {
    /// `on_close` runs once when the reader stops (EOF, I/O error or `close()`).
    pub fn new(
        mut reader: Box<dyn Read + Send>,
        writer: Box<dyn Write + Send>,
        on_close: Box<dyn FnOnce() + Send>,
    ) -> Arc<Client> {
        let pending: Pending = Arc::new(Mutex::new(HashMap::new()));
        let alive = Arc::new(AtomicBool::new(true));
        let stop = Arc::new(AtomicBool::new(false));
        let client = Arc::new(Client {
            writer: Mutex::new(writer),
            pending: pending.clone(),
            next_tag: AtomicU32::new(1),
            op: Mutex::new(()),
            alive: alive.clone(),
            stop: stop.clone(),
        });
        thread::spawn(move || {
            let mut sp = Splitter::new();
            let mut buf = vec![0u8; 16384];
            let mut events: Vec<Event> = Vec::new();
            while !stop.load(Ordering::Relaxed) {
                match reader.read(&mut buf) {
                    Ok(0) => break,
                    Ok(n) => {
                        events.clear();
                        sp.feed(&buf[..n], &mut events);
                        let map = pending.lock().unwrap();
                        for ev in events.drain(..) {
                            if let Some(tx) = map.get(&ev.tag) {
                                let _ = tx.send(ev.msg);
                            }
                        }
                    }
                    Err(e) if matches!(e.kind(), ErrorKind::TimedOut | ErrorKind::WouldBlock | ErrorKind::Interrupted) => {}
                    Err(_) => break,
                }
            }
            alive.store(false, Ordering::SeqCst);
            pending.lock().unwrap().clear(); // wakes every waiter with Disconnected
            on_close();
        });
        client
    }

    pub fn is_alive(&self) -> bool {
        self.alive.load(Ordering::SeqCst)
    }

    pub fn close(&self) {
        self.stop.store(true, Ordering::SeqCst);
    }

    fn begin(&self) -> Result<(u32, Receiver<Msg>, CallGuard<'_>), LinkError> {
        if !self.is_alive() {
            return Err(LinkError::disconnected());
        }
        let tag = (self.next_tag.fetch_add(1, Ordering::Relaxed) % 99999) + 1;
        let (tx, rx) = channel();
        self.pending.lock().unwrap().insert(tag, tx);
        Ok((tag, rx, CallGuard { pending: &self.pending, tag }))
    }

    fn write_all(&self, data: &[u8]) -> Result<(), LinkError> {
        let mut w = self.writer.lock().unwrap();
        w.write_all(data).and_then(|_| w.flush()).map_err(|e| {
            self.alive.store(false, Ordering::SeqCst);
            LinkError::from(e)
        })
    }

    fn send_cmd(&self, tag: u32, cmd: &str) -> Result<(), LinkError> {
        let line = format!("#{tag} {cmd}\n");
        if line.len() > 1023 {
            return Err(LinkError::new("toolong", "Command line too long"));
        }
        if cmd.contains('\n') {
            return Err(LinkError::badarg("Newline in argument"));
        }
        self.write_all(line.as_bytes())
    }

    fn recv(rx: &Receiver<Msg>, timeout: Duration) -> Result<Msg, LinkError> {
        match rx.recv_timeout(timeout) {
            Ok(m) => Ok(m),
            Err(RecvTimeoutError::Timeout) => Err(LinkError::timeout()),
            Err(RecvTimeoutError::Disconnected) => Err(LinkError::disconnected()),
        }
    }

    fn dev_err(code: String, msg: String) -> LinkError {
        LinkError { code, message: msg }
    }

    /// Sends one command and collects `+` lines until the final `ok`.
    pub fn request(&self, cmd: &str, timeout: Duration) -> Result<Reply, LinkError> {
        let _op = self.op.lock().unwrap();
        self.request_locked(cmd, timeout)
    }

    fn request_locked(&self, cmd: &str, timeout: Duration) -> Result<Reply, LinkError> {
        let (tag, rx, _g) = self.begin()?;
        self.send_cmd(tag, cmd)?;
        let mut plus = Vec::new();
        loop {
            match Self::recv(&rx, timeout)? {
                Msg::Plus(s) => plus.push(s),
                Msg::Ok(s) => return Ok(Reply { plus, ok: s }),
                Msg::Err { code, msg } => return Err(Self::dev_err(code, msg)),
                Msg::Ack(_) => {}
                Msg::Bin { .. } => return Err(LinkError::new("proto", "Unexpected binary reply")),
            }
        }
    }

    /// Sends a command whose reply is a binary frame.
    fn request_bin(&self, cmd: &str, timeout: Duration) -> Result<(u32, String, Vec<u8>), LinkError> {
        let (tag, rx, _g) = self.begin()?;
        self.send_cmd(tag, cmd)?;
        loop {
            match Self::recv(&rx, timeout)? {
                Msg::Bin { crc, extra, data } => {
                    if crc32(&data) != crc {
                        return Err(LinkError::new("crc", "Checksum mismatch in received data"));
                    }
                    return Ok((crc, extra, data));
                }
                Msg::Err { code, msg } => return Err(Self::dev_err(code, msg)),
                Msg::Ok(_) => return Err(LinkError::new("proto", "Expected a binary reply")),
                _ => {}
            }
        }
    }

    pub fn hello(&self) -> Result<serde_json::Value, LinkError> {
        let r = self.request("hello", Duration::from_millis(1500))?;
        serde_json::from_str(&r.ok).map_err(|e| LinkError::new("proto", format!("Bad hello reply: {e}")))
    }

    pub fn ls(&self, dir: &str) -> Result<Vec<Entry>, LinkError> {
        let r = self.request(&format!("ls {}", quote(dir)), T_CMD)?;
        r.plus
            .iter()
            .map(|s| serde_json::from_str::<Entry>(s).map_err(|e| LinkError::new("proto", format!("Bad entry: {e}"))))
            .collect()
    }

    pub fn df(&self) -> Result<serde_json::Value, LinkError> {
        let r = self.request("df", T_CMD)?;
        serde_json::from_str(&r.ok).map_err(|e| LinkError::new("proto", format!("Bad df reply: {e}")))
    }

    pub fn rm(&self, path: &str) -> Result<(), LinkError> {
        self.request(&format!("rm {}", quote(path)), T_FINISH).map(|_| ())
    }

    pub fn mv(&self, from: &str, to: &str) -> Result<(), LinkError> {
        self.request(&format!("mv {} {}", quote(from), quote(to)), T_FINISH).map(|_| ())
    }

    pub fn mkdir(&self, path: &str) -> Result<(), LinkError> {
        self.request(&format!("mkdir {}", quote(path)), T_FINISH).map(|_| ())
    }

    pub fn set_time(&self, epoch: i64, tz: Option<&str>) -> Result<(), LinkError> {
        let cmd = match tz {
            Some(tz) => format!("time {epoch} {}", quote(tz)),
            None => format!("time {epoch}"),
        };
        self.request(&cmd, T_CMD).map(|_| ())
    }

    /// Re-reads /sd/janus/moth.conf on the device. Returns {applied, unknown, bad, problem}.
    pub fn conf_apply(&self) -> Result<serde_json::Value, LinkError> {
        let r = self.request("conf apply", T_FINISH)?;
        serde_json::from_str(&r.ok).map_err(|e| LinkError::new("proto", format!("Bad conf reply: {e}")))
    }

    /// Makes /sd/janus/themes/<name>.theme the device's theme ("default" = the built-in one).
    pub fn conf_theme(&self, name: &str) -> Result<(), LinkError> {
        self.request(&format!("conf theme {}", quote(name)), T_FINISH).map(|_| ())
    }

    pub fn play(&self, ringtone: &str) -> Result<(), LinkError> {
        self.request(&format!("play {}", quote(ringtone)), T_CMD).map(|_| ())
    }

    pub fn stop(&self) -> Result<(), LinkError> {
        self.request("stop", T_CMD).map(|_| ())
    }

    pub fn drive(&self) -> Result<(), LinkError> {
        self.request("drive", T_CMD).map(|_| ())
    }

    pub fn ring_list(&self) -> Result<Vec<serde_json::Value>, LinkError> {
        let r = self.request("ring list", T_CMD)?;
        r.plus
            .iter()
            .map(|s| serde_json::from_str(s).map_err(|e| LinkError::new("proto", format!("Bad ring entry: {e}"))))
            .collect()
    }

    /// Returns (width, height, RGB565 little-endian bytes).
    pub fn shot(&self) -> Result<(u32, u32, Vec<u8>), LinkError> {
        let _op = self.op.lock().unwrap();
        let (_, extra, data) = self.request_bin("shot", Duration::from_secs(8))?;
        let mut it = extra.split_whitespace();
        let w: u32 = it.next().and_then(|s| s.parse().ok()).unwrap_or(240);
        let h: u32 = it.next().and_then(|s| s.parse().ok()).unwrap_or(135);
        if data.len() != (w * h * 2) as usize {
            return Err(LinkError::new("proto", "Screenshot has the wrong size"));
        }
        Ok((w, h, data))
    }

    /// Downloads a file into `out`. `size` (from a listing) avoids the extra empty read at the end.
    pub fn get(
        &self,
        path: &str,
        size: Option<u64>,
        out: &mut dyn Write,
        progress: &mut dyn FnMut(u64, u64),
        cancel: &AtomicBool,
    ) -> Result<u64, LinkError> {
        let mut offset: u64 = 0;
        let total = size.unwrap_or(0);
        progress(0, total);
        loop {
            if cancel.load(Ordering::Relaxed) {
                return Err(LinkError::cancelled());
            }
            if let Some(s) = size {
                if offset >= s {
                    break;
                }
            }
            let cmd = format!("get {} {} {}", quote(path), offset, GET_CHUNK);
            let mut attempt = 0;
            let data = loop {
                let res = {
                    let _op = self.op.lock().unwrap();
                    self.request_bin(&cmd, Duration::from_secs(10))
                };
                match res {
                    Ok((_, _, d)) => break d,
                    Err(e) if e.code == "crc" && attempt < 2 => attempt += 1,
                    Err(e) => return Err(e),
                }
            };
            if data.is_empty() {
                break;
            }
            out.write_all(&data)?;
            offset += data.len() as u64;
            progress(offset, total.max(offset));
        }
        out.flush()?;
        Ok(offset)
    }

    /// Uploads `size` bytes from `src` (seekable: it is read once for the CRC, then rewound).
    pub fn put<R: Read + Seek>(
        &self,
        path: &str,
        src: &mut R,
        size: u64,
        progress: &mut dyn FnMut(u64, u64),
        cancel: &AtomicBool,
    ) -> Result<(), LinkError> {
        // pass 1: CRC
        let mut hasher = crc32fast::Hasher::new();
        let mut buf = vec![0u8; PUT_CHUNK];
        let mut left = size;
        while left > 0 {
            let want = buf.len().min(left as usize);
            src.read_exact(&mut buf[..want])?;
            hasher.update(&buf[..want]);
            left -= want as u64;
        }
        let crc = hasher.finalize();
        src.seek(SeekFrom::Start(0))?;

        let _op = self.op.lock().unwrap();
        let (tag, rx, _g) = self.begin()?;
        self.send_cmd(tag, &format!("put {} {} {}", quote(path), size, crc_hex(crc)))?;
        let mut chunk = PUT_CHUNK;
        match Self::recv(&rx, T_CMD)? {
            Msg::Ok(t) if t.starts_with("ready") => {
                if let Some(n) = t.split_whitespace().nth(1).and_then(|s| s.parse::<usize>().ok()) {
                    chunk = n.clamp(256, PUT_CHUNK);
                }
            }
            Msg::Ok(_) if size == 0 => return Ok(()),
            Msg::Ok(_) => return Err(LinkError::new("proto", "Unexpected reply to put")),
            Msg::Err { code, msg } => return Err(Self::dev_err(code, msg)),
            _ => return Err(LinkError::new("proto", "Unexpected reply to put")),
        }
        progress(0, size);
        let mut sent: u64 = 0;
        if size == 0 {
            return Self::wait_put_ok(&rx);
        }
        let mut buf = vec![0u8; chunk];
        while sent < size {
            if cancel.load(Ordering::Relaxed) {
                // Stop sending: the device gives up after 3 s of silence and drops the .part file.
                let _ = Self::drain_until_final(&rx);
                return Err(LinkError::cancelled());
            }
            let want = chunk.min((size - sent) as usize);
            src.read_exact(&mut buf[..want])?;
            self.write_all(&buf[..want])?;
            sent += want as u64;
            let last = sent == size;
            loop {
                match Self::recv(&rx, if last { T_FINISH } else { T_CMD })? {
                    Msg::Ack(_) => {
                        if !last {
                            break;
                        }
                    }
                    Msg::Ok(_) if last => {
                        progress(sent, size);
                        return Ok(());
                    }
                    Msg::Ok(_) => return Err(LinkError::new("proto", "Device finished the upload early")),
                    Msg::Err { code, msg } => return Err(Self::dev_err(code, msg)),
                    _ => {}
                }
            }
            progress(sent, size);
        }
        Self::wait_put_ok(&rx)
    }

    fn wait_put_ok(rx: &Receiver<Msg>) -> Result<(), LinkError> {
        loop {
            match Self::recv(rx, T_FINISH)? {
                Msg::Ok(_) => return Ok(()),
                Msg::Err { code, msg } => return Err(Self::dev_err(code, msg)),
                _ => {}
            }
        }
    }

    fn drain_until_final(rx: &Receiver<Msg>) -> Result<(), LinkError> {
        let deadline = Instant::now() + Duration::from_secs(6);
        while Instant::now() < deadline {
            match rx.recv_timeout(Duration::from_millis(250)) {
                Ok(Msg::Ok(_)) | Ok(Msg::Err { .. }) => return Ok(()),
                Ok(_) => {}
                Err(RecvTimeoutError::Timeout) => {}
                Err(RecvTimeoutError::Disconnected) => return Err(LinkError::disconnected()),
            }
        }
        Ok(())
    }
}

#[cfg(test)]
pub mod fake;

#[cfg(test)]
mod tests;

#[cfg(test)]
mod simtests;
