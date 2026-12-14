import { test } from "node:test";
import assert from "node:assert/strict";
import { createMockApi } from "../api.mock.ts";
import { inlineParts, parseMarkdown } from "./markdown.ts";
import {
  addObject, budgetState, DEVICE_LIMITS, distinctTags, sceneMemory, sceneProblems, defaultScene, duplicateObject, paintFace, paintObject, parseHex, removeObject, renameObject, rgb565, sceneStats,
  SceneError, uniqueName, type MeshData,
} from "./model.ts";
import { parseObj } from "./obj.ts";
import { cube, cylinder, makePrimitive, plane, pyramid, ramp, sphere, terrain } from "./primitives.ts";
import {
  buildPackage, crc32, crcHex, checkFileStem, checkProjectName, defaultGameJson, NEW_GAME_NAME, NEW_MICROBIT_NAME, newGameFiles, newMicrobitFiles, newScratchFiles, fromBase64, luacName, parseGameJson, parseScene, sendPackage, serializeScene, type CompileResult,
} from "./project.ts";

const tris = (m: { triangles: number[] }) => m.triangles.length / 3;

function checkMesh(m: Omit<MeshData, "name">) {
  const nv = m.vertices.length / 3;
  assert.ok(m.triangles.every((i) => Number.isInteger(i) && i >= 0 && i < nv), "indices in range");
  assert.equal(m.colors.length, tris(m), "one colour per triangle");
  assert.ok(m.vertices.every(Number.isFinite));
}

/** Convex solid: every face normal must point away from the bounding-box centre. */
function outward(m: Omit<MeshData, "name">): boolean {
  const v = m.vertices;
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < v.length; i += 3) for (let k = 0; k < 3; k++) { lo[k] = Math.min(lo[k], v[i + k]); hi[k] = Math.max(hi[k], v[i + k]); }
  // use the centroid of the vertices (inside any convex solid)
  const c = [0, 0, 0];
  for (let i = 0; i < v.length; i += 3) for (let k = 0; k < 3; k++) c[k] += v[i + k] / (v.length / 3);
  for (let t = 0; t < m.triangles.length; t += 3) {
    const [a, b, d] = [m.triangles[t], m.triangles[t + 1], m.triangles[t + 2]].map((i) => [v[i * 3], v[i * 3 + 1], v[i * 3 + 2]]);
    const u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], w = [d[0] - a[0], d[1] - a[1], d[2] - a[2]];
    const n = [u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]];
    if (n[0] ** 2 + n[1] ** 2 + n[2] ** 2 < 1e-12) return false; // degenerate
    if ((a[0] - c[0]) * n[0] + (a[1] - c[1]) * n[1] + (a[2] - c[2]) * n[2] <= 0) return false;
  }
  return true;
}

test("primitive triangle counts", () => {
  assert.equal(tris(cube(1)), 12);
  assert.equal(tris(plane(1)), 2);
  assert.equal(tris(ramp(1)), 8);
  assert.equal(tris(pyramid(1)), 6);
  assert.equal(tris(cylinder(1, 8)), 32);
  assert.equal(tris(cylinder(1, 6)), 24);
  assert.equal(tris(sphere(1, 8, 6)), 80);
  assert.equal(tris(sphere(1, 6, 4)), 36);
  assert.equal(tris(terrain(1, 8)), 128);
  assert.equal(tris(terrain(1, 10)), 200);
  for (const k of ["cube", "plane", "ramp", "pyramid", "cylinder", "sphere", "terrain"] as const) checkMesh(makePrimitive(k, { color: 0xff0000 }));
});

test("convex primitives face outward, plane and terrain face up", () => {
  for (const m of [cube(1), ramp(1), pyramid(1), cylinder(1, 8), cylinder(1, 3), sphere(1, 8, 6), sphere(1, 5, 3)]) assert.ok(outward(m));
  for (const m of [plane(1), terrain(7, 6)]) {
    const v = m.vertices;
    for (let t = 0; t < m.triangles.length; t += 3) {
      const [a, b, d] = [m.triangles[t], m.triangles[t + 1], m.triangles[t + 2]].map((i) => [v[i * 3], v[i * 3 + 1], v[i * 3 + 2]]);
      const ny = (b[2] - a[2]) * (d[0] - a[0]) - (b[0] - a[0]) * (d[2] - a[2]); // y of (b-a) x (d-a)
      assert.ok(ny > 0, "normal.y > 0");
    }
  }
});

