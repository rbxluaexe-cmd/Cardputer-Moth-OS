#!/usr/bin/env node
// JANUS asset generator.  Usage:  node tools/assets/gen.js
// Rasterises OFL fonts (opentype.js outlines, own exact-coverage AA rasteriser, non-zero winding) into
// 4 bpp bitmap fonts and writes C++ sources + header into firmware/components/jx_assets/.
// Output is fully deterministic.
'use strict';
const fs = require('fs');
const path = require('path');
const opentype = require('opentype.js');

const FONT_DIR = path.join(__dirname, 'fonts');
const OUT_DIR = path.join(__dirname, '..', '..', 'firmware', 'components', 'jx_assets');
const SRC_DIR = path.join(OUT_DIR, 'src');
const INC_DIR = path.join(OUT_DIR, 'include');

const ATK_R = 'AtkinsonHyperlegible-Regular.ttf';
const ATK_B = 'AtkinsonHyperlegible-Bold.ttf';
const CHK_M = 'ChakraPetch-Medium.ttf';
const CHK_B = 'ChakraPetch-Bold.ttf';
const MONO = 'SpaceMono-Regular.ttf';

// set: 'text' | 'clock'.  gamma < 1 lifts mid coverage a little (small text looks too thin otherwise).
const FONTS = [
  { name: 'school_12', file: ATK_R, px: 12, set: 'text', gamma: 0.85 },
  { name: 'school_15', file: ATK_R, px: 15, set: 'text', gamma: 0.9 },
  { name: 'school_b15', file: ATK_B, px: 15, set: 'text', gamma: 0.95 },
  { name: 'school_b20', file: ATK_B, px: 20, set: 'text', gamma: 1.0 },
  { name: 'school_clock', file: ATK_B, px: 44, set: 'clock', gamma: 1.0 },
  { name: 'studio_12', file: CHK_M, px: 12, set: 'text', gamma: 0.85 },
  { name: 'studio_b16', file: CHK_B, px: 16, set: 'text', gamma: 0.95 },
  { name: 'studio_b22', file: CHK_B, px: 22, set: 'text', gamma: 1.0 },
  { name: 'studio_clock', file: CHK_B, px: 46, set: 'clock', gamma: 1.0 },
  { name: 'mono_11', file: MONO, px: 11, set: 'text', gamma: 0.85 },
  { name: 'status_10', file: CHK_B, px: 10, set: 'text', gamma: 0.85 },
];

function textCodepoints() {
  const cps = [];
  for (let c = 0x20; c <= 0x7e; c++) cps.push(c);
  for (let c = 0xa0; c <= 0xff; c++) cps.push(c);
  // degree and multiply are in Latin-1 already; extras:
  for (const c of [0x2022, 0x2026, 0x2190, 0x2191, 0x2192, 0x2193, 0x2713]) cps.push(c);
  return cps;
}
const CLOCK_CPS = [...'0123456789: '].map((ch) => ch.codePointAt(0));

// ------------------------------------------------------------------------------------------
// Outline flattening and rasterisation
// ------------------------------------------------------------------------------------------
function flatten(commands, dx) {
  const edges = [];
  let cx = 0, cy = 0, sx = 0, sy = 0;
  const line = (x0, y0, x1, y1) => {
    if (y0 !== y1) edges.push([x0, y0, x1, y1]);
  };
  for (const c of commands) {
    switch (c.type) {
      case 'M':
        if (cx !== sx || cy !== sy) line(cx, cy, sx, sy);
        cx = sx = c.x + dx;
        cy = sy = c.y;
        break;
      case 'L':
        line(cx, cy, c.x + dx, c.y);
        cx = c.x + dx;
        cy = c.y;
        break;
      case 'Q': {
        const x1 = c.x1 + dx, x = c.x + dx;
        const len = Math.hypot(x1 - cx, c.y1 - cy) + Math.hypot(x - x1, c.y - c.y1);
        const n = Math.min(32, Math.max(4, Math.ceil(len * 1.5)));
        let px = cx, py = cy;
        for (let i = 1; i <= n; i++) {
          const t = i / n, u = 1 - t;
          const qx = u * u * cx + 2 * u * t * x1 + t * t * x;
          const qy = u * u * cy + 2 * u * t * c.y1 + t * t * c.y;
          line(px, py, qx, qy);
          px = qx;
          py = qy;
        }
        cx = x;
        cy = c.y;
        break;
      }
      case 'C': {
        const x1 = c.x1 + dx, x2 = c.x2 + dx, x = c.x + dx;
        const len = Math.hypot(x1 - cx, c.y1 - cy) + Math.hypot(x2 - x1, c.y2 - c.y1) + Math.hypot(x - x2, c.y - c.y2);
        const n = Math.min(40, Math.max(6, Math.ceil(len * 1.5)));
        let px = cx, py = cy;
        for (let i = 1; i <= n; i++) {
          const t = i / n, u = 1 - t;
          const b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
          const qx = b0 * cx + b1 * x1 + b2 * x2 + b3 * x;
          const qy = b0 * cy + b1 * c.y1 + b2 * c.y2 + b3 * c.y;
          line(px, py, qx, qy);
          px = qx;
          py = qy;
        }
        cx = x;
        cy = c.y;
        break;
      }
      case 'Z':
        if (cx !== sx || cy !== sy) line(cx, cy, sx, sy);
        cx = sx;
        cy = sy;
        break;
    }
  }
  if (cx !== sx || cy !== sy) line(cx, cy, sx, sy);
  return edges;
}

