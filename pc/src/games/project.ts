// Project files: scene JSON (save / load with validation), game.json, and the package that goes to the device.
import { addObject, DEVICE_LIMITS, defaultScene, LIMITS, sceneProblems, sceneStats, SceneError, type MeshData, type Scene, type SceneObject, type Vec3 } from "./model.ts";

/** Same rule as the Rust side (games.rs check_project_name). Returns an error text, or null. */
export function checkProjectName(name: string): string | null {
  if (!name.trim() || [...name].length > 40) return "A game name needs 1 to 40 characters";
  if (name !== name.trim() || name.endsWith(".")) return "A game name cannot start or end with a space or end with a dot";
  if (/[\\/:*?"<>|\u0000-\u001f]/.test(name)) return "A game name cannot contain \\ / : * ? \" < > |";
  if (/^(con|prn|aux|nul|com\d|lpt\d)(\.|$)/i.test(name)) return "That name is reserved by Windows";
  return null;
}

/** The names a new project dialog starts with (each must pass checkProjectName: ":" is not allowed). */
export const NEW_GAME_NAME = "My game";
export const NEW_MICROBIT_NAME = "My microbit";

/** A name for a new scene or script file: letters, digits, _ and -, 1..30 characters. */
export function checkFileStem(stem: string): string | null {
  return /^[A-Za-z0-9_-]{1,30}$/.test(stem) ? null : "Use 1 to 30 letters, digits, _ or -";
}

import { cube, plane, sphere } from "./primitives.ts";
import { convertMicrobit, MICROBIT_MODULE, MICROBIT_STARTER } from "../convert/microbit.ts";

export const SCENE_DIR = "scenes";
export const SCRIPT_DIR = "scripts";
export const DEVICE_GAMES = "/sd/janus/games";

export function serializeScene(scene: Scene): string {
  return JSON.stringify(scene);
}

const isNum = (x: unknown): x is number => typeof x === "number" && Number.isFinite(x);
function vec3(x: unknown, what: string): Vec3 {
  if (!Array.isArray(x) || x.length !== 3 || !x.every(isNum)) throw new SceneError(`${what} must be three numbers`);
  return [x[0], x[1], x[2]];
}
function numArr(x: unknown, what: string): number[] {
  if (!Array.isArray(x) || !x.every(isNum)) throw new SceneError(`${what} must be a list of numbers`);
  return x as number[];
}
function colour(x: unknown, what: string): number {
  if (!isNum(x) || x < 0 || x > 0xffffff || !Number.isInteger(x)) throw new SceneError(`${what} must be a colour number`);
  return x;
}

/** Reads and checks scene JSON. Throws SceneError with a readable message on any problem. */
export function parseScene(text: string): Scene {
  let j: any;
  try {
    j = JSON.parse(text);
  } catch {
    throw new SceneError("The scene file is not valid JSON");
  }
  if (!j || typeof j !== "object" || j.version !== 1) throw new SceneError("Unknown scene version");
  const base = defaultScene(typeof j.name === "string" ? j.name : "main");
  const e = j.env ?? {};
  const c = j.camera ?? {};
  const scene: Scene = {
    version: 1,
    name: base.name,
    env: {
      sky: colour(e.sky ?? base.env.sky, "sky"),
      ambient: colour(e.ambient ?? base.env.ambient, "ambient"),
      lightColor: colour(e.lightColor ?? base.env.lightColor, "lightColor"),
      light: vec3(e.light ?? base.env.light, "light"),
      fogOn: e.fogOn === undefined ? base.env.fogOn : !!e.fogOn,
      fogNear: isNum(e.fogNear) ? e.fogNear : base.env.fogNear,
      fogFar: isNum(e.fogFar) ? e.fogFar : base.env.fogFar,
    },
    camera: {
      pos: vec3(c.pos ?? base.camera.pos, "camera.pos"),
      yaw: isNum(c.yaw) ? c.yaw : base.camera.yaw,
      pitch: isNum(c.pitch) ? c.pitch : base.camera.pitch,
      fov: isNum(c.fov) ? c.fov : base.camera.fov,
      near: isNum(c.near) ? c.near : base.camera.near,
      far: isNum(c.far) ? c.far : base.camera.far,
    },
    meshes: [],
    objects: [],
  };
  if (scene.env.fogNear >= scene.env.fogFar) throw new SceneError("Fog near must be smaller than fog far");
  if (!Array.isArray(j.meshes) || !Array.isArray(j.objects)) throw new SceneError("The scene has no meshes / objects lists");
  if (j.meshes.length > LIMITS.meshes) throw new SceneError("Too many meshes");
  if (j.objects.length > LIMITS.objects) throw new SceneError("Too many objects");
  const meshNames = new Set<string>();
  for (const m of j.meshes) {
    if (typeof m?.name !== "string" || meshNames.has(m.name)) throw new SceneError("Mesh names must be unique");
    meshNames.add(m.name);
    const vertices = numArr(m.vertices, "vertices");
    const triangles = numArr(m.triangles, "triangles");
    const colors = numArr(m.colors, "colors");
    if (vertices.length % 3 || vertices.length === 0 || vertices.length / 3 > LIMITS.meshVerts) throw new SceneError(`Mesh ${m.name}: bad vertex count`);
    if (triangles.length % 3 || triangles.length === 0 || triangles.length / 3 > LIMITS.meshTris) throw new SceneError(`Mesh ${m.name}: bad triangle count`);
    if (colors.length !== triangles.length / 3) throw new SceneError(`Mesh ${m.name}: one colour per triangle is needed`);
    const nv = vertices.length / 3;
    if (!triangles.every((i) => Number.isInteger(i) && i >= 0 && i < nv)) throw new SceneError(`Mesh ${m.name}: a triangle uses a vertex that does not exist`);
    scene.meshes.push({ name: m.name, vertices, triangles, colors: colors.map((x) => colour(x, "face colour")) } satisfies MeshData);
  }
  const objNames = new Set<string>();
  for (const o of j.objects) {
    if (typeof o?.name !== "string" || objNames.has(o.name)) throw new SceneError("Object names must be unique");
    objNames.add(o.name);
    if (typeof o.mesh !== "string" || !meshNames.has(o.mesh)) throw new SceneError(`Object ${o.name} uses a mesh that does not exist`);
    const tags = Array.isArray(o.tags) ? o.tags.filter((t: unknown): t is string => typeof t === "string") : [];
    scene.objects.push({
      name: o.name, mesh: o.mesh, pos: vec3(o.pos, "pos"), rot: vec3(o.rot, "rot"), scale: vec3(o.scale, "scale"),
      color: colour(o.color ?? 0xb0b4bc, "object colour"), tags, twoSided: !!o.twoSided,
    } satisfies SceneObject);
  }
  return scene;
}

export interface GameMeta {
  name: string;
  author: string;
  version: string;
  /** start scene name (without extension) */
  start: string;
  /** compiled main script on the device */
  script: string;
  /** a micro:bit project: scripts/main.py is converted to Luau and runs on the native micro:bit runtime */
  microbit?: boolean;
  /** the game reads the motion sensor (micro:bit projects: set from the program) */
  sensors?: boolean;
  /** the coroutine library (micro:bit projects always need it) */
  coroutines?: boolean;
  /** sprite sheet file (.jsp) for hud.sprite; kept in the project as sprites/<name>.b64 (base64) */
  sprites?: string;
  /** a project imported from Scratch: main.luau runs on the firmware's native Scratch runtime */
  scratch?: boolean;
}

export function defaultGameJson(name: string, author = ""): GameMeta {
  return { name, author, version: "1.0", start: "main", script: "main.luac" };
}

export function parseGameJson(text: string, fallbackName: string): GameMeta {
  let j: any = {};
  try {
    j = JSON.parse(text);
  } catch {
    /* use defaults */
  }
  const d = defaultGameJson(fallbackName);
  const s = (x: unknown, def: string) => (typeof x === "string" && x ? x : def);
  const m: GameMeta = { name: s(j.name, d.name), author: typeof j.author === "string" ? j.author : "", version: s(j.version, d.version), start: s(j.start, d.start), script: s(j.script, d.script) };
  for (const k of ["microbit", "sensors", "coroutines", "scratch"] as const) if (j[k] === true) m[k] = true;
  if (typeof j.sprites === "string" && /^[A-Za-z0-9_-]{1,30}\.jsp$/.test(j.sprites)) m.sprites = j.sprites;
  return m;
}

export const STARTER_SCRIPT = `-- main.luau: runs on the device. See the API reference on the right.
local ball

function start()
  ball = scene.find("ball")
end

function update(dt)
  if ball then
    ball:turn(0, 90 * dt, 0)
  end
  hud.text(4, 4, "Moth game", 0xFFFFFF)
end
`;

// ---- packaging ----

export interface CompileResult {
  ok: boolean;
  bytecode: Uint8Array;
  errors: Array<{ line: number; message: string }>;
}
export interface PackageInput {
  name: string;
  meta: GameMeta;
  /** scene name (file stem) -> parsed scene */
  scenes: Array<{ name: string; scene: Scene }>;
  /** script file name (e.g. main.luau) -> source */
  scripts: Array<{ name: string; source: string }>;
  /** other files sent as they are (the sprite sheet): device file name -> bytes */
  data?: Array<{ name: string; bytes: Uint8Array }>;
}
export interface PackageFile {
  /** path relative to the game folder on the device */
  path: string;
  bytes: Uint8Array;
}
export interface PackageProblem {
  file: string;
  line: number;
  message: string;
}
export interface Package {
  files: PackageFile[];
  problems: PackageProblem[];
}

export function luacName(script: string): string {
  return script.replace(/\.luau?$/i, "") + ".luac";
}

/** zlib-compatible CRC-32 (IEEE). */
export function crc32(bytes: Uint8Array): number {
  let crc = 0xffffffff;
  for (let i = 0; i < bytes.length; i++) {
    crc ^= bytes[i];
    for (let k = 0; k < 8; k++) crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1));
  }
  return (~crc) >>> 0;
}
export const crcHex = (bytes: Uint8Array) => crc32(bytes).toString(16).padStart(8, "0");

