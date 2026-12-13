//! Media converter: any common audio file -> MP3 sized for the Cardputer (LAME), with an ID3v2.3 tag.
//!
//! Pipeline (streaming, so a 2-hour FLAC does not need gigabytes of RAM):
//! symphonia decode -> channel mix (proper downmix) -> rubato resample -> gain -> i16 -> LAME -> bytes.
//! The only buffer that grows is the finished MP3 (about 0.5 MB/min at 64 kbps).
//! Clipping: the first pass runs at unity gain and remembers the peak. Only if the peak went above full scale is
//! the file encoded a second time with a gain that brings it just under it.

use crate::audio;
use mp3lame_encoder::{Bitrate, Builder, DualPcm, FlushNoGap, MonoPcm, Quality};
use rubato::{FftFixedIn, Resampler};
use serde::{Deserialize, Serialize};
use std::fs::File;
use std::io::Write;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use symphonia::core::audio::{Channels, SampleBuffer};
use symphonia::core::codecs::{
    CODEC_TYPE_AAC, CODEC_TYPE_ALAC, CODEC_TYPE_FLAC, CODEC_TYPE_MP3, CODEC_TYPE_VORBIS,
};
use symphonia::core::errors::Error as SymError;
use symphonia::core::io::MediaSourceStream;
use symphonia::core::meta::{MetadataRevision, StandardTagKey};
use symphonia::core::probe::Hint;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Preset {
    /// Mono 64 kbps 32 kHz: one small speaker.
    Small,
    /// Stereo 128 kbps 44.1 kHz.
    Good,
    /// MP3 input is copied unchanged (other formats fall back to Good).
    Keep,
}

impl Preset {
    /// (channels, sample rate, kbps)
    fn params(self) -> (usize, u32, u32) {
        match self {
            Preset::Small => (1, 32_000, 64),
            Preset::Good | Preset::Keep => (2, 44_100, 128),
        }
    }
}