// ------------------------------------------------------------------------------------------
// Synthetic symbols for fonts that lack them (arrows, check mark), drawn to match the cap height.
// ------------------------------------------------------------------------------------------
const SYNTH = new Set([0x2190, 0x2191, 0x2192, 0x2193, 0x2713]);

const SUB = 16; // vertical sub-scanlines per pixel; horizontal coverage is exact

function polyEdges(pts) {
  let area = 0;
  for (let i = 0; i < pts.length; i++) {
    const a = pts[i], b = pts[(i + 1) % pts.length];
    area += a[0] * b[1] - b[0] * a[1];
  }
  const p = area < 0 ? pts.slice().reverse() : pts;
  const e = [];
  for (let i = 0; i < p.length; i++) {
    const a = p[i], b = p[(i + 1) % p.length];
    if (a[1] !== b[1]) e.push([a[0], a[1], b[0], b[1]]);
  }
  return e;
}
function segQuad(x0, y0, x1, y1, w) {
  const dx = x1 - x0, dy = y1 - y0, l = Math.hypot(dx, dy);
  const ux = dx / l, uy = dy / l, nx = -uy * w / 2, ny = ux * w / 2;
  const ex = ux * w / 2, ey = uy * w / 2; // extend so joints overlap
  return [[x0 - ex + nx, y0 - ey + ny], [x1 + ex + nx, y1 + ey + ny], [x1 + ex - nx, y1 + ey - ny], [x0 - ex - nx, y0 - ey - ny]];
}
function synthGlyph(cp, capPx) {
  const sw = Math.max(1, capPx * 0.14);
  const L = Math.round(capPx * 0.95), hl = capPx * 0.42, hw = capPx * 0.3;
  const adv = L + 2;
  const cy = -capPx / 2, x0 = 1, x1 = 1 + L;
  let edges = [];
  const arrowH = (dir) => { // dir +1 right, -1 left
    const tip = dir > 0 ? x1 : x0, tail = dir > 0 ? x0 : x1, hb = tip - dir * hl;
    edges.push(...polyEdges([[tail, cy - sw / 2], [hb + dir * 0.5 * hl * 0.4, cy - sw / 2], [hb + dir * 0.5 * hl * 0.4, cy + sw / 2], [tail, cy + sw / 2]]));
    edges.push(...polyEdges([[tip, cy], [hb, cy - hw], [hb, cy + hw]]));
  };
  const arrowV = (dir) => { // dir -1 up, +1 down; vertical extent centred on cy, width L
    const mx = adv / 2, top = cy - L / 2, bot = cy + L / 2;
    const tip = dir < 0 ? top : bot, tail = dir < 0 ? bot : top, hb = tip - dir * hl;
    edges.push(...polyEdges([[mx - sw / 2, tail], [mx - sw / 2, hb - dir * 0.5 * hl * 0.4], [mx + sw / 2, hb - dir * 0.5 * hl * 0.4], [mx + sw / 2, tail]]));
    edges.push(...polyEdges([[mx, tip], [mx - hw, hb], [mx + hw, hb]]));
  };
  if (cp === 0x2192) arrowH(1);
  else if (cp === 0x2190) arrowH(-1);
  else if (cp === 0x2191) arrowV(-1);
  else if (cp === 0x2193) arrowV(1);
  else if (cp === 0x2713) {
    const s = capPx;
    const p = [[0.08 * s, -0.45 * s], [0.36 * s, -0.12 * s], [0.9 * s, -0.95 * s]];
    edges.push(...polyEdges(segQuad(p[0][0] + 1, p[0][1], p[1][0] + 1, p[1][1], sw * 1.15)));
    edges.push(...polyEdges(segQuad(p[1][0] + 1, p[1][1], p[2][0] + 1, p[2][1], sw * 1.15)));
    return { edges, adv: Math.round(0.9 * s) + 3 };
  }
  return { edges, adv };
}



