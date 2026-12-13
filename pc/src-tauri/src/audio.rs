//! Audio import for ringtones: symphonia decode -> trim -> rubato resample -> normalise/fade -> hound encode.
//! Output is always a mono 16-bit 22050 Hz PCM WAV of at most 30 s (what the device plays happily).

use rubato::{FftFixedIn, Resampler};
use serde::Deserialize;
use std::io::Cursor;
use symphonia::core::audio::SampleBuffer;
use symphonia::core::codecs::{DecoderOptions, CODEC_TYPE_NULL};
use symphonia::core::errors::Error as SymError;
use symphonia::core::formats::FormatOptions;
use symphonia::core::io::MediaSourceStream;
use symphonia::core::meta::MetadataOptions;
use symphonia::core::probe::Hint;

pub const OUT_RATE: u32 = 22_050;
pub const MAX_MS: u32 = 30_000;
/// Normalise target: peak at 0.95 of full scale (leaves a little headroom for the speaker amp).
const NORM_PEAK: f32 = 0.95;

#[derive(Debug, Clone, Default, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct ConvertOpts {
    /// Start of the kept part, in ms of the source. 0 = from the beginning.
    pub start_ms: u32,
    /// End of the kept part, in ms of the source. 0 = to the end. At most 30 s after the start are kept.
    pub end_ms: u32,
    pub fade_in_ms: u32,
    pub fade_out_ms: u32,
    pub normalise: bool,
}

/// An opened audio stream: container reader + decoder for its first audio track.
pub(crate) struct Opened {
    pub format: Box<dyn symphonia::core::formats::FormatReader>,
    pub decoder: Box<dyn symphonia::core::codecs::Decoder>,
    pub track_id: u32,
    pub params: symphonia::core::codecs::CodecParameters,
    /// Metadata that came before the container (ID3v2 on MP3, for instance).
    pub pre_meta: Option<symphonia::core::meta::MetadataRevision>,
}

/// Probes `mss` and makes a decoder for its first audio track (shared with the media converter).
pub(crate) fn open(mss: MediaSourceStream, hint: &Hint) -> Result<Opened, String> {
    let mut probed = symphonia::default::get_probe()
        .format(hint, mss, &FormatOptions::default(), &MetadataOptions::default())
        .map_err(|_| "This does not look like a WAV, MP3, FLAC, OGG or M4A file".to_string())?;
    let pre_meta = probed.metadata.get().and_then(|m| m.current().cloned());
    let format = probed.format;
    let track = format
        .tracks()
        .iter()
        .find(|t| t.codec_params.codec != CODEC_TYPE_NULL)
        .ok_or_else(|| "No audio track found in this file".to_string())?;
    let track_id = track.id;
    let params = track.codec_params.clone();
    let decoder = symphonia::default::get_codecs()
        .make(&params, &DecoderOptions::default())
        .map_err(|e| format!("Unsupported audio format: {e}"))?;
    Ok(Opened { format, decoder, track_id, params, pre_meta })
}

/// Decodes `input` (WAV/MP3/FLAC/OGG), mixes to mono and returns the first `stop_ms` ms (None = all).
fn decode(input: &[u8], stop_ms: Option<u64>) -> Result<(Vec<f32>, u32), String> {
    let mss = MediaSourceStream::new(Box::new(Cursor::new(input.to_vec())), Default::default());
    let Opened { mut format, mut decoder, track_id, .. } = open(mss, &Hint::new())?;

    let mut mono: Vec<f32> = Vec::new();
    let mut rate = 0u32;
    let mut limit = usize::MAX;
    let mut sbuf: Option<SampleBuffer<f32>> = None;
    loop {
        let packet = match format.next_packet() {
            Ok(p) => p,
            Err(SymError::IoError(_)) | Err(SymError::ResetRequired) => break,
            Err(e) => return Err(format!("Could not read the audio: {e}")),
        };
        if packet.track_id() != track_id {
            continue;
        }
        let decoded = match decoder.decode(&packet) {
            Ok(d) => d,
            Err(SymError::DecodeError(_)) => continue, // one bad frame is not fatal
            Err(SymError::IoError(_)) => break,
            Err(e) => return Err(format!("Could not decode the audio: {e}")),
        };
        let spec = *decoded.spec();
        if rate == 0 {
            rate = spec.rate;
            if let Some(ms) = stop_ms {
                limit = (ms * rate as u64 / 1000) as usize + 1;
            }
        }
        let ch = spec.channels.count().max(1);
        if sbuf.as_ref().map_or(true, |b| b.capacity() < decoded.capacity() * ch) {
            sbuf = Some(SampleBuffer::<f32>::new(decoded.capacity() as u64, spec));
        }
        let sb = sbuf.as_mut().unwrap();
        sb.copy_interleaved_ref(decoded);
        for frame in sb.samples().chunks(ch) {
            mono.push(frame.iter().sum::<f32>() / ch as f32);
        }
        if mono.len() >= limit {
            mono.truncate(limit);
            break;
        }
    }
    if rate == 0 || mono.is_empty() {
        return Err("The file has no audio in it".to_string());
    }
    Ok((mono, rate))
}

