//! Tauri commands: thin wrappers around `client::Client` that run on blocking threads.

use crate::audio::{self, ConvertOpts};
use crate::client::{Client, Entry};
use crate::media::{self, ConvertOutcome, MediaInfo, Preset, TagInfo};
use crate::proto::LinkError;
use crate::transport::{self, PortInfo};
use crate::tz;
use crate::AppState;
use serde::Serialize;
use std::fs::File;
use std::io::{BufWriter, Cursor};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};
use tauri::ipc::{InvokeBody, Request, Response};
use tauri::{AppHandle, Emitter, State};

type R<T> = Result<T, LinkError>;

async fn blocking<T: Send + 'static>(f: impl FnOnce() -> R<T> + Send + 'static) -> R<T> {
    tauri::async_runtime::spawn_blocking(f)
        .await
        .map_err(|e| LinkError::new("io", e.to_string()))?
}

fn client(state: &State<'_, AppState>) -> R<Arc<Client>> {
    state.client.lock().unwrap().clone().ok_or_else(LinkError::disconnected)
}

#[tauri::command]
pub async fn list_ports() -> R<Vec<PortInfo>> {
    blocking(transport::list_ports).await
}

/// `target`: "auto", a port name, or "sim[:host:port]". Returns the hello reply.
#[tauri::command]
pub async fn connect(app: AppHandle, state: State<'_, AppState>, target: String) -> R<serde_json::Value> {
    if let Some(old) = state.client.lock().unwrap().take() {
        old.close();
    }
    let app2 = app.clone();
    let hello = blocking(move || {
        let handle = app2.clone();
        let c = transport::open(&target, Box::new(move || {
            let _ = handle.emit("link-closed", ());
        }))?;
        // The device may be mid-log or just waking up: retry hello a few times.
        let mut last = LinkError::timeout();
        for _ in 0..4 {
            match c.hello() {
                Ok(h) => return Ok((c, h)),
                Err(e) => last = e,
            }
        }
        c.close();
        Err(LinkError::new(
            "nohello",
            format!("Opened the port but the device did not answer ({last}). Is it running Moth OS with the link enabled?"),
        ))
    })
    .await?;
    *state.client.lock().unwrap() = Some(hello.0);
    Ok(hello.1)
}

#[tauri::command]
pub async fn disconnect(state: State<'_, AppState>) -> R<()> {
    if let Some(c) = state.client.lock().unwrap().take() {
        c.close();
    }
    Ok(())
}

#[tauri::command]
pub async fn hello(state: State<'_, AppState>) -> R<serde_json::Value> {
    let c = client(&state)?;
    blocking(move || c.hello()).await
}

#[tauri::command]
pub async fn ls(state: State<'_, AppState>, path: String) -> R<Vec<Entry>> {
    let c = client(&state)?;
    blocking(move || c.ls(&path)).await
}

#[tauri::command]
pub async fn df(state: State<'_, AppState>) -> R<serde_json::Value> {
    let c = client(&state)?;
    blocking(move || c.df()).await
}

#[derive(Serialize, Clone)]
struct Progress {
    id: String,
    kind: &'static str,
    name: String,
    done: u64,
    total: u64,
    bps: f64,
}

/// Emits `transfer-progress` events at most every 100 ms (and always on completion).
struct Reporter {
    app: AppHandle,
    id: String,
    kind: &'static str,
    name: String,
    start: Instant,
    last: Instant,
}

impl Reporter {
    fn new(app: AppHandle, id: String, kind: &'static str, name: String) -> Self {
        let now = Instant::now();
        Reporter { app, id, kind, name, start: now, last: now - Duration::from_secs(1) }
    }
    fn report(&mut self, done: u64, total: u64) {
        let now = Instant::now();
        if now.duration_since(self.last) < Duration::from_millis(100) && done < total {
            return;
        }
        self.last = now;
        let secs = now.duration_since(self.start).as_secs_f64().max(0.001);
        let _ = self.app.emit(
            "transfer-progress",
            Progress { id: self.id.clone(), kind: self.kind, name: self.name.clone(), done, total, bps: done as f64 / secs },
        );
    }
}

fn register_cancel(state: &State<'_, AppState>, id: &str) -> Arc<AtomicBool> {
    let flag = Arc::new(AtomicBool::new(false));
    state.cancels.lock().unwrap().insert(id.to_string(), flag.clone());
    flag
}

