// Wavefront OBJ import: v and f lines only (polygons are fanned into triangles, negative indices work). Normals,
// texture coordinates, materials and groups are ignored. Anything over the limits is refused with a clear message.
import { LIMITS, SceneError, type MeshData } from "./model.ts";

export interface ObjResult {
  mesh: Omit<MeshData, "name">;
  triangles: number;
  vertices: number;
  /** what was dropped (degenerate faces, ignored lines) */
  notes: string[];
}

export const MAX_OBJ_BYTES = 8 * 1024 * 1024;

/**
 * @param maxTriangles refuse files with more triangles than this (the scene budget)
 * @param colour face colour (0xRRGGBB)
 */
export function parseObj(text: string, maxTriangles: number, colour = 0xb0b4bc): ObjResult {
  if (text.length > MAX_OBJ_BYTES) throw new SceneError("That OBJ file is too big (over 8 MB)");
  const pos: number[] = [];
  const faces: number[][] = [];
  let ignored = 0;
  let tris = 0;
  const lines = text.split(/\r?\n/);
  for (let ln = 0; ln < lines.length; ln++) {
    const line = lines[ln].trim();
    if (!line || line[0] === "#") continue;
    const parts = line.split(/\s+/);
    const tag = parts[0];
    if (tag === "v") {
      const x = Number(parts[1]), y = Number(parts[2]), z = Number(parts[3]);
      if (![x, y, z].every(Number.isFinite)) throw new SceneError(`Line ${ln + 1}: bad vertex`);
      pos.push(x, y, z);
    } else if (tag === "f") {
      if (parts.length < 4) throw new SceneError(`Line ${ln + 1}: a face needs at least 3 vertices`);
      const nv = pos.length / 3;
      const ids = parts.slice(1).map((p) => {
        const i = parseInt(p.split("/")[0], 10);
        if (!Number.isFinite(i) || i === 0) throw new SceneError(`Line ${ln + 1}: bad face index "${p}"`);
        const r = i > 0 ? i - 1 : nv + i;
        if (r < 0 || r >= nv) throw new SceneError(`Line ${ln + 1}: face uses vertex ${i}, which does not exist (yet)`);
        return r;
      });
      tris += ids.length - 2;
      if (tris > maxTriangles) throw new SceneError(`Too many triangles: over ${maxTriangles} (the limit). Simplify the model first.`);
      faces.push(ids);
    } else if (!["vt", "vn", "vp", "o", "g", "s", "usemtl", "mtllib", "l", "p"].includes(tag)) {
      ignored++;
    }
  }
  if (!faces.length) throw new SceneError("No faces found: is this an OBJ file?");
  // fan + compact the vertices that are used
  const remap = new Map<number, number>();
  const vertices: number[] = [];
  const triangles: number[] = [];
  let degenerate = 0;
  const use = (i: number) => {
    let m = remap.get(i);
    if (m === undefined) {
      m = vertices.length / 3;
      remap.set(i, m);
      vertices.push(pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]);
    }
    return m;
  };
  for (const f of faces) {
    for (let k = 1; k + 1 < f.length; k++) {
      const a = f[0], b = f[k], c = f[k + 1];
      if (a === b || b === c || a === c) {
        degenerate++;
        continue;
      }
      triangles.push(use(a), use(b), use(c));
    }
  }
  if (!triangles.length) throw new SceneError("The model has no usable triangles");
  const nv = vertices.length / 3;
  if (nv > LIMITS.meshVerts) throw new SceneError(`Too many vertices (${nv}; the format allows ${LIMITS.meshVerts})`);
  // stand the model on the ground, centred in x and z
  let minY = Infinity, minX = Infinity, maxX = -Infinity, minZ = Infinity, maxZ = -Infinity;
  for (let i = 0; i < vertices.length; i += 3) {
    minX = Math.min(minX, vertices[i]); maxX = Math.max(maxX, vertices[i]);
    minY = Math.min(minY, vertices[i + 1]);
    minZ = Math.min(minZ, vertices[i + 2]); maxZ = Math.max(maxZ, vertices[i + 2]);
  }
  const cx = (minX + maxX) / 2, cz = (minZ + maxZ) / 2;
  for (let i = 0; i < vertices.length; i += 3) {
    vertices[i] -= cx;
    vertices[i + 1] -= minY;
    vertices[i + 2] -= cz;
  }
  const notes: string[] = [];
  if (degenerate) notes.push(`${degenerate} degenerate triangle${degenerate === 1 ? "" : "s"} dropped`);
  if (ignored) notes.push(`${ignored} unsupported line${ignored === 1 ? "" : "s"} ignored`);
  const count = triangles.length / 3;
  return { mesh: { vertices, triangles, colors: new Array<number>(count).fill(colour & 0xffffff) }, triangles: count, vertices: nv, notes };
}