#[derive(Debug, Clone, Default, Serialize, Deserialize, PartialEq, Eq)]
#[serde(default, rename_all = "camelCase")]
pub struct TagInfo {
    pub title: String,
    pub artist: String,
    pub album: String,
    /// 0 = none
    pub track: u32,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MediaInfo {
    pub path: String,
    pub name: String,
    /// Human text: "MP3", "FLAC", "OGG Vorbis", "WAV 16-bit", "AAC (M4A)"...
    pub format: String,
    pub is_mp3: bool,
    pub size: u64,
    pub duration_ms: u64,
    pub rate: u32,
    pub channels: u32,
    pub tags: TagInfo,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ConvertOutcome {
    pub size: u64,
    pub duration_ms: u64,
    pub rate: u32,
    pub channels: u32,
    pub kbps: u32,
    /// True when the input MP3 was copied byte for byte.
    pub copied: bool,
    /// The preset that was really used ("keep" turns into "good" for non-MP3 input).
    pub preset: Preset,
    /// True when the level was lowered because the peak would have clipped.
    pub lowered: bool,
}

fn open_source(path: &Path) -> Result<audio::Opened, String> {
    let f = File::open(path).map_err(|e| format!("Cannot open the file: {e}"))?;
    if f.metadata().map(|m| m.len()).unwrap_or(0) == 0 {
        return Err("The file is empty".to_string());
    }
    let mut hint = Hint::new();
    if let Some(ext) = path.extension().and_then(|e| e.to_str()) {
        hint.with_extension(&ext.to_ascii_lowercase());
    }
    let mss = MediaSourceStream::new(Box::new(f), Default::default());
    audio::open(mss, &hint)
}

fn pick_tags(rev: &MetadataRevision, out: &mut TagInfo) {
    for t in rev.tags() {
        let v = t.value.to_string();
        let v = v.trim().trim_matches('\0').trim();
        if v.is_empty() {
            continue;
        }
        match t.std_key {
            Some(StandardTagKey::TrackTitle) if out.title.is_empty() => out.title = v.to_string(),
            Some(StandardTagKey::Artist) if out.artist.is_empty() => out.artist = v.to_string(),
            Some(StandardTagKey::Album) if out.album.is_empty() => out.album = v.to_string(),
            Some(StandardTagKey::TrackNumber) if out.track == 0 => {
                // "3" or "3/12"
                out.track = v.split('/').next().and_then(|n| n.trim().parse().ok()).unwrap_or(0);
            }
            _ => {}
        }
    }
}

fn format_label(o: &audio::Opened, path: &Path) -> String {
    let c = o.params.codec;
    if c == CODEC_TYPE_MP3 {
        "MP3".into()
    } else if c == CODEC_TYPE_FLAC {
        "FLAC".into()
    } else if c == CODEC_TYPE_VORBIS {
        "OGG Vorbis".into()
    } else if c == CODEC_TYPE_AAC {
        "AAC (M4A)".into()
    } else if c == CODEC_TYPE_ALAC {
        "ALAC (M4A)".into()
    } else if let Some(bits) = o.params.bits_per_sample.or(o.params.bits_per_coded_sample) {
        // PCM family: the WAV container; the codec id tells int vs float
        let float = symphonia::default::get_codecs().get_codec(c).map_or(false, |d| d.short_name.contains("f32") || d.short_name.contains("f64"));
        if float {
            format!("WAV float {bits}-bit")
        } else {
            format!("WAV {bits}-bit")
        }
    } else {
        symphonia::default::get_codecs()
            .get_codec(c)
            .map(|d| d.short_name.to_string())
            .unwrap_or_else(|| path.extension().and_then(|e| e.to_str()).unwrap_or("audio").to_uppercase())
    }
}

/// Reads format, length, rate, channels and tags without decoding the whole file.
pub fn probe(path: &Path) -> Result<MediaInfo, String> {
    let size = std::fs::metadata(path).map_err(|e| format!("Cannot open the file: {e}"))?.len();
    let mut o = open_source(path)?;
    let mut tags = TagInfo::default();
    if let Some(m) = o.format.metadata().current() {
        pick_tags(m, &mut tags);
    }
    if let Some(m) = &o.pre_meta {
        pick_tags(m, &mut tags);
    }
    let mut rate = o.params.sample_rate.unwrap_or(0);
    let mut channels = o.params.channels.map_or(0, |c| c.count() as u32);
    let mut frames = o.params.n_frames;
    if rate == 0 || channels == 0 || frames.is_none() {
        // Walk the packets (no decoding): cheap, and gives the exact length of a VBR/untagged MP3.
        let mut total = 0u64;
        let mut first = true;
        loop {
            match o.format.next_packet() {
                Ok(p) => {
                    if p.track_id() != o.track_id {
                        continue;
                    }
                    if first && (rate == 0 || channels == 0) {
                        if let Ok(d) = o.decoder.decode(&p) {
                            rate = d.spec().rate;
                            channels = d.spec().channels.count() as u32;
                        }
                    }
                    first = false;
                    total += p.dur;
                }
                Err(SymError::IoError(_)) | Err(SymError::ResetRequired) => break,
                Err(e) => return Err(format!("Could not read the audio: {e}")),
            }
        }
        if frames.is_none() {
            frames = Some(total);
        }
    }
    if rate == 0 || channels == 0 {
        return Err("The file has no audio in it".to_string());
    }
    let duration_ms = frames.unwrap_or(0) * 1000 / rate as u64;
    if duration_ms == 0 {
        return Err("The file has no audio in it".to_string());
    }
    Ok(MediaInfo {
        path: path.to_string_lossy().into_owned(),
        name: path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default(),
        format: format_label(&o, path),
        is_mp3: o.params.codec == CODEC_TYPE_MP3,
        size,
        duration_ms,
        rate,
        channels,
        tags,
    })
}

/// Per input channel: how much of it goes to (left, right) of a stereo downmix.
fn mix_matrix(ch: Channels) -> Vec<(f32, f32)> {
    const H: f32 = std::f32::consts::FRAC_1_SQRT_2;
    let n = ch.count();
    if n == 1 {
        return vec![(1.0, 1.0)];
    }
    if n == 2 {
        return vec![(1.0, 0.0), (0.0, 1.0)];
    }
    let mut m: Vec<(f32, f32)> = ch
        .iter()
        .map(|c| {
            if c == Channels::FRONT_LEFT {
                (1.0, 0.0)
            } else if c == Channels::FRONT_RIGHT {
                (0.0, 1.0)
            } else if c == Channels::FRONT_CENTRE {
                (H, H)
            } else if c == Channels::LFE1 || c == Channels::LFE2 {
                (0.0, 0.0)
            } else if c == Channels::REAR_LEFT || c == Channels::SIDE_LEFT || c == Channels::FRONT_LEFT_CENTRE || c == Channels::FRONT_LEFT_WIDE || c == Channels::TOP_FRONT_LEFT || c == Channels::TOP_REAR_LEFT {
                (H, 0.0)
            } else if c == Channels::REAR_RIGHT || c == Channels::SIDE_RIGHT || c == Channels::FRONT_RIGHT_CENTRE || c == Channels::FRONT_RIGHT_WIDE || c == Channels::TOP_FRONT_RIGHT || c == Channels::TOP_REAR_RIGHT {
                (0.0, H)
            } else {
                (0.5, 0.5)
            }
        })
        .collect();
    if m.len() != n {
        // unknown layout: average everything
        m = vec![(1.0, 1.0); n];
    }
    // No scaling: a hot mix is caught by the peak check (second pass at lower gain).
    m
}

/// Streaming resampler for 1-2 channels with the filter delay removed.
struct StreamResampler {
    r: FftFixedIn<f32>,
    acc: Vec<Vec<f32>>,
    skip: usize,
    fed: u64,
    emitted: u64,
    from: u32,
    to: u32,
}

impl StreamResampler {
    fn new(from: u32, to: u32, ch: usize) -> Result<Self, String> {
        let r = FftFixedIn::<f32>::new(from as usize, to as usize, 1024, 2, ch).map_err(|e| format!("resampler: {e}"))?;
        let skip = r.output_delay();
        Ok(Self { r, acc: vec![Vec::new(); ch], skip, fed: 0, emitted: 0, from, to })
    }

    fn take(&mut self, out: Vec<Vec<f32>>, sink: &mut Vec<Vec<f32>>, limit: Option<u64>) {
        let mut n = out[0].len();
        let drop = self.skip.min(n);
        self.skip -= drop;
        n -= drop;
        if let Some(l) = limit {
            n = n.min(l.saturating_sub(self.emitted) as usize);
        }
        for (c, o) in out.iter().enumerate() {
            sink[c].extend_from_slice(&o[drop..drop + n]);
        }
        self.emitted += n as u64;
    }

    /// Feeds frames; whatever is ready comes out in `sink`.
    fn push(&mut self, frames: &[Vec<f32>], sink: &mut Vec<Vec<f32>>) -> Result<(), String> {
        for (c, f) in frames.iter().enumerate() {
            self.acc[c].extend_from_slice(f);
        }
        self.fed += frames[0].len() as u64;
        loop {
            let need = self.r.input_frames_next();
            if self.acc[0].len() < need {
                return Ok(());
            }
            let chunk: Vec<&[f32]> = self.acc.iter().map(|a| &a[..need]).collect();
            let out = self.r.process(&chunk, None).map_err(|e| format!("resampler: {e}"))?;
            for a in self.acc.iter_mut() {
                a.drain(..need);
            }
            self.take(out, sink, None);
        }
    }

    fn finish(&mut self, sink: &mut Vec<Vec<f32>>) -> Result<(), String> {
        let expected = (self.fed * self.to as u64 + self.from as u64 / 2) / self.from as u64;
        if !self.acc[0].is_empty() {
            let rest: Vec<Vec<f32>> = std::mem::take(&mut self.acc);
            let refs: Vec<&[f32]> = rest.iter().map(|a| a.as_slice()).collect();
            let out = self.r.process_partial(Some(&refs), None).map_err(|e| format!("resampler: {e}"))?;
            self.take(out, sink, Some(expected));
        }
        let out = self.r.process_partial(None::<&[&[f32]]>, None).map_err(|e| format!("resampler: {e}"))?;
        self.take(out, sink, Some(expected));
        Ok(())
    }
}

struct PassResult {
    mp3: Vec<u8>,
    peak: f32,
    out_frames: u64,
}

/// One full decode + encode. `gain` is applied before the 16-bit conversion; `peak` is measured before it.
fn encode_pass(
    path: &Path,
    preset: Preset,
    gain: f32,
    progress: &mut dyn FnMut(f32),
    cancel: &AtomicBool,
) -> Result<PassResult, String> {
    let (out_ch, out_rate, kbps) = preset.params();
    let mut o = open_source(path)?;
    let total_in = o.params.n_frames;

    let mut b = Builder::new().ok_or("Could not start the MP3 encoder (out of memory)")?;
    let e = |e: mp3lame_encoder::BuildError| format!("MP3 encoder setup: {e}");
    b.set_num_channels(out_ch as u8).map_err(e)?;
    b.set_sample_rate(out_rate).map_err(e)?;
    b.set_brate(match kbps {
        64 => Bitrate::Kbps64,
        _ => Bitrate::Kbps128,
    })
    .map_err(e)?;
    b.set_mode(if out_ch == 1 { mp3lame_encoder::Mode::Mono } else { mp3lame_encoder::Mode::JointStereo }).map_err(e)?;
    b.set_quality(Quality::VeryNice).map_err(e)?;
    b.set_to_write_vbr_tag(true).map_err(e)?;
    let mut enc = b.build().map_err(e)?;

    let mut out: Vec<u8> = Vec::new();
    let mut peak = 0.0f32;
    let mut out_frames = 0u64;
    let mut rs: Option<StreamResampler> = None;
    let mut in_rate = 0u32;
    let mut matrix: Vec<(f32, f32)> = Vec::new();
    let mut sbuf: Option<SampleBuffer<f32>> = None;
    let mut sink: Vec<Vec<f32>> = vec![Vec::new(); out_ch];
    let mut fed_in = 0u64;
    let mut last_report = 0.0f32;

    // PCM -> LAME. Called with whatever the resampler produced (or the mixed input when no resampling is needed).
    let feed = |sink: &mut Vec<Vec<f32>>, out: &mut Vec<u8>, peak: &mut f32, out_frames: &mut u64, enc: &mut mp3lame_encoder::Encoder| -> Result<(), String> {
        let n = sink[0].len();
        if n == 0 {
            return Ok(());
        }
        let conv: Vec<Vec<i16>> = sink
            .iter()
            .map(|c| {
                c.iter()
                    .map(|&v| {
                        *peak = peak.max(v.abs());
                        ((v * gain).clamp(-1.0, 1.0) * 32767.0).round() as i16
                    })
                    .collect()
            })
            .collect();
        out.reserve(n * 5 / 4 + 7200);
        let r = if out_ch == 1 {
            enc.encode_to_vec(MonoPcm(&conv[0]), out)
        } else {
            enc.encode_to_vec(DualPcm { left: &conv[0], right: &conv[1] }, out)
        };
        r.map_err(|e| format!("MP3 encoding failed: {e}"))?;
        *out_frames += n as u64;
        sink.iter_mut().for_each(|c| c.clear());
        Ok(())
    };

    loop {
        if cancel.load(Ordering::Relaxed) {
            return Err("cancelled".to_string());
        }
        let packet = match o.format.next_packet() {
            Ok(p) => p,
            Err(SymError::IoError(_)) | Err(SymError::ResetRequired) => break,
            Err(e) => return Err(format!("Could not read the audio: {e}")),
        };
        if packet.track_id() != o.track_id {
            continue;
        }
        let decoded = match o.decoder.decode(&packet) {
            Ok(d) => d,
            Err(SymError::DecodeError(_)) => continue, // one bad frame is not fatal
            Err(SymError::IoError(_)) => break,
            Err(e) => return Err(format!("Could not decode the audio: {e}")),
        };
        let spec = *decoded.spec();
        let ch = spec.channels.count().max(1);
        if in_rate == 0 {
            in_rate = spec.rate;
            matrix = mix_matrix(spec.channels);
            if in_rate != out_rate {
                rs = Some(StreamResampler::new(in_rate, out_rate, out_ch)?);
            }
        }
        if sbuf.as_ref().map_or(true, |s| s.capacity() < decoded.capacity() * ch) {
            sbuf = Some(SampleBuffer::<f32>::new(decoded.capacity() as u64, spec));
        }
        let sb = sbuf.as_mut().unwrap();
        sb.copy_interleaved_ref(decoded);
        let frames = sb.samples().len() / ch;
        let mut mixed: Vec<Vec<f32>> = vec![Vec::with_capacity(frames); out_ch];
        for fr in sb.samples().chunks_exact(ch) {
            let (mut l, mut r) = (0.0f32, 0.0f32);
            for (s, m) in fr.iter().zip(matrix.iter()) {
                l += s * m.0;
                r += s * m.1;
            }
            if out_ch == 1 {
                mixed[0].push(if ch == 1 { fr[0] } else { (l + r) * 0.5 });
            } else {
                mixed[0].push(l);
                mixed[1].push(r);
            }
        }
        fed_in += frames as u64;
        match rs.as_mut() {
            Some(r) => r.push(&mixed, &mut sink)?,
            None => {
                for c in 0..out_ch {
                    sink[c].extend_from_slice(&mixed[c]);
                }
            }
        }
        feed(&mut sink, &mut out, &mut peak, &mut out_frames, &mut enc)?;
        if let Some(t) = total_in {
            let f = (fed_in as f32 / t.max(1) as f32).min(1.0);
            if f - last_report >= 0.01 {
                last_report = f;
                progress(f);
            }
        }
    }
    if in_rate == 0 || fed_in == 0 {
        return Err("The file has no audio in it".to_string());
    }
    if let Some(r) = rs.as_mut() {
        r.finish(&mut sink)?;
        feed(&mut sink, &mut out, &mut peak, &mut out_frames, &mut enc)?;
    }
    out.reserve(8192);
    enc.flush_to_vec::<FlushNoGap>(&mut out).map_err(|e| format!("MP3 encoding failed: {e}"))?;
    // The Xing/Info frame LAME reserved at the start gets its real contents now (exact length for players).
    let mut tag = Vec::with_capacity(enc.lame_tag_size());
    if enc.lame_tag_encode_to_vec(&mut tag).is_some() && tag.len() <= out.len() {
        out[..tag.len()].copy_from_slice(&tag);
    }
    progress(1.0);
    Ok(PassResult { mp3: out, peak, out_frames })
}

/// The ID3v2.3 tag as bytes (empty fields are left out).
pub fn id3_bytes(tags: &TagInfo) -> Result<Vec<u8>, String> {
    use id3::{Tag, TagLike, Version};
    if tags.title.is_empty() && tags.artist.is_empty() && tags.album.is_empty() && tags.track == 0 {
        return Ok(Vec::new()); // no tag at all beats an empty one
    }
    let mut t = Tag::new();
    if !tags.title.is_empty() {
        t.set_title(&tags.title);
    }
    if !tags.artist.is_empty() {
        t.set_artist(&tags.artist);
    }
    if !tags.album.is_empty() {
        t.set_album(&tags.album);
    }
    if tags.track > 0 {
        t.set_track(tags.track);
    }
    let mut v = Vec::new();
    t.write_to(&mut v, Version::Id3v23).map_err(|e| format!("Could not build the tag: {e}"))?;
    Ok(v)
}

/// Converts `src` into an MP3 at `dst`. `tags` is written as ID3v2.3 (not for a straight copy).
pub fn convert(
    src: &Path,
    dst: &Path,
    preset: Preset,
    tags: &TagInfo,
    progress: &mut dyn FnMut(f32),
    cancel: &AtomicBool,
) -> Result<ConvertOutcome, String> {
    let info = probe(src)?;
    if preset == Preset::Keep && info.is_mp3 {
        std::fs::copy(src, dst).map_err(|e| format!("Could not copy the file: {e}"))?;
        progress(1.0);
        let size = std::fs::metadata(dst).map(|m| m.len()).unwrap_or(info.size);
        let kbps = if info.duration_ms > 0 { (size * 8 / info.duration_ms) as u32 } else { 0 };
        return Ok(ConvertOutcome { size, duration_ms: info.duration_ms, rate: info.rate, channels: info.channels, kbps, copied: true, preset: Preset::Keep, lowered: false });
    }
    let used = if preset == Preset::Keep { Preset::Good } else { preset };
    let (out_ch, out_rate, kbps) = used.params();

    let mut pass = encode_pass(src, used, 1.0, progress, cancel)?;
    let mut lowered = false;
    if pass.peak > 1.0 {
        lowered = true;
        pass = encode_pass(src, used, 0.98 / pass.peak, progress, cancel)?;
    }
    let mut bytes = id3_bytes(tags)?;
    bytes.extend_from_slice(&pass.mp3);
    // Write to a sibling file and rename, so a failure never leaves half an MP3 at `dst`.
    let tmp = dst.with_extension("part");
    let res = (|| -> std::io::Result<()> {
        let mut f = File::create(&tmp)?;
        f.write_all(&bytes)?;
        f.sync_all()?;
        std::fs::rename(&tmp, dst)
    })();
    if let Err(e) = res {
        let _ = std::fs::remove_file(&tmp);
        return Err(format!("Could not write the MP3: {e}"));
    }
    Ok(ConvertOutcome {
        size: bytes.len() as u64,
        duration_ms: pass.out_frames * 1000 / out_rate as u64,
        rate: out_rate,
        channels: out_ch as u32,
        kbps,
        copied: false,
        preset: used,
        lowered,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;
    use symphonia::core::codecs::DecoderOptions;
    use symphonia::core::formats::FormatOptions;
    use symphonia::core::meta::MetadataOptions;

    static N: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);

    fn tmp(name: &str) -> std::path::PathBuf {
        let d = std::env::temp_dir().join(format!("janus-media-test-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        d.join(format!("{}-{}", N.fetch_add(1, Ordering::Relaxed), name))
    }

    fn sine(rate: u32, ch: u16, secs: f32, amp: f32, freq: f32) -> Vec<Vec<f32>> {
        let n = (rate as f32 * secs) as usize;
        (0..ch)
            .map(|c| {
                (0..n)
                    .map(|i| {
                        // channel 1 gets a different pitch so downmix mistakes show up
                        let f = if c == 1 { freq * 1.5 } else { freq };
                        ((i as f32 / rate as f32) * f * std::f32::consts::TAU).sin() * amp
                    })
                    .collect()
            })
            .collect()
    }

    fn write_wav(path: &Path, rate: u32, bits: u16, float: bool, data: &[Vec<f32>]) {
        let spec = hound::WavSpec {
            channels: data.len() as u16,
            sample_rate: rate,
            bits_per_sample: bits,
            sample_format: if float { hound::SampleFormat::Float } else { hound::SampleFormat::Int },
        };
        let mut w = hound::WavWriter::create(path, spec).unwrap();
        for i in 0..data[0].len() {
            for c in data {
                let v = c[i];
                if float {
                    w.write_sample(v).unwrap();
                } else {
                    let max = ((1i64 << (bits - 1)) - 1) as f32;
                    w.write_sample((v.clamp(-1.0, 1.0) * max).round() as i32).unwrap();
                }
            }
        }
        w.finalize().unwrap();
    }

    struct Decoded {
        rate: u32,
        ch: usize,
        frames: usize,
        peak: f32,
        /// interleaved
        pcm: Vec<f32>,
    }

    fn decode_back(path: &Path) -> Decoded {
        let bytes = std::fs::read(path).unwrap();
        let mss = MediaSourceStream::new(Box::new(Cursor::new(bytes)), Default::default());
        let mut hint = Hint::new();
        hint.with_extension("mp3");
        let probed = symphonia::default::get_probe().format(&hint, mss, &FormatOptions::default(), &MetadataOptions::default()).unwrap();
        let mut f = probed.format;
        let t = f.tracks().iter().find(|t| t.codec_params.codec != symphonia::core::codecs::CODEC_TYPE_NULL).unwrap();
        let id = t.id;
        let mut dec = symphonia::default::get_codecs().make(&t.codec_params, &DecoderOptions::default()).unwrap();
        let (mut rate, mut ch) = (0, 0);
        let mut pcm = Vec::new();
        while let Ok(p) = f.next_packet() {
            if p.track_id() != id {
                continue;
            }
            if let Ok(d) = dec.decode(&p) {
                let spec = *d.spec();
                rate = spec.rate;
                ch = spec.channels.count();
                let mut sb = SampleBuffer::<f32>::new(d.capacity() as u64, spec);
                sb.copy_interleaved_ref(d);
                pcm.extend_from_slice(sb.samples());
            }
        }
        let peak = pcm.iter().fold(0.0f32, |m, v| m.max(v.abs()));
        Decoded { rate, ch, frames: pcm.len() / ch.max(1), peak, pcm }
    }

    /// RMS of one channel, skipping the encoder/resampler start-up and tail.
    fn rms(d: &Decoded, c: usize) -> f32 {
        let a = d.frames / 10;
        let b = d.frames - d.frames / 10;
        let s: f32 = (a..b).map(|i| d.pcm[i * d.ch + c].powi(2)).sum();
        (s / (b - a) as f32).sqrt()
    }

    fn run(src: &Path, preset: Preset, tags: &TagInfo) -> (std::path::PathBuf, ConvertOutcome) {
        let dst = tmp("out.mp3");
        let never = AtomicBool::new(false);
        let mut last = 0.0f32;
        let r = convert(src, &dst, preset, tags, &mut |f| last = f, &never).unwrap();
        assert!((last - 1.0).abs() < 1e-6, "progress ends at 1");
        (dst, r)
    }

    #[test]
    fn small_preset_makes_mono_32k_64kbps() {
        let src = tmp("a.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 2, 3.0, 0.5, 440.0));
        let tags = TagInfo { title: "Sine".into(), artist: "Test Band".into(), album: "Beeps".into(), track: 3 };
        let (dst, r) = run(&src, Preset::Small, &tags);
        assert_eq!((r.rate, r.channels, r.kbps, r.copied), (32_000, 1, 64, false));
        let d = decode_back(&dst);
        assert_eq!((d.rate, d.ch), (32_000, 1));
        let want = 3 * 32_000;
        assert!((d.frames as i64 - want as i64).abs() < 2_400, "frames {} want {want}", d.frames);
        assert!((r.duration_ms as i64 - 3_000).abs() < 5, "duration {}", r.duration_ms);
        // 64 kbps: 24 KB for 3 s (plus tag), well under 128 kbps
        assert!(r.size > 20_000 && r.size < 32_000, "size {}", r.size);
        assert!(d.peak > 0.3 && d.peak < 0.8, "level kept, peak {}", d.peak);
        // tags
        let t = id3::Tag::read_from_path(&dst).unwrap();
        use id3::TagLike;
        assert_eq!((t.title(), t.artist(), t.album(), t.track()), (Some("Sine"), Some("Test Band"), Some("Beeps"), Some(3)));
        assert_eq!(t.version(), id3::Version::Id3v23);
        // symphonia (what the importer uses) sees them too
        let p = probe(&dst).unwrap();
        assert_eq!(p.tags, tags);
        assert_eq!((p.format.as_str(), p.channels, p.rate), ("MP3", 1, 32_000));
        assert!((p.duration_ms as i64 - 3_000).abs() < 150, "probed {}", p.duration_ms);
    }

    #[test]
    fn good_preset_keeps_stereo_44k_and_channels_separate() {
        let src = tmp("b.wav");
        write_wav(&src, 48_000, 16, false, &sine(48_000, 2, 2.0, 0.4, 500.0));
        let (dst, r) = run(&src, Preset::Good, &TagInfo::default());
        assert_eq!((r.rate, r.channels, r.kbps), (44_100, 2, 128));
        let d = decode_back(&dst);
        assert_eq!((d.rate, d.ch), (44_100, 2));
        assert!((d.frames as i64 - 88_200).abs() < 2_400, "frames {}", d.frames);
        assert!(rms(&d, 0) > 0.2 && rms(&d, 1) > 0.2, "both channels carry sound");
    }

    #[test]
    fn mono_input_to_stereo_and_stereo_to_mono_downmix() {
        // mono -> Good: both channels get the signal
        let src = tmp("m.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 1, 1.5, 0.5, 440.0));
        let (dst, _) = run(&src, Preset::Good, &TagInfo::default());
        let d = decode_back(&dst);
        assert!(rms(&d, 0) > 0.25 && rms(&d, 1) > 0.25);
        // hard-panned stereo -> Small: the mono sum is the average, so each side is half level
        let mut data = sine(44_100, 2, 1.5, 0.8, 440.0);
        data[1].iter_mut().for_each(|v| *v = 0.0);
        let src = tmp("p.wav");
        write_wav(&src, 44_100, 16, false, &data);
        let (dst, _) = run(&src, Preset::Small, &TagInfo::default());
        let d = decode_back(&dst);
        let level = d.peak;
        assert!(level > 0.3 && level < 0.5, "average of 0.8 and 0 is 0.4, got {level}");
    }

    #[test]
    fn all_wav_flavours_decode() {
        for (bits, float) in [(8u16, false), (16, false), (24, false), (32, true)] {
            let src = tmp(&format!("w{bits}{float}.wav"));
            write_wav(&src, 22_050, bits, float, &sine(22_050, 1, 1.0, 0.5, 330.0));
            let info = probe(&src).unwrap();
            assert!(info.format.starts_with("WAV"), "{}", info.format);
            assert!((info.duration_ms as i64 - 1000).abs() <= 2);
            let (dst, r) = run(&src, Preset::Small, &TagInfo::default());
            let d = decode_back(&dst);
            assert_eq!(d.rate, 32_000, "{bits} {float}");
            assert!((r.duration_ms as i64 - 1000).abs() < 5, "{bits} {float} {}", r.duration_ms);
            // 8-bit WAV is unsigned in the file; a mishandled sign shows up as DC/noise, so check the tone level
            assert!(d.peak > 0.3 && d.peak < 0.8, "{bits} {float}: peak {}", d.peak);
        }
    }

    #[test]
    fn hot_signal_is_lowered_not_clipped() {
        // float WAV above full scale: 1.8
        let src = tmp("hot.wav");
        write_wav(&src, 44_100, 32, true, &sine(44_100, 1, 1.0, 1.8, 440.0));
        let (dst, r) = run(&src, Preset::Small, &TagInfo::default());
        assert!(r.lowered);
        let d = decode_back(&dst);
        assert!(d.peak < 1.05 && d.peak > 0.8, "peak {}", d.peak);
        // a normal signal is left alone
        let src = tmp("ok.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 1, 1.0, 0.5, 440.0));
        let (_, r) = run(&src, Preset::Small, &TagInfo::default());
        assert!(!r.lowered);
    }

    #[test]
    fn keep_copies_mp3_unchanged_and_converts_others() {
        let src = tmp("k.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 2, 1.0, 0.5, 440.0));
        let (mp3, _) = run(&src, Preset::Good, &TagInfo { title: "K".into(), ..Default::default() });
        let (kept, r) = run(&mp3, Preset::Keep, &TagInfo { title: "ignored".into(), ..Default::default() });
        assert!(r.copied && r.preset == Preset::Keep);
        assert_eq!(std::fs::read(&mp3).unwrap(), std::fs::read(&kept).unwrap());
        // a WAV with "keep" cannot be kept: it becomes a Good MP3
        let (other, r) = run(&src, Preset::Keep, &TagInfo::default());
        assert!(!r.copied && r.preset == Preset::Good && r.channels == 2);
        assert!(std::fs::metadata(other).unwrap().len() > 10_000);
    }

    #[test]
    fn mp3_input_is_recompressed_to_small() {
        let src = tmp("r.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 2, 2.0, 0.5, 440.0));
        let (big, big_r) = run(&src, Preset::Good, &TagInfo::default());
        let (small, small_r) = run(&big, Preset::Small, &TagInfo::default());
        assert!(small_r.size * 3 < big_r.size * 2, "{} vs {}", small_r.size, big_r.size);
        let d = decode_back(&small);
        assert_eq!((d.rate, d.ch), (32_000, 1));
        assert!((d.frames as i64 - 64_000).abs() < 3_000, "frames {}", d.frames);
    }

    #[test]
    fn broken_and_missing_files_fail_cleanly() {
        let never = AtomicBool::new(false);
        let dst = tmp("x.mp3");
        let junk = tmp("junk.mp3");
        std::fs::write(&junk, b"this is definitely not audio, only text").unwrap();
        let e = convert(&junk, &dst, Preset::Small, &TagInfo::default(), &mut |_| {}, &never).unwrap_err();
        assert!(e.contains("does not look like"), "{e}");
        assert!(!dst.exists(), "nothing written");
        let empty = tmp("empty.wav");
        std::fs::write(&empty, b"").unwrap();
        assert!(probe(&empty).unwrap_err().contains("empty"));
        let missing = tmp("missing.flac");
        assert!(probe(&missing).unwrap_err().contains("Cannot open"));
        // a WAV cut short in the middle still converts what is there
        let src = tmp("cut.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 1, 2.0, 0.5, 440.0));
        let mut b = std::fs::read(&src).unwrap();
        b.truncate(44 + 44_100); // about 0.5 s of 16-bit mono
        std::fs::write(&src, &b).unwrap();
        match convert(&src, &dst, Preset::Small, &TagInfo::default(), &mut |_| {}, &never) {
            Ok(r) => assert!(r.duration_ms > 300 && r.duration_ms < 700, "{}", r.duration_ms),
            Err(e) => assert!(!e.is_empty()),
        }
        // header only: no audio
        std::fs::write(&src, &b[..44]).unwrap();
        assert!(convert(&src, &dst, Preset::Small, &TagInfo::default(), &mut |_| {}, &never).is_err());
    }

    #[test]
    fn cancel_stops_and_leaves_no_file() {
        let src = tmp("c.wav");
        write_wav(&src, 44_100, 16, false, &sine(44_100, 1, 2.0, 0.5, 440.0));
        let dst = tmp("c.mp3");
        let flag = AtomicBool::new(true);
        let e = convert(&src, &dst, Preset::Small, &TagInfo::default(), &mut |_| {}, &flag).unwrap_err();
        assert_eq!(e, "cancelled");
        assert!(!dst.exists());
    }

    #[test]
    fn non_ascii_tags_round_trip() {
        let src = tmp("u.wav");
        write_wav(&src, 32_000, 16, false, &sine(32_000, 1, 0.5, 0.5, 440.0));
        let tags = TagInfo { title: "Café – 夜".into(), artist: "Björk".into(), album: String::new(), track: 0 };
        let (dst, _) = run(&src, Preset::Small, &tags);
        let p = probe(&dst).unwrap();
        assert_eq!(p.tags.title, "Café – 夜");
        assert_eq!(p.tags.artist, "Björk");
        assert_eq!(p.tags.album, "");
    }

    #[test]
    fn downmix_matrix_for_surround_stays_sane() {
        let m = mix_matrix(Channels::FRONT_LEFT | Channels::FRONT_RIGHT | Channels::FRONT_CENTRE | Channels::LFE1 | Channels::REAR_LEFT | Channels::REAR_RIGHT);
        assert_eq!(m.len(), 6);
        assert!(m[3] == (0.0, 0.0), "LFE dropped");
        assert!(m[0].0 > 0.0 && m[0].1 == 0.0 && m[1].1 > 0.0 && m[1].0 == 0.0);
        assert!(m[2].0 > 0.0 && (m[2].0 - m[2].1).abs() < 1e-6, "centre goes to both");
        let (l, r): (f32, f32) = (m.iter().map(|c| c.0).sum(), m.iter().map(|c| c.1).sum());
        assert!(l <= 2.6 && r <= 2.6);
    }

    #[test]
    fn stream_resampler_length_is_exact() {
        for (from, to, n) in [(44_100u32, 32_000u32, 100_000usize), (22_050, 44_100, 12_345), (48_000, 32_000, 777), (8_000, 32_000, 5)] {
            let mut r = StreamResampler::new(from, to, 1).unwrap();
            let mut sink = vec![Vec::new()];
            let sig: Vec<f32> = (0..n).map(|i| (i as f32 * 0.05).sin() * 0.5).collect();
            for ch in sig.chunks(1000) {
                r.push(&[ch.to_vec()], &mut sink).unwrap();
            }
            r.finish(&mut sink).unwrap();
            let want = ((n as u64 * to as u64 + from as u64 / 2) / from as u64) as i64;
            assert!((sink[0].len() as i64 - want).abs() <= 1, "{from}->{to} n={n}: {} vs {want}", sink[0].len());
        }
    }
}