test("primitives stand on the ground", () => {
  for (const m of [cube(1), ramp(1), pyramid(1), cylinder(1), sphere(1)]) {
    const ys = m.vertices.filter((_, i) => i % 3 === 1);
    assert.equal(Math.min(...ys), 0);
    assert.ok(Math.abs(Math.max(...ys) - 1) < 1e-9);
  }
});

test("terrain is deterministic per seed", () => {
  assert.deepEqual(terrain(5, 8).vertices, terrain(5, 8).vertices);
  assert.notDeepEqual(terrain(5, 8).vertices, terrain(6, 8).vertices);
  const ys = terrain(3, 8, 16, 2).vertices.filter((_, i) => i % 3 === 1);
  assert.ok(Math.min(...ys) >= 0 && Math.max(...ys) <= 2 + 1e-9);
});

test("scene edit helpers", () => {
  const s = defaultScene();
  const a = addObject(s, "cube", cube(0xff0000), 0xff0000);
  const b = addObject(s, "cube", cube(0x00ff00), 0x00ff00);
  assert.equal(a.name, "cube");
  assert.equal(b.name, "cube_2");
  assert.equal(uniqueName("cube", ["cube", "cube_2"]), "cube_3");
  assert.equal(renameObject(s, "cube_2", "cube"), "Another object has that name");
  assert.equal(renameObject(s, "cube_2", "bad/name"), "Use letters, digits, space, _ . -");
  assert.equal(renameObject(s, "cube_2", "ball"), null);
  paintObject(s, a, 0x123456);
  assert.ok(s.meshes[0].colors.every((c) => c === 0x123456));
  assert.ok(paintFace(s, a, 3, 0xabcdef));
  assert.equal(s.meshes[0].colors[3], 0xabcdef);
  assert.ok(!paintFace(s, a, 99, 0));
  const d = duplicateObject(s, "ball")!;
  assert.equal(d.name, "ball_2");
  assert.equal(s.meshes.length, 3);
  removeObject(s, "ball_2");
  assert.equal(s.meshes.length, 2);
  assert.equal(parseHex("#ff8000"), 0xff8000);
  assert.throws(() => parseHex("red"), SceneError);
  assert.equal(rgb565(0xffffff), 0xffff);
  assert.equal(rgb565(0xff0000), 0xf800);
  assert.equal(rgb565(0x0000ff), 0x001f);
});

test("stats: totals, visible by the start camera, memory", () => {
  const s = defaultScene();
  s.camera = { pos: [0, 0, 10], yaw: 0, pitch: 0, fov: 60, near: 0.2, far: 50 };
  const front = addObject(s, "front", cube(1), 1, { pos: [0, 0, 0] });
  addObject(s, "behind", sphere(1), 1, { pos: [0, 0, 30] }); // behind the camera
  addObject(s, "far", cube(1), 1, { pos: [0, 0, -100] }); // beyond far
  addObject(s, "side", cube(1), 1, { pos: [100, 0, 0] }); // way off to the side
  const st = sceneStats(s);
  assert.equal(st.triangles, 12 + 80 + 12 + 12);
  assert.equal(st.visible, 12);
  assert.equal(st.objects, 4);
  assert.equal(st.meshes, 2, "the three cubes share one stored mesh");
  assert.equal(st.vertices, 8 + 42);
  front.pos = [0, 0, 11]; // now behind the camera
  assert.equal(sceneStats(s).visible, 0);
  assert.equal(budgetState(600, 600), "warn");
  assert.equal(budgetState(601, 600), "over");
  assert.equal(budgetState(100, 600), "ok");
});

