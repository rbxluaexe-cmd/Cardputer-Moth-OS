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

// ---- zip robustness ----
import { deflateRawSync } from "node:zlib";
import { ZIP_MAX_TOTAL, ZipError } from "./zip.ts";

/** A zip with one deflated entry (method 8). */
function deflatedZip(name: string, raw: Uint8Array): Uint8Array {
  const z = writeZipStore([[name, new Uint8Array(deflateRawSync(raw))]]);
  const dv = new DataView(z.buffer);
  dv.setUint16(8, 8, true); // local header: method
  const cen = z.length - 22 - (46 + name.length);
  dv.setUint16(cen + 10, 8, true); // central directory: method
  return z;
}

test("zip: a zip bomb stops at the size limit instead of filling memory", async () => {
  const z = deflatedZip("project.json", new Uint8Array(ZIP_MAX_TOTAL + 1024));
  assert.ok(z.length < 200 * 1024);
  await assert.rejects(readZip(z), (e: unknown) => e instanceof ZipError && /more than 64 MB/.test((e as Error).message));
});

test("zip: damaged or cut-short entries are ZipErrors that name the entry", async () => {
  const good = deflatedZip("a.txt", enc.encode("hello hello hello hello"));
  assert.equal(new TextDecoder().decode((await readZip(good)).get("a.txt")), "hello hello hello hello");
  const bad = good.slice();
  for (let i = 35; i < 40; i++) bad[i] ^= 0xff; // inside the deflate data
  await assert.rejects(readZip(bad), (e: unknown) => e instanceof ZipError && /a\.txt/.test((e as Error).message));
  const short = writeZipStore([["b.bin", new Uint8Array(100)]]);
  new DataView(short.buffer).setUint32(short.length - 22 - 51 + 20, 5000, true); // claims more bytes than the file has
  await assert.rejects(readZip(short), (e: unknown) => e instanceof ZipError && /b\.bin/.test((e as Error).message));
});

test("zip: entries the caller does not want are not unpacked", async () => {
  const z = writeZipStore([["project.json", enc.encode("{}")], ["s.wav", new Uint8Array(10)]]);
  assert.deepEqual([...(await readZip(z, (n) => !n.endsWith(".wav"))).keys()], ["project.json"]);
});

test("scratch: blocks that link back to themselves are a problem, not a hang or a stack overflow", () => {
  const loops: Array<(bl: any) => void> = [
    (bl) => { bl.b10.next = "b5"; },                      // the chain comes back to a block above it
    (bl) => { bl.b4.next = "b4"; bl.b5.next = "b5"; },    // two loops inside each other (was a hang)
    (bl) => { bl.b4.inputs.SUBSTACK = [2, "b4"]; },       // forever holds itself
    (bl) => { bl.b5v.opcode = "operator_add"; bl.b5v.inputs = { NUM1: [3, "b5v"], NUM2: [1, [4, "1"]] }; }, // a reporter in itself
  ];
  for (const mutate of loops) {
    const p = JSON.parse(fixture().toString());
    mutate(p.targets[1].blocks);
    const t0 = Date.now();
    const r = generateScratch(p, new Map(), [0, 0]);
    assert.ok(Date.now() - t0 < 2000);
    assert.equal(r.ok, false);
    assert.match(r.problems[0].message, /link back to themselves/);
  }
});

test("scratch: very deep nesting is refused by name", () => {
  const p = JSON.parse(fixture().toString());
  const bl = p.targets[1].blocks;
  let inner = "b5v";
  for (let i = 0; i < 5000; i++) {
    bl[`deep${i}`] = { opcode: "operator_add", next: null, parent: null, inputs: { NUM1: [3, inner], NUM2: [1, [4, "1"]] }, fields: {} };
    inner = `deep${i}`;
  }
  bl.b5.inputs.STEPS = [3, inner, [4, "10"]];
  const r = generateScratch(p, new Map(), [0, 0]);
  assert.equal(r.ok, false);
  assert.match(r.problems[0].message, /nested more than \d+ deep/);
});

