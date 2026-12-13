// End-to-end check of the JANUS Link game packaging, outside the Tauri window:
// newGameFiles -> parseScene -> buildPackage (real Luau compiler + real Rust .j3d writer) -> files on disk.
// usage (from the project folder): node tools/games/e2e_package.ts <out_dir>   then send the files with tools/linkcp.py
import { execFileSync } from "node:child_process";
import { mkdirSync, readFileSync, writeFileSync, mkdtempSync } from "node:fs";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { fileURLToPath } from "node:url";
import { newGameFiles, parseScene, buildPackage } from "../../pc/src/games/project.ts";

const root = fileURLToPath(new URL("../../", import.meta.url));
const out = process.argv[2];
const files = new Map(newGameFiles("Editor test"));
const meta = JSON.parse(files.get("game.json")!);
const sceneName = meta.start;
const scene = parseScene(files.get(`scenes/${sceneName}.json`)!);
const tmp = mkdtempSync(join(tmpdir(), "janus-e2e-"));

const compile = async (source: string) => {
  const src = join(tmp, "s.luau");
  writeFileSync(src, source);
  try {
    const bc = execFileSync(join(root, "tools/luau/bin/luau-compile.exe"), ["--binary", "-O1", "-g1", src]);
    return { ok: true, bytecode: new Uint8Array(bc), errors: [] };
  } catch (e: any) {
    return { ok: false, bytecode: new Uint8Array(), errors: [{ line: 0, message: String(e.stderr ?? e) }] };
  }
};
const exportScene = async (_s: unknown, name: string) => {
  const inp = join(tmp, name + ".json"), o = join(tmp, name + ".j3d");
  writeFileSync(inp, files.get(`scenes/${name}.json`)!);
  execFileSync("cargo", ["test", "-q", "export_file_from_env", "--", "--ignored"], {
    cwd: join(root, "pc/src-tauri"), env: { ...process.env, J3D_IN: inp, J3D_OUT: o }, stdio: "ignore",
  });
  return new Uint8Array(readFileSync(o));
};

const pkg = await buildPackage(
  { name: "Editor test", meta, scenes: [{ name: sceneName, scene }], scripts: [{ name: "main.luau", source: files.get("scripts/main.luau")! }] },
  compile, exportScene,
);
console.log("problems:", JSON.stringify((pkg as any).problems));
mkdirSync(out, { recursive: true });
for (const f of (pkg as any).files) {
  writeFileSync(join(out, f.path), f.bytes);
  console.log(f.path, f.bytes.length);
}
console.log(new TextDecoder().decode((pkg as any).files.find((f: any) => f.path === "game.json").bytes));
