export interface ApiError {
  code: string;
  message: string;
}

export interface PortInfo {
  name: string;
  description: string;
  vid: number | null;
  pid: number | null;
  janus: boolean;
}

/** One directory entry: d is 1 for a folder, s the size in bytes, t the mtime (unix seconds). */
export interface Entry {
  n: string;
  d: 0 | 1;
  s: number;
  t: number;
}

export interface Hello {
  proto: number;
  app: string;
  ver: string;
  heap: number;
  bat_mv: number;
  bat_pct: number;
  usb: number;
  sd: number;
  time: number;
  time_valid: number;
  tz: string;
  [k: string]: unknown;
}

export interface Space {
  free: number;
  total: number;
}

export interface Df {
  data: Space;
  sd: Space | null;
}

export interface TimeSet {
  epoch: number;
  iana: string;
  tz: string;
}

/** What the device made of moth.conf. */
export interface ConfReport {
  applied: number;
  unknown: number;
  bad: number;
  /** The first problem, e.g. "line 4: unknown key foo"; "" when none. */
  problem: string;
}

export interface RingtoneInfo {
  key: string;
  name: string;
}

export interface ProgressEvent {
  id: string;
  kind: "get" | "put";
  name: string;
  done: number;
  total: number;
  bps: number;
}

/** Options for the audio importer (the Ringtones tab owns the exact fields). */
export interface ConvertOpts {
  startMs?: number;
  endMs?: number;
  fadeInMs?: number;
  fadeOutMs?: number;
  normalise?: boolean;
}

export type MediaPreset = "small" | "good" | "keep";

export interface TagInfo {
  title: string;
  artist: string;
  album: string;
  /** 0 = none */
  track: number;
}

/** What the Rust side found out about an audio file (no full decode). */
export interface MediaInfo {
  path: string;
  name: string;
  format: string;
  isMp3: boolean;
  size: number;
  durationMs: number;
  rate: number;
  channels: number;
  tags: TagInfo;
}

export interface MediaConverted {
  /** Temp file holding the MP3 (delete it with mediaDiscard). */
  outPath: string;
  size: number;
  durationMs: number;
  rate: number;
  channels: number;
  kbps: number;
  copied: boolean;
  preset: MediaPreset;
  lowered: boolean;
}

export interface ProjectInfo {
  name: string;
  /** unix seconds */
  modified: number;
}

export interface LuauCompileResult {
  ok: boolean;
  bytecode: Uint8Array;
  errors: Array<{ line: number; message: string }>;
}

export type Unlisten = () => void;

/** Everything the UI can ask of the device. The real one talks to Rust; a mock serves browser previews. */
export interface DeviceApi {
  readonly mode: "tauri" | "mock";

  // connection
  listPorts(): Promise<PortInfo[]>;
  /** target: "auto", a port name, or "sim[:host:port]". */
  connect(target: string): Promise<Hello>;
  disconnect(): Promise<void>;
  hello(): Promise<Hello>;
  onClosed(cb: () => void): Promise<Unlisten>;

  // files
  ls(path: string): Promise<Entry[]>;
  df(): Promise<Df>;
  rm(path: string): Promise<void>;
  mv(from: string, to: string): Promise<void>;
  mkdir(path: string): Promise<void>;
  /** Device -> local file. `id` ties progress events and cancellation together. */
  getFile(id: string, devicePath: string, localPath: string, size?: number): Promise<number>;
  /** Local file -> device. */
  putFile(id: string, localPath: string, devicePath: string): Promise<number>;
  getBytes(devicePath: string, size?: number): Promise<Uint8Array>;
  putBytes(devicePath: string, bytes: Uint8Array): Promise<number>;
  cancelTransfer(id: string): Promise<void>;
  onProgress(cb: (e: ProgressEvent) => void): Promise<Unlisten>;

  // device actions
  setTime(): Promise<TimeSet>;
  play(ringtone: string): Promise<void>;
  stop(): Promise<void>;
  /** PNG bytes. */
  shot(): Promise<Uint8Array>;
  drive(): Promise<void>;
  ringList(): Promise<RingtoneInfo[]>;
  /** Re-reads /sd/janus/moth.conf on the device (even when unchanged). */
  confApply(): Promise<ConfReport>;
  /** Makes /sd/janus/themes/<name>.theme the device theme; "default" = built-in. */
  confTheme(name: string): Promise<void>;
  /** Audio import (Rust side is a placeholder until the Ringtones task fills it in). */
  convertAudio(input: Uint8Array, opts: ConvertOpts): Promise<Uint8Array>;

  // media converter
  mediaProbe(path: string): Promise<MediaInfo>;
  /** Converts to an MP3 in a temp file. Progress arrives through onMediaProgress; cancelTransfer(id) stops it. */
  mediaConvert(id: string, path: string, preset: MediaPreset, tags: TagInfo): Promise<MediaConverted>;
  onMediaProgress(cb: (id: string, frac: number) => void): Promise<Unlisten>;
  /** Copies a converted temp MP3 to dest; fails with code "exists" unless overwrite. */
  mediaSave(src: string, dest: string, overwrite: boolean): Promise<number>;
  mediaDiscard(path: string): Promise<void>;
  localExists(path: string): Promise<boolean>;
  pickAudioFiles(): Promise<string[]>;
  pickFolder(): Promise<string | null>;

  // game editor: projects live in Documents/JANUS Games/<name>/ (paths are relative, forward slashes)
  gamesRoot(): Promise<string>;
  gamesList(): Promise<ProjectInfo[]>;
  /** Makes the folder and writes the files; fails with code "exists" if the game exists. */
  gamesCreate(name: string, files: Array<[string, string]>): Promise<void>;
  gamesRename(oldName: string, newName: string): Promise<void>;
  /** Removes that project folder only. */
  gamesDelete(name: string): Promise<void>;
  gamesFiles(name: string): Promise<string[]>;
  gamesRead(name: string, path: string): Promise<string>;
  gamesWrite(name: string, path: string, text: string): Promise<void>;
  gamesRemoveFile(name: string, path: string): Promise<void>;
  /** Luau source -> bytecode (same compiler commit as the device VM) or errors with line numbers. */
  compileLuau(source: string): Promise<LuauCompileResult>;
  /** Editor scene JSON -> .j3d bytes (jx_3d format v1, identical meshes shared). Rejects with code "badscene". */
  j3dExport(sceneJson: string): Promise<Uint8Array>;

  // local machine helpers
  pickUploadFiles(): Promise<string[]>;
  pickSavePath(defaultName: string): Promise<string | null>;
  saveLocalFile(path: string, bytes: Uint8Array): Promise<void>;
  localFileInfo(path: string): Promise<{ size: number; is_dir: boolean }>;
  /** Files dropped on the window (native paths). */
  onFileDrop(cb: (paths: string[], over: boolean) => void): Promise<Unlisten>;
}
