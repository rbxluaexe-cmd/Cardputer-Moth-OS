// Ringtones tab: the device's ringtone files, a JRT editor (piano roll + text, PC preview that copies the device
// synth) and audio import (waveform trim -> Rust converter -> mono 16-bit 22050 Hz WAV).
import { clear, h, ICON, svgIcon } from "../lib/dom.ts";
import { friendly } from "../lib/errors.ts";
import { formatBytes } from "../lib/format.ts";
import { confirmDialog, promptDialog, toast } from "../lib/ui.ts";
import type { ConvertOpts, DeviceApi, Entry, RingtoneInfo } from "../types.ts";
import { BUILTIN_JRT } from "./builtins.ts";
import { MAX_FILE, MAX_NOTES, NAME_MAX, parse, toGrid, write, type EnvName, type GNote, type Wave } from "./jrt.ts";
import { Roll } from "./roll.ts";
import { render, renderTone, SYNTH_RATE, ticksToFrames } from "./synth.ts";
import { WaveTrim } from "./wavetrim.ts";
import { convertLocal, decodeWav16, MAX_MS, mixMono, OUT_RATE } from "./wavutil.ts";

const DIR = "/sd/janus/ringtones";
const PREVIEW_PATH = "/data/ring_preview.jrt";
const EXTS = [".jrt", ".wav", ".mp3"];
const PLAY = "M8 5l11 7-11 7z";
const STOP = "M7 7h10v10H7z";
const SAVE = "M5 4h12l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6";

const STYLE = `
.rt { display: grid; grid-template-columns: minmax(0, 1fr); gap: 14px; align-content: start; min-width: 0; }
.rt .card { min-width: 0; }
.rt .tools { display: flex; flex-wrap: wrap; gap: 10px 14px; align-items: end; margin-bottom: 12px; }
.rt-field { display: grid; gap: 4px; font-size: 12px; color: var(--muted); }
.rt-field .input { min-width: 0; padding: 6px 8px; color: var(--text); }
.rt-field select.input { padding-right: 4px; }
.rt-field.w-name .input { width: 190px; }
.rt-field.w-num .input { width: 74px; }
.rt-check { display: inline-flex; gap: 6px; align-items: center; padding-bottom: 6px; font-size: 13px; color: var(--text); }
.rt-sep { width: 1px; align-self: stretch; background: var(--line); margin: 0 2px; }
.rt-list { display: grid; }
.rt-row { display: grid; grid-template-columns: 22px 1fr 80px auto; gap: 10px; align-items: center; padding: 5px 4px; border-bottom: 1px solid #f0eee8; }
.rt-row:last-child { border-bottom: 0; }
.rt-row .nm { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.rt-row svg.kind { color: var(--accent); }
.rt-row .size { text-align: right; color: var(--muted); font-size: 13px; }
.rt-row .acts { display: flex; gap: 2px; justify-content: flex-end; }
.rt-sub { font-size: 12px; text-transform: uppercase; letter-spacing: 0.08em; color: var(--muted); margin: 14px 0 4px; }
.rt-roll { border: 1px solid var(--line); border-radius: 8px; overflow: auto; max-height: 330px; background: #fbfaf7; }
.rt-roll-flex { display: flex; width: max-content; min-width: 100%; }
.rt-roll-flex > canvas { flex: none; display: block; position: sticky; left: 0; z-index: 1; }
.rt-roll-scroll { flex: 1; min-width: 0; }
.rt-roll-scroll canvas { display: block; outline: none; touch-action: none; }
.rt-roll-scroll canvas:focus-visible { box-shadow: inset 0 0 0 2px var(--accent); }
.rt-text { width: 100%; min-height: 128px; resize: vertical; font: 13px/1.5 ui-monospace, "Cascadia Mono", Consolas, monospace; border: 1px solid #cfccc2; border-radius: 8px; padding: 8px 10px; background: #fff; color: var(--text); tab-size: 2; }
.rt-text:focus { outline: 2px solid var(--accent); outline-offset: 1px; }
.rt-status { font-size: 12px; color: var(--muted); display: flex; gap: 6px 14px; flex-wrap: wrap; margin-top: 6px; }
.rt-status .warn { color: var(--danger); font-weight: 600; }
.rt-hint { font-size: 12px; color: var(--muted); margin: 6px 0 0; }
.rt-wave { border-radius: 8px; overflow: hidden; background: #0f1015; margin-bottom: 12px; }
.rt-wave canvas { display: block; touch-action: none; }
.rt-sel { font-size: 13px; color: var(--text); padding-bottom: 6px; }
`;