// Returns Float64Array(w*h) coverage 0..1 for the pixel grid whose top-left is (bx0, by0).
function rasterise(edges, bx0, by0, w, h) {
  const cov = new Float64Array(w * h);
  const acc = new Float64Array(w);
  const xs = [];
  const ds = [];
  for (let y = 0; y < h; y++) {
    acc.fill(0);
    for (let k = 0; k < SUB; k++) {
      const ys = by0 + y + (k + 0.5) / SUB;
      xs.length = 0;
      ds.length = 0;
      for (const e of edges) {
        const [x0, y0, x1, y1] = e;
        if ((y0 <= ys && y1 > ys) || (y1 <= ys && y0 > ys)) {
          const x = x0 + ((ys - y0) * (x1 - x0)) / (y1 - y0);
          const d = y1 > y0 ? 1 : -1;
          let p = xs.length;
          xs.push(x);
          ds.push(d);
          while (p > 0 && xs[p - 1] > x) {
            xs[p] = xs[p - 1];
            ds[p] = ds[p - 1];
            p--;
          }
          xs[p] = x;
          ds[p] = d;
        }
      }
      let wnd = 0;
      for (let j = 0; j + 1 < xs.length; j++) {
        wnd += ds[j];
        if (wnd === 0) continue;
        let xa = xs[j] - bx0, xb = xs[j + 1] - bx0;
        if (xa < 0) xa = 0;
        if (xb > w) xb = w;
        if (xb <= xa) continue;
        const ia = Math.floor(xa), ib = Math.floor(xb);
        if (ia === ib) {
          acc[ia] += xb - xa;
        } else {
          acc[ia] += ia + 1 - xa;
          for (let i = ia + 1; i < ib; i++) acc[i] += 1;
          if (ib < w) acc[ib] += xb - ib;
        }
      }
    }
    for (let x = 0; x < w; x++) cov[y * w + x] = Math.min(1, acc[x] / SUB);
  }
  return cov;
}

// ------------------------------------------------------------------------------------------
// Font build
// ------------------------------------------------------------------------------------------
const fontCache = new Map();
function loadFont(file) {
  if (!fontCache.has(file)) {
    const buf = fs.readFileSync(path.join(FONT_DIR, file));
    const ab = buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength);
    fontCache.set(file, opentype.parse(ab));
  }
  return fontCache.get(file);
}

function capHeightUnits(font) {
  const os2 = font.tables.os2;
  if (os2 && os2.sCapHeight) return os2.sCapHeight;
  const g = font.charToGlyph('H');
  return g.getBoundingBox().y2;
}

