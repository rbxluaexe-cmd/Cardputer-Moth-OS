// Small WAV helpers for the Ringtones tab: read the converter's output for the preview, and a JS stand-in for the
// Rust converter that only the browser mock uses (so the import card can be tried without the desktop app).
import type { ConvertOpts } from "../types.ts";

export const OUT_RATE = 22050;
export const MAX_MS = 30000;

export function encodeWav(samples: Float32Array, rate = OUT_RATE): Uint8Array {
  const n = samples.length;
  const out = new Uint8Array(44 + n * 2);
  const v = new DataView(out.buffer);
  const tag = (o: number, s: string) => {
    for (let i = 0; i < s.length; i++) out[o + i] = s.charCodeAt(i);
  };
  tag(0, "RIFF");
  v.setUint32(4, 36 + n * 2, true);
  tag(8, "WAVE");
  tag(12, "fmt ");
  v.setUint32(16, 16, true);
  v.setUint16(20, 1, true);
  v.setUint16(22, 1, true);
  v.setUint32(24, rate, true);
  v.setUint32(28, rate * 2, true);
  v.setUint16(32, 2, true);
  v.setUint16(34, 16, true);
  tag(36, "data");
  v.setUint32(40, n * 2, true);
  for (let i = 0; i < n; i++) v.setInt16(44 + i * 2, Math.round(Math.max(-1, Math.min(1, samples[i])) * 32767), true);
  return out;
}

/** Reads 16-bit PCM WAV (any channel count, mixed to mono). Throws on anything else. */
export function decodeWav16(bytes: Uint8Array): { samples: Float32Array; rate: number } {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const str = (o: number, n: number) => String.fromCharCode(...bytes.subarray(o, o + n));
  if (bytes.length < 44 || str(0, 4) !== "RIFF" || str(8, 4) !== "WAVE") throw new Error("not a WAV file");
  let p = 12;
  let ch = 1;
  let rate = OUT_RATE;
  let bits = 16;
  while (p + 8 <= bytes.length) {
    const id = str(p, 4);
    const sz = v.getUint32(p + 4, true);
    if (id === "fmt ") {
      ch = v.getUint16(p + 10, true);
      rate = v.getUint32(p + 12, true);
      bits = v.getUint16(p + 22, true);
    } else if (id === "data") {
      if (bits !== 16) throw new Error("only 16-bit WAV is supported here");
      const frames = Math.floor(Math.min(sz, bytes.length - p - 8) / (2 * ch));
      const s = new Float32Array(frames);
      for (let i = 0; i < frames; i++) {
        let a = 0;
        for (let c = 0; c < ch; c++) a += v.getInt16(p + 8 + (i * ch + c) * 2, true);
        s[i] = a / ch / 32768;
      }
      return { samples: s, rate };
    }
    p += 8 + sz + (sz & 1);
  }
  throw new Error("WAV has no data chunk");
}

/** Mono mix of a decoded AudioBuffer-like object. */
export function mixMono(channels: Float32Array[]): Float32Array {
  if (channels.length === 1) return channels[0];
  const n = channels[0]?.length ?? 0;
  const out = new Float32Array(n);
  for (const c of channels) for (let i = 0; i < n; i++) out[i] += c[i] / channels.length;
  return out;
}

/**
 * Browser-mock stand-in for the Rust `audio::convert` (same options, same output format). Linear-interpolating
 * resampler, so it is only good enough to try the UI; the real app always uses the Rust converter.
 */
export function convertLocal(mono: Float32Array, rate: number, o: ConvertOpts): Uint8Array {
  const start = o.startMs ?? 0;
  let stop = start + MAX_MS;
  if (o.endMs) stop = Math.min(stop, o.endMs);
  const a = Math.min(mono.length, Math.floor((start * rate) / 1000));
  const b = Math.min(mono.length, Math.floor((stop * rate) / 1000));
  if (b <= a) throw { code: "badarg", message: "The selection is empty" };
  const n = Math.min(Math.round(((b - a) * OUT_RATE) / rate), Math.floor((MAX_MS * OUT_RATE) / 1000));
  const s = new Float32Array(n);
  for (let i = 0; i < n; i++) {
    const t = a + (i * rate) / OUT_RATE;
    const i0 = Math.floor(t);
    const f = t - i0;
    s[i] = mono[i0] * (1 - f) + (mono[Math.min(i0 + 1, mono.length - 1)] ?? 0) * f;
  }
  if (o.normalise) {
    let peak = 0;
    for (const v of s) peak = Math.max(peak, Math.abs(v));
    if (peak > 1e-4) for (let i = 0; i < n; i++) s[i] *= 0.95 / peak;
  }
  const fi = Math.min(n, Math.floor(((o.fadeInMs ?? 0) * OUT_RATE) / 1000));
  const fo = Math.min(n, Math.floor(((o.fadeOutMs ?? 0) * OUT_RATE) / 1000));
  for (let i = 0; i < fi; i++) s[i] *= i / fi;
  for (let i = 0; i < fo; i++) s[n - 1 - i] *= i / fo;
  return encodeWav(s);
}