const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

function icon(path: string, label: string, onclick: () => void, extra = ""): HTMLButtonElement {
  const b = h("button", { class: `icon-btn ${extra}`, title: label, "aria-label": label, onclick }, svgIcon(path));
  return b;
}

function btn(path: string, label: string, onclick: () => void | Promise<void>, cls = "btn"): HTMLButtonElement {
  const b = h("button", { class: cls }, svgIcon(path), label);
  b.addEventListener("click", async () => {
    b.disabled = true;
    try {
      await onclick();
    } catch (e) {
      toast(friendly(e), "error");
    } finally {
      b.disabled = false;
    }
  });
  return b;
}

function field(label: string, control: HTMLElement, cls = ""): HTMLElement {
  return h("label", { class: `rt-field ${cls}` }, h("span", null, label), control);
}

function select(options: Array<[string, string]>, value: string): HTMLSelectElement {
  const s = h("select", { class: "input" });
  for (const [v, t] of options) s.appendChild(h("option", { value: v }, t));
  s.value = value;
  return s;
}

const utf8Len = (s: string) => new TextEncoder().encode(s).length;
const extOf = (n: string) => {
  const i = n.lastIndexOf(".");
  return i < 0 ? "" : n.slice(i).toLowerCase();
};

/** A file name that fits FAT and the device's 95-byte ringtone path limit. */
function fileNameProblem(name: string, ext: string): string | null {
  if (!name.trim()) return "Give it a name.";
  if (/[\\/:*?"<>|\u0000-\u001f]/.test(name)) return 'A file name cannot contain \\ / : * ? " < > |';
  if (!name.toLowerCase().endsWith(ext)) return `The name must end in ${ext}`;
  if (/^[. ]|[. ]$/.test(name.slice(0, name.length - ext.length)) ) return "The name cannot start or end with a dot or space.";
  if (utf8Len(`${DIR}/${name}`) >= 96) return "That name is too long: the device only plays paths under 96 bytes.";
  return null;
}

function baseName(file: string): string {
  const b = file.replace(/\.[^.]*$/, "").replace(/[\\/:*?"<>|\u0000-\u001f]/g, " ").replace(/\s+/g, " ").trim();
  return b || "ringtone";
}

export function mountRingtones(el: HTMLElement, api: DeviceApi): void {
  if (!document.getElementById("rt-style")) {
    const st = document.createElement("style");
    st.id = "rt-style";
    st.textContent = STYLE;
    document.head.appendChild(st);
  }
  const root = h("div", { class: "rt" });
  el.appendChild(root);

  // ------------------------------------------------------------------ PC audio
  let actx: AudioContext | null = null;
  let src: AudioBufferSourceNode | null = null;
  let raf = 0;
  let onStopped: (() => void) | null = null;
  const audio = () => (actx ??= new AudioContext());

  function stopPc() {
    cancelAnimationFrame(raf);
    if (src) {
      src.onended = null;
      try {
        src.stop();
      } catch {
        /* already stopped */
      }
      src = null;
    }
    const f = onStopped;
    onStopped = null;
    f?.();
  }

  async function playSamples(samples: Float32Array, rate: number, onPos: (sec: number | null) => void) {
    stopPc();
    if (!samples.length) return;
    const ctx = audio();
    if (ctx.state === "suspended") await ctx.resume();
    const buf = ctx.createBuffer(1, samples.length, rate);
    buf.copyToChannel(samples as Float32Array<ArrayBuffer>, 0);
    const node = ctx.createBufferSource();
    node.buffer = buf;
    node.connect(ctx.destination);
    const t0 = ctx.currentTime + 0.03;
    const tick = () => {
      onPos(Math.max(0, ctx.currentTime - t0));
      raf = requestAnimationFrame(tick);
    };
    node.onended = () => stopPc();
    onStopped = () => onPos(null);
    src = node;
    node.start(t0);
    raf = requestAnimationFrame(tick);
  }

  async function stopAll() {
    stopPc();
    await api.stop().catch(() => undefined);
  }

  // ------------------------------------------------------------------ the device's files
  let files: Entry[] = [];
  let builtins: RingtoneInfo[] = [];
  const listBox = h("div", { class: "rt-list" });
  const builtinBox = h("div", { class: "rt-list" });
  let loadSeq = 0;

  async function refresh() {
    const my = ++loadSeq;
    let list: Entry[] = [];
    let note = "";
    try {
      list = (await api.ls(DIR)).filter((e) => !e.d && EXTS.includes(extOf(e.n)));
    } catch (e) {
      const code = (e as { code?: string })?.code;
      if (code === "notfound") note = "No ringtones folder yet. It is created when you save the first one.";
      else if (code === "nosd") note = "There is no SD card in the device, so there are no ringtone files.";
      else note = friendly(e);
    }
    if (builtins.length === 0) builtins = await api.ringList().catch(() => []);
    if (my !== loadSeq) return;
    files = list.sort((a, b) => a.n.localeCompare(b.n, undefined, { sensitivity: "base", numeric: true }));
    clear(listBox);
    if (!files.length) listBox.append(h("div", { class: "empty" }, note || "No ringtone files on the SD card yet. Make one below, or import a song."));
    for (const f of files) listBox.append(fileRow(f));
    clear(builtinBox);
    for (const b of builtins) builtinBox.append(builtinRow(b));
  }

  function fileRow(f: Entry) {
    const ext = extOf(f.n);
    const acts = h("div", { class: "acts" },
      icon(PLAY, "Play on the device", () => void api.play(`${DIR}/${f.n}`).catch((e) => toast(friendly(e), "error"))),
      ext === ".jrt" ? icon(ICON.edit, "Open in the editor", () => void openDeviceJrt(f)) : null,
      icon(ICON.trash, "Delete", () => void deleteFile(f), "danger"),
    );
    return h("div", { class: "rt-row" }, svgIcon(ext === ".jrt" ? ICON.music : ICON.file), h("div", { class: "nm", title: f.n }, f.n), h("div", { class: "size" }, formatBytes(f.s)), acts);
  }

  function builtinRow(b: RingtoneInfo) {
    const text = BUILTIN_JRT[b.key.replace(/^built-in:/, "")];
    return h("div", { class: "rt-row" }, svgIcon(ICON.music), h("div", { class: "nm" }, b.name, " ", h("span", { class: "muted" }, b.key)), h("div", { class: "size" }, ""),
      h("div", { class: "acts" },
        icon(PLAY, "Play on the device", () => void api.play(b.key).catch((e) => toast(friendly(e), "error"))),
        text ? icon(ICON.edit, "Open a copy in the editor", () => void openText(text, "")) : null));
  }

  async function deleteFile(f: Entry) {
    const ok = await confirmDialog({
      title: "Delete this ringtone?",
      body: h("div", null, h("p", null, `${f.n} will be removed from the SD card.`), h("p", { class: "muted" }, "This cannot be undone.")),
      ok: "Delete",
      danger: true,
    });
    if (!ok) return;
    try {
      await api.rm(`${DIR}/${f.n}`);
      toast("Deleted", "ok");
    } catch (e) {
      toast(friendly(e), "error");
    }
    await refresh();
  }

  root.append(
    h("section", { class: "card" },
      h("div", { class: "card-head" },
        h("h2", null, "On the device"),
        h("div", { class: "row" }, btn(STOP, "Stop sound", stopAll), btn(ICON.refresh, "Refresh", refresh))),
      h("p", { class: "muted" }, `Files in ${DIR}. The device plays .jrt (notes), .wav and .mp3.`),
      listBox,
      h("div", { class: "rt-sub" }, "Built in"),
      builtinBox),
  );

  // ------------------------------------------------------------------ editor
  let dirty = false;
  let currentFile = "";
  let guard = false; // true while the text is being rewritten from the grid
  const roll = new Roll({
    onChange: (notes) => {
      dirty = true;
      writeText(notes);
    },
    onAudition: (midi) => {
      const { wave, env } = songNow();
      const samples = renderTone(midi, { wave, env: env === "auto" ? (wave === "tri" || wave === "sin" ? "pad" : "pluck") : env });
      void playSamples(samples, SYNTH_RATE, () => undefined);
    },
  });
  const nameIn = h("input", { class: "input", type: "text", value: "", maxlength: 40, placeholder: "My ringtone", spellcheck: "false" });
  const tempoIn = h("input", { class: "input", type: "number", min: 30, max: 300, step: 1, value: 120 });
  const waveSel = select([["sq", "Square"], ["tri", "Triangle"], ["sin", "Sine"], ["saw", "Saw"], ["pls", "Pulse 25%"]], "tri");
  const envSel = select([["auto", "Automatic"], ["pluck", "Pluck"], ["pad", "Pad"], ["bell", "Bell"], ["organ", "Organ"]], "auto");
  const lenSel = select([["192", "1 (whole)"], ["96", "1/2"], ["48", "1/4"], ["24", "1/8"], ["12", "1/16"], ["6", "1/32"]], "24");
  const dotted = h("input", { type: "checkbox" });
  const snapSel = select([["48", "1/4"], ["24", "1/8"], ["12", "1/16"], ["6", "1/32"]], "12");
  const zoomSel = select([["0.5", "Small"], ["1", "Normal"], ["2", "Large"]], "1");
  const textArea = h("textarea", { class: "rt-text", spellcheck: "false", "aria-label": "Ringtone text" });
  const status = h("div", { class: "rt-status" });
  const exSel = select([["", "Start from a built-in..."], ...Object.keys(BUILTIN_JRT).map((k): [string, string] => [k, k[0].toUpperCase() + k.slice(1)])], "");

  function songNow(): { name: string; tempo: number; wave: Wave; env: EnvName } {
    const t = Math.max(30, Math.min(300, Math.round(Number(tempoIn.value) || 120)));
    return { name: nameIn.value.trim(), tempo: t, wave: waveSel.value as Wave, env: envSel.value as EnvName };
  }

  function updateStatus() {
    const { song, notes } = parse(textArea.value);
    const frames = notes.reduce((a, n) => a + ticksToFrames(n.ticks, song.tempo), 0);
    const bytes = utf8Len(textArea.value);
    clear(status);
    status.append(h("span", null, `${notes.length} notes`), h("span", null, `${(frames / SYNTH_RATE).toFixed(1)} s`), h("span", null, `${bytes} bytes`));
    const warn = (t: string) => status.append(h("span", { class: "warn" }, t));
    if (song.skipped) warn(`${song.skipped} token${song.skipped > 1 ? "s" : ""} the device will skip`);
    if (song.truncated) warn(`only the first ${MAX_NOTES} notes play`);
    if (bytes > MAX_FILE) warn(`the device reads only the first ${MAX_FILE} bytes`);
    if (utf8Len(nameIn.value) > NAME_MAX) warn(`the device shows only the first ${NAME_MAX} bytes of the name`);
    if (!notes.length) warn("no notes yet: click in the piano roll to add some");
  }

  /** Grid / controls -> text. */
  function writeText(notes: GNote[]) {
    guard = true;
    textArea.value = write({ ...songNow(), notes });
    guard = false;
    updateStatus();
  }

  /** Text -> grid / controls. */
  function readText() {
    if (guard) return;
    const { song, notes } = parse(textArea.value);
    nameIn.value = song.name;
    tempoIn.value = String(song.tempo);
    waveSel.value = song.wave;
    // keep "Automatic" when the text has no env=, so the choice survives a round trip
    envSel.value = /\benv\s*=/i.test(textArea.value.split("\n").find((l) => /^\s*jrt1/i.test(l)) ?? "") ? song.env : "auto";
    roll.setNotes(toGrid(notes));
    dirty = true;
    updateStatus();
  }

  function controlsChanged() {
    dirty = true;
    writeText(roll.getNotes());
  }

  let textTimer = 0;
  textArea.addEventListener("input", () => {
    clearTimeout(textTimer);
    textTimer = window.setTimeout(readText, 250);
  });
  for (const c of [nameIn, tempoIn, waveSel, envSel]) c.addEventListener("input", controlsChanged);
  lenSel.addEventListener("input", () => (roll.newLen = Number(lenSel.value) * (dotted.checked ? 1.5 : 1)));
  dotted.addEventListener("input", () => (roll.newLen = Number(lenSel.value) * (dotted.checked ? 1.5 : 1)));
  snapSel.addEventListener("input", () => {
    roll.snap = Number(snapSel.value);
    roll.draw();
  });
  zoomSel.addEventListener("input", () => roll.setZoom(Number(zoomSel.value)));
  roll.newLen = 24;

  async function loadDoc(text: string, file: string) {
    if (dirty && !(await confirmDialog({ title: "Replace what is in the editor?", body: "You have changes that were not saved to the device.", ok: "Replace", danger: true }))) return false;
    stopPc();
    textArea.value = text;
    guard = false;
    readText();
    dirty = false;
    currentFile = file;
    return true;
  }
  const openText = async (text: string, file: string) => {
    if (await loadDoc(text, file)) editorCard.scrollIntoView({ behavior: "smooth", block: "start" });
  };

  async function openDeviceJrt(f: Entry) {
    try {
      const bytes = await api.getBytes(`${DIR}/${f.n}`, f.s);
      await openText(new TextDecoder().decode(bytes), f.n);
    } catch (e) {
      toast(friendly(e), "error");
    }
  }

  const sizeOf = () => parse(textArea.value);
  const previewBtn = btn(PLAY, "Preview on PC", async () => {
    const { song, notes } = sizeOf();
    if (!notes.length) {
      toast("There are no notes to play yet.", "info");
      return;
    }
    const samples = render(song, notes);
    let acc = 0;
    const starts = notes.map((n) => {
      const s = acc;
      acc += ticksToFrames(n.ticks, song.tempo);
      return s;
    });
    const ticksAt = (frame: number) => {
      let i = starts.length - 1;
      while (i > 0 && starts[i] > frame) i--;
      const into = (frame - starts[i]) / Math.max(1, ticksToFrames(notes[i].ticks, song.tempo));
      return notes.slice(0, i).reduce((a, n) => a + n.ticks, 0) + into * notes[i].ticks;
    };
    await playSamples(samples, SYNTH_RATE, (sec) => roll.setPlayhead(sec === null ? null : ticksAt(sec * SYNTH_RATE)));
  }, "btn primary");

  const deviceBtn = btn(PLAY, "Play on device", async () => {
    if (!sizeOf().notes.length) {
      toast("There are no notes to play yet.", "info");
      return;
    }
    await api.putBytes(PREVIEW_PATH, new TextEncoder().encode(textArea.value));
    await api.play(PREVIEW_PATH);
    toast("Playing on the device", "ok", 2000);
    void wait(4000).then(() => api.rm(PREVIEW_PATH).catch(() => undefined));
  });

  async function saveToDevice(name: string, bytes: Uint8Array, ext: string): Promise<string | null> {
    const chosen = await promptDialog({
      title: "Save to the device",
      label: `File name (saved in ${DIR})`,
      value: name,
      ok: "Save",
      validate: (v) => fileNameProblem(v, ext),
    });
    if (!chosen) return null;
    await refreshQuiet();
    if (files.some((f) => f.n.toLowerCase() === chosen.toLowerCase())) {
      const ok = await confirmDialog({ title: "Replace the existing file?", body: `${chosen} is already on the SD card. The old one is replaced only when the new upload is complete.`, ok: "Replace" });
      if (!ok) return null;
    }
    await api.mkdir(DIR);
    await api.putBytes(`${DIR}/${chosen}`, bytes);
    toast(`Saved ${chosen}`, "ok");
    await refresh();
    return chosen;
  }
  const refreshQuiet = () => refresh().catch(() => undefined);

  const saveBtn = btn(SAVE, "Save to device", async () => {
    const text = textArea.value;
    if (!sizeOf().notes.length) {
      toast("There are no notes to save yet.", "info");
      return;
    }
    const bytes = new TextEncoder().encode(text);
    if (bytes.length > MAX_FILE && !(await confirmDialog({ title: "This file is long", body: `The device reads only the first ${MAX_FILE} bytes of a ringtone. The rest will not play.`, ok: "Save anyway" }))) return;
    const def = currentFile || `${baseName(nameIn.value || "ringtone")}.jrt`;
    const saved = await saveToDevice(def, bytes, ".jrt");
    if (saved) {
      currentFile = saved;
      dirty = false;
    }
  });

  const newBtn = btn(ICON.file, "New", async () => {
    nameIn.value = "";
    tempoIn.value = "120";
    waveSel.value = "tri";
    envSel.value = "auto";
    if (await loadDoc(write({ ...songNow(), notes: [] }), "")) roll.setNotes([]);
  });
  exSel.addEventListener("input", () => {
    const k = exSel.value;
    exSel.value = "";
    if (k && BUILTIN_JRT[k]) void openText(BUILTIN_JRT[k], "");
  });

  const editorCard = h("section", { class: "card" },
    h("div", { class: "card-head" }, h("h2", null, "Ringtone editor"), h("div", { class: "row" }, newBtn, field("", exSel))),
    h("div", { class: "tools" },
      field("Name", nameIn, "w-name"),
      field("Tempo (bpm)", tempoIn, "w-num"),
      field("Wave", waveSel),
      field("Envelope", envSel),
      h("span", { class: "rt-sep" }),
      field("New note length", lenSel),
      h("label", { class: "rt-check" }, dotted, "dotted"),
      field("Snap", snapSel),
      field("Zoom", zoomSel)),
    roll.el,
    h("p", { class: "rt-hint" }, "Click to add a note, drag to move it, drag its right edge to resize, right-click or Delete to remove. Arrow keys nudge the selected note. The device plays one note at a time."),
    h("div", { class: "rt-sub" }, "Text"),
    textArea,
    status,
    h("div", { class: "row", style: "margin-top:12px" }, previewBtn, btn(STOP, "Stop", stopAll), h("span", { class: "grow" }), deviceBtn, saveBtn),
    h("p", { class: "rt-hint" }, "The preview copies the device synth (same oscillators, envelopes and level). Real loudness also depends on the device volume. Editing the grid rewrites the text, so comments in the text are not kept."),
  );
  root.append(editorCard);

  // ------------------------------------------------------------------ audio import
  let srcBytes: Uint8Array | null = null;
  let srcName = "";
  let srcMono: Float32Array | null = null;
  let srcRate = 0;
  let startMs = 0;
  let endMs = 0;
  const fileIn = h("input", { type: "file", accept: "audio/*,.mp3,.wav,.flac,.ogg", class: "hidden" });
  const fileLabel = h("span", { class: "muted" }, "No file chosen");
  const startIn = h("input", { class: "input", type: "number", min: 0, step: 0.05, value: 0 });
  const endIn = h("input", { class: "input", type: "number", min: 0, step: 0.05, value: 0 });
  const fadeInIn = h("input", { class: "input", type: "number", min: 0, max: 5000, step: 50, value: 0 });
  const fadeOutIn = h("input", { class: "input", type: "number", min: 0, max: 5000, step: 50, value: 200 });
  const normIn = h("input", { type: "checkbox", checked: true });
  const selInfo = h("div", { class: "rt-sel" });
  const trim = new WaveTrim({
    maxMs: MAX_MS,
    onChange: (a, b) => {
      startMs = a;
      endMs = b;
      startIn.value = (a / 1000).toFixed(2);
      endIn.value = (b / 1000).toFixed(2);
      updateSel();
    },
  });

  function opts(): ConvertOpts {
    return {
      startMs: Math.round(startMs),
      endMs: Math.round(endMs),
      fadeInMs: Math.max(0, Math.round(Number(fadeInIn.value) || 0)),
      fadeOutMs: Math.max(0, Math.round(Number(fadeOutIn.value) || 0)),
      normalise: normIn.checked,
    };
  }

  function updateSel() {
    if (!srcBytes) {
      selInfo.textContent = "";
      return;
    }
    const total = trim.durationMs;
    const len = endMs > startMs ? endMs - startMs : Math.min(MAX_MS, total || MAX_MS);
    const kept = Math.min(len, MAX_MS);
    let t = `Selection ${(kept / 1000).toFixed(2)} s`;
    if (total) t += ` of ${(total / 1000).toFixed(1)} s`;
    t += `  ->  mono 16-bit ${OUT_RATE} Hz WAV, about ${formatBytes(Math.round((kept / 1000) * OUT_RATE * 2 + 44))}.`;
    if (total && total > MAX_MS) t += " Ringtones are limited to 30 s.";
    selInfo.textContent = t;
  }

  const numberInput = (inp: HTMLInputElement, which: "a" | "b") =>
    inp.addEventListener("change", () => {
      if (!trim.durationMs) return;
      const ms = Math.max(0, (Number(inp.value) || 0) * 1000);
      const [a, b] = trim.range;
      if (which === "a") trim.setRange(ms, Math.max(b, ms + 50), true);
      else trim.setRange(a, ms, true);
      // keep to 30 s
      const [a2, b2] = trim.range;
      if (b2 - a2 > MAX_MS) trim.setRange(which === "a" ? a2 : b2 - MAX_MS, which === "a" ? a2 + MAX_MS : b2, true);
    });
  numberInput(startIn, "a");
  numberInput(endIn, "b");

  async function chooseFile(f: File) {
    srcBytes = new Uint8Array(await f.arrayBuffer());
    srcName = f.name;
    fileLabel.textContent = `${f.name} (${formatBytes(f.size)})`;
    srcMono = null;
    try {
      // the webview decodes it just to draw the waveform; the real conversion happens in Rust
      const buf = await audio().decodeAudioData(srcBytes.slice().buffer);
      srcRate = buf.sampleRate;
      srcMono = mixMono(Array.from({ length: buf.numberOfChannels }, (_, i) => buf.getChannelData(i)));
      trim.setAudio(srcMono, srcRate);
      convertBtn.disabled = previewConv.disabled = false;
    } catch {
      trim.clear();
      startMs = 0;
      endMs = 0;
      toast("Could not draw this file's waveform here. You can still convert it: the first 30 s are used.", "info");
      convertBtn.disabled = previewConv.disabled = false;
    }
    updateSel();
  }
  fileIn.addEventListener("change", () => {
    const f = fileIn.files?.[0];
    fileIn.value = "";
    if (f) void chooseFile(f).catch((e) => toast(friendly(e), "error"));
  });

  async function convertNow(): Promise<Uint8Array> {
    if (!srcBytes) throw { code: "badarg", message: "Choose an audio file first." };
    if (api.mode === "mock") {
      // browser preview only: the Rust converter is not there
      if (!srcMono) throw { code: "badarg", message: "This browser could not decode the file." };
      return convertLocal(srcMono, srcRate, opts());
    }
    return api.convertAudio(srcBytes, opts());
  }

  const previewConv = btn(PLAY, "Preview result", async () => {
    stopPc();
    const wav = await convertNow();
    const { samples, rate } = decodeWav16(wav);
    await playSamples(samples, rate, (sec) => trim.setMarker(sec === null ? null : sec * 1000));
  }, "btn primary");
  const convertBtn = btn(ICON.upload, "Convert and save to device", async () => {
    const wav = await convertNow();
    const name = `${baseName(srcName)}.wav`;
    await saveToDevice(name, wav, ".wav");
  });
  previewConv.disabled = convertBtn.disabled = true;

  root.append(
    h("section", { class: "card" },
      h("div", { class: "card-head" }, h("h2", null, "Import a song or sound"),
        h("div", { class: "row" }, fileLabel, btn(ICON.folder, "Choose audio file...", () => fileIn.click()), fileIn)),
      h("p", { class: "muted" }, "WAV, MP3, FLAC or OGG. Drag the handles to pick the part you want (30 s at most); it is converted to a small mono WAV the device plays."),
      trim.el,
      h("div", { class: "tools" },
        field("Start (s)", startIn, "w-num"),
        field("End (s)", endIn, "w-num"),
        field("Fade in (ms)", fadeInIn, "w-num"),
        field("Fade out (ms)", fadeOutIn, "w-num"),
        h("label", { class: "rt-check" }, normIn, "Normalise volume")),
      selInfo,
      h("div", { class: "row", style: "margin-top:8px" }, previewConv, btn(STOP, "Stop", stopAll), h("span", { class: "grow" }), convertBtn),
      api.mode === "mock" ? h("p", { class: "rt-hint" }, "Browser preview: a simple JavaScript converter stands in for the Rust one.") : null),
  );

  // start with a small starter song and the real list
  textArea.value = write({ name: "My ringtone", tempo: 120, wave: "tri", env: "auto", notes: [] });
  readText();
  dirty = false;
  void refresh();
}
