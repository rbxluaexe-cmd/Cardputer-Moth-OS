// Scene model of the game editor: plain data, no three.js, no DOM (so node can test it).
//
// The editor JSON maps 1:1 onto the device's .j3d binary (firmware/components/jx_3d/include/jx_3d.h):
//   meshes[i]  -> MESH chunk i: vertices (f32 x,y,z) + triangles (u16 a,b,c, CCW = front) + colours (0xRRGGBB -> RGB565)
//   objects[i] -> OBJS entry: mesh index (looked up by name), pos, rot (degrees, order yaw Y * pitch X * roll Z), scale
//   env        -> ENVR chunk, camera -> CAMR chunk (yaw/pitch -> quaternion)
// Conventions are the device's: right-handed, +Y up, the camera looks along -Z, counter-clockwise = front face.

export type Vec3 = [number, number, number];

export interface MeshData {
  name: string;
  /** flat x,y,z */
  vertices: number[];
  /** flat a,b,c (vertex indices, counter-clockwise seen from outside) */
  triangles: number[];
  /** one 0xRRGGBB per triangle */
  colors: number[];
}

export interface SceneObject {
  name: string;
  /** name of a mesh in `meshes` */
  mesh: string;
  pos: Vec3;
  /** degrees: rx = pitch, ry = yaw, rz = roll */
  rot: Vec3;
  scale: Vec3;
  /** the colour last painted on the whole object (the faces in the mesh are what counts) */
  color: number;
  tags: string[];
  twoSided: boolean;
}

export interface Env {
  sky: number;
  ambient: number;
  lightColor: number;
  /** direction the light travels (world); 0,0,0 = no sun */
  light: Vec3;
  fogOn: boolean;
  fogNear: number;
  fogFar: number;
}

export interface StartCamera {
  pos: Vec3;
  /** degrees; 0 looks along -Z, positive turns left */
  yaw: number;
  pitch: number;
  fov: number;
  near: number;
  far: number;
}

export interface Scene {
  version: 1;
  name: string;
  env: Env;
  camera: StartCamera;
  meshes: MeshData[];
  objects: SceneObject[];
}

/** Limits of the device runtime (docs/dev/PHASE6_BRIEF.md). Send to device is blocked when a scene or the scripts exceed them. */
export const DEVICE_LIMITS = {
  /** triangles of all objects in a scene */
  sceneTris: 1600,
  /** triangles in view of the start camera (renderer max_tris) */
  visibleTris: 800,
  /** scene memory as jx_3d counts it */
  sceneBytes: 14 * 1024,
  objects: 64,
  tags: 32,
  /** total compiled bytecode of main + modules */
  scriptBytes: 24 * 1024,
  /** modules besides main.luac */
  modules: 8,
};

/** Hard limits of the .j3d format. */
export const LIMITS = { meshVerts: 65535, meshTris: 65535, objects: 4096, meshes: 1024, tags: 32, nameLen: 63 };

export class SceneError extends Error {}