function buildFont(spec) {
  const font = loadFont(spec.file);
  const upm = font.unitsPerEm;
  // Scale so that the cap height lands on a whole number of pixels (crisp flat tops and baselines).
  const nominal = spec.px / upm;
  const capPx = capHeightUnits(font) * nominal;
  const capSnap = Math.max(1, Math.round(capPx));
  const scale = nominal * (capSnap / capPx);
  const fontPx = upm * scale; // effective em size in px

  const have = (cp) => font.charToGlyphIndex(String.fromCodePoint(cp)) > 0 || cp === 0x20;
  const wanted = spec.set === 'clock' ? CLOCK_CPS : textCodepoints();
  const cps = wanted.filter((cp) => have(cp) || (spec.set === 'text' && SYNTH.has(cp)));
  const missing = wanted.filter((cp) => !cps.includes(cp));
  const synthesised = cps.filter((cp) => !have(cp));

  const glyphs = [];
  let bitmap = [];
  let maxTop = 0, maxBottom = 0;
  for (const cp of cps) {
    let edges, adv;
    if (!have(cp)) {
      const sg = synthGlyph(cp, capSnap);
      edges = sg.edges;
      adv = sg.adv;
    } else {
      const g = font.charToGlyph(String.fromCodePoint(cp));
      const realAdv = g.advanceWidth * scale;
      adv = Math.max(0, Math.round(realAdv));
      const dx = (adv - realAdv) / 2; // spread the advance rounding over both sides
      edges = flatten(g.getPath(0, 0, fontPx).commands, dx);
    }
    let gl = { cp, bitmap: bitmap.length, w: 0, h: 0, ox: 0, oy: 0, advance: Math.min(255, adv) };
    if (edges.length) {
      let minx = Infinity, maxx = -Infinity, miny = Infinity, maxy = -Infinity;
      for (const e of edges) {
        minx = Math.min(minx, e[0], e[2]);
        maxx = Math.max(maxx, e[0], e[2]);
        miny = Math.min(miny, e[1], e[3]);
        maxy = Math.max(maxy, e[1], e[3]);
      }
      const bx0 = Math.floor(minx), by0 = Math.floor(miny);
      const w = Math.ceil(maxx) - bx0, h = Math.ceil(maxy) - by0;
      const cov = rasterise(edges, bx0, by0, w, h);
      const q = new Uint8Array(w * h);
      for (let i = 0; i < q.length; i++) {
        const c = Math.pow(cov[i], spec.gamma);
        q[i] = Math.min(15, Math.round(c * 15));
      }
      // trim empty borders
      let tx0 = w, tx1 = -1, ty0 = h, ty1 = -1;
      for (let y = 0; y < h; y++)
        for (let x = 0; x < w; x++)
          if (q[y * w + x]) {
            tx0 = Math.min(tx0, x);
            tx1 = Math.max(tx1, x);
            ty0 = Math.min(ty0, y);
            ty1 = Math.max(ty1, y);
          }
      if (tx1 >= tx0) {
        const gw = tx1 - tx0 + 1, gh = ty1 - ty0 + 1;
        const stride = (gw + 1) >> 1;
        for (let y = 0; y < gh; y++) {
          for (let b = 0; b < stride; b++) {
            const xa = tx0 + b * 2, xb = xa + 1;
            const hi = q[(ty0 + y) * w + xa];
            const lo = xb <= tx1 ? q[(ty0 + y) * w + xb] : 0;
            bitmap.push((hi << 4) | lo);
          }
        }
        gl.w = gw;
        gl.h = gh;
        gl.ox = bx0 + tx0;
        gl.oy = by0 + ty0;
        if (gl.ox < -128 || gl.ox > 127 || gl.oy < -128 || gl.oy > 127) throw new Error('offset overflow ' + spec.name);
        if (gw > 255 || gh > 255) throw new Error('glyph too large ' + spec.name);
        maxTop = Math.max(maxTop, -gl.oy);
        maxBottom = Math.max(maxBottom, gl.oy + gh);
      }
    }
    glyphs.push(gl);
  }

  let ascent, lineHeight;
  if (spec.set === 'clock') {
    // tight box around the digits
    ascent = maxTop;
    lineHeight = maxTop + Math.max(0, maxBottom);
  } else {
    const asc = Math.round((font.ascender * scale));
    const desc = Math.round(-font.descender * scale);
    // include accented capitals so nothing is clipped by the line box
    ascent = Math.max(asc, Math.min(maxTop, asc + 2));
    lineHeight = ascent + desc;
    const minLh = Math.round(fontPx * 1.22);
    if (lineHeight < minLh) lineHeight = minLh;
  }

  // ranges
  const ranges = [];
  glyphs.forEach((g, i) => {
    const last = ranges[ranges.length - 1];
    if (last && last.first + last.count === g.cp) last.count++;
    else ranges.push({ first: g.cp, count: 1, index: i });
  });

  return { spec, scale, fontPx, capSnap, ascent, lineHeight, glyphs, ranges, bitmap: Uint8Array.from(bitmap), missing, synthesised, maxTop, maxBottom };
}