fn resample(mono: &[f32], from: u32, to: u32) -> Result<Vec<f32>, String> {
    if from == to {
        return Ok(mono.to_vec());
    }
    let mut r = FftFixedIn::<f32>::new(from as usize, to as usize, 1024, 2, 1).map_err(|e| format!("resampler: {e}"))?;
    let delay = r.output_delay();
    let expected = ((mono.len() as u64 * to as u64 + from as u64 / 2) / from as u64) as usize;
    let mut out: Vec<f32> = Vec::with_capacity(expected + delay + 2048);
    let mut pos = 0;
    loop {
        let need = r.input_frames_next();
        if pos + need > mono.len() {
            break;
        }
        let o = r.process(&[&mono[pos..pos + need]], None).map_err(|e| format!("resampler: {e}"))?;
        out.extend_from_slice(&o[0]);
        pos += need;
    }
    if pos < mono.len() {
        let o = r.process_partial(Some(&[&mono[pos..]]), None).map_err(|e| format!("resampler: {e}"))?;
        out.extend_from_slice(&o[0]);
    }
    let o = r.process_partial(None::<&[&[f32]]>, None).map_err(|e| format!("resampler: {e}"))?;
    out.extend_from_slice(&o[0]);
    let start = delay.min(out.len());
    let mut res = out.split_off(start);
    res.truncate(expected);
    Ok(res)
}

/// The whole import: decode, trim, 30 s cap, resample, normalise, fades, encode.
pub fn convert(input: &[u8], opts: &ConvertOpts) -> Result<Vec<u8>, String> {
    let start_ms = opts.start_ms as u64;
    let mut stop_ms = start_ms + MAX_MS as u64;
    if opts.end_ms != 0 {
        if (opts.end_ms as u64) <= start_ms {
            return Err("The end of the selection is before its start".to_string());
        }
        stop_ms = stop_ms.min(opts.end_ms as u64);
    }
    let (mono, rate) = decode(input, Some(stop_ms))?;
    let a = ((start_ms * rate as u64 / 1000) as usize).min(mono.len());
    let b = ((stop_ms * rate as u64 / 1000) as usize).min(mono.len());
    if b <= a {
        return Err("The selection is empty (it starts after the end of the audio)".to_string());
    }
    let mut s = resample(&mono[a..b], rate, OUT_RATE)?;
    s.truncate((MAX_MS as u64 * OUT_RATE as u64 / 1000) as usize);
    if s.is_empty() {
        return Err("The selection is too short".to_string());
    }

    if opts.normalise {
        let peak = s.iter().fold(0.0f32, |m, v| m.max(v.abs()));
        if peak > 1e-4 {
            let g = NORM_PEAK / peak;
            s.iter_mut().for_each(|v| *v *= g);
        }
    }
    let n = s.len();
    let fi = ((opts.fade_in_ms as u64 * OUT_RATE as u64 / 1000) as usize).min(n);
    let fo = ((opts.fade_out_ms as u64 * OUT_RATE as u64 / 1000) as usize).min(n);
    for i in 0..fi {
        s[i] *= i as f32 / fi as f32;
    }
    for i in 0..fo {
        s[n - 1 - i] *= i as f32 / fo as f32;
    }

    let spec = hound::WavSpec { channels: 1, sample_rate: OUT_RATE, bits_per_sample: 16, sample_format: hound::SampleFormat::Int };
    let mut cur = Cursor::new(Vec::with_capacity(44 + n * 2));
    {
        let mut w = hound::WavWriter::new(&mut cur, spec).map_err(|e| format!("encode: {e}"))?;
        for v in &s {
            w.write_sample((v.clamp(-1.0, 1.0) * 32767.0).round() as i16).map_err(|e| format!("encode: {e}"))?;
        }
        w.finalize().map_err(|e| format!("encode: {e}"))?;
    }
    Ok(cur.into_inner())
}

