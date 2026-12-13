// JRT1 ringtone text format: a line-for-line port of firmware/components/jx_core/jrt.cpp (parser) plus a
// writer for the editor. Pure TypeScript, no DOM, so node can test it.

export type Wave = "sq" | "tri" | "sin" | "saw" | "pls";
export type EnvName = "auto" | "pluck" | "pad" | "bell" | "organ";

export const TICKS_PER_WHOLE = 192;
/** Device limits (sound.cpp): notes buffer and the amount of the file it reads. */
export const MAX_NOTES = 640;
export const MAX_FILE = 8192;
export const NAME_MAX = 23;

/** A parsed note as the device sees it: midi 0 = rest. */
export interface Note {
  midi: number;
  flags: number;
  ticks: number;
}

export interface Song {
  name: string;
  tempo: number;
  wave: Wave;
  /** After parsing, never "auto" (it is resolved from the wave, like the device does). */
  env: EnvName;
  hasHeader: boolean;
  skipped: number;
  truncated: boolean;
}

const isSpace = (c: string) => c === " " || c === "\t" || c === "\n" || c === "\v" || c === "\f" || c === "\r";
const isDigit = (c: string) => c >= "0" && c <= "9";

function ieq(s: string, lit: string): boolean {
  return s.length === lit.length && s.toLowerCase() === lit;
}

/** UTF-8 bytes of `s`, cut to at most `max` bytes (the device keeps 23 bytes of the name). */
function cutBytes(s: string, max: number): string {
  const enc = new TextEncoder().encode(s);
  if (enc.length <= max) return s;
  return new TextDecoder("utf-8", { fatal: false }).decode(enc.subarray(0, max)).replace(/�+$/, "");
}

function parseHeader(line: string, song: Song): void {
  let p = 4; // after "JRT1"
  const end = line.length;
  while (p < end) {
    while (p < end && isSpace(line[p])) p++;
    const ks = p;
    while (p < end && line[p] !== "=" && !isSpace(line[p])) p++;
    const key = line.slice(ks, p);
    if (p >= end || line[p] !== "=") continue; // key without value: ignore
    p++;
    let val: string;
    if (p < end && line[p] === '"') {
      const vs = ++p;
      while (p < end && line[p] !== '"') p++;
      val = line.slice(vs, p);
      if (p < end) p++;
    } else {
      const vs = p;
      while (p < end && !isSpace(line[p])) p++;
      val = line.slice(vs, p);
    }
    const k = key.toLowerCase();
    if (k === "name") {
      song.name = cutBytes(val, NAME_MAX);
    } else if (k === "tempo") {
      // atoi on at most 7 chars
      const m = /^[ \t\n\v\f\r]*([+-]?\d+)/.exec(val.slice(0, 7));
      let t = m ? parseInt(m[1], 10) : 0;
      if (t < 30) t = 30;
      if (t > 300) t = 300;
      song.tempo = t;
    } else if (k === "wave") {
      if (ieq(val, "sq") || ieq(val, "square")) song.wave = "sq";
      else if (ieq(val, "tri") || ieq(val, "triangle")) song.wave = "tri";
      else if (ieq(val, "sin") || ieq(val, "sine")) song.wave = "sin";
      else if (ieq(val, "saw")) song.wave = "saw";
      else if (ieq(val, "pls") || ieq(val, "pulse")) song.wave = "pls";
    } else if (k === "env") {
      if (ieq(val, "pluck")) song.env = "pluck";
      else if (ieq(val, "pad") || ieq(val, "soft")) song.env = "pad";
      else if (ieq(val, "bell")) song.env = "bell";
      else if (ieq(val, "organ")) song.env = "organ";
    }
  }
}

interface PState {
  oct: number;
  den: number;
}
type Tok = { kind: "bad" } | { kind: "tie" } | { kind: "note"; midi: number; ticks: number; tie: boolean };