/** The game.json the runtime reads (not the editor's own game.json): every sent file with its CRC-32. */
export function deviceGameJson(meta: GameMeta, scenes: string[], files: PackageFile[]): string {
  const crcs: Record<string, string> = {};
  for (const f of files) crcs[f.path] = crcHex(f.bytes);
  const j: Record<string, unknown> = { name: meta.name, author: meta.author, version: 1, start: meta.start, script: meta.script, scenes: [...scenes].sort() };
  for (const k of ["microbit", "sensors", "coroutines", "scratch"] as const) if (meta[k]) j[k] = true;
  if (meta.sprites) j.sprites = meta.sprites;
  j.files = crcs;
  return JSON.stringify(j, null, 2) + "\n";
}

/**
 * One compiled .luac per script, one .j3d per scene, and last game.json (with the CRC of every other file).
 * Problems (compile errors, device limits, a missing start scene or main script) come back in `problems`; files are then incomplete.
 */
export async function buildPackage(
  input: PackageInput,
  compile: (source: string) => Promise<CompileResult>,
  exportScene: (scene: Scene, name: string) => Promise<Uint8Array>,
): Promise<Package> {
  const enc = new TextEncoder();
  const files: PackageFile[] = [];
  const problems: PackageProblem[] = [];
  const meta: GameMeta = { ...input.meta, name: input.meta.name || input.name };
  // A micro:bit project: main.py becomes main.luau (the program) + microbit.luau (its game loop) before compiling.
  let scripts = input.scripts;
  const py = scripts.filter((s) => /\.py$/i.test(s.name));
  if (py.length) {
    scripts = scripts.filter((s) => !/\.py$/i.test(s.name));
    if (!meta.microbit) problems.push({ file: py[0].name, line: 0, message: "Python runs only in a micro:bit project (game.json \"microbit\": true)" });
    for (const s of py) {
      if (s.name !== "main.py") {
        problems.push({ file: s.name, line: 0, message: "A micro:bit project has one program: scripts/main.py" });
        continue;
      }
      const r = convertMicrobit(s.source);
      if (!r.ok) {
        for (const e of r.problems) problems.push({ file: s.name, line: e.line, message: e.message });
        continue;
      }
      scripts = [...scripts.filter((x) => x.name !== "main.luau" && x.name !== `${MICROBIT_MODULE}.luau`),
        { name: "main.luau", source: r.main }, { name: `${MICROBIT_MODULE}.luau`, source: r.runtime }];
      meta.coroutines = true;
      meta.sensors = meta.sensors || r.sensors;
    }
  }
  if (!input.scenes.some((s) => s.name === meta.start)) problems.push({ file: "game.json", line: 0, message: `The start scene "${meta.start}" does not exist` });
  const mainSrc = scripts.find((s) => luacName(s.name) === meta.script);
  if (!mainSrc && !py.length) problems.push({ file: "game.json", line: 0, message: `The main script "${meta.script}" has no source (add scripts/${meta.script.replace(/\.luac$/, ".luau")})` });
  if (scripts.length > DEVICE_LIMITS.modules + 1) problems.push({ file: "scripts", line: 0, message: `${scripts.length} scripts: the device takes main plus ${DEVICE_LIMITS.modules} modules` });
  let scriptBytes = 0;
  for (const s of scripts) {
    const r = await compile(s.source);
    if (!r.ok) {
      // a converted program's lines are the Python lines, so errors point into main.py
      for (const e of r.errors) problems.push({ file: py.length && s.name === "main.luau" ? "main.py" : s.name, line: e.line, message: e.message });
      continue;
    }
    scriptBytes += r.bytecode.length;
    files.push({ path: luacName(s.name), bytes: r.bytecode });
  }
  if (meta.sprites) {
    const sheet = input.data?.find((d) => d.name === meta.sprites);
    if (sheet) files.push({ path: meta.sprites, bytes: sheet.bytes });
    else problems.push({ file: "game.json", line: 0, message: `The sprite sheet "${meta.sprites}" is missing (sprites/${meta.sprites}.b64)` });
  }
  if (scriptBytes > DEVICE_LIMITS.scriptBytes) problems.push({ file: "scripts", line: 0, message: `Scripts compile to ${scriptBytes} bytes, the device takes ${DEVICE_LIMITS.scriptBytes}` });
  for (const sc of input.scenes) {
    for (const m of sceneProblems(sc.scene, sceneStats(sc.scene))) problems.push({ file: `${sc.name}.json`, line: 0, message: m });
    try {
      files.push({ path: `${sc.name}.j3d`, bytes: await exportScene(sc.scene, sc.name) });
    } catch (e) {
      problems.push({ file: `${sc.name}.json`, line: 0, message: (e as { message?: string })?.message ?? String(e) });
    }
  }
  files.push({ path: "game.json", bytes: enc.encode(deviceGameJson(meta, input.scenes.map((s) => s.name), files)) });
  return { files, problems };
}