#[cfg(test)]
mod tests {
    use super::*;

    /// 0.4 s, 440 Hz, mono 22050 Hz, 24 kbit/s MP3 made with libmp3lame (real encoder output).
    const TEST_MP3_HEX: &str = "49443304000000000022545353450000000e0000034c61766636332e362e3130300000000000000000000000fff370c0000000000000000000496e666f0000000f000000120000063900292929292936363636363643434343434f4f4f4f4f4f5c5c5c5c5c68686868686875757575758282828282828e8e8e8e8e9b9b9b9b9b9ba7a7a7a7a7a7b4b4b4b4b4c1c1c1c1c1c1cdcdcdcdcddadadadadadae6e6e6e6e6f3f3f3f3f3f3ffffffffff000000004c61766336332e392e00000000000000000000000002f3cc00000000000006399dc2ca5c00000000000000000000000000fff330c4000c1042bc7f43180249c97edb7003bbbbbfa3b81818181b9f04010040e4b83e077c407383fe0841c777f29e7f94f3fca7bfa38200f83e0f87d52f30080da4fdc9d13188c0c14fb6b065fff332c41012290e7c019c680001714050c553634e830c160c12b52a0324841c907482ba0acfe3886184bbf2447a8f532ff2f178c4ba5dffd248c960ab3f2c15054447bfe0aa005b83b65007ee5b4afff330c409102856447fde0000d80c004010c014210c08c178c194060c114338c4d4408dce4a7cc5003bca02d1078c0240312ed4d5ca95c57fd55fe9fff8aeffb7fffb3f7da00000c375a6b8019efff332c40909a83e4e5e0f9e2440c05d99ad2e6226b043600895a98d7d9774fb22bddff91ff6b3fff6ff7a208bfffe8bf7006b07aff23cb3773af3ecda9b353dcffd747ff7ff885b4b3ff5faeac400fff330c42408503a85be03760687daeb68b80120e4096be54a7643f485efec7a9cb2ee651ed4dcaffe4ffffffd9d55e0001601c3ddf6e009f306fd5b1a56b4683e38e9e53a6a2bafeffebe9ffd67fff330c44308d836765e0c3822b6ecabfffabf24e004f7fffbb7dc0157875ff13a84218af4f5b2aa2fe67fb37ffe4bfdefd7ffdbfc5a80001db2451490019660dcab634ae11f0ae8ade9d3515a5afff332c46009783a567e0e7c200599d7b356d5d3fd11f77fa1bffbb5b97dd555fd6f555bb1945299705218c0010000c028010cdc8e4120e00343069585d690dbd87372b2fd7fc897ffa28ffb6af5abfff330c47c08703e8a5e6ed642aa9396752ac0072491b70400659816ead8d2b847b5c1eb3a743966ddbb137bba5fa3ff53bf8bfbbfffe3eac804effc7b80dc019e4131fea9db373cb68cdb657db1fff330c49b0a883a5a5e0e7a22dfd7a3ff57fffffafe6a3995efe58cd2f9304142e63000c0042d2980140079807603a1c6a2c5d9d290018b50a992bf54442bfe9aec8d475d757b2d74d7419defeefff332c4b10cc84e1800eff640ff7f630eaaf53da85eefde28bc94e26c4ee54c414d45342e312028616c706861203029ec04da01e3ee3ee00b3c82b7faa72cd102871eb64509f5f2331f3caff8cffefff330c4bf09503a59be0e7a22334f4ff67f724c414d45342e312028616c706861203029aaaaaaaaaaaae00016599fdd36e007e665fd4d4b2955634253434ce96da729d32e6fa9157b3bffd727fefff332c4da08583a865e0b7622cfff56cfa9f5554c414d45342e312028616c7068612030295580c92eb76dc01ffad618af1805539671054ec2292e9141dc9ca7eeedce56fe7217e43be9ffd6ceefedfff330c4fa11a1561000fec4646ffebf92a4553170d8c8c6a0003c680196c14ac3d0bd8c222a3202075e7b01426219300863d1c7f816f0b3818c0059c0e9c0c978366c2c3c397167112f0b981641fff330c4e30928368a7e0b7622102d91c2b610b10df2284e0b9c73c898cc8ca993a3f1c05c3448b86845cc88b102312e9755fc9f3727106520817e8a8bc5e45131ffcbe6e68d520c6e9a6868a923fff332c4e80a883e527e0e7c202129d2a22fffcb2a4c414d45342e312028616c706861203029aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaafff330c4ed0bb052811f5b1002aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaafff330c4ff20ca0660019c9000aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaafff332c4bc0000034801c00000aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

