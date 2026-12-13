/** Name, tag and size rules of the Media converter tab (pure functions, covered by media.test.ts). */
import type { MediaPreset, TagInfo } from "../types.ts";

/** What the symphonia build can decode. Used by the file pickers and to give dropped files a first check. */
export const AUDIO_EXTENSIONS = ["mp3", "wav", "flac", "ogg", "oga", "m4a", "aac"] as const;

export const MUSIC_ROOT = "/sd/music";
export const UNSORTED = "Unsorted";
/** The JXL1 link uploads about this much per second (measured on the device: 71 KB/s). */
export const UPLOAD_BPS = 70 * 1024;
/** Longest folder or file name we create, extension included. */
export const MAX_NAME = 120;

const BAD = /[\\/:*?"<>|\u0000-\u001f\u007f]/g;
const WIN_RESERVED = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?$/i;

export function hasAudioExtension(path: string): boolean {
  const m = /\.([^./\\]+)$/.exec(path);
  return !!m && (AUDIO_EXTENSIONS as readonly string[]).includes(m[1].toLowerCase());
}

/** Longest UTF-8 size of a name part: the Files tab and FAT refuse names over 250 bytes, and ".mp3" follows. */
const MAX_BYTES = 246;
const enc = new TextEncoder();

/** At most `max` characters and MAX_BYTES of UTF-8, never splitting a character. */
function cut(s: string, max: number): string {
  let out = "";
  let n = 0;
  let bytes = 0;
  for (const ch of s) {
    const b = enc.encode(ch).length;
    if (n + 1 > max || bytes + b > MAX_BYTES) break;
    out += ch;
    n++;
    bytes += b;
  }
  return out;
}

function trimEnd(s: string): string {
  return s.replace(/[. ]+$/, "");
}

/**
 * Makes `s` a legal FAT / Windows file name part: no \ / : * ? " < > | or control characters, no leading or trailing
 * dots and spaces, at most `max` characters. Never returns an empty string (falls back to `fallback`).
 */
export function safeName(s: string, max = MAX_NAME, fallback = "Untitled"): string {
  let v = s.normalize("NFC").replace(BAD, "_").replace(/\s+/g, " ").trim();
  v = trimEnd(v.replace(/^[. ]+/, ""));
  v = trimEnd(cut(v, max)).trim();
  if (!v) return max === MAX_NAME ? fallback : cut(fallback, max);
  if (WIN_RESERVED.test(v)) v = "_" + v;
  return cut(v, max);
}

/** File name part of a path without folder and extension. */
export function stemOf(path: string): string {
  const base = path.slice(Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\")) + 1);
  const dot = base.lastIndexOf(".");
  return dot > 0 ? base.slice(0, dot) : base;
}

export function dirOf(path: string): string {
  return path.slice(0, Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\")) + 1);
}

/** Joins a local folder and a name, using the folder's own separator. */
export function joinLocal(dir: string, name: string): string {
  if (!dir) return name;
  if (/[\\/]$/.test(dir)) return dir + name;
  return dir + (dir.includes("\\") && !dir.includes("/") ? "\\" : "/") + name;
}

/** "03 - Artist - Title", "03. Title", "Artist - Title", "Title" -> tags guessed from a file name. */
export function tagsFromFileName(stem: string): TagInfo {
  let s = stem.replace(/_/g, " ").replace(/\s+/g, " ").trim();
  let track = 0;
  // "3 - x", "03. x", "03) x", or two or more digits and a space ("7 Rings" is a title, "07 Rings" is track 7)
  const m = /^(?:(\d{1,3})\s*[-.)]\s*|(\d{2,3})\s+)(?=\S)/.exec(s);
  if (m && s.length > m[0].length) {
    track = parseInt(m[1] ?? m[2], 10);
    s = s.slice(m[0].length);
  }
  const i = s.indexOf(" - ");
  if (i > 0 && i + 3 < s.length) return { title: s.slice(i + 3).trim(), artist: s.slice(0, i).trim(), album: "", track };
  return { title: s, artist: "", album: "", track };
}

/** Tags found in the file win; the file name fills the gaps (title always ends up non-empty). */
export function mergeTags(embedded: Partial<TagInfo>, stem: string): TagInfo {
  const g = tagsFromFileName(stem);
  const title = (embedded.title ?? "").trim() || g.title || stem;
  const artist = (embedded.artist ?? "").trim() || ((embedded.title ?? "").trim() ? "" : g.artist);
  return { title, artist, album: (embedded.album ?? "").trim(), track: embedded.track || (embedded.title ? 0 : g.track) };
}

/** Folder + file name on the device: /sd/music/<artist or Unsorted>/<title>.mp3, both parts safe. */
export function devicePathFor(tags: TagInfo, stem: string, used?: Set<string>): string {
  const dir = `${MUSIC_ROOT}/${safeName(tags.artist, MAX_NAME, UNSORTED)}`;
  const base = safeName(tags.title || stem, MAX_NAME - 4, "Untitled");
  let path = `${dir}/${base}.mp3`;
  if (used) {
    let n = 2;
    while (used.has(path.toLowerCase())) {
      const suffix = ` (${n++})`;
      path = `${dir}/${safeName(base, MAX_NAME - 4 - suffix.length, "Untitled")}${suffix}.mp3`;
    }
    used.add(path.toLowerCase());
  }
  return path;
}

/** Same for a PC file name (no folder). */
export function localNameFor(tags: TagInfo, stem: string): string {
  const base = safeName(tags.artist && tags.title ? `${tags.artist} - ${tags.title}` : tags.title || stem, MAX_NAME - 4, "Untitled");
  return `${base}.mp3`;
}

/** Estimated size of the converted MP3 (plus ~1 KB of tag). */
export function estimateSize(preset: MediaPreset, durationMs: number, isMp3: boolean, inputSize: number): number {
  if (preset === "keep" && isMp3) return inputSize;
  const bytesPerSec = preset === "small" ? 8000 : 16000;
  return Math.round((durationMs / 1000) * bytesPerSec) + 1024;
}

export function uploadSeconds(bytes: number): number {
  return bytes / UPLOAD_BPS;
}

/** "45 s", "3 min 20 s", "1 h 05 min" */
export function formatUploadTime(bytes: number): string {
  const s = Math.max(1, Math.round(uploadSeconds(bytes)));
  if (s < 60) return `${s} s`;
  if (s < 3600) return `${Math.floor(s / 60)} min ${String(s % 60).padStart(2, "0")} s`;
  return `${Math.floor(s / 3600)} h ${String(Math.floor((s % 3600) / 60)).padStart(2, "0")} min`;
}

/** m:ss, or h:mm:ss for long tracks */
export function formatDuration(ms: number): string {
  const t = Math.max(0, Math.round(ms / 1000));
  const h = Math.floor(t / 3600);
  const m = Math.floor((t % 3600) / 60);
  const s = t % 60;
  const ss = String(s).padStart(2, "0");
  return h ? `${h}:${String(m).padStart(2, "0")}:${ss}` : `${m}:${ss}`;
}

export const PRESETS: { id: MediaPreset; label: string; hint: string }[] = [
  { id: "small", label: "Small - mono 64 kbps 32 kHz", hint: "Best for the Cardputer's one small speaker. About 0.5 MB per minute." },
  { id: "good", label: "Good - stereo 128 kbps 44.1 kHz", hint: "Better for headphones. About 1 MB per minute." },
  { id: "keep", label: "Keep as is", hint: "MP3 files are copied unchanged. Other formats are converted with Good." },
];