function parseToken(t: string, st: PState): Tok {
  const n = t.length;
  if (n === 1 && t[0] === "~") return { kind: "tie" };
  let i = 0;
  const c = t[i++].toLowerCase();
  let pc = 0;
  let rest = false;
  switch (c) {
    case "c": pc = 0; break;
    case "d": pc = 2; break;
    case "e": pc = 4; break;
    case "f": pc = 5; break;
    case "g": pc = 7; break;
    case "a": pc = 9; break;
    case "b": pc = 11; break;
    case "r": rest = true; break;
    default: return { kind: "bad" };
  }
  let oct = st.oct;
  if (!rest) {
    if (i < n && t[i] === "#") { pc++; i++; }
    else if (i < n && t[i] === "b") { pc--; i++; }
    if (i < n && isDigit(t[i])) oct = t.charCodeAt(i++) - 48;
  }
  let den = st.den;
  if (i < n && t[i] === "/") {
    i++;
    let d = 0;
    let digits = 0;
    while (i < n && isDigit(t[i]) && digits < 3) { d = d * 10 + (t.charCodeAt(i++) - 48); digits++; }
    if (d !== 1 && d !== 2 && d !== 4 && d !== 8 && d !== 16 && d !== 32) return { kind: "bad" };
    den = d;
  }
  const base = Math.trunc(TICKS_PER_WHOLE / den);
  let tk = base;
  if (i < n && t[i] === ".") { tk = base + (base >> 1); i++; }
  if (i < n && t[i] === ".") { tk = base + (base >> 1) + (base >> 2); i++; }
  let tie = false;
  if (i < n && t[i] === "~") { tie = true; i++; }
  if (i !== n) return { kind: "bad" };
  const m = 12 * (oct + 1) + pc;
  if (!rest && (m < 24 || m > 108)) return { kind: "bad" };
  st.den = den;
  if (!rest) st.oct = oct;
  return { kind: "note", midi: rest ? 0 : m, ticks: tk, tie };
}

/** Same behaviour as jx::jrt::parse: never throws, bad tokens are counted and skipped. */
export function parse(text: string, cap = MAX_NOTES): { song: Song; notes: Note[] } {
  const song: Song = { name: "", tempo: 120, wave: "tri", env: "auto", hasHeader: false, skipped: 0, truncated: false };
  const notes: Note[] = [];
  const end = text.length;
  let p = 0;
  const st: PState = { oct: 5, den: 4 };
  let first = true;
  let pendingTie = false;
  while (p < end) {
    while (p < end && (isSpace(text[p]) || text[p] === "|")) p++;
    if (p >= end) break;
    if (text[p] === "#") {
      while (p < end && text[p] !== "\n") p++;
      continue;
    }
    if (first && end - p >= 4 && text.substr(p, 4).toLowerCase() === "jrt1") {
      let e = p;
      while (e < end && text[e] !== "\n") e++;
      parseHeader(text.slice(p, e), song);
      song.hasHeader = true;
      p = e;
      first = false;
      continue;
    }
    first = false;
    const tk = p;
    while (p < end && !isSpace(text[p]) && text[p] !== "|") p++;
    if (p === tk) continue;
    const r = parseToken(text.slice(tk, p), st);
    if (r.kind === "bad") { song.skipped++; continue; }
    if (r.kind === "tie") { if (notes.length) pendingTie = true; continue; }
    const { midi, ticks, tie } = r;
    if (pendingTie || (notes.length && (notes[notes.length - 1].flags & 1))) {
      const prev = notes[notes.length - 1];
      if (midi && prev.midi === midi && prev.ticks + ticks < 65535) {
        prev.ticks += ticks;
        prev.flags = tie ? 1 : 0;
        pendingTie = false;
        continue;
      }
      prev.flags &= ~1;
      pendingTie = false;
    }
    if (notes.length >= cap) { song.truncated = true; break; }
    notes.push({ midi, flags: tie && midi ? 1 : 0, ticks });
  }
  if (notes.length) notes[notes.length - 1].flags = 0;
  if (song.env === "auto") song.env = song.wave === "tri" || song.wave === "sin" ? "pad" : "pluck";
  return { song, notes };
}

export function ticksToMs(ticks: number, tempo: number): number {
  return Math.floor((ticks * 1250) / (tempo || 120));
}

// ---------------------------------------------------------------- writing (editor side)

/** A note on the editor's grid: absolute start, monophonic. */
export interface GNote {
  start: number;
  ticks: number;
  midi: number;
}

export interface Doc {
  name: string;
  tempo: number;
  wave: Wave;
  env: EnvName;
  notes: GNote[];
}