    fn unhex(s: &str) -> Vec<u8> {
        (0..s.len() / 2).map(|i| u8::from_str_radix(&s[2 * i..2 * i + 2], 16).unwrap()).collect()
    }

    /// Generated WAV: `secs` of a sine at `amp`, `ch` channels, 16-bit.
    fn make_wav(rate: u32, ch: u16, secs: f32, amp: f32) -> Vec<u8> {
        let spec = hound::WavSpec { channels: ch, sample_rate: rate, bits_per_sample: 16, sample_format: hound::SampleFormat::Int };
        let mut cur = Cursor::new(Vec::new());
        {
            let mut w = hound::WavWriter::new(&mut cur, spec).unwrap();
            for i in 0..(rate as f32 * secs) as usize {
                let v = ((i as f32 / rate as f32) * 440.0 * std::f32::consts::TAU).sin() * amp;
                for _ in 0..ch {
                    w.write_sample((v * 32767.0) as i16).unwrap();
                }
            }
            w.finalize().unwrap();
        }
        cur.into_inner()
    }

    fn read_out(wav: &[u8]) -> (hound::WavSpec, Vec<i16>) {
        let mut r = hound::WavReader::new(Cursor::new(wav)).unwrap();
        let spec = r.spec();
        (spec, r.samples::<i16>().map(|s| s.unwrap()).collect())
    }

    fn peak(s: &[i16]) -> i32 {
        s.iter().map(|v| (*v as i32).abs()).max().unwrap_or(0)
    }

    #[test]
    fn output_header_is_mono_16bit_22050() {
        let out = convert(&make_wav(22_050, 1, 0.5, 0.5), &ConvertOpts::default()).unwrap();
        assert_eq!(&out[0..4], b"RIFF");
        assert_eq!(&out[8..12], b"WAVE");
        assert_eq!(u16::from_le_bytes([out[22], out[23]]), 1, "channels");
        assert_eq!(u32::from_le_bytes([out[24], out[25], out[26], out[27]]), 22_050, "rate");
        assert_eq!(u16::from_le_bytes([out[34], out[35]]), 16, "bits");
        let (spec, s) = read_out(&out);
        assert_eq!((spec.channels, spec.sample_rate, spec.bits_per_sample), (1, 22_050, 16));
        assert_eq!(s.len(), 11_025);
    }

    #[test]
    fn decodes_stereo_wav_and_resamples_44100() {
        let out = convert(&make_wav(44_100, 2, 1.0, 0.5), &ConvertOpts::default()).unwrap();
        let (spec, s) = read_out(&out);
        assert_eq!(spec.sample_rate, 22_050);
        assert!((s.len() as i64 - 22_050).abs() <= 2, "len {}", s.len());
        let p = peak(&s);
        assert!((14_500..18_000).contains(&p), "peak {p} should stay near 0.5 full scale");
    }

    #[test]
    fn resamples_up_from_8k() {
        let out = convert(&make_wav(8_000, 1, 1.0, 0.5), &ConvertOpts::default()).unwrap();
        let (spec, s) = read_out(&out);
        assert_eq!(spec.sample_rate, 22_050);
        assert!((s.len() as i64 - 22_050).abs() <= 2);
        assert!(peak(&s) > 14_000);
    }

