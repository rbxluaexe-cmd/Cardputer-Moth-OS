// An open game project in memory + debounced saving to Documents/JANUS Games/<name>/.
import type { DeviceApi } from "../types.ts";
import { SceneError, type Scene } from "./model.ts";
import { fromBase64, parseGameJson, parseScene, SCENE_DIR, SCRIPT_DIR, serializeScene, type GameMeta } from "./project.ts";

export interface OpenProject {
  name: string;
  meta: GameMeta;
  scenes: Map<string, Scene>;
  scripts: Map<string, string>;
  /** sprites/<file>.b64: files sent as they are (device name -> bytes) */
  data: Map<string, Uint8Array>;
  /** scene files that could not be read (name -> why): left untouched on disk */
  broken: Map<string, string>;
}

export async function loadProject(api: DeviceApi, name: string): Promise<OpenProject> {
  const files = await api.gamesFiles(name);
  const meta = parseGameJson(files.includes("game.json") ? await api.gamesRead(name, "game.json") : "", name);
  const p: OpenProject = { name, meta, scenes: new Map(), scripts: new Map(), data: new Map(), broken: new Map() };
  for (const f of files) {
    const m = /^scenes\/([A-Za-z0-9_-]+)\.json$/.exec(f);
    if (m) {
      try {
        p.scenes.set(m[1], parseScene(await api.gamesRead(name, f)));
      } catch (e) {
        p.broken.set(m[1], e instanceof SceneError ? e.message : String(e));
      }
    }
    const s = /^scripts\/([A-Za-z0-9_-]+\.(?:luau|py))$/.exec(f);
    if (s) p.scripts.set(s[1], await api.gamesRead(name, f));
    const d = /^sprites\/([A-Za-z0-9_-]{1,30}\.jsp)\.b64$/.exec(f);
    if (d) {
      try {
        p.data.set(d[1], fromBase64(await api.gamesRead(name, f)));
      } catch {
        p.broken.set(f, "not valid base64");
      }
    }
  }
  return p;
}

export const scenePath = (stem: string) => `${SCENE_DIR}/${stem}.json`;
export const scriptPath = (file: string) => `${SCRIPT_DIR}/${file}`;

/** Collects writes and performs them 500 ms after the last change of each file. */
export class Saver {
  private timers = new Map<string, ReturnType<typeof setTimeout>>();
  private jobs = new Map<string, () => string>();
  private pending = 0;
  state: "saved" | "saving" | "error" = "saved";
  error = "";
  onState: () => void = () => {};

  private api: DeviceApi;
  private project: string;

  constructor(api: DeviceApi, project: string) {
    this.api = api;
    this.project = project;
  }

  schedule(path: string, text: () => string) {
    this.jobs.set(path, text);
    clearTimeout(this.timers.get(path));
    this.timers.set(path, setTimeout(() => void this.run(path), 500));
    this.state = "saving";
    this.onState();
  }

  private async run(path: string) {
    const job = this.jobs.get(path);
    this.jobs.delete(path);
    this.timers.delete(path);
    if (!job) return;
    this.pending++;
    try {
      await this.api.gamesWrite(this.project, path, job());
      this.error = "";
    } catch (e) {
      this.state = "error";
      this.error = (e as { message?: string })?.message ?? String(e);
    } finally {
      this.pending--;
      if (this.state !== "error" && this.timers.size === 0 && this.pending === 0) this.state = "saved";
      this.onState();
    }
  }

  async flush() {
    for (const path of [...this.timers.keys()]) {
      clearTimeout(this.timers.get(path));
      await this.run(path);
    }
  }
}

export function sceneText(s: Scene): string {
  return serializeScene(s);
}