test("OBJ import: quads, negative indices, recentring", () => {
  const txt = ["# a unit quad plus a triangle", "v 0 5 0", "v 2 5 0", "v 2 5 2", "v 0 5 2", "vn 0 1 0", "f 1//1 2//1 3//1 4//1", "f -4 -3 -2"].join("\n");
  const r = parseObj(txt, 100);
  assert.equal(r.triangles, 3); // quad -> 2, plus 1
  assert.equal(r.vertices, 4);
  assert.equal(Math.min(...r.mesh.vertices.filter((_, i) => i % 3 === 1)), 0); // stands on the ground
  assert.equal(Math.min(...r.mesh.vertices.filter((_, i) => i % 3 === 0)), -1); // centred in x
  checkMesh(r.mesh);
});

test("OBJ import: limits and bad input", () => {
  const big = ["v 0 0 0", "v 1 0 0", "v 0 1 0", ...Array.from({ length: 50 }, () => "f 1 2 3")].join("\n");
  assert.equal(parseObj(big, 50).triangles, 50);
  assert.throws(() => parseObj(big, 49), /Too many triangles/);
  assert.throws(() => parseObj("v 0 0 0\nf 1 2 3", 10), /does not exist/);
  assert.throws(() => parseObj("hello", 10), /No faces/);
  assert.throws(() => parseObj("v 0 0 0\nv 1 0 0\nf 1 2", 10), /at least 3/);
  assert.throws(() => parseObj("v a b c", 10), /bad vertex/);
  const d = parseObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\nf 1 1 2", 10);
  assert.equal(d.triangles, 1);
  assert.match(d.notes.join(), /degenerate/);
});

test("project save/load round trip", () => {
  const s = defaultScene("level1");
  s.env.fogNear = 5;
  s.camera.yaw = 33;
  addObject(s, "ground", terrain(9, 6), 0x44aa44, { pos: [1, 2, 3], rot: [0, 45, 0], scale: [2, 1, 2], tags: ["solid"] });
  const o = addObject(s, "plane", plane(0xff0000), 0xff0000, { twoSided: true });
  paintFace(s, o, 1, 0x0000ff);
  const back = parseScene(serializeScene(s));
  assert.deepEqual(back, s);
  assert.equal(sceneStats(back).triangles, sceneStats(s).triangles);
});

test("scene loading rejects broken files", () => {
  const good = JSON.parse(serializeScene((() => { const s = defaultScene(); addObject(s, "c", cube(1), 1); return s; })()));
  const bad = (f: (j: any) => void) => {
    const j = structuredClone(good);
    f(j);
    assert.throws(() => parseScene(JSON.stringify(j)), SceneError);
  };
  assert.throws(() => parseScene("{"), SceneError);
  bad((j) => (j.version = 2));
  bad((j) => (j.meshes[0].triangles[0] = 999));
  bad((j) => (j.meshes[0].colors.pop()));
  bad((j) => (j.objects[0].mesh = "nope"));
  bad((j) => (j.objects.push({ ...j.objects[0] })));
  bad((j) => (j.objects[0].pos = [0, "x", 0]));
  bad((j) => (j.env.fogNear = 100));
  bad((j) => (j.meshes[0].vertices.length = 4));
});