fn base_name(p: &str) -> String {
    p.rsplit(['/', '\\']).next().unwrap_or(p).to_string()
}

/// Device -> local file. Written to `<local>.part` first, then moved into place.
#[tauri::command]
pub async fn get_file(
    app: AppHandle,
    state: State<'_, AppState>,
    id: String,
    device_path: String,
    local_path: String,
    size: Option<u64>,
) -> R<u64> {
    let c = client(&state)?;
    let cancel = register_cancel(&state, &id);
    let res = blocking(move || {
        let part = format!("{local_path}.part");
        let mut rep = Reporter::new(app, id, "get", base_name(&device_path));
        let r = {
            let f = File::create(&part)?;
            let mut w = BufWriter::new(f);
            c.get(&device_path, size, &mut w, &mut |d, t| rep.report(d, t), &cancel)
        };
        match r {
            Ok(n) => {
                std::fs::rename(&part, &local_path).or_else(|_| {
                    let _ = std::fs::remove_file(&local_path);
                    std::fs::rename(&part, &local_path)
                })?;
                rep.report(n, n);
                Ok(n)
            }
            Err(e) => {
                let _ = std::fs::remove_file(&part);
                Err(e)
            }
        }
    })
    .await;
    res
}

/// Local file -> device.
#[tauri::command]
pub async fn put_file(
    app: AppHandle,
    state: State<'_, AppState>,
    id: String,
    local_path: String,
    device_path: String,
) -> R<u64> {
    let c = client(&state)?;
    let cancel = register_cancel(&state, &id);
    let id2 = id.clone();
    let res = blocking(move || {
        let mut f = File::open(&local_path)?;
        let size = f.metadata()?.len();
        let mut rep = Reporter::new(app, id2, "put", base_name(&device_path));
        c.put(&device_path, &mut f, size, &mut |d, t| rep.report(d, t), &cancel)?;
        Ok(size)
    })
    .await;
    state.cancels.lock().unwrap().remove(&id);
    res
}

/// Device file -> bytes (small files: ringtones, notes).
#[tauri::command]
pub async fn get_bytes(state: State<'_, AppState>, device_path: String, size: Option<u64>) -> R<Response> {
    let c = client(&state)?;
    let data = blocking(move || {
        let mut out = Vec::new();
        let never = AtomicBool::new(false);
        c.get(&device_path, size, &mut out, &mut |_, _| {}, &never)?;
        Ok(out)
    })
    .await?;
    Ok(Response::new(data))
}

/// Raw request body = file bytes, header `x-path` = percent-encoded device path.
#[tauri::command]
pub async fn put_bytes(state: State<'_, AppState>, request: Request<'_>) -> R<u64> {
    let c = client(&state)?;
    let path = header_str(&request, "x-path")?;
    let InvokeBody::Raw(bytes) = request.body() else {
        return Err(LinkError::badarg("Expected a raw body"));
    };
    let bytes = bytes.clone();
    blocking(move || {
        let size = bytes.len() as u64;
        let never = AtomicBool::new(false);
        c.put(&path, &mut Cursor::new(bytes), size, &mut |_, _| {}, &never)?;
        Ok(size)
    })
    .await
}

fn header_str(request: &Request<'_>, name: &str) -> R<String> {
    let v = request
        .headers()
        .get(name)
        .and_then(|v| v.to_str().ok())
        .ok_or_else(|| LinkError::badarg(format!("Missing header {name}")))?;
    Ok(percent_decode(v))
}