    #[test]
    fn trims_to_selection() {
        let o = ConvertOpts { start_ms: 500, end_ms: 1500, ..Default::default() };
        let (_, s) = read_out(&convert(&make_wav(22_050, 1, 3.0, 0.5), &o).unwrap());
        assert!((s.len() as i64 - 22_050).abs() <= 2, "len {}", s.len());
        let bad = ConvertOpts { start_ms: 1000, end_ms: 900, ..Default::default() };
        assert!(convert(&make_wav(22_050, 1, 1.0, 0.5), &bad).is_err());
        let past = ConvertOpts { start_ms: 5000, ..Default::default() };
        assert!(convert(&make_wav(22_050, 1, 1.0, 0.5), &past).is_err());
    }

    #[test]
    fn normalise_brings_peak_to_target() {
        let o = ConvertOpts { normalise: true, ..Default::default() };
        let (_, s) = read_out(&convert(&make_wav(22_050, 1, 0.5, 0.1), &o).unwrap());
        let want = (NORM_PEAK * 32767.0) as i32;
        assert!((peak(&s) - want).abs() <= 60, "peak {}", peak(&s));
        // not asked: untouched level
        let (_, q) = read_out(&convert(&make_wav(22_050, 1, 0.5, 0.1), &ConvertOpts::default()).unwrap());
        assert!(peak(&q) < 3_500);
        // silence stays silence (no divide by zero)
        let (_, z) = read_out(&convert(&make_wav(22_050, 1, 0.2, 0.0), &o).unwrap());
        assert_eq!(peak(&z), 0);
    }

    #[test]
    fn fades_ramp_the_ends() {
        let o = ConvertOpts { fade_in_ms: 100, fade_out_ms: 200, ..Default::default() };
        let (_, s) = read_out(&convert(&make_wav(22_050, 1, 1.0, 0.8), &o).unwrap());
        assert!(s[0].abs() < 50 && s[s.len() - 1].abs() < 50);
        let mid = &s[8_000..12_000];
        assert!(peak(mid) > 24_000, "middle unaffected");
        let head = &s[..2_205 / 2]; // first half of the fade-in: below half level
        assert!(peak(head) < 14_000);
        let tail = &s[s.len() - 4_410 / 2..];
        assert!(peak(tail) < 14_000);
    }

    #[test]
    fn caps_at_30_seconds() {
        let out = convert(&make_wav(8_000, 1, 40.0, 0.3), &ConvertOpts::default()).unwrap();
        let (_, s) = read_out(&out);
        assert!(s.len() <= 30 * 22_050, "len {}", s.len());
        assert!(s.len() >= 30 * 22_050 - 4, "len {}", s.len());
        // an explicit longer selection is capped as well, counted from its start
        let o = ConvertOpts { start_ms: 2_000, end_ms: 39_000, ..Default::default() };
        let (_, t) = read_out(&convert(&make_wav(8_000, 1, 40.0, 0.3), &o).unwrap());
        assert!((t.len() as i64 - 30 * 22_050).abs() <= 4, "len {}", t.len());
    }

    #[test]
    fn decodes_mp3() {
        let mp3 = unhex(TEST_MP3_HEX);
        assert!(mp3[0] == 0xFF || &mp3[0..3] == b"ID3", "MP3 data (ID3 tag or frame sync)");
        let (m, rate) = decode(&mp3, None).unwrap();
        assert_eq!(rate, 22_050);
        assert!((m.len() as i64 - 8_820).abs() < 2_400, "decoded {} samples", m.len());
        let out = convert(&mp3, &ConvertOpts { normalise: true, ..Default::default() }).unwrap();
        let (spec, s) = read_out(&out);
        assert_eq!((spec.channels, spec.sample_rate), (1, 22_050));
        assert!(peak(&s) > 20_000, "tone survives decoding");
    }

    #[test]
    fn garbage_is_a_friendly_error() {
        let e = convert(b"definitely not audio, just some text bytes", &ConvertOpts::default()).unwrap_err();
        assert!(e.contains("WAV"), "{e}");
        assert!(convert(&[], &ConvertOpts::default()).is_err());
    }
}