// ------------------------------------------------------------------------------------------
// Emit C++
// ------------------------------------------------------------------------------------------
function hexLines(bytes, perLine) {
  const lines = [];
  for (let i = 0; i < bytes.length; i += perLine) {
    lines.push('    ' + Array.from(bytes.subarray(i, i + perLine)).map((b) => '0x' + b.toString(16).padStart(2, '0')).join(',') + ',');
  }
  return lines.join('\n');
}

function emitFont(f) {
  const n = f.spec.name;
  let s = `// GENERATED by tools/assets/gen.js - do not edit.\n`;
  s += `// ${n}: ${f.spec.file} @ ${f.spec.px}px (effective em ${f.fontPx.toFixed(2)}px, cap height ${f.capSnap}px)\n`;
  s += `#include "jx_assets.h"\n\nnamespace jx {\nnamespace fonts {\nnamespace {\n\n`;
  s += `const uint8_t kBitmap[${Math.max(1, f.bitmap.length)}] = {\n${f.bitmap.length ? hexLines(f.bitmap, 24) : '    0,'}\n};\n\n`;
  s += `const Glyph kGlyphs[${f.glyphs.length}] = {\n`;
  for (const g of f.glyphs) s += `    {${g.bitmap}u, ${g.w}, ${g.h}, ${g.ox}, ${g.oy}, ${g.advance}},  // U+${g.cp.toString(16).toUpperCase().padStart(4, '0')}\n`;
  s += `};\n\nconst GlyphRange kRanges[${f.ranges.length}] = {\n`;
  for (const r of f.ranges) s += `    {0x${r.first.toString(16).toUpperCase()}u, ${r.count}, ${r.index}},\n`;
  s += `};\n\n}  // namespace\n\n`;
  s += `extern const Font ${n} = {"${n}", ${f.spec.px}, ${f.ascent}, ${f.lineHeight}, kRanges, ${f.ranges.length}, kGlyphs, kBitmap};\n\n}  // namespace fonts\n}  // namespace jx\n`;
  return s;
}

function emitHeader(fonts) {
  let s = `// GENERATED by tools/assets/gen.js - do not edit.\n`;
  s += `// Bitmap fonts (4 bpp AA, OFL-licensed sources: Atkinson Hyperlegible, Chakra Petch, Space Mono).\n`;
  s += `#pragma once\n#include "jx_gfx.h"\n\nnamespace jx {\nnamespace fonts {\n\n`;
  for (const f of fonts) s += `// ${f.spec.file} ${f.spec.px}px  ascent ${f.ascent}  line ${f.lineHeight}${f.spec.set === 'clock' ? '  (digits : space only)' : ''}\nextern const Font ${f.spec.name};\n`;
  s += `\n}  // namespace fonts\n}  // namespace jx\n`;
  return s;
}

function main() {
  fs.mkdirSync(SRC_DIR, { recursive: true });
  fs.mkdirSync(INC_DIR, { recursive: true });
  const built = FONTS.map(buildFont);
  let total = 0;
  for (const f of built) {
    fs.writeFileSync(path.join(SRC_DIR, `font_${f.spec.name}.cpp`), emitFont(f));
    const flash = f.bitmap.length + f.glyphs.length * 12 + f.ranges.length * 8;
    total += flash;
    console.log(
      `${f.spec.name.padEnd(13)} ${f.spec.file.padEnd(34)} ${String(f.spec.px).padStart(2)}px  em=${f.fontPx.toFixed(2)} cap=${f.capSnap}  ascent=${f.ascent} line=${f.lineHeight}  glyphs=${f.glyphs.length} bitmap=${f.bitmap.length}B total=${flash}B` +
        (f.synthesised.length ? `  synth: ${f.synthesised.map((c) => 'U+' + c.toString(16).toUpperCase()).join(' ')}` : '') +
        (f.missing.length ? `  missing: ${f.missing.map((c) => 'U+' + c.toString(16).toUpperCase()).join(' ')}` : '')
    );
  }
  fs.writeFileSync(path.join(INC_DIR, 'jx_assets.h'), emitHeader(built));
  console.log(`total flash data: ${total} bytes`);
}

main();