fn percent_decode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'%' && i + 2 < b.len() {
            if let Ok(v) = u8::from_str_radix(&s[i + 1..i + 3], 16) {
                out.push(v);
                i += 3;
                continue;
            }
        }
        out.push(b[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

#[tauri::command]
pub fn cancel_transfer(state: State<'_, AppState>, id: String) {
    if let Some(f) = state.cancels.lock().unwrap().get(&id) {
        f.store(true, Ordering::Relaxed);
    }
}

#[tauri::command]
pub async fn rm(state: State<'_, AppState>, path: String) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.rm(&path)).await
}

#[tauri::command]
pub async fn mv(state: State<'_, AppState>, from: String, to: String) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.mv(&from, &to)).await
}

#[tauri::command]
pub async fn mkdir(state: State<'_, AppState>, path: String) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.mkdir(&path)).await
}

#[derive(Serialize)]
pub struct TimeSet {
    epoch: i64,
    iana: String,
    tz: String,
}

/// One click: the PC's UTC epoch plus its zone as a POSIX TZ string.
#[tauri::command]
pub async fn set_time(state: State<'_, AppState>) -> R<TimeSet> {
    let c = client(&state)?;
    blocking(move || {
        let epoch = SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0);
        let (iana, posix) = tz::local_zone();
        c.set_time(epoch, Some(&posix))?;
        Ok(TimeSet { epoch, iana, tz: posix })
    })
    .await
}

#[tauri::command]
pub async fn conf_apply(state: State<'_, AppState>) -> R<serde_json::Value> {
    let c = client(&state)?;
    blocking(move || c.conf_apply()).await
}

#[tauri::command]
pub async fn conf_theme(state: State<'_, AppState>, name: String) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.conf_theme(&name)).await
}

#[tauri::command]
pub async fn play(state: State<'_, AppState>, ringtone: String) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.play(&ringtone)).await
}

#[tauri::command]
pub async fn stop(state: State<'_, AppState>) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.stop()).await
}

#[tauri::command]
pub async fn drive(state: State<'_, AppState>) -> R<()> {
    let c = client(&state)?;
    blocking(move || c.drive()).await
}

#[tauri::command]
pub async fn ring_list(state: State<'_, AppState>) -> R<Vec<serde_json::Value>> {
    let c = client(&state)?;
    blocking(move || c.ring_list()).await
}

/// Screenshot as PNG bytes (RGB565 little-endian from the device, converted here).
#[tauri::command]
pub async fn shot(state: State<'_, AppState>) -> R<Response> {
    let c = client(&state)?;
    let png = blocking(move || {
        let (w, h, px) = c.shot()?;
        encode_png(w, h, &px)
    })
    .await?;
    Ok(Response::new(png))
}

pub fn rgb565_to_rgb8(px: &[u8]) -> Vec<u8> {
    let mut rgb = Vec::with_capacity(px.len() / 2 * 3);
    for p in px.chunks_exact(2) {
        let v = u16::from_le_bytes([p[0], p[1]]);
        let r = ((v >> 11) & 0x1F) as u8;
        let g = ((v >> 5) & 0x3F) as u8;
        let b = (v & 0x1F) as u8;
        rgb.push((r << 3) | (r >> 2));
        rgb.push((g << 2) | (g >> 4));
        rgb.push((b << 3) | (b >> 2));
    }
    rgb
}

fn encode_png(w: u32, h: u32, px: &[u8]) -> R<Vec<u8>> {
    let rgb = rgb565_to_rgb8(px);
    let mut out = Vec::new();
    {
        let mut enc = png::Encoder::new(&mut out, w, h);
        enc.set_color(png::ColorType::Rgb);
        enc.set_depth(png::BitDepth::Eight);
        let mut wr = enc.write_header().map_err(|e| LinkError::new("io", e.to_string()))?;
        wr.write_image_data(&rgb).map_err(|e| LinkError::new("io", e.to_string()))?;
    }
    Ok(out)
}

/// Placeholder hook for the Ringtones tab: body = encoded audio, header `x-opts` = JSON ConvertOpts.
#[tauri::command]
pub async fn convert_audio(request: Request<'_>) -> Result<Response, String> {
    let opts: ConvertOpts = match request.headers().get("x-opts").and_then(|v| v.to_str().ok()) {
        Some(s) => serde_json::from_str(s).map_err(|e| format!("bad options: {e}"))?,
        None => ConvertOpts::default(),
    };
    let InvokeBody::Raw(bytes) = request.body() else {
        return Err("expected a raw body".to_string());
    };
    let bytes = bytes.clone();
    tauri::async_runtime::spawn_blocking(move || audio::convert(&bytes, &opts))
        .await
        .map_err(|e| e.to_string())?
        .map(Response::new)
}

// ---- media converter -------------------------------------------------------------------------------------------

fn media_tmp_dir() -> std::path::PathBuf {
    std::env::temp_dir().join("janus-link-media")
}

/// A converted file: directly inside the temp folder, no `..` anywhere (starts_with alone would accept `dir/../x`).
fn is_media_tmp(p: &std::path::Path) -> bool {
    p.parent() == Some(media_tmp_dir().as_path())
        && !p.components().any(|c| matches!(c, std::path::Component::ParentDir | std::path::Component::CurDir))
}

#[derive(Serialize, Clone)]
struct MediaProgress {
    id: String,
    frac: f32,
}

/// Format, length, rate, channels and tags of an audio file (no full decode).
#[tauri::command]
pub async fn media_probe(path: String) -> R<MediaInfo> {
    blocking(move || media::probe(std::path::Path::new(&path)).map_err(|e| LinkError::new("media", e))).await
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MediaConverted {
    out_path: String,
    #[serde(flatten)]
    outcome: ConvertOutcome,
}

/// Converts to an MP3 in the temp folder; progress arrives as `media-progress` events, `cancel_transfer(id)` stops it.
#[tauri::command]
pub async fn media_convert(
    app: AppHandle,
    state: State<'_, AppState>,
    id: String,
    path: String,
    preset: Preset,
    tags: TagInfo,
) -> R<MediaConverted> {
    let cancel = register_cancel(&state, &id);
    let id2 = id.clone();
    let res = blocking(move || {
        let dir = media_tmp_dir();
        std::fs::create_dir_all(&dir)?;
        let out = dir.join(format!("{}.mp3", id2.chars().filter(|c| c.is_ascii_alphanumeric()).collect::<String>()));
        let mut last = Instant::now() - Duration::from_secs(1);
        let outcome = media::convert(std::path::Path::new(&path), &out, preset, &tags, &mut |f| {
            if f >= 1.0 || last.elapsed() > Duration::from_millis(80) {
                last = Instant::now();
                let _ = app.emit("media-progress", MediaProgress { id: id2.clone(), frac: f });
            }
        }, &cancel)
        .map_err(|e| if e == "cancelled" { LinkError::new("cancelled", "Cancelled") } else { LinkError::new("media", e) })?;
        Ok(MediaConverted { out_path: out.to_string_lossy().into_owned(), outcome })
    })
    .await;
    state.cancels.lock().unwrap().remove(&id);
    res
}

/// Is there a file or folder at this local path? (Used to ask before overwriting.)
#[tauri::command]
pub fn local_exists(path: String) -> bool {
    std::path::Path::new(&path).exists()
}

/// Copies a converted MP3 from the temp folder to `dest`. Refuses to overwrite unless `overwrite` is set.
#[tauri::command]
pub async fn media_save(src: String, dest: String, overwrite: bool) -> R<u64> {
    blocking(move || {
        let src_p = std::path::Path::new(&src);
        if !is_media_tmp(src_p) {
            return Err(LinkError::badarg("Not a converted file"));
        }
        let d = std::path::Path::new(&dest);
        if d.exists() && !overwrite {
            return Err(LinkError::new("exists", "A file with this name already exists"));
        }
        if let Some(dir) = d.parent() {
            std::fs::create_dir_all(dir)?;
        }
        Ok(std::fs::copy(src_p, d)?)
    })
    .await
}

#[cfg(test)]
mod media_tmp_tests {
    #[test]
    fn only_files_directly_in_the_temp_folder() {
        let d = super::media_tmp_dir();
        assert!(super::is_media_tmp(&d.join("abc.mp3")));
        assert!(!super::is_media_tmp(&d.join("..").join("x.mp3")));
        assert!(!super::is_media_tmp(&d.join("sub").join("x.mp3")));
        assert!(!super::is_media_tmp(std::path::Path::new("C:/Windows/x.mp3")));
    }
}

/// Deletes a converted file from the temp folder (only there).
#[tauri::command]
pub fn media_discard(path: String) {
    let p = std::path::Path::new(&path);
    if is_media_tmp(p) {
        let _ = std::fs::remove_file(p);
    }
}

/// Writes the raw request body to a local path (header `x-path`, percent-encoded).
#[tauri::command]
pub async fn save_local_file(request: Request<'_>) -> R<()> {
    let path = header_str(&request, "x-path")?;
    let InvokeBody::Raw(bytes) = request.body() else {
        return Err(LinkError::badarg("Expected a raw body"));
    };
    let bytes = bytes.clone();
    blocking(move || std::fs::write(&path, &bytes).map_err(LinkError::from)).await
}

#[derive(Serialize)]
pub struct LocalInfo {
    size: u64,
    is_dir: bool,
}

/// Size of a dropped / picked local path (the file-drop event only gives paths).
#[tauri::command]
pub fn local_file_info(path: String) -> R<LocalInfo> {
    let m = std::fs::metadata(&path)?;
    Ok(LocalInfo { size: m.len(), is_dir: m.is_dir() })
}


// ---- game projects (Documents/Moth Games; an existing Documents/JANUS Games is kept) and the Luau compiler ----

fn games_store(app: &AppHandle) -> R<crate::games::Store> {
    use tauri::Manager;
    let docs = app.path().document_dir().map_err(|e| LinkError::new("io", format!("No Documents folder: {e}")))?;
    // Projects made before the rename live in "JANUS Games": keep using that folder if it is the only one there.
    let old = docs.join("JANUS Games");
    let new = docs.join("Moth Games");
    crate::games::Store::new(if old.is_dir() && !new.exists() { old } else { new })
}

#[tauri::command]
pub async fn games_root(app: AppHandle) -> R<String> {
    blocking(move || Ok(games_store(&app)?.root.to_string_lossy().into_owned())).await
}

#[tauri::command]
pub async fn games_list(app: AppHandle) -> R<Vec<crate::games::ProjectInfo>> {
    blocking(move || games_store(&app)?.list()).await
}

/// `files`: (relative path, text) pairs written into the new project folder.
#[tauri::command]
pub async fn games_create(app: AppHandle, name: String, files: Vec<(String, String)>) -> R<()> {
    blocking(move || {
        let files: Vec<(String, Vec<u8>)> = files.into_iter().map(|(p, t)| (p, t.into_bytes())).collect();
        games_store(&app)?.create(&name, &files)
    })
    .await
}

#[tauri::command]
pub async fn games_rename(app: AppHandle, old: String, new: String) -> R<()> {
    blocking(move || games_store(&app)?.rename(&old, &new)).await
}

#[tauri::command]
pub async fn games_delete(app: AppHandle, name: String) -> R<()> {
    blocking(move || games_store(&app)?.delete(&name)).await
}

#[tauri::command]
pub async fn games_files(app: AppHandle, name: String) -> R<Vec<String>> {
    blocking(move || games_store(&app)?.files(&name)).await
}

#[tauri::command]
pub async fn games_read(app: AppHandle, name: String, path: String) -> R<String> {
    blocking(move || {
        let b = games_store(&app)?.read(&name, &path)?;
        String::from_utf8(b).map_err(|_| LinkError::new("badfile", "That file is not UTF-8 text"))
    })
    .await
}

#[tauri::command]
pub async fn games_write(app: AppHandle, name: String, path: String, text: String) -> R<()> {
    blocking(move || games_store(&app)?.write(&name, &path, text.as_bytes())).await
}

#[tauri::command]
pub async fn games_remove_file(app: AppHandle, name: String, path: String) -> R<()> {
    blocking(move || games_store(&app)?.remove_file(&name, &path)).await
}

#[derive(Serialize)]
pub struct CompileReply {
    ok: bool,
    /// Bytecode (first byte = version) when ok.
    bytecode: Vec<u8>,
    errors: Vec<crate::luau::CompileIssue>,
}

/// Compiles Luau source with the same compiler commit as the device VM.
#[tauri::command]
pub async fn compile_luau(source: String) -> R<CompileReply> {
    blocking(move || {
        Ok(match crate::luau::compile(&source) {
            Ok(bytecode) => CompileReply { ok: true, bytecode, errors: vec![] },
            Err(errors) => CompileReply { ok: false, bytecode: vec![], errors },
        })
    })
    .await
}

/// Editor scene JSON -> .j3d bytes (jx_3d format v1; identical meshes shared).
#[tauri::command]
pub async fn j3d_export(scene_json: String) -> R<Vec<u8>> {
    blocking(move || crate::j3d::export_json(&scene_json).map(|e| e.bytes).map_err(|m| LinkError::new("badscene", m))).await
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rgb565_conversion() {
        // white, pure red, pure green, pure blue (little-endian)
        let px = [0xFF, 0xFF, 0x00, 0xF8, 0xE0, 0x07, 0x1F, 0x00];
        assert_eq!(
            rgb565_to_rgb8(&px),
            vec![255, 255, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255]
        );
    }

    #[test]
    fn png_has_signature() {
        let out = encode_png(2, 1, &[0, 0, 0xFF, 0xFF]).unwrap();
        assert_eq!(&out[..8], &[0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A]);
    }

    #[test]
    fn percent_decoding() {
        assert_eq!(percent_decode("/sd/caf%C3%A9 x.txt"), "/sd/café x.txt");
        assert_eq!(percent_decode("100%"), "100%");
    }
}