test("package: game.json, luac per script, j3d per scene, problems reported", async () => {
  const s = defaultScene("main");
  addObject(s, "c", cube(1), 1);
  const fakeCompile = async (src: string): Promise<CompileResult> =>
    src.includes("BAD") ? { ok: false, bytecode: new Uint8Array(), errors: [{ line: 3, message: "oops" }] } : { ok: true, bytecode: Uint8Array.from([6, ...new TextEncoder().encode(src)]), errors: [] };
  const exp = async (_s: unknown, name: string) => new TextEncoder().encode("J3D:" + name);
  const input = { name: "Maze", meta: defaultGameJson("Maze", "me"), scenes: [{ name: "main", scene: s }], scripts: [{ name: "main.luau", source: "print(1)" }, { name: "util.luau", source: "x=1" }] };
  const pkg = await buildPackage(input, fakeCompile, exp);
  assert.deepEqual(pkg.problems, []);
  assert.deepEqual(pkg.files.map((f) => f.path), ["main.luac", "util.luac", "main.j3d", "game.json"]);
  const gj = JSON.parse(new TextDecoder().decode(pkg.files[3].bytes));
  assert.deepEqual(gj, {
    name: "Maze", author: "me", version: 1, start: "main", script: "main.luac", scenes: ["main"],
    files: { "main.luac": crcHex(pkg.files[0].bytes), "util.luac": crcHex(pkg.files[1].bytes), "main.j3d": crcHex(pkg.files[2].bytes) },
  });
  assert.match(gj.files["main.luac"], /^[0-9a-f]{8}$/);
  assert.equal(pkg.files[0].bytes[0], 6);
  assert.equal(luacName("a.luau"), "a.luac");
  const broken = await buildPackage({ ...input, scripts: [{ name: "main.luau", source: "BAD" }] }, fakeCompile, exp);
  assert.deepEqual(broken.problems, [{ file: "main.luau", line: 3, message: "oops" }]);
  const nostart = await buildPackage({ ...input, meta: { ...input.meta, start: "zzz" }, scripts: [] }, fakeCompile, exp);
  assert.equal(nostart.problems.length, 2);
  assert.deepEqual(parseGameJson("not json", "X").start, "main");
});

test("send to device (mock): folders then files", async () => {
  const api = createMockApi({ latency: 0 });
  await api.connect("x");
  const pkg = { files: [{ path: "game.json", bytes: new Uint8Array([1, 2]) }, { path: "main.luac", bytes: new Uint8Array(10) }], problems: [] };
  const seen: string[] = [];
  const total = await sendPackage(api, "Maze", pkg, (_d, _t, p) => p && seen.push(p));
  assert.equal(total, 12);
  assert.deepEqual(seen, ["game.json", "main.luac"]);
  const ls = await api.ls("/sd/janus/games/Maze");
  assert.deepEqual(ls.map((e) => e.n).sort(), ["game.json", "main.luac"]);
  await sendPackage(api, "Maze", pkg); // folders exist already: still fine
});

test("markdown", () => {
  const md = "# T\n\n> draft\n\nSome `code` and **bold**.\n\n| A | B |\n|---|---|\n| `x` | y |\n\n- one\n- two\n\n```lua\nprint(1)\n```\n";
  const b = parseMarkdown(md);
  assert.deepEqual(b.map((x) => x.t), ["h", "quote", "p", "table", "ul", "code"]);
  assert.deepEqual(b[3], { t: "table", head: ["A", "B"], rows: [["`x`", "y"]] });
  assert.deepEqual(inlineParts("a `b` **c** d").map((p) => p.kind), ["text", "code", "text", "bold", "text"]);
});

test("names and a new game", () => {
  assert.equal(checkProjectName("Maze 2"), null);
  for (const b of ["", " x", "x ", "a/b", "a\\b", "x.", "CON", "com1", "a:b", "x".repeat(41)]) assert.notEqual(checkProjectName(b), null, b);
  assert.equal(checkFileStem("level_1"), null);
  assert.notEqual(checkFileStem("a b"), null);
  const files = newGameFiles("Maze");
  assert.deepEqual(files.map((f) => f[0]), ["game.json", "scenes/main.json", "scripts/main.luau"]);
  const sc = parseScene(files[1][1]);
  assert.deepEqual(sc.objects.map((o) => o.name), ["ground", "ball", "crate"]);
  assert.equal(sceneStats(sc).triangles, 2 + 80 + 12);
});

test("crc32 is zlib compatible", () => {
  assert.equal(crc32(new TextEncoder().encode("123456789")), 0xcbf43926);
  assert.equal(crc32(new Uint8Array()), 0);
  assert.equal(crcHex(new TextEncoder().encode("a")), "e8b7be43");
});

test("scene memory formula matches the Rust writer and jx_3d", () => {
  // same case as j3d.rs memory_matches_the_device_accounting: 1 mesh, 8 verts, 4 tris, 1 object, no tags, pool of 2 bytes
  assert.equal(sceneMemory(1, 8, 4, 1, 0, 2), 224);
  const s = defaultScene();
  addObject(s, "a", cube(1), 1);
  const st = sceneStats(s);
  // 8 vertices, 12 triangles, 1 mesh, 1 object, pool "a\0" (mesh and object share the name)
  assert.equal(st.bytes, sceneMemory(1, 8, 12, 1, 0, 2));
});