export interface DeviceFs {
  mkdir(path: string): Promise<void>;
  putBytes(path: string, bytes: Uint8Array): Promise<number>;
}

/** Writes the package into /sd/janus/games/<name>/ (folders are created as needed). Returns the bytes written. */
export async function sendPackage(fs: DeviceFs, name: string, pkg: Package, onFile?: (done: number, total: number, path: string) => void): Promise<number> {
  for (const d of ["/sd/janus", DEVICE_GAMES, `${DEVICE_GAMES}/${name}`]) {
    try {
      await fs.mkdir(d);
    } catch (e) {
      const code = (e as { code?: string })?.code;
      if (code !== "exists") throw e;
    }
  }
  let total = 0;
  for (let i = 0; i < pkg.files.length; i++) {
    const f = pkg.files[i];
    onFile?.(i, pkg.files.length, f.path);
    total += await fs.putBytes(`${DEVICE_GAMES}/${name}/${f.path}`, f.bytes);
  }
  onFile?.(pkg.files.length, pkg.files.length, "");
  return total;
}

/** Files of a new micro:bit project: game.json ("microbit": true), an empty dark scene and scripts/main.py. */
export function newMicrobitFiles(name: string): Array<[string, string]> {
  const scene = defaultScene("main");
  scene.env.sky = 0x101014;
  const meta: GameMeta = { ...defaultGameJson(name), microbit: true, coroutines: true };
  return [
    ["game.json", JSON.stringify(meta, null, 2) + "\n"],
    [`${SCENE_DIR}/main.json`, serializeScene(scene)],
    [`${SCRIPT_DIR}/main.py`, MICROBIT_STARTER],
  ];
}

