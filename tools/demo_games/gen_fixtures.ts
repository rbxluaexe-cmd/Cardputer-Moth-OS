// Makes the generated simulator fixtures (run by build.ps1 with node 22.6+):
//   tests/microbit, mbapi, mbio: main.luau + microbit.luau converted from main.py (pc/src/convert/microbit.ts)
//   tests/sprites:  sprites.jsp (pc/src/convert/jsp.ts)
//   tests/scratch:  main.luau + sprites.jsp imported from project.json (pc/src/convert/scratch.ts), packed
//                   as an .sb3 with stand-in costumes (each asset is {"w","h","c"}: a solid block, drawn here instead of
//                   by the browser)
//   node tools/demo_games/gen_fixtures.ts
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const pc = join(here, "..", "..", "pc", "src", "convert");
const { convertMicrobit } = await import(pathToFileURL(join(pc, "microbit.ts")).href);
const { encodeJsp } = await import(pathToFileURL(join(pc, "jsp.ts")).href);
const { importSb3 } = await import(pathToFileURL(join(pc, "scratch.ts")).href);
const { writeZipStore } = await import(pathToFileURL(join(pc, "zip.ts")).href);

for (const name of ["microbit", "mbapi", "mbio"]) {
  const dir = join(here, "tests", name);
  const r = convertMicrobit(readFileSync(join(dir, "main.py"), "utf8"));
  if (!r.ok) {
    console.error(`tests/${name}/main.py:`, JSON.stringify(r.problems));
    process.exit(1);
  }
  writeFileSync(join(dir, "main.luau"), r.main);
  writeFileSync(join(dir, "microbit.luau"), r.runtime);
  console.log(`  tests/${name}: main.luau ${r.main.length} B, microbit.luau ${r.runtime.length} B, sensors ${r.sensors}`);
}

function image(w: number, h: number, px: (x: number, y: number) => number[] | null) {
  const rgba = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const c = px(x, y);
      if (c) rgba.set([...c, 255], (y * w + x) * 4);
    }
  return { w, h, rgba };
}
const ring = image(16, 16, (x, y) => {
  const d = Math.hypot(x - 7.5, y - 7.5);
  return d < 7.5 && d > 4.5 ? [255, 106, 43] : null;
});
const arrow = image(24, 12, (x, y) => (Math.abs(y - 5.5) < 2 && x < 16) || (x >= 14 && Math.abs(y - 5.5) < 24 - x - 4) ? [255, 177, 92] : null);
const jsp = encodeJsp([ring, arrow]);
writeFileSync(join(here, "tests", "sprites", "sprites.jsp"), jsp);
console.log(`  tests/sprites: sprites.jsp ${jsp.length} B`);

// Scratch: the project's costumes as stand-ins, then the real importer
{
  const dir = join(here, "tests", "scratch");
  const enc = new TextEncoder();
  const fake = (w: number, h: number, c: number[]) => enc.encode(JSON.stringify({ w, h, c }));
  const sb3 = writeZipStore([
    ["project.json", readFileSync(join(dir, "project.json"))],
    ["bd0.svg", fake(480, 360, [40, 90, 160])], ["bd1.svg", fake(480, 360, [10, 10, 40])],
    ["c0.svg", fake(40, 40, [230, 60, 50])], ["c1.png", fake(80, 80, [60, 120, 240])], ["c2.svg", fake(120, 16, [240, 240, 240])],
  ]);
  const raster = async (bytes: Uint8Array, _fmt: string, scale: number) => {
    const j = JSON.parse(new TextDecoder().decode(bytes));
    const w = Math.max(1, Math.round(j.w * scale)), h = Math.max(1, Math.round(j.h * scale));
    return image(w, h, () => j.c);
  };
  const r = await importSb3(sb3, raster, "Scratch test");
  if (!r.ok) {
    console.error("tests/scratch:", JSON.stringify(r.problems));
    process.exit(1);
  }
  writeFileSync(join(dir, "main.luau"), r.main);
  writeFileSync(join(dir, "sprites.jsp"), r.sheet);
  console.log(`  tests/scratch: main.luau ${r.main.length} B, sprites.jsp ${r.sheet.length} B; ${r.warnings.join("; ")}`);
}