test("device limits block a scene, with reasons", () => {
  const s = defaultScene();
  s.camera = { pos: [0, 0, 10], yaw: 0, pitch: 0, fov: 60, near: 0.2, far: 50 };
  addObject(s, "a", cube(1), 1);
  assert.deepEqual(sceneProblems(s), []);
  // 70 objects: too many objects (64)
  for (let i = 0; i < 69; i++) addObject(s, "a", cube(1), 1, { pos: [0, 0, 0] });
  const p = sceneProblems(s);
  assert.ok(p.some((m) => m.includes("70 objects")), p.join("|"));
  // big different meshes (128 triangles each): 6 fit, 7 are too many to draw, 16 are too many for the scene
  const big = defaultScene();
  big.camera = s.camera;
  for (let i = 0; i < 6; i++) addObject(big, "t" + i, terrain(i, 8), 1, { pos: [0, 0, 0] });
  assert.deepEqual(sceneProblems(big), []);
  addObject(big, "t6", terrain(6, 8), 1, { pos: [0, 0, 0] });
  assert.ok(sceneProblems(big).some((m) => m.includes("triangles in view")), "896 in view");
  for (let i = 7; i < 16; i++) addObject(big, "t" + i, terrain(i, 8), 1, { pos: [5000, 0, 0] });
  const q = sceneProblems(big);
  assert.ok(q.some((m) => m.includes("2048 triangles in the scene")), q.join("|"));
  assert.ok(q.some((m) => m.includes("KB scene memory")), q.join("|"));
  // 33 tags
  const tg = defaultScene();
  addObject(tg, "a", cube(1), 1, { tags: Array.from({ length: 33 }, (_, i) => "t" + i) });
  assert.equal(distinctTags(tg).length, 33);
  assert.ok(sceneProblems(tg).some((m) => m.includes("33 different tags")));
  assert.equal(DEVICE_LIMITS.sceneBytes, 14336);
});

test("package: limits on scripts and scenes become problems", async () => {
  const s = defaultScene("main");
  addObject(s, "c", cube(1), 1);
  const ok = async (src: string): Promise<CompileResult> => ({ ok: true, bytecode: new Uint8Array(src.length), errors: [] });
  const exp = async () => new Uint8Array([1]);
  const meta = defaultGameJson("G");
  const many = Array.from({ length: 10 }, (_, i) => ({ name: i ? "m" + i + ".luau" : "main.luau", source: "x" }));
  const p1 = await buildPackage({ name: "G", meta, scenes: [{ name: "main", scene: s }], scripts: many }, ok, exp);
  assert.ok(p1.problems.some((x) => x.message.includes("main plus 8 modules")));
  const p2 = await buildPackage({ name: "G", meta, scenes: [{ name: "main", scene: s }], scripts: [{ name: "main.luau", source: "x".repeat(25000) }] }, ok, exp);
  assert.ok(p2.problems.some((x) => x.message.includes("25000 bytes")));
  const failing = async () => { throw { message: "bad scene" }; };
  const p3 = await buildPackage({ name: "G", meta, scenes: [{ name: "main", scene: s }], scripts: [{ name: "main.luau", source: "x" }] }, ok, failing);
  assert.deepEqual(p3.problems, [{ file: "main.json", line: 0, message: "bad scene" }]);
});

