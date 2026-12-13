// Primitive mesh generators. Every mesh has its origin at the bottom centre (y >= 0) and counter-clockwise faces
// seen from outside. Convex solids are oriented automatically (flip any triangle whose normal points to the centre).
import type { MeshData } from "./model.ts";

export type Primitive = "cube" | "plane" | "ramp" | "pyramid" | "cylinder" | "sphere" | "terrain";
export const PRIMITIVES: Array<{ id: Primitive; label: string }> = [
  { id: "cube", label: "Cube" },
  { id: "plane", label: "Plane" },
  { id: "ramp", label: "Ramp" },
  { id: "pyramid", label: "Pyramid" },
  { id: "cylinder", label: "Cylinder" },
  { id: "sphere", label: "Sphere" },
  { id: "terrain", label: "Terrain" },
];

type Body = Omit<MeshData, "name">;

class Builder {
  vertices: number[] = [];
  triangles: number[] = [];
  v(x: number, y: number, z: number): number {
    this.vertices.push(x, y, z);
    return this.vertices.length / 3 - 1;
  }
  tri(a: number, b: number, c: number) {
    this.triangles.push(a, b, c);
  }
  /** Adds a triangle, flipped if needed so that its normal points away from `inside`. */
  out(a: number, b: number, c: number, inside: [number, number, number]) {
    const p = this.vertices;
    const ax = p[a * 3], ay = p[a * 3 + 1], az = p[a * 3 + 2];
    const ux = p[b * 3] - ax, uy = p[b * 3 + 1] - ay, uz = p[b * 3 + 2] - az;
    const vx = p[c * 3] - ax, vy = p[c * 3 + 1] - ay, vz = p[c * 3 + 2] - az;
    const nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    const toward = (ax - inside[0]) * nx + (ay - inside[1]) * ny + (az - inside[2]) * nz;
    if (toward >= 0) this.tri(a, b, c);
    else this.tri(a, c, b);
  }
  done(color: number): Body {
    return { vertices: this.vertices, triangles: this.triangles, colors: new Array<number>(this.triangles.length / 3).fill(color & 0xffffff) };
  }
}

export function cube(color: number): Body {
  const b = new Builder();
  const i: number[] = [];
  for (const y of [0, 1]) for (const z of [-0.5, 0.5]) for (const x of [-0.5, 0.5]) i.push(b.v(x, y, z));
  // index = y*4 + z*2 + x
  const quad = (a: number, c: number, d: number, e: number) => {
    b.out(i[a], i[c], i[d], [0, 0.5, 0]);
    b.out(i[a], i[d], i[e], [0, 0.5, 0]);
  };
  quad(0, 1, 3, 2); // bottom
  quad(4, 5, 7, 6); // top
  quad(0, 1, 5, 4); // z = -0.5
  quad(2, 3, 7, 6); // z = +0.5
  quad(0, 2, 6, 4); // x = -0.5
  quad(1, 3, 7, 5); // x = +0.5
  return b.done(color);
}

/** 1 x 1 on the ground, facing up (a two-sided object by default in the editor). */
export function plane(color: number): Body {
  const b = new Builder();
  const a = b.v(-0.5, 0, -0.5), c = b.v(0.5, 0, -0.5), d = b.v(0.5, 0, 0.5), e = b.v(-0.5, 0, 0.5);
  b.tri(a, e, d); // +Y normal (counter-clockwise seen from above)
  b.tri(a, d, c);
  return b.done(color);
}

/** A wedge 1 wide, 1 deep and 1 high: it climbs towards -Z. */
export function ramp(color: number): Body {
  const b = new Builder();
  const p = [b.v(-0.5, 0, -0.5), b.v(0.5, 0, -0.5), b.v(0.5, 0, 0.5), b.v(-0.5, 0, 0.5), b.v(-0.5, 1, -0.5), b.v(0.5, 1, -0.5)];
  const c: [number, number, number] = [0, 0.4, 0];
  b.out(p[0], p[1], p[2], c); b.out(p[0], p[2], p[3], c); // bottom
  b.out(p[0], p[1], p[5], c); b.out(p[0], p[5], p[4], c); // back
  b.out(p[3], p[2], p[5], c); b.out(p[3], p[5], p[4], c); // slope
  b.out(p[0], p[3], p[4], c); // left side
  b.out(p[1], p[2], p[5], c); // right side
  return b.done(color);
}

export function pyramid(color: number): Body {
  const b = new Builder();
  const p = [b.v(-0.5, 0, -0.5), b.v(0.5, 0, -0.5), b.v(0.5, 0, 0.5), b.v(-0.5, 0, 0.5)];
  const top = b.v(0, 1, 0);
  const c: [number, number, number] = [0, 0.25, 0];
  b.out(p[0], p[1], p[2], c); b.out(p[0], p[2], p[3], c);
  for (let k = 0; k < 4; k++) b.out(p[k], p[(k + 1) % 4], top, c);
  return b.done(color);
}