export function hex(c: number): string {
  return "#" + (c & 0xffffff).toString(16).padStart(6, "0");
}
export function parseHex(s: string): number {
  const m = /^#?([0-9a-fA-F]{6})$/.exec(s.trim());
  if (!m) throw new SceneError("Colour must look like #RRGGBB");
  return parseInt(m[1], 16);
}
/** 0xRRGGBB -> RGB565 (what the device stores per face). */
export function rgb565(c: number): number {
  const r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
  return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

export function defaultScene(name = "main"): Scene {
  return {
    version: 1,
    name,
    env: { sky: 0x87b4e8, ambient: 0x505860, lightColor: 0xffffff, light: [-0.4, -1, -0.3], fogOn: true, fogNear: 30, fogFar: 70 },
    camera: { pos: [0, 3, 8], yaw: 0, pitch: -15, fov: 60, near: 0.2, far: 80 },
    meshes: [],
    objects: [],
  };
}

/** The first "base_2"-style name not used in `taken`. */
export function uniqueName(base: string, taken: Iterable<string>): string {
  const set = new Set(taken);
  if (!set.has(base)) return base;
  const stem = base.replace(/_\d+$/, "");
  for (let i = 2; ; i++) {
    const n = `${stem}_${i}`;
    if (!set.has(n)) return n;
  }
}

export function checkObjectName(name: string): string | null {
  if (!name) return "A name is needed";
  if (new TextEncoder().encode(name).length > LIMITS.nameLen) return `At most ${LIMITS.nameLen} bytes`;
  if (!/^[A-Za-z0-9_ .\-]+$/.test(name)) return "Use letters, digits, space, _ . -";
  return null;
}

export function meshOf(scene: Scene, obj: SceneObject): MeshData | undefined {
  return scene.meshes.find((m) => m.name === obj.mesh);
}

/** Adds an object that owns a fresh mesh (named like the object). Returns the object. */
export function addObject(scene: Scene, base: string, mesh: Omit<MeshData, "name">, color: number, extra: Partial<SceneObject> = {}): SceneObject {
  const name = uniqueName(base, scene.objects.map((o) => o.name));
  const meshName = uniqueName(name, scene.meshes.map((m) => m.name));
  scene.meshes.push({ name: meshName, ...mesh });
  const obj: SceneObject = { name, mesh: meshName, pos: [0, 0, 0], rot: [0, 0, 0], scale: [1, 1, 1], color, tags: [], twoSided: false, ...extra };
  scene.objects.push(obj);
  return obj;
}

export function removeObject(scene: Scene, name: string) {
  const o = scene.objects.find((x) => x.name === name);
  if (!o) return;
  scene.objects = scene.objects.filter((x) => x !== o);
  if (!scene.objects.some((x) => x.mesh === o.mesh)) scene.meshes = scene.meshes.filter((m) => m.name !== o.mesh);
}

/** Copy with its own mesh copy, shifted a little so it is visible. */
export function duplicateObject(scene: Scene, name: string): SceneObject | null {
  const o = scene.objects.find((x) => x.name === name);
  const m = o && meshOf(scene, o);
  if (!o || !m) return null;
  const c = addObject(scene, o.name, { vertices: [...m.vertices], triangles: [...m.triangles], colors: [...m.colors] }, o.color, {
    pos: [o.pos[0] + 1, o.pos[1], o.pos[2]], rot: [...o.rot], scale: [...o.scale], tags: [...o.tags], twoSided: o.twoSided,
  });
  return c;
}

export function renameObject(scene: Scene, from: string, to: string): string | null {
  const bad = checkObjectName(to);
  if (bad) return bad;
  const o = scene.objects.find((x) => x.name === from);
  if (!o) return "No such object";
  if (to !== from && scene.objects.some((x) => x.name === to)) return "Another object has that name";
  o.name = to;
  return null;
}

/** Paints every face of the object's mesh. */
export function paintObject(scene: Scene, obj: SceneObject, color: number) {
  const m = meshOf(scene, obj);
  if (m) m.colors = m.colors.map(() => color & 0xffffff);
  obj.color = color & 0xffffff;
}

export function paintFace(scene: Scene, obj: SceneObject, face: number, color: number): boolean {
  const m = meshOf(scene, obj);
  if (!m || face < 0 || face >= m.colors.length) return false;
  m.colors[face] = color & 0xffffff;
  return true;
}

// ---- counting ----

export function totalTriangles(scene: Scene): number {
  let n = 0;
  for (const o of scene.objects) n += (meshOf(scene, o)?.triangles.length ?? 0) / 3;
  return n;
}

export interface Stats {
  /** triangles of all objects (a shared mesh counts once per object that uses it) */
  triangles: number;
  /** vertices of the meshes that will be stored (identical meshes are stored once) */
  vertices: number;
  objects: number;
  /** meshes that will be stored */
  meshes: number;
  tags: number;
  /** triangles of objects that are (at least partly) inside the start camera's view: an upper bound */
  visible: number;
  /** scene memory on the device, computed like jx_3d's Scene::load (12 B/vertex, 8 B/triangle, 32 B/mesh, 52 B/object, strings, 2 B/tag, parts aligned to 8) */
  bytes: number;
}

/** Content key of a mesh after the colour conversion: what the exporter uses to share identical meshes. */
export function meshKey(m: MeshData): string {
  const f = new Float32Array(m.vertices);
  return `${Array.from(new Uint32Array(f.buffer)).join(",")}|${m.triangles.join(",")}|${m.colors.map(rgb565).join(",")}`;
}

/** Tags in order of first use (the order of the TAGS chunk). */
export function distinctTags(scene: Scene): string[] {
  const out: string[] = [];
  for (const o of scene.objects) for (const t of o.tags) if (!out.includes(t)) out.push(t);
  return out;
}

const align8 = (n: number) => (n + 7) & ~7;
/** Same formula as the Rust writer (j3d.rs scene_memory) and Scene::load. */
export function sceneMemory(meshes: number, verts: number, tris: number, objects: number, tags: number, pool: number): number {
  const oV = align8(meshes * 32);
  const oObj = align8(oV + verts * 12);
  const oTri = align8(oObj + objects * 52);
  const oTag = align8(oTri + tris * 8);
  const oStr = align8(oTag + tags * 2);
  return align8(oStr + pool + 1);
}

export function sceneStats(scene: Scene): Stats {
  const kept = new Map<string, MeshData>(); // content key -> first mesh
  const keyOfName = new Map<string, string>();
  for (const m of scene.meshes) {
    const k = meshKey(m);
    if (!kept.has(k)) kept.set(k, m);
    keyOfName.set(m.name, k);
  }
  let verts = 0, tris = 0;
  for (const m of kept.values()) {
    verts += m.vertices.length / 3;
    tris += m.triangles.length / 3;
  }
  let triInstances = 0, visible = 0;
  const cam = cameraFrustum(scene.camera);
  for (const o of scene.objects) {
    const m = meshOf(scene, o);
    const t = m ? m.triangles.length / 3 : 0;
    triInstances += t;
    if (m && sphereInFrustum(cam, objectSphere(m, o))) visible += t;
  }
  const tags = distinctTags(scene);
  const strings = new Set<string>();
  for (const m of kept.values()) strings.add(m.name);
  for (const o of scene.objects) strings.add(o.name);
  for (const t of tags) strings.add(t);
  let pool = 0;
  const enc = new TextEncoder();
  for (const st of strings) if (st) pool += enc.encode(st).length + 1;
  return {
    triangles: triInstances,
    vertices: verts,
    objects: scene.objects.length,
    meshes: kept.size,
    tags: tags.length,
    visible,
    bytes: sceneMemory(kept.size, verts, tris, scene.objects.length, tags.length, pool),
  };
}

/** Why this scene cannot be sent (empty = fits the device). */
export function sceneProblems(scene: Scene, st: Stats = sceneStats(scene)): string[] {
  const L = DEVICE_LIMITS, out: string[] = [];
  if (st.triangles > L.sceneTris) out.push(`${st.triangles} triangles in the scene, the device takes ${L.sceneTris}`);
  if (st.visible > L.visibleTris) out.push(`${st.visible} triangles in view of the start camera, the device draws ${L.visibleTris}`);
  if (st.bytes > L.sceneBytes) out.push(`${(st.bytes / 1024).toFixed(1)} KB scene memory, the device has ${L.sceneBytes / 1024} KB`);
  if (st.objects > L.objects) out.push(`${st.objects} objects, the device takes ${L.objects}`);
  if (st.tags > L.tags) out.push(`${st.tags} different tags, the device takes ${L.tags}`);
  const c = scene.camera;
  if (!(c.fov >= 10 && c.fov <= 160)) out.push("Start camera: field of view must be 10 to 160 degrees");
  if (!(c.near > 0 && c.far > c.near && c.far / c.near <= 100000)) out.push("Start camera: far must be larger than near, near above 0");
  return out;
}

export type BudgetState = "ok" | "warn" | "over";
export function budgetState(value: number, limit: number): BudgetState {
  if (value > limit) return "over";
  return value > limit * 0.85 ? "warn" : "ok";
}

// ---- geometry helpers (frustum test for the "visible" counter) ----

const rad = (d: number) => (d * Math.PI) / 180;

/** Rotation matrix (row-major 3x3) for yaw Y * pitch X * roll Z, angles in degrees: rot = [pitch, yaw, roll]. */
export function rotationMatrix(rot: Vec3): number[] {
  const [px, py, pz] = rot.map(rad);
  const cx = Math.cos(px), sx = Math.sin(px), cy = Math.cos(py), sy = Math.sin(py), cz = Math.cos(pz), sz = Math.sin(pz);
  // R = Ry * Rx * Rz
  const ry = [cy, 0, sy, 0, 1, 0, -sy, 0, cy];
  const rx = [1, 0, 0, 0, cx, -sx, 0, sx, cx];
  const rz = [cz, -sz, 0, sz, cz, 0, 0, 0, 1];
  return mul3(mul3(ry, rx), rz);
}
function mul3(a: number[], b: number[]): number[] {
  const o = new Array<number>(9).fill(0);
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) for (let k = 0; k < 3; k++) o[r * 3 + c] += a[r * 3 + k] * b[k * 3 + c];
  return o;
}
export function applyRot(m: number[], v: Vec3): Vec3 {
  return [m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]];
}

