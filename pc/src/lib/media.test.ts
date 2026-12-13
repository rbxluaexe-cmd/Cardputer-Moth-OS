import { test } from "node:test";
import assert from "node:assert/strict";
import {
  devicePathFor, estimateSize, formatDuration, formatUploadTime, hasAudioExtension, joinLocal, localNameFor,
  mergeTags, safeName, stemOf, tagsFromFileName,
} from "./medianames.ts";
import { validateName } from "./paths.ts";

test("safeName removes characters FAT and Windows refuse", () => {
  assert.equal(safeName('AC/DC: Back "In" Black?'), "AC_DC_ Back _In_ Black_");
  assert.equal(safeName("a\\b*c<d>e|f"), "a_b_c_d_e_f");
  assert.equal(safeName("tab\there\u0001"), "tab_here_");
  assert.equal(safeName("Song..."), "Song");
  assert.equal(safeName("  Spaces   inside  "), "Spaces inside");
  assert.equal(safeName(".hidden. . "), "hidden");
  assert.equal(safeName("Café – 夜"), "Café – 夜");
  assert.equal(safeName(""), "Untitled");
  assert.equal(safeName("...", 120, "Unsorted"), "Unsorted");
  assert.equal(safeName("CON"), "_CON");
  assert.equal(safeName("nul.txt"), "_nul.txt");
});

test("safeName limits to 120 characters and never ends in dot or space", () => {
  const long = safeName("x".repeat(300));
  assert.equal(long.length, 120);
  const edge = safeName("a".repeat(119) + " b");
  assert.ok(edge.length <= 120 && !/[. ]$/.test(edge));
  const dotted = safeName("a".repeat(119) + ".b");
  assert.ok(!/[. ]$/.test(dotted));
  // emoji are one character each, never cut in half
  const emoji = safeName("🎵".repeat(200));
  assert.equal(Array.from(emoji).length, 61, "limited by 246 UTF-8 bytes (4 per emoji)");
  assert.ok(!/[\ud800-\udbff]$/.test(emoji));
  // and what we produce passes the same check as the Files tab
  for (const s of ["a/b", "x".repeat(300), "end.", "🎵".repeat(200), "q?"]) assert.equal(validateName(safeName(s)), null, s);
});

test("tagsFromFileName", () => {
  assert.deepEqual(tagsFromFileName("Daft Punk - Around the World"), { title: "Around the World", artist: "Daft Punk", album: "", track: 0 });
  assert.deepEqual(tagsFromFileName("03 - Queen - Bohemian Rhapsody"), { title: "Bohemian Rhapsody", artist: "Queen", album: "", track: 3 });
  assert.deepEqual(tagsFromFileName("07. Hello"), { title: "Hello", artist: "", album: "", track: 7 });
  assert.deepEqual(tagsFromFileName("my_cool_song"), { title: "my cool song", artist: "", album: "", track: 0 });
  assert.deepEqual(tagsFromFileName("1999"), { title: "1999", artist: "", album: "", track: 0 });
  assert.deepEqual(tagsFromFileName("Artist - "), { title: "Artist -", artist: "", album: "", track: 0 });
});

test("mergeTags: embedded wins, the file name fills the gaps", () => {
  assert.deepEqual(mergeTags({ title: "T", artist: "A", album: "Al", track: 2 }, "whatever - else"), { title: "T", artist: "A", album: "Al", track: 2 });
  assert.deepEqual(mergeTags({ title: "", artist: "", album: "", track: 0 }, "Band - Tune"), { title: "Tune", artist: "Band", album: "", track: 0 });
  // a title without an artist stays without one (do not invent from the file name)
  assert.equal(mergeTags({ title: "Real", artist: "", album: "", track: 0 }, "Band - Tune").artist, "");
  assert.equal(mergeTags({}, "x").title, "x");
});