/** From parsed device notes to grid notes (rests become gaps). */
export function toGrid(notes: Note[]): GNote[] {
  const out: GNote[] = [];
  let t = 0;
  for (const n of notes) {
    if (n.midi) out.push({ start: t, ticks: n.ticks, midi: n.midi });
    t += n.ticks;
  }
  return out;
}

export function songTicks(notes: Note[]): number {
  return notes.reduce((a, n) => a + n.ticks, 0);
}

// [ticks, den, dots], longest first. Every entry is exactly what the parser makes of "/den" + dots.
const DURS: Array<[number, number, number]> = [
  [192, 1, 0], [168, 2, 2], [144, 2, 1], [96, 2, 0], [84, 4, 2], [72, 4, 1], [48, 4, 0], [42, 8, 2],
  [36, 8, 1], [24, 8, 0], [21, 16, 2], [18, 16, 1], [12, 16, 0], [10, 32, 2], [9, 32, 1], [6, 32, 0],
];

/** Splits a length into token durations (greedy, longest first). Anything under 6 ticks is dropped. */
export function splitTicks(len: number): Array<[number, number, number]> {
  const out: Array<[number, number, number]> = [];
  let left = len;
  for (const d of DURS) {
    while (left >= d[0]) {
      out.push(d);
      left -= d[0];
    }
  }
  return out;
}

const NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];
export const noteName = (m: number) => `${NAMES[m % 12]}${Math.floor(m / 12) - 1}`;
export const isBlack = (m: number) => NAMES[m % 12].includes("#");

/** Makes the grid monophonic and ordered: a note that starts before the previous one ends cuts it short. */
export function normalise(notes: GNote[]): GNote[] {
  const s = notes.filter((n) => n.ticks >= 1 && n.midi >= 24 && n.midi <= 108).sort((a, b) => a.start - b.start || a.midi - b.midi);
  const out: GNote[] = [];
  for (const n of s) {
    const prev = out[out.length - 1];
    if (prev && prev.start + prev.ticks > n.start) {
      prev.ticks = n.start - prev.start;
      if (prev.ticks < 1) out.pop();
    }
    out.push({ ...n });
  }
  return out;
}

function quote(name: string): string {
  return `"${name.replace(/["\r\n]/g, "'")}"`;
}

export function writeHeader(d: { name: string; tempo: number; wave: Wave; env: EnvName }): string {
  let h = "JRT1";
  if (d.name) h += ` name=${quote(d.name)}`;
  h += ` tempo=${d.tempo} wave=${d.wave}`;
  if (d.env !== "auto") h += ` env=${d.env}`;
  return h;
}

/** Text for the whole file. Bar lines ("|") every 4/4 bar, a new line every two bars. */
export function write(doc: Doc): string {
  const notes = normalise(doc.notes);
  const toks: Array<{ text: string; ticks: number }> = [];
  let t = 0;
  let den = 4; // the parser's running default
  const emit = (midi: number, durs: Array<[number, number, number]>, tieAll: boolean) => {
    durs.forEach((d, i) => {
      const dur = (d[1] !== den ? `/${d[1]}` : "") + ".".repeat(d[2] === 0 ? 0 : d[2] === 1 ? 1 : 2);
      den = d[1];
      const tie = tieAll && midi && i < durs.length - 1 ? "~" : "";
      toks.push({ text: (midi ? noteName(midi) : "r") + dur + tie, ticks: d[0] });
    });
  };
  for (const n of notes) {
    if (n.start > t) emit(0, splitTicks(n.start - t), false);
    emit(n.midi, splitTicks(n.ticks), true);
    t = n.start + n.ticks;
  }
  let body = "";
  let elapsed = 0;
  let lineStart = true;
  for (const k of toks) {
    body += (lineStart ? "" : " ") + k.text;
    lineStart = false;
    elapsed += k.ticks;
    if (elapsed % TICKS_PER_WHOLE === 0) {
      if (elapsed % (2 * TICKS_PER_WHOLE) === 0) { body += "\n"; lineStart = true; }
      else body += " |";
    }
  }
  return writeHeader(doc) + "\n" + body.replace(/\s+$/, "") + "\n";
}
