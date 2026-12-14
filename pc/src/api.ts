import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";
import { getCurrentWebview } from "@tauri-apps/api/webview";
import { open, save } from "@tauri-apps/plugin-dialog";
import { createMockApi } from "./api.mock.ts";
import type { ConfReport, ConvertOpts, DeviceApi, Hello, MediaConverted, MediaInfo, ProgressEvent, RingtoneInfo, Unlisten } from "./types.ts";

export type { DeviceApi } from "./types.ts";

function rawHeaders(h: Record<string, string>) {
  return { headers: h };
}

export function createTauriApi(): DeviceApi {
  return {
    mode: "tauri",
    listPorts: () => invoke("list_ports"),
    connect: (target) => invoke<Hello>("connect", { target }),
    disconnect: () => invoke("disconnect"),
    hello: () => invoke<Hello>("hello"),
    onClosed: (cb) => listen("link-closed", () => cb()),

    ls: (path) => invoke("ls", { path }),
    df: () => invoke("df"),
    rm: (path) => invoke("rm", { path }),
    mv: (from, to) => invoke("mv", { from, to }),
    mkdir: (path) => invoke("mkdir", { path }),
    getFile: (id, devicePath, localPath, size) =>
      invoke("get_file", { id, devicePath, localPath, size: size ?? null }),
    putFile: (id, localPath, devicePath) => invoke("put_file", { id, localPath, devicePath }),
    getBytes: async (devicePath, size) =>
      new Uint8Array(await invoke<ArrayBuffer>("get_bytes", { devicePath, size: size ?? null })),
    putBytes: (devicePath, bytes) =>
      invoke("put_bytes", bytes, rawHeaders({ "x-path": encodeURIComponent(devicePath) })),
    cancelTransfer: (id) => invoke("cancel_transfer", { id }),
    onProgress: (cb: (e: ProgressEvent) => void) => listen<ProgressEvent>("transfer-progress", (e) => cb(e.payload)),

    setTime: () => invoke("set_time"),
    play: (ringtone) => invoke("play", { ringtone }),
    stop: () => invoke("stop"),
    shot: async () => new Uint8Array(await invoke<ArrayBuffer>("shot")),
    drive: () => invoke("drive"),
    ringList: () => invoke<RingtoneInfo[]>("ring_list"),
    confApply: () => invoke<ConfReport>("conf_apply"),
    confTheme: (name) => invoke("conf_theme", { name }),
    convertAudio: async (input: Uint8Array, opts: ConvertOpts) =>
      new Uint8Array(await invoke<ArrayBuffer>("convert_audio", input, rawHeaders({ "x-opts": JSON.stringify(opts) }))),

    mediaProbe: (path) => invoke<MediaInfo>("media_probe", { path }),
    mediaConvert: (id, path, preset, tags) => invoke<MediaConverted>("media_convert", { id, path, preset, tags }),
    onMediaProgress: (cb) => listen<{ id: string; frac: number }>("media-progress", (e) => cb(e.payload.id, e.payload.frac)),
    mediaSave: (src, dest, overwrite) => invoke<number>("media_save", { src, dest, overwrite }),
    mediaDiscard: (path) => invoke("media_discard", { path }),
    localExists: (path) => invoke<boolean>("local_exists", { path }),
    pickAudioFiles: async () => {
      const r = await open({ multiple: true, directory: false, title: "Choose audio files", filters: [{ name: "Audio", extensions: ["mp3", "wav", "flac", "ogg", "oga", "m4a", "aac"] }] });
      if (!r) return [];
      return Array.isArray(r) ? r : [r];
    },
    pickFolder: async () => {
      const r = await open({ multiple: false, directory: true, title: "Save the MP3 files in..." });
      return typeof r === "string" ? r : null;
    },

    gamesRoot: () => invoke<string>("games_root"),
    gamesList: () => invoke("games_list"),
    gamesCreate: (name, files) => invoke("games_create", { name, files }),
    gamesRename: (oldName, newName) => invoke("games_rename", { old: oldName, new: newName }),
    gamesDelete: (name) => invoke("games_delete", { name }),
    gamesFiles: (name) => invoke("games_files", { name }),
    gamesRead: (name, path) => invoke<string>("games_read", { name, path }),
    gamesWrite: (name, path, text) => invoke("games_write", { name, path, text }),
    gamesRemoveFile: (name, path) => invoke("games_remove_file", { name, path }),
    compileLuau: async (source) => {
      const r = await invoke<{ ok: boolean; bytecode: number[]; errors: Array<{ line: number; message: string }> }>("compile_luau", { source });
      return { ok: r.ok, bytecode: Uint8Array.from(r.bytecode), errors: r.errors };
    },
    j3dExport: async (sceneJson) => Uint8Array.from(await invoke<number[]>("j3d_export", { sceneJson })),

    pickUploadFiles: async () => {
      const r = await open({ multiple: true, directory: false, title: "Choose files to upload" });
      if (!r) return [];
      return Array.isArray(r) ? r : [r];
    },
    pickSavePath: async (defaultName) => (await save({ defaultPath: defaultName, title: "Save as" })) ?? null,
    saveLocalFile: (path, bytes) =>
      invoke("save_local_file", bytes, rawHeaders({ "x-path": encodeURIComponent(path) })),
    localFileInfo: (path) => invoke("local_file_info", { path }),
    onFileDrop: async (cb): Promise<Unlisten> =>
      getCurrentWebview().onDragDropEvent((ev) => {
        const p = ev.payload;
        if (p.type === "enter" || p.type === "over") cb([], true);
        else if (p.type === "leave") cb([], false);
        else if (p.type === "drop") cb(p.paths, false);
      }),
  };
}

export function isTauri(): boolean {
  return typeof (window as unknown as { __TAURI_INTERNALS__?: unknown }).__TAURI_INTERNALS__ !== "undefined";
}

/** The real API inside the app; an in-memory mock when the page is opened in a plain browser. */
export function createApi(): DeviceApi {
  return isTauri() ? createTauriApi() : createMockApi();
}