test("scratch: odd values in project.json give valid Luau or a problem, never a script error", async () => {
  const p = JSON.parse(fixture().toString());
  delete p.targets[0].costumes;
  p.targets[0].variables.v_bad = null;
  p.targets[0].lists.l_bad = ["items", "not a list"];
  p.targets[1].name = 42;
  p.targets[1].currentCostume = "1";
  p.targets[1].blocks.junk = null;
  p.targets[1].blocks.b6.opcode = undefined;
  p.monitors = [{ opcode: "data_variable", params: { VARIABLE: "score" }, x: "abc", y: null, visible: true }];
  const r = generateScratch(p, new Map(), []);
  assert.ok(!/\bNaN\b|undefined/.test(r.main), r.main);
  assert.match(r.main, /costume = 2,/);
  assert.match(r.main, /x = 30, y = 0/);
  assert.match(r.main, /name = "42"/);
  // and through the whole import: still a refusal with a message, not an exception
  const p2 = JSON.parse(fixture().toString());
  p2.targets.push(null, 7);
  p2.targets[1].costumes.push(null);
  p2.targets[1].size = "big";
  const r2 = await importSb3(writeZipStore([["project.json", enc.encode(JSON.stringify(p2))], ...assets()]), fakeRaster);
  assert.equal(r2.ok, true, JSON.stringify(r2.problems));
});

test("scratch: literal values are kept exactly, and a negative layer count is not a Luau comment", () => {
  const p = JSON.parse(fixture().toString());
  const bl = p.targets[1].blocks;
  bl.b3.inputs.DIRECTION = [1, [8, "0.0001"]];
  p.targets[0].variables.v_score[1] = 3.14159;
  bl.b10 = { opcode: "looks_say", next: "b11", parent: "b7", inputs: { MESSAGE: [1, [10, "007"]] }, fields: {} };
  bl.b11 = { opcode: "looks_goforwardbackwardlayers", next: null, parent: "b10", inputs: { NUM: [1, [7, "-2"]] }, fields: { FORWARD_BACKWARD: ["backward", null] } };
  const r = generateScratch(p, new Map(), [0, 0]);
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  assert.match(r.main, /R\.dir\(S, 0\.0001\)/);       // was rounded to 0
  assert.match(r.main, /V\["score"\] = 3\.14159/);     // was 3.142
  assert.match(r.main, /R\.say\(S, "007"\)/);          // was 7
  assert.match(r.main, /R\.layers\(S, -\(-2\)\)/);     // was "--2", which starts a comment
});

test("scratch: a line break in a sprite name or the title cannot add code to main.luau", () => {
  const p = JSON.parse(fixture().toString());
  p.targets[1].name = "Ball\nR.stopall()";
  const r = generateScratch(p, new Map(), [0, 0], "T\r\nerror('x')");
  assert.ok(!/^R\.stopall\(\)|^error/m.test(r.main), r.main);
  assert.match(r.main, /^-- Ball R\.stopall\(\)$/m);
});

test("scratch: a costume wider than a device sprite is drawn smaller; one that cannot be decoded is named", async () => {
  const wide = assets().map(([n, b]): [string, Uint8Array] => (n === "c2.svg" ? [n, enc.encode('{"w":2000,"h":16,"c":[240,240,240]}')] : [n, b]));
  const r = await importSb3(writeZipStore([["project.json", fixture()], ...wide]), fakeRaster);
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  assert.ok(r.warnings.some((w) => /bigger than the screen/.test(w)), r.warnings.join("; "));
  assert.equal(new DataView(r.sheet.buffer).getUint16(8 + 2 * 8, true) <= 480, true); // third sprite's width
  const broken = assets().map(([n, b]): [string, Uint8Array] => (n === "c0.svg" ? [n, enc.encode("not a picture")] : [n, b]));
  const r2 = await importSb3(writeZipStore([["project.json", fixture()], ...broken]), fakeRaster);
  assert.equal(r2.ok, false);
  assert.match(r2.problems[0].message, /the costume "red" could not be drawn/);
});

