import assert from "node:assert/strict";
import { test } from "node:test";
import { BUILTIN_JRT } from "./builtins.ts";
import { normalise, parse, songTicks, splitTicks, ticksToMs, toGrid, write, type Doc } from "./jrt.ts";
import { render, ticksToFrames, renderTone } from "./synth.ts";

test("parser follows jrt.cpp: header, defaults, octave/duration carry, dots, ties, skips", () => {
  const { song, notes } = parse('JRT1 name="Hi there" tempo=400 wave=SQ\nC5/8 E G/4. r/2 F#4/4~ F#4/8 zz x/3 Bb3 |');
  assert.equal(song.name, "Hi there");
  assert.equal(song.tempo, 300, "tempo clamps to 300");
  assert.equal(song.wave, "sq");
  assert.equal(song.env, "pluck", "auto env for a square wave is pluck");
  assert.equal(song.skipped, 2);
  assert.deepEqual(
    notes.map((n) => [n.midi, n.ticks]),
    [[72, 24], [76, 24], [79, 72], [0, 96], [66, 72], [58, 24]],
  );
  assert.equal(notes[5].midi, 58, "Bb3");
  assert.equal(notes[5].ticks, 24, "duration carries over from the last good token");
});

test("parser: default tri wave gets the pad envelope, no header is fine, bad tempo becomes 30", () => {
  assert.equal(parse("C5 D5").song.env, "pad");
  assert.equal(parse("C5 D5").song.hasHeader, false);
  assert.equal(parse("JRT1 tempo=abc").song.tempo, 30);
  assert.equal(parse("# comment\nJRT1 env=bell wave=sin\nC5").song.env, "bell");
  assert.equal(parse("C9 C0 C5").notes.length, 1, "out-of-range pitches are skipped");
});

test("every built-in parses with no skipped tokens and plays for a sensible time", () => {
  for (const [k, text] of Object.entries(BUILTIN_JRT)) {
    const { song, notes } = parse(text);
    assert.equal(song.skipped, 0, k);
    assert.ok(notes.length >= 8, k);
    const ms = ticksToMs(songTicks(notes), song.tempo);
    assert.ok(ms > 2000 && ms < 30000, `${k} ${ms} ms`);
  }
});

test("writer round trip keeps the notes and their timing for every built-in", () => {
  for (const [k, text] of Object.entries(BUILTIN_JRT)) {
    const a = parse(text);
    const doc: Doc = { name: a.song.name, tempo: a.song.tempo, wave: a.song.wave, env: a.song.env, notes: toGrid(a.notes) };
    const out = write(doc);
    const b = parse(out);
    assert.equal(b.song.skipped, 0, k);
    assert.equal(b.song.name, a.song.name);
    assert.equal(b.song.tempo, a.song.tempo);
    assert.equal(b.song.wave, a.song.wave);
    assert.equal(b.song.env, a.song.env);
    // same sounding notes at the same absolute positions
    assert.deepEqual(toGrid(b.notes), toGrid(a.notes), k);
  }
});

test("writer: long notes become ties, gaps become rests, overlaps cut the earlier note", () => {
  const doc: Doc = { name: "", tempo: 120, wave: "tri", env: "auto", notes: [{ start: 12, ticks: 400, midi: 60 }, { start: 300, ticks: 48, midi: 64 }] };
  const text = write(doc);
  const { notes } = parse(text);
  assert.deepEqual(toGrid(notes), [{ start: 12, ticks: 288, midi: 60 }, { start: 300, ticks: 48, midi: 64 }]);
  const n = normalise([{ start: 0, ticks: 96, midi: 60 }, { start: 48, ticks: 12, midi: 62 }]);
  assert.equal(n[0].ticks, 48);
  assert.deepEqual(splitTicks(30).map((d) => d[0]), [24, 6]);
  assert.deepEqual(splitTicks(390).map((d) => d[0]).reduce((a, b) => a + b, 0), 390);
});

test("synth renders the device frame count and stays inside int16", () => {
  const { song, notes } = parse(BUILTIN_JRT.dawn);
  const s = render(song, notes);
  const frames = notes.reduce((a, n) => a + ticksToFrames(n.ticks, song.tempo), 0);
  assert.equal(s.length, frames);
  let peak = 0;
  for (const v of s) peak = Math.max(peak, Math.abs(v));
  assert.ok(peak > 0.3 && peak < 0.62, `peak ${peak}`);
  // 72 bpm: a quarter note is 833 ms = 18375 frames
  assert.equal(ticksToFrames(48, 72), Math.floor((48 * 22050 * 5) / (72 * 4)));
  assert.ok(renderTone(69, { wave: "sq", env: "pluck" }).length > 4000);
  assert.equal(render({ tempo: 120, wave: "tri", env: "pad" }, []).length, 0);
});

test("synth: rests are silent, the first note starts at zero, release fades before the next note", () => {
  const { song, notes } = parse("JRT1 tempo=120 wave=sin env=organ\nA4/4 r/4 A4/4");
  const s = render(song, notes);
  const q = ticksToFrames(48, 120);
  assert.equal(s[0], 0);
  const restMid = s.slice(q + Math.floor(q / 2), q + Math.floor(q / 2) + 100);
  assert.ok(restMid.every((v) => v === 0));
  let peak = 0;
  for (let i = 0; i < q; i++) peak = Math.max(peak, Math.abs(s[i]));
  assert.ok(peak > 0.5);
});

test("wav helpers: encode/decode round trip and the mock converter output format", async () => {
  const { encodeWav, decodeWav16, convertLocal } = await import("./wavutil.ts");
  const src = Float32Array.from({ length: 1000 }, (_, i) => Math.sin(i / 10) * 0.5);
  const wav = encodeWav(src);
  assert.equal(wav.length, 44 + 2000);
  const back = decodeWav16(wav);
  assert.equal(back.rate, 22050);
  assert.ok(Math.abs(back.samples[100] - src[100]) < 1e-3);
  const long = new Float32Array(44100 * 40).fill(0.1);
  const out = decodeWav16(convertLocal(long, 44100, { normalise: true }));
  assert.equal(out.samples.length, 30 * 22050, "capped at 30 s");
  assert.ok(Math.abs(Math.max(...out.samples.slice(0, 1000)) - 0.95) < 0.01);
});
