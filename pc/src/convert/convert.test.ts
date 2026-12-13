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