test("package: a micro:bit project converts main.py and turns on its game.json keys", async () => {
  const files = new Map(newMicrobitFiles("Blink"));
  const meta = parseGameJson(files.get("game.json")!, "Blink");
  assert.equal(meta.microbit, true);
  const scene = parseScene(files.get("scenes/main.json")!);
  assert.equal(scene.objects.length, 0);
  const seen: string[] = [];
  const compile = async (src: string): Promise<CompileResult> => {
    seen.push(src);
    return { ok: true, bytecode: Uint8Array.from([6, 1]), errors: [] };
  };
  const exp = async () => new Uint8Array([1]);
  const py = "from microbit import *\nwhile True:\n    x = accelerometer.get_x()\n    sleep(100)\n";
  const pkg = await buildPackage({ name: "Blink", meta, scenes: [{ name: "main", scene }], scripts: [{ name: "main.py", source: py }] }, compile, exp);
  assert.deepEqual(pkg.problems, []);
  assert.deepEqual(pkg.files.map((f) => f.path), ["main.luac", "microbit.luac", "main.j3d", "game.json"]);
  assert.match(seen[0], /^require\("microbit"\); mb\.open\(/);
  const gj = JSON.parse(new TextDecoder().decode(pkg.files[3].bytes));
  assert.equal(gj.microbit, true);
  assert.equal(gj.coroutines, true);
  assert.equal(gj.sensors, true);
  // conversion problems point at main.py with the Python line
  const bad = await buildPackage({ name: "Blink", meta, scenes: [{ name: "main", scene }], scripts: [{ name: "main.py", source: "from microbit import *\nclass A:\n  pass\n" }] }, compile, exp);
  assert.equal(bad.problems[0].file, "main.py");
  assert.equal(bad.problems[0].line, 2);
  // Python outside a micro:bit project is refused
  const plain = await buildPackage({ name: "G", meta: defaultGameJson("G"), scenes: [{ name: "main", scene }], scripts: [{ name: "main.py", source: py }] }, compile, exp);
  assert.match(plain.problems[0].message, /micro:bit project/);
  // the starter program converts
  const starter = await buildPackage({ name: "Blink", meta, scenes: [{ name: "main", scene }], scripts: [{ name: "main.py", source: files.get("scripts/main.py")! }] }, compile, exp);
  assert.deepEqual(starter.problems, []);
});

test("package: an imported Scratch project sends its sprite sheet and the scratch key", async () => {
  const sheet = Uint8Array.from([0x4a, 0x53, 0x50, 0x31, 1, 0, 0, 0, 1, 2, 3]);
  const files = new Map(newScratchFiles("Pong", "print(1)\n", sheet));
  assert.deepEqual([...fromBase64(files.get("sprites/sprites.jsp.b64")!)], [...sheet]);
  const meta = parseGameJson(files.get("game.json")!, "Pong");
  assert.equal(meta.scratch, true);
  assert.equal(meta.sprites, "sprites.jsp");
  const scene = parseScene(files.get("scenes/main.json")!);
  const ok = async (): Promise<CompileResult> => ({ ok: true, bytecode: Uint8Array.from([6]), errors: [] });
  const exp = async () => new Uint8Array([1]);
  const input = { name: "Pong", meta, scenes: [{ name: "main", scene }], scripts: [{ name: "main.luau", source: "x" }] };
  const pkg = await buildPackage({ ...input, data: [{ name: "sprites.jsp", bytes: sheet }] }, ok, exp);
  assert.deepEqual(pkg.problems, []);
  assert.deepEqual(pkg.files.map((f) => f.path), ["main.luac", "sprites.jsp", "main.j3d", "game.json"]);
  const gj = JSON.parse(new TextDecoder().decode(pkg.files[3].bytes));
  assert.equal(gj.scratch, true);
  assert.equal(gj.sprites, "sprites.jsp");
  assert.equal(gj.files["sprites.jsp"], crcHex(sheet));
  const missing = await buildPackage(input, ok, exp);
  assert.match(missing.problems[0].message, /sprite sheet/);
});

test("the names the New game / New micro:bit project dialogs start with are valid", () => {
  // "My micro:bit" was refused by its own dialog (":" is not allowed in a folder name)
  assert.equal(checkProjectName(NEW_GAME_NAME), null);
  assert.equal(checkProjectName(NEW_MICROBIT_NAME), null);
});

test("markdown: an indented line carries on the list item above it", () => {
  const b = parseMarkdown("- Motion: move, turn,\n  if on edge bounce.\n- Looks: say\n\nNext.\n");
  assert.deepEqual(b, [{ t: "ul", items: ["Motion: move, turn, if on edge bounce.", "Looks: say"] }, { t: "p", text: "Next." }]);
});