export function cylinder(color: number, segments = 8): Body {
  const n = Math.max(3, Math.min(32, Math.floor(segments)));
  const b = new Builder();
  const lo: number[] = [], hi: number[] = [];
  for (let k = 0; k < n; k++) {
    const a = (k / n) * Math.PI * 2;
    lo.push(b.v(Math.cos(a) * 0.5, 0, Math.sin(a) * 0.5));
    hi.push(b.v(Math.cos(a) * 0.5, 1, Math.sin(a) * 0.5));
  }
  const cl = b.v(0, 0, 0), ch = b.v(0, 1, 0);
  const c: [number, number, number] = [0, 0.5, 0];
  for (let k = 0; k < n; k++) {
    const j = (k + 1) % n;
    b.out(lo[k], lo[j], hi[j], c);
    b.out(lo[k], hi[j], hi[k], c);
    b.out(cl, lo[j], lo[k], c);
    b.out(ch, hi[k], hi[j], c);
  }
  return b.done(color);
}

/** UV sphere of diameter 1 standing on the ground: triangles = segments * (2*rings - 2). */
export function sphere(color: number, segments = 8, rings = 6): Body {
  const s = Math.max(3, Math.min(32, Math.floor(segments)));
  const r = Math.max(2, Math.min(24, Math.floor(rings)));
  const b = new Builder();
  const south = b.v(0, 0, 0);
  const mid: number[][] = [];
  for (let i = 1; i < r; i++) {
    const phi = (i / r) * Math.PI; // 0 = south pole
    const ring: number[] = [];
    for (let k = 0; k < s; k++) {
      const a = (k / s) * Math.PI * 2;
      const rr = Math.sin(phi) * 0.5;
      ring.push(b.v(Math.cos(a) * rr, 0.5 - Math.cos(phi) * 0.5, Math.sin(a) * rr));
    }
    mid.push(ring);
  }
  const north = b.v(0, 1, 0);
  const c: [number, number, number] = [0, 0.5, 0];
  for (let k = 0; k < s; k++) {
    const j = (k + 1) % s;
    b.out(south, mid[0][j], mid[0][k], c);
    b.out(north, mid[r - 2][k], mid[r - 2][j], c);
    for (let i = 0; i < r - 2; i++) {
      b.out(mid[i][k], mid[i][j], mid[i + 1][j], c);
      b.out(mid[i][k], mid[i + 1][j], mid[i + 1][k], c);
    }
  }
  return b.done(color);
}

/** Deterministic PRNG (mulberry32). */
export function rng(seed: number): () => number {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function lerpColor(a: number, b: number, t: number): number {
  const ch = (s: number) => Math.round(((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t);
  return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

/**
 * A grid of n x n cells (2n^2 triangles) spanning `size` units, heights from smoothed seeded noise (0..height).
 * Faces are coloured by height: grass, earth, rock. `color` tints nothing (kept for a uniform signature).
 */
export function terrain(seed: number, n = 8, size = 16, height = 2): Body {
  const cells = Math.max(1, Math.min(60, Math.floor(n)));
  const rnd = rng(seed);
  const g = cells + 1;
  let h = Array.from({ length: g * g }, () => rnd());
  // one blur pass so it does not look like static
  const sm = h.slice();
  for (let z = 0; z < g; z++) for (let x = 0; x < g; x++) {
    let s = 0, c = 0;
    for (let dz = -1; dz <= 1; dz++) for (let dx = -1; dx <= 1; dx++) {
      const xx = x + dx, zz = z + dz;
      if (xx >= 0 && xx < g && zz >= 0 && zz < g) { s += h[zz * g + xx]; c++; }
    }
    sm[z * g + x] = s / c;
  }
  h = sm;
  const lo = Math.min(...h), hi = Math.max(...h);
  const b = new Builder();
  const step = size / cells;
  const idx: number[] = [];
  const hy: number[] = [];
  for (let z = 0; z < g; z++) for (let x = 0; x < g; x++) {
    const y = hi > lo ? ((h[z * g + x] - lo) / (hi - lo)) * height : 0;
    hy.push(y);
    idx.push(b.v(-size / 2 + x * step, y, -size / 2 + z * step));
  }
  const colors: number[] = [];
  const shade = (y: number) => {
    const t = height > 0 ? y / height : 0;
    return t < 0.5 ? lerpColor(0x4f9d4a, 0x8a7a4a, t * 2) : lerpColor(0x8a7a4a, 0xc8c8c8, (t - 0.5) * 2);
  };
  for (let z = 0; z < cells; z++) for (let x = 0; x < cells; x++) {
    const a = z * g + x, c = a + 1, d = a + g + 1, e = a + g;
    b.tri(idx[a], idx[e], idx[d]);
    colors.push(shade((hy[a] + hy[e] + hy[d]) / 3));
    b.tri(idx[a], idx[d], idx[c]);
    colors.push(shade((hy[a] + hy[d] + hy[c]) / 3));
  }
  return { vertices: b.vertices, triangles: b.triangles, colors };
}

export interface PrimitiveOpts {
  color: number;
  segments?: number;
  rings?: number;
  seed?: number;
  cells?: number;
  size?: number;
  height?: number;
}

export function makePrimitive(kind: Primitive, o: PrimitiveOpts): Body {
  switch (kind) {
    case "cube": return cube(o.color);
    case "plane": return plane(o.color);
    case "ramp": return ramp(o.color);
    case "pyramid": return pyramid(o.color);
    case "cylinder": return cylinder(o.color, o.segments ?? 8);
    case "sphere": return sphere(o.color, o.segments ?? 8, o.rings ?? 6);
    case "terrain": return terrain(o.seed ?? 1, o.cells ?? 8, o.size ?? 16, o.height ?? 2);
  }
}