export interface Sphere {
  c: Vec3;
  r: number;
}

/** World bounding sphere of an object (centre of the mesh bounds, radius to the farthest vertex, scaled). */
export function objectSphere(mesh: MeshData, o: SceneObject): Sphere {
  const v = mesh.vertices;
  if (v.length < 3) return { c: [...o.pos], r: 0 };
  const lo: Vec3 = [Infinity, Infinity, Infinity], hi: Vec3 = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < v.length; i += 3) for (let k = 0; k < 3; k++) {
    lo[k] = Math.min(lo[k], v[i + k]);
    hi[k] = Math.max(hi[k], v[i + k]);
  }
  const mid: Vec3 = [(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2];
  let r2 = 0;
  for (let i = 0; i < v.length; i += 3) {
    const d = [(v[i] - mid[0]) * o.scale[0], (v[i + 1] - mid[1]) * o.scale[1], (v[i + 2] - mid[2]) * o.scale[2]];
    r2 = Math.max(r2, d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  }
  const m = rotationMatrix(o.rot);
  const off = applyRot(m, [mid[0] * o.scale[0], mid[1] * o.scale[1], mid[2] * o.scale[2]]);
  return { c: [o.pos[0] + off[0], o.pos[1] + off[1], o.pos[2] + off[2]], r: Math.sqrt(r2) };
}

export interface Frustum {
  pos: Vec3;
  /** unit camera axes in world space */
  fwd: Vec3;
  right: Vec3;
  up: Vec3;
  tanY: number;
  tanX: number;
  near: number;
  far: number;
}

/** The start camera's frustum for the 240x135 screen. */
export function cameraFrustum(c: StartCamera, aspect = 240 / 135): Frustum {
  const m = rotationMatrix([c.pitch, c.yaw, 0]);
  const tanY = Math.tan(rad(c.fov) / 2);
  return { pos: c.pos, right: applyRot(m, [1, 0, 0]), up: applyRot(m, [0, 1, 0]), fwd: applyRot(m, [0, 0, -1]), tanY, tanX: tanY * aspect, near: c.near, far: c.far };
}

const dot = (a: Vec3, b: Vec3) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];

export function sphereInFrustum(f: Frustum, s: Sphere): boolean {
  const d: Vec3 = [s.c[0] - f.pos[0], s.c[1] - f.pos[1], s.c[2] - f.pos[2]];
  const z = dot(d, f.fwd);
  if (z + s.r < f.near || z - s.r > f.far) return false;
  const x = dot(d, f.right), y = dot(d, f.up);
  // side planes: |x| <= z*tanX (distance to the plane = (|x| - z*tan) / sqrt(1+tan^2))
  if (Math.abs(x) - z * f.tanX > s.r * Math.sqrt(1 + f.tanX * f.tanX)) return false;
  if (Math.abs(y) - z * f.tanY > s.r * Math.sqrt(1 + f.tanY * f.tanY)) return false;
  return true;
}