export const SPRITE_DIR = "sprites";
export function toBase64(bytes: Uint8Array): string {
  let s = "";
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(s);
}
export function fromBase64(text: string): Uint8Array {
  const s = atob(text.replace(/\s+/g, ""));
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) out[i] = s.charCodeAt(i);
  return out;
}

/** Files of a project imported from Scratch: game.json ("scratch": true), an empty black scene, main.luau, the sprite sheet. */
export function newScratchFiles(name: string, main: string, sheet: Uint8Array): Array<[string, string]> {
  const scene = defaultScene("main");
  scene.env.sky = 0x000000;
  const meta: GameMeta = { ...defaultGameJson(name), scratch: true, sprites: "sprites.jsp" };
  return [
    ["game.json", JSON.stringify(meta, null, 2) + "\n"],
    [`${SCENE_DIR}/main.json`, serializeScene(scene)],
    [`${SCRIPT_DIR}/main.luau`, main],
    [`${SPRITE_DIR}/sprites.jsp.b64`, toBase64(sheet) + "\n"],
  ];
}

/** Files of a brand new game: game.json, a scene with a ground and a ball, and a starter script. */
export function newGameFiles(name: string): Array<[string, string]> {
  const scene = defaultScene("main");
  addObject(scene, "ground", plane(0x4f9d4a), 0x4f9d4a, { scale: [30, 1, 30], twoSided: true });
  addObject(scene, "ball", sphere(0xff7a2a), 0xff7a2a, { pos: [0, 0, 0] });
  addObject(scene, "crate", cube(0xb98b52), 0xb98b52, { pos: [2.5, 0, -1] });
  return [
    ["game.json", JSON.stringify(defaultGameJson(name), null, 2) + "\n"],
    [`${SCENE_DIR}/main.json`, serializeScene(scene)],
    [`${SCRIPT_DIR}/main.luau`, STARTER_SCRIPT],
  ];
}
