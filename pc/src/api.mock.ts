// In-memory device for browser previews (`npm run dev` opened in a normal browser) and for node tests.
// It is NOT the simulator: it never touches the wire format.
import { checkConf, CONF_PATH, THEME_DIR } from "./lib/conf.ts";
import type { ConfReport, LuauCompileResult, ProjectInfo, ConvertOpts, DeviceApi, Df, Entry, Hello, MediaConverted, MediaInfo, PortInfo, ProgressEvent, RingtoneInfo, Unlisten } from "./types.ts";

interface Node {
  dir: boolean;
  size: number;
  t: number;
}

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

function err(code: string, message: string) {
  return { code, message };
}

export interface MockOptions {
  app?: string;
  latency?: number;
}

const mediaProgress: Array<(id: string, frac: number) => void> = [];

export function createMockApi(opts: MockOptions = {}): DeviceApi {
  const latency = opts.latency ?? 40;
  const now = Math.floor(Date.now() / 1000);
  const fsMap = new Map<string, Node>();
  const add = (p: string, dir: boolean, size = 0) => fsMap.set(p, { dir, size, t: now - Math.floor(Math.random() * 5_000_000) });
  add("/data", true);
  add("/data/settings.bin", false, 612);
  add("/data/notes", true);
  add("/data/notes/maths homework.txt", false, 1840);
  add("/data/notes/shopping.txt", false, 233);
  add("/sd", true);
  add("/sd/janus", true);
  add("/sd/janus/ringtones", true);
  add("/sd/janus/ringtones/morning.jrt", false, 412);
  add("/sd/janus/ringtones/beep.wav", false, 88_244);
  add("/sd/Music", true);
  add("/sd/Music/Café del Mar - Sunrise.mp3", false, 4_812_033);
  add("/sd/photo 2026-12-01.bmp", false, 64_854);

  const projects = new Map<string, { files: Map<string, string>; modified: number }>();
  const LS = "janus-link-mock-games";
  try {
    const raw = typeof localStorage !== "undefined" ? localStorage.getItem(LS) : null;
    if (raw) for (const [n, p] of JSON.parse(raw) as Array<[string, { files: Array<[string, string]>; modified: number }]>) projects.set(n, { files: new Map(p.files), modified: p.modified });
  } catch {
    /* start empty */
  }
  const saveProjects = () => {
    try {
      if (typeof localStorage !== "undefined") localStorage.setItem(LS, JSON.stringify([...projects].map(([n, p]) => [n, { files: [...p.files], modified: p.modified }])));
    } catch {
      /* ignore */
    }
  };

  let connected = false;
  const app = opts.app ?? "STUDIO";
  const closed: Array<() => void> = [];
  const progress: Array<(e: ProgressEvent) => void> = [];
  const cancelled = new Set<string>();
  const blobs = new Map<string, Uint8Array>();

  const need = () => {
    if (!connected) throw err("disconnected", "The device is not connected");
  };
  const lat = () => sleep(latency);
  const childrenOf = (dir: string): Entry[] => {
    const prefix = dir.replace(/\/+$/, "") + "/";
    const out: Entry[] = [];
    for (const [p, n] of fsMap) {
      if (p.startsWith(prefix) && !p.slice(prefix.length).includes("/")) {
        out.push({ n: p.slice(prefix.length), d: n.dir ? 1 : 0, s: n.size, t: n.t });
      }
    }
    return out;
  };
  const check = (p: string) => {
    if (p === "/") return;
    if (p.includes("..") || !(p.startsWith("/data") || p.startsWith("/sd"))) throw err("denied", "denied");
  };
  const emit = (e: ProgressEvent) => progress.forEach((f) => f(e));

  async function transfer(id: string, kind: "get" | "put", name: string, total: number) {
    const steps = 20;
    for (let i = 1; i <= steps; i++) {
      await sleep(60);
      if (cancelled.has(id)) {
        cancelled.delete(id);
        throw err("cancelled", "Cancelled");
      }
      const done = Math.round((total * i) / steps);
      emit({ id, kind, name, done, total, bps: 350_000 });
    }
  }

  const api: DeviceApi = {
    mode: "mock",
    async listPorts(): Promise<PortInfo[]> {
      await lat();
      return [
        { name: "COM7", description: "Cardputer (USB Serial/JTAG)", vid: 0x303a, pid: 0x1001, janus: true },
        { name: "COM3", description: "USB serial", vid: 0x1a86, pid: 0x7523, janus: false },
      ];
    },
    async connect(target) {
      await sleep(250);
      if (target === "none") throw err("notfound", "No Cardputer found. Plug it in with the USB cable.");
      connected = true;
      return api.hello();
    },
    async disconnect() {
      connected = false;
    },
    async hello(): Promise<Hello> {
      need();
      await lat();
      return {
        proto: 1,
        app,
        ver: "mock-0000000",
        heap: 96_000,
        bat_mv: 3980,
        bat_pct: 78,
        usb: 1,
        sd: 1,
        time: Math.floor(Date.now() / 1000) - 3600,
        time_valid: 1,
        tz: "UTC0",
      };
    },
    async onClosed(cb): Promise<Unlisten> {
      closed.push(cb);
      return () => void closed.splice(closed.indexOf(cb), 1);
    },

    async ls(path) {
      need();
      await lat();
      check(path);
      if (path === "/") return [{ n: "data", d: 1, s: 0, t: 0 }, { n: "sd", d: 1, s: 0, t: 0 }];
      if (!fsMap.get(path)?.dir) throw err("notfound", "no such folder");
      return childrenOf(path);
    },
    async df(): Promise<Df> {
      need();
      await lat();
      return { data: { free: 640_000, total: 850_000 }, sd: { free: 25_000_000_000, total: 32_000_000_000 } };
    },
    async rm(path) {
      need();
      await lat();
      check(path);
      const n = fsMap.get(path);
      if (!n) throw err("notfound", "missing");
      if (n.dir && childrenOf(path).length) throw err("denied", "folder not empty");
      fsMap.delete(path);
    },
    async mv(from, to) {
      need();
      await lat();
      check(from);
      check(to);
      if (fsMap.has(to)) throw err("exists", "exists");
      const n = fsMap.get(from);
      if (!n) throw err("notfound", "missing");
      fsMap.delete(from);
      fsMap.set(to, n);
      if (n.dir) {
        for (const [p, c] of [...fsMap]) {
          if (p.startsWith(from + "/")) {
            fsMap.delete(p);
            fsMap.set(to + p.slice(from.length), c);
          }
        }
      }
    },
    async mkdir(path) {
      need();
      await lat();
      check(path);
      if (!fsMap.has(path)) add(path, true);
    },
    async getFile(id, devicePath, _local, size) {
      need();
      const n = fsMap.get(devicePath);
      if (!n) throw err("notfound", "missing");
      const total = size ?? n.size;
      await transfer(id, "get", devicePath.split("/").pop() ?? "", total);
      return total;
    },
    async putFile(id, localPath, devicePath) {
      need();
      check(devicePath);
      const total = 120_000 + (localPath.length % 7) * 90_000;
      await transfer(id, "put", devicePath.split("/").pop() ?? "", total);
      fsMap.set(devicePath, { dir: false, size: total, t: Math.floor(Date.now() / 1000) });
      return total;
    },
    async getBytes(devicePath) {
      need();
      await lat();
      return blobs.get(devicePath) ?? new Uint8Array(0);
    },
    async putBytes(devicePath, bytes) {
      need();
      await lat();
      check(devicePath);
      blobs.set(devicePath, bytes);
      fsMap.set(devicePath, { dir: false, size: bytes.length, t: Math.floor(Date.now() / 1000) });
      return bytes.length;
    },
    async cancelTransfer(id) {
      cancelled.add(id);
    },
    async onProgress(cb): Promise<Unlisten> {
      progress.push(cb);
      return () => void progress.splice(progress.indexOf(cb), 1);
    },

    async setTime() {
      need();
      await lat();
      return { epoch: Math.floor(Date.now() / 1000), iana: "Europe/Rome", tz: "CET-1CEST,M3.5.0,M10.5.0/3" };
    },
    async play() {
      need();
      await lat();
    },
    async stop() {
      need();
      await lat();
    },
    async shot() {
      need();
      await lat();
      return mockPng();
    },
    async drive() {
      need();
      await lat();
      connected = false;
      setTimeout(() => closed.forEach((f) => f()), 300);
    },
    async ringList(): Promise<RingtoneInfo[]> {
      need();
      await lat();
      return [
        { key: "built-in:dawn", name: "Dawn" },
        { key: "built-in:chime", name: "Chime" },
      ];
    },
    async confApply(): Promise<ConfReport> {
      need();
      await lat();
      const b = blobs.get(CONF_PATH);
      if (!b) throw err("notfound", "no /sd/janus/moth.conf");
      const r = checkConf(new TextDecoder().decode(b));
      const unknown = r.problems.filter((p) => p.message.startsWith("unknown key")).length;
      const first = r.problems[0];
      return { applied: r.applied, unknown, bad: r.problems.length - unknown, problem: first ? `line ${first.line}: ${first.message}` : "" };
    },
    async confTheme(name) {
      need();
      await lat();
      if (name !== "default" && !blobs.has(`${THEME_DIR}/${name}.theme`)) throw err("notfound", `no theme '${name}'`);
    },
    async convertAudio(_i: Uint8Array, _o: ConvertOpts) {
      throw err("unknown", "not yet");
    },

    async mediaProbe(path): Promise<MediaInfo> {
      await sleep(20);
      const name = path.split(/[\\/]/).pop() ?? path;
      if (/broken|\.txt$/i.test(name)) throw err("media", "This does not look like a WAV, MP3, FLAC, OGG or M4A file");
      const mp3 = /\.mp3$/i.test(name);
      const stem = name.replace(/\.[^.]+$/, "");
      return { path, name, format: mp3 ? "MP3" : /\.flac$/i.test(name) ? "FLAC" : "WAV 16-bit", isMp3: mp3, size: mp3 ? 4_200_000 : 31_000_000, durationMs: 262_000, rate: 44_100, channels: 2, tags: mp3 ? { title: stem, artist: "Mock Artist", album: "", track: 0 } : { title: "", artist: "", album: "", track: 0 } };
    },
    async mediaConvert(id, path, preset, _tags): Promise<MediaConverted> {
      for (let i = 1; i <= 5; i++) {
        await sleep(60);
        if (cancelled.has(id)) throw err("cancelled", "Cancelled");
        mediaProgress.forEach((f) => f(id, i / 5));
      }
      const small = preset === "small";
      return { outPath: "C:\\Temp\\janus-link-media\\" + id + ".mp3", size: small ? 2_100_000 : 4_200_000, durationMs: 262_000, rate: small ? 32_000 : 44_100, channels: small ? 1 : 2, kbps: small ? 64 : 128, copied: preset === "keep" && /\.mp3$/i.test(path), preset, lowered: false };
    },
    async onMediaProgress(cb): Promise<Unlisten> {
      mediaProgress.push(cb);
      return () => void mediaProgress.splice(mediaProgress.indexOf(cb), 1);
    },
    async mediaSave() {
      return 2_100_000;
    },
    async mediaDiscard() {},
    async localExists() {
      return false;
    },
    async pickAudioFiles() {
      return ["C:\\Users\\me\\Music\\Mock Artist - Song One.flac", "C:\\Users\\me\\Music\\02 - Other Song.wav"];
    },
    async pickFolder() {
      return "C:\\Users\\me\\Music\\Cardputer";
    },

    // ---- game projects (in memory; kept in localStorage in a browser) ----
    async gamesRoot() {
      return "C:\\Users\\me\\Documents\\Moth Games";
    },
    async gamesList(): Promise<ProjectInfo[]> {
      return [...projects].map(([name, p]) => ({ name, modified: p.modified })).sort((a, b) => a.name.localeCompare(b.name));
    },
    async gamesCreate(name, files) {
      if (!name.trim() || /[\\/:*?"<>|]/.test(name)) throw err("badname", "Bad game name");
      if (projects.has(name)) throw err("exists", "A game called \"" + name + "\" already exists");
      projects.set(name, { files: new Map(files), modified: Math.floor(Date.now() / 1000) });
      saveProjects();
    },
    async gamesRename(oldName, newName) {
      const p = projects.get(oldName);
      if (!p) throw err("notfound", "No such game");
      if (projects.has(newName)) throw err("exists", "A game called \"" + newName + "\" already exists");
      projects.delete(oldName);
      projects.set(newName, p);
      saveProjects();
    },
    async gamesDelete(name) {
      if (!projects.delete(name)) throw err("notfound", "No such game");
      saveProjects();
    },
    async gamesFiles(name) {
      const p = projects.get(name);
      if (!p) throw err("notfound", "No such game");
      return [...p.files.keys()].sort();
    },
    async gamesRead(name, path) {
      const t = projects.get(name)?.files.get(path);
      if (t === undefined) throw err("notfound", "No file " + path);
      return t;
    },
    async gamesWrite(name, path, text) {
      const p = projects.get(name);
      if (!p) throw err("notfound", "No such game");
      p.files.set(path, text);
      p.modified = Math.floor(Date.now() / 1000);
      saveProjects();
    },
    async gamesRemoveFile(name, path) {
      projects.get(name)?.files.delete(path);
      saveProjects();
    },
    async compileLuau(source): Promise<LuauCompileResult> {
      // A stand-in: the real compiler is in Rust. Only catches unbalanced brackets and "@@" so the UI can be tried.
      const lines = source.split("\n");
      let depth = 0;
      for (let i = 0; i < lines.length; i++) {
        const l = lines[i].replace(/--.*$/, "");
        if (l.includes("@@")) return { ok: false, bytecode: new Uint8Array(), errors: [{ line: i + 1, message: "Unexpected symbol '@' (browser preview compiler)" }] };
        for (const ch of l) depth += ch === "(" || ch === "{" ? 1 : ch === ")" || ch === "}" ? -1 : 0;
        if (depth < 0) return { ok: false, bytecode: new Uint8Array(), errors: [{ line: i + 1, message: "Unexpected closing bracket (browser preview compiler)" }] };
      }
      if (depth !== 0) return { ok: false, bytecode: new Uint8Array(), errors: [{ line: lines.length, message: "Unclosed bracket (browser preview compiler)" }] };
      return { ok: true, bytecode: Uint8Array.from([6, ...new TextEncoder().encode(source)]), errors: [] };
    },
    async j3dExport(sceneJson) {
      // Browser preview only: not a real .j3d (the real writer is in Rust).
      return Uint8Array.from([0x4a, 0x58, 0x33, 0x44, ...new TextEncoder().encode(sceneJson.slice(0, 64))]);
    },

    async pickUploadFiles() {
      return ["C:\\Users\\me\\Pictures\\holiday.png", "C:\\Users\\me\\Music\\song.mp3"];
    },
    async pickSavePath(name) {
      return "C:\\Users\\me\\Downloads\\" + name;
    },
    async saveLocalFile() {},
    async localFileInfo() {
      return { size: 150_000, is_dir: false };
    },
    async onFileDrop(): Promise<Unlisten> {
      return () => {};
    },
  };
  return api;
}

/** A 240x135 test card, as PNG bytes (browser only; a 1x1 PNG elsewhere). */
function mockPng(): Uint8Array {
  const ONE = Uint8Array.from(
    atob("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg=="),
    (c) => c.charCodeAt(0),
  );
  if (typeof document === "undefined") return ONE;
  const c = document.createElement("canvas");
  c.width = 240;
  c.height = 135;
  const g = c.getContext("2d");
  if (!g) return ONE;
  g.fillStyle = "#0B0C10";
  g.fillRect(0, 0, 240, 135);
  g.fillStyle = "#F4F4F6";
  g.font = "bold 40px sans-serif";
  g.fillText("13:49", 62, 62);
  g.fillStyle = "#FF5A1F";
  g.font = "bold 18px sans-serif";
  g.fillText("STUDIO", 88, 112);
  const url = c.toDataURL("image/png").split(",")[1];
  return Uint8Array.from(atob(url), (ch) => ch.charCodeAt(0));
}
