// Offline port of the device synth (firmware/components/jx_core/sound.cpp: osc_next, kEnv, start_synth,
// synth_begin_note, render_synth). It renders a whole ringtone to samples at the device's 22050 Hz; the
// editor then plays them with WebAudio. Pure TypeScript so node can test it.
//
// Differences from the device (everything else is the same arithmetic, in the same order):
//  * float64 here, float32 there: phase and envelope drift by ~1e-7, inaudible.
//  * The device then applies the system volume (codec gain) and sends mono as identical left/right: not modelled.
//  * The device starts with two chunks of silence and powers the codec down ~300 ms later: not modelled.
//  * Samples are truncated to int16 like the device (x * 0.55 * 32767), then scaled to -1..1 for WebAudio.
import type { EnvName, Note, Song, Wave } from "./jrt.ts";

export const SYNTH_RATE = 22050;
const AMP = 0.55 * 32767;

interface EnvP {
  a: number;
  d: number;
  s: number;
  r: number;
}
// Pluck, Pad, Bell, Organ (a/d/r in ms, s = sustain level). "auto" is resolved by the parser.
const ENV: Record<Exclude<EnvName, "auto">, EnvP> = {
  pluck: { a: 4, d: 160, s: 0.55, r: 60 },
  pad: { a: 40, d: 120, s: 0.8, r: 140 },
  bell: { a: 2, d: 700, s: 0.0, r: 80 },
  organ: { a: 6, d: 10, s: 1.0, r: 30 },
};

class Osc {
  ph = 0;
  lp = 0;
}

function blep(t: number, dt: number): number {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1.0;
  }
  if (t > 1.0 - dt) {
    t = (t - 1.0) / dt;
    return t * t + t + t + 1.0;
  }
  return 0.0;
}

function oscNext(o: Osc, w: Wave, inc: number): number {
  let x: number;
  switch (w) {
    case "sin":
      x = Math.sin(6.2831853 * o.ph);
      break;
    case "tri":
      x = 4.0 * Math.abs(o.ph - 0.5) - 1.0;
      break;
    case "saw":
      x = 2.0 * o.ph - 1.0 - blep(o.ph, inc);
      break;
    case "pls": {
      let p2 = o.ph + 0.75;
      if (p2 >= 1.0) p2 -= 1.0;
      x = (o.ph < 0.25 ? 1.0 : -1.0) + blep(o.ph, inc) - blep(p2, inc);
      break;
    }
    case "sq":
    default: {
      let p2 = o.ph + 0.5;
      if (p2 >= 1.0) p2 -= 1.0;
      x = (o.ph < 0.5 ? 1.0 : -1.0) + blep(o.ph, inc) - blep(p2, inc);
      break;
    }
  }
  o.ph += inc;
  if (o.ph >= 1.0) o.ph -= 1.0;
  if (w === "sq" || w === "saw" || w === "pls") {
    o.lp += 0.5 * (x - o.lp); // take the edge off, like the device
    return o.lp;
  }
  return x;
}

/** Length in frames of a note, as ticks_to_frames(): ticks * rate * 5 / (tempo * 4), at least 1. */
export function ticksToFrames(ticks: number, tempo: number, rate = SYNTH_RATE): number {
  const f = Math.floor((ticks * rate * 5) / (tempo * 4));
  return f || 1;
}

/** The whole song as float samples (-1..1). `noteCap` limits the frames just in case (default 10 minutes). */
export function render(song: Pick<Song, "tempo" | "wave" | "env">, notes: Note[], rate = SYNTH_RATE, maxFrames = rate * 600): Float32Array {
  if (!notes.length) return new Float32Array(0);
  const e = ENV[song.env === "auto" ? "pluck" : song.env];
  const fs = rate;
  const aStep = 1.0 / ((e.a * fs) / 1000.0);
  const dStep = (1.0 - e.s) / ((e.d * fs) / 1000.0);
  const sLvl = e.s;
  const rStep = 1.0 / ((e.r * fs) / 1000.0);
  const relFrames = Math.floor((e.r * fs) / 1000.0);

  let total = 0;
  for (const n of notes) total += ticksToFrames(n.ticks, song.tempo, rate);
  total = Math.min(total, maxFrames);
  const out = new Float32Array(total);

  const osc = new Osc();
  let level = 0;
  let stage = 0; // 0 attack 1 decay 2 sustain 3 release
  let gate = false;
  let idx = 0;
  let noteFrames = 0;
  let gateFrames = 0;
  let pos = 0;
  let inc = 0;

  const begin = () => {
    const n = notes[idx];
    noteFrames = ticksToFrames(n.ticks, song.tempo, rate);
    const rel = Math.min(relFrames, Math.floor(noteFrames / 4));
    gateFrames = noteFrames - rel;
    pos = 0;
    if (n.midi) {
      inc = (440.0 * Math.pow(2, (n.midi - 69) / 12.0)) / rate;
      gate = true;
      stage = 0;
    } else {
      gate = false;
      stage = 3;
    }
  };
  begin();
  let done = false;
  for (let i = 0; i < total && !done; i++) {
    if (pos >= noteFrames) {
      if (++idx >= notes.length) {
        done = true;
        break;
      }
      begin();
    }
    if (gate && pos >= gateFrames) {
      gate = false;
      stage = 3;
    }
    switch (stage) {
      case 0:
        level += aStep;
        if (level >= 1.0) {
          level = 1.0;
          stage = sLvl < 1.0 ? 1 : 2;
        }
        break;
      case 1:
        level -= dStep;
        if (level <= sLvl) {
          level = sLvl;
          stage = 2;
        }
        break;
      case 3:
        level -= rStep;
        if (level < 0) level = 0;
        break;
      default:
        break;
    }
    const x = level > 0.0001 ? oscNext(osc, song.wave, inc) : 0.0;
    out[i] = Math.trunc(x * level * AMP) / 32768;
    pos++;
  }
  return out;
}

/** A short single-note audition (the click in the piano roll). */
export function renderTone(midi: number, song: Pick<Song, "wave" | "env">, ms = 260): Float32Array {
  const ticks = Math.max(6, Math.round((ms / 1000) * (120 / 60) * 48));
  return render({ tempo: 120, wave: song.wave, env: song.env }, [{ midi, flags: 0, ticks }]);
}