test("devicePathFor: /sd/music/<artist or Unsorted>/<title>.mp3", () => {
  assert.equal(devicePathFor({ title: "Song", artist: "Band", album: "", track: 0 }, "f"), "/sd/music/Band/Song.mp3");
  assert.equal(devicePathFor({ title: "Song", artist: "", album: "", track: 0 }, "f"), "/sd/music/Unsorted/Song.mp3");
  assert.equal(devicePathFor({ title: "", artist: "", album: "", track: 0 }, "my file"), "/sd/music/Unsorted/my file.mp3");
  assert.equal(devicePathFor({ title: "A/B: C?", artist: "AC/DC", album: "", track: 0 }, "f"), "/sd/music/AC_DC/A_B_ C_.mp3");
  const p = devicePathFor({ title: "t".repeat(300), artist: "a".repeat(300), album: "", track: 0 }, "f");
  const [, , , dir, file] = p.split("/");
  assert.ok(dir.length <= 120 && file.length <= 120, `${dir.length} ${file.length}`);
  assert.ok(file.endsWith(".mp3"));
});

test("devicePathFor keeps two tracks with the same name apart", () => {
  const used = new Set<string>();
  const t = { title: "Intro", artist: "Band", album: "", track: 0 };
  assert.equal(devicePathFor(t, "a", used), "/sd/music/Band/Intro.mp3");
  assert.equal(devicePathFor(t, "b", used), "/sd/music/Band/Intro (2).mp3");
  assert.equal(devicePathFor({ ...t, title: "INTRO" }, "c", used), "/sd/music/Band/INTRO (3).mp3");
  const longT = { title: "t".repeat(300), artist: "Band", album: "", track: 0 };
  const a = devicePathFor(longT, "x", used);
  const b = devicePathFor(longT, "y", used);
  assert.notEqual(a, b);
  assert.ok(b.split("/")[4].length <= 120);
  assert.equal(validateName(b.split("/")[4]), null);
});

test("localNameFor and path helpers", () => {
  assert.equal(localNameFor({ title: "Song", artist: "Band", album: "", track: 0 }, "f"), "Band - Song.mp3");
  assert.equal(localNameFor({ title: "Song", artist: "", album: "", track: 0 }, "f"), "Song.mp3");
  assert.equal(stemOf("C:\\Music\\a.b.flac"), "a.b");
  assert.equal(stemOf("/home/me/x.wav"), "x");
  assert.equal(joinLocal("C:\\Music", "a.mp3"), "C:\\Music\\a.mp3");
  assert.equal(joinLocal("C:\\Music\\", "a.mp3"), "C:\\Music\\a.mp3");
  assert.equal(joinLocal("/home/me", "a.mp3"), "/home/me/a.mp3");
  assert.ok(hasAudioExtension("x.FLAC") && hasAudioExtension("a/b.m4a") && !hasAudioExtension("x.txt") && !hasAudioExtension("mp3"));
});

test("sizes and times", () => {
  assert.equal(formatDuration(0), "0:00");
  assert.equal(formatDuration(65_400), "1:05");
  assert.equal(formatDuration(3_725_000), "1:02:05");
  // 4 minutes: small 64 kbps ~ 1.9 MB, good ~ 3.8 MB
  assert.ok(Math.abs(estimateSize("small", 240_000, false, 0) - 1_921_024) < 10);
  assert.ok(Math.abs(estimateSize("good", 240_000, false, 0) - 3_841_024) < 10);
  assert.equal(estimateSize("keep", 240_000, true, 5_000_000), 5_000_000);
  assert.ok(estimateSize("keep", 240_000, false, 30_000_000) < 5_000_000, "non-MP3 with keep is estimated as good");
  assert.equal(formatUploadTime(70 * 1024 * 30), "30 s");
  assert.equal(formatUploadTime(70 * 1024 * 200), "3 min 20 s");
  assert.equal(formatUploadTime(1), "1 s");
});
