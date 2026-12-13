// Converter tests (node --test). The full check runs the converted fixtures on the simulator and the device:
// tools/demo_games/gen_fixtures.ts + tools/sim/games.ps1 (game_microbit, game_mbapi, game_mbio).
import test from "node:test";
import assert from "node:assert/strict";
import { convertMicrobit, nativeNames } from "./microbit.ts";
import { encodeJsp, jspSize, JSP_TRANSPARENT } from "./jsp.ts";

test("micro:bit: one Luau line per Python line, runtime names opened on line 1", () => {
  const r = convertMicrobit("from microbit import *\ndisplay.show(Image.HEART)\nsleep(500)\nprint('hi', 2)\n");
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  const lines = r.main.trimEnd().split("\n");
  assert.equal(lines.length, 4);
  assert.match(lines[0], /^require\("microbit"\); mb\.open\("([^"]*)"\);/);
  const open = lines[0].match(/mb\.open\("([^"]*)"\)/)![1].split(" ");
  for (const n of ["Image", "display.show", "sleep", "__print"]) assert.ok(open.includes(n), n);
  assert.ok(!open.includes("display"), "only the members used, not the whole library");
  assert.match(lines[3], /__print\(/);
  assert.equal(r.sensors, false);
});

test("micro:bit: the accelerometer turns the motion sensor on", () => {
  const r = convertMicrobit("from microbit import *\nx = accelerometer.get_x()\n");
  assert.equal(r.ok, true);
  assert.equal(r.sensors, true);
});

test("micro:bit: names inside strings are not opened, unknown members are reported on their line", () => {
  assert.deepEqual(nativeNames('local s = "display.show sleep"').names, []);
  const r = convertMicrobit("from microbit import *\n\ndisplay.flash()\n");
  assert.equal(r.ok, false);
  assert.equal(r.problems[0].line, 3);
  assert.match(r.problems[0].message, /display\.flash/);
});

test("micro:bit: Python the converter does not support is a problem with a line, not a crash", () => {
  const r = convertMicrobit("from microbit import *\nclass A:\n    pass\n");
  assert.equal(r.ok, false);
  assert.equal(r.problems.length > 0, true);
  assert.equal(r.problems[0].line >= 1, true);
});

test("jsp: header, offsets, big-endian RGB565 and transparency", () => {
  const rgba = new Uint8Array([255, 0, 0, 255, 0, 0, 0, 0, 255, 0, 255, 255, 255, 255, 255, 255]);
  const out = encodeJsp([{ w: 2, h: 2, rgba }]);
  assert.equal(out.length, jspSize([{ w: 2, h: 2 }]));
  assert.equal(String.fromCharCode(...out.slice(0, 4)), "JSP1");
  const dv = new DataView(out.buffer);
  assert.equal(dv.getUint16(4, true), 1);
  assert.equal(dv.getUint16(8, true), 2);
  assert.equal(dv.getUint32(12, true), 16);
  assert.equal(dv.getUint16(16, false), 0xf800);          // red
  assert.equal(dv.getUint16(18, false), JSP_TRANSPARENT); // alpha 0
  assert.equal(dv.getUint16(20, false), 0xf81e);          // real magenta stays visible
  assert.equal(dv.getUint16(22, false), 0xffff);
  assert.throws(() => encodeJsp([]));
});

// ---- Scratch ----
import { importSb3, generateScratch } from "./scratch.ts";
import { readZip, writeZipStore } from "./zip.ts";
import { readFileSync } from "node:fs";

const enc = new TextEncoder();
const fakeRaster = async (bytes: Uint8Array, _f: string, scale: number) => {
  const j = JSON.parse(new TextDecoder().decode(bytes));
  const w = Math.max(1, Math.round(j.w * scale)), h = Math.max(1, Math.round(j.h * scale));
  const rgba = new Uint8Array(w * h * 4);
  for (let i = 0; i < w * h; i++) rgba.set([...j.c, 255], i * 4);
  return { w, h, rgba };
};
const fixture = () => readFileSync(new URL("../../../tools/demo_games/tests/scratch/project.json", import.meta.url));
const assets = (): Array<[string, Uint8Array]> => [
  ["bd0.svg", enc.encode('{"w":480,"h":360,"c":[40,90,160]}')], ["bd1.svg", enc.encode('{"w":480,"h":360,"c":[10,10,40]}')],
  ["c0.svg", enc.encode('{"w":40,"h":40,"c":[230,60,50]}')], ["c1.png", enc.encode('{"w":80,"h":80,"c":[60,120,240]}')],
  ["c2.svg", enc.encode('{"w":120,"h":16,"c":[240,240,240]}')],
];

test("zip: stored files round trip", async () => {
  const z = await readZip(writeZipStore([["a.txt", enc.encode("hello")], ["dir/b.bin", new Uint8Array([1, 2, 3])]]));
  assert.equal(new TextDecoder().decode(z.get("a.txt")), "hello");
  assert.deepEqual([...z.get("dir/b.bin")!], [1, 2, 3]);
  await assert.rejects(readZip(enc.encode("not a zip")));
});

test("scratch: the test project converts; costumes at stage scale, backdrops as colours", async () => {
  const r = await importSb3(writeZipStore([["project.json", fixture()], ...assets()]), fakeRaster, "T");
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  assert.equal(r.stats.costumes, 3);
  assert.match(r.main, /^-- T: converted from Scratch/);
  assert.match(r.main, /local R = scratch\.open\("[a-z_ ]+"\)/);
  assert.match(r.main, /R\.backdrops = \{\{"sky", 0x285aa0\}, \{"night", 0x0a0a28\}\}/);
  // 40 x 40 stage units at 3/8 = 15 px, centre 7.5; the 2x bitmap (80 px) is the same size
  assert.match(r.main, /\{"red", 15, 15, 7\.5, 7\.5, 0\}, \{"blue", 15, 15, 7\.5, 7\.5, 1\}/);
  assert.match(r.main, /R\.hat\(S1, "msg", "hit", function\(S\)/);
  assert.match(r.main, /P1 = function\(S, a1\)\n  R\.go\(S, a1, 40\)/);
  assert.ok(r.warnings.some((w) => /one colour/.test(w)));
});

test("scratch: clones and the pen are refused with the sprite's name", () => {
  const p = JSON.parse(fixture().toString());
  const ball = p.targets[1];
  ball.blocks.x1 = { opcode: "control_create_clone_of", next: null, parent: "b4", inputs: {}, fields: {} };
  ball.blocks.b10.next = "x1";
  ball.blocks.x2 = { opcode: "pen_clear", next: null, parent: "x1", inputs: {}, fields: {} };
  ball.blocks.x1.next = "x2";
  const r = generateScratch(p, new Map(), [0xffffff, 0]);
  assert.equal(r.ok, false);
  assert.deepEqual(r.problems.map((x) => x.where + ": " + x.message).sort(), ["Ball: clones are not supported", "Ball: the pen is not supported"]);
});

test("scratch: a missing costume file is a problem, not a crash", async () => {
  const r = await importSb3(writeZipStore([["project.json", fixture()], ...assets().slice(0, 3)]), fakeRaster);
  assert.equal(r.ok, false);
  assert.match(r.problems[0].message, /missing/);
});