test("micro:bit: and / or use Python truth (0, '' and [] are false), as conditions and as values", () => {
  const r = convertMicrobit("n = 0\nok = True\nif n and ok:\n    pass\nx = n or 5\ny = len([]) or 7\nz = n > 1 and n\n");
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  const l = r.main.split("\n");
  assert.match(l[2], /if \(__truthy\(n\) and __truthy\(ok\)\) then/);   // was __truthy((n and ok)): true for n = 0
  assert.match(l[4], /x = \(if __truthy\(n\) then n else 5\)/);         // was (n or 5): 0 in Luau, 5 in Python
  assert.match(l[5], /y = \(function\(__v\) if __truthy\(__v\) then return __v end return 7 end\)\(len\(/); // a call runs once
  assert.match(l[6], /z = \(\(n > 1\) and n\)/);                               // a real boolean on the left: plain and
});

test("micro:bit: from random / time / music / math import name calls the module's member", () => {
  const r = convertMicrobit("from microbit import *\nfrom random import randint\nfrom time import sleep\nx = randint(1, 6)\nsleep(1)\n");
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  const l = r.main.split("\n");
  assert.match(l[3], /x = random\.randint\(1, 6\)/); // was randint(1, 6): a nil call on the device
  assert.match(l[4], /__sleep_s\(1\)/);              // was sleep(1): 1 ms instead of 1 s
  assert.match(l[0], /mb\.open\("[^"]*random\.randint/);
  const star = convertMicrobit("from random import *\nx = randint(1, 2)\n");
  assert.equal(star.ok, false);
  assert.match(star.problems[0].message, /import random/);
});

test("micro:bit: a for loop's variable keeps its last value after the loop; range(a, b, +2) stops before b", () => {
  const r = convertMicrobit("for i in range(5):\n    pass\nprint(i)\nfor k in range(0, 10, +2):\n    pass\nfor j, x in enumerate([7]):\n    pass\n");
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  const l = r.main.split("\n");
  assert.match(l[0], /for __f1 = 0, \(5\) - 1 do i = __f1; __loop\(\);/); // was "for i = ...": i is nil after the loop
  assert.match(l[3], /for __f2 = 0, \(10\) - 1, 2 do k = __f2;/);         // was "(10) + 1": ran k = 10 too
  assert.match(l[5], /for __f3, __g3 in __enumerate\(.*\) do j = __f3; x = __g3;/);
  assert.match(l[0], /local i, k, j, x;/);
});

test("micro:bit: f-string errors name the f-string's line; deep nesting is a problem, not a crash", () => {
  const bad = convertMicrobit("x = 1\n\n\ny = f\"{x $ 1}\"\n");
  assert.deepEqual([bad.ok, bad.problems[0].line], [false, 4]); // was line 1
  const junk = convertMicrobit("x = 1\ny = f\"{x y}\"\n");
  assert.equal(junk.ok, false); // the "y" was dropped without a word
  assert.match(junk.problems[0].message, /f-string/);
  for (const src of ["x = " + "(".repeat(5000) + "1" + ")".repeat(5000) + "\n", "x = " + "not ".repeat(20000) + "True\n", "x = " + "1 + ".repeat(20000) + "1\n"]) {
    const r = convertMicrobit(src); // was RangeError: Maximum call stack size exceeded
    assert.equal(r.ok, false);
    assert.match(r.problems[0].message, /nested|too long/);
  }
});

test("micro:bit: valid Python that used to give invalid Luau (found by fuzzing)", () => {
  const r = convertMicrobit("x = 1\n''.join([])\nwhile True:\n    continue\n    break\ny = 0('a')\n");
  assert.equal(r.ok, true, JSON.stringify(r.problems));
  const l = r.main.split("\n");
  assert.match(l[1], /^do local _ = \(""\):join\(/); // was "":join(...), and a "(" there would continue line 1
  assert.match(l[3], /^do continue end$/);           // Luau wants continue / break last in their block
  assert.match(l[4], /^do break end$/);
  assert.match(l[5], /y = \(0\)\("a"\)/);
  assert.equal(convertMicrobit("[] = []\n").ok, false);       // was " = "
  assert.equal(convertMicrobit("None.x = 3\n").ok, false);    // was "nil.x = 3"
});
