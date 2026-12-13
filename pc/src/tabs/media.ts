import type { AppCtx } from "../ctx.ts";
import { clear, h, ICON, svgIcon } from "../lib/dom.ts";
import { friendly, toApiError } from "../lib/errors.ts";
import { formatBytes, formatPercent } from "../lib/format.ts";
import {
  devicePathFor, dirOf, estimateSize, formatDuration, formatUploadTime, hasAudioExtension, joinLocal, localNameFor,
  mergeTags, MUSIC_ROOT, PRESETS, stemOf,
} from "../lib/medianames.ts";
import { confirmDialog, toast } from "../lib/ui.ts";
import type { MediaConverted, MediaInfo, MediaPreset, TagInfo } from "../types.ts";

type State = "probing" | "ready" | "converting" | "error";

interface Item {
  id: string;
  path: string;
  stem: string;
  state: State;
  error?: string;
  info?: MediaInfo;
  tags: TagInfo;
  frac: number;
  /** The last conversion and what it was made from (preset + tags), so a second send does not redo it. */
  result?: MediaConverted;
  resultKey?: string;
  convId?: string;
  /** A queued upload still needs the temp file: do not delete it. */
  sending: boolean;
  note?: string;
  ui?: { row: HTMLElement; sub: HTMLElement; status: HTMLElement; fill: HTMLElement; meter: HTMLElement; target: HTMLElement; cancel: HTMLButtonElement; remove: HTMLButtonElement };
}

export function mountMedia(el: HTMLElement, ctx: AppCtx) {
  const api = ctx.api;
  let items: Item[] = [];
  let preset: MediaPreset = "small";
  let saveMode: "next" | "folder" = "next";
  let saveFolder: string | null = null;
  let busy = false;
  let seq = 0;

  const key = (it: Item) => `${preset}|${JSON.stringify(it.tags)}`;
  const find = (id: string) => items.find((i) => i.convId === id);

  // ---- layout ----
  const drop = h("section", { class: "card media-drop" },
    h("div", { class: "media-drop-in" },
      svgIcon(ICON.music, 30),
      h("div", null,
        h("strong", null, "Drop music here"),
        h("div", { class: "muted" }, "MP3, WAV, FLAC, OGG, M4A or AAC. One file or many."),
      ),
      h("button", { class: "btn primary", onclick: () => void choose() }, svgIcon(ICON.upload), "Choose files..."),
    ),
  );

  const presetBox = h("div", { class: "seg media-presets" });
  const presetHint = h("div", { class: "muted" });
  const listBox = h("div", { class: "media-list" });
  const summary = h("div", { class: "muted media-summary" });
  const sendBtn = h("button", { class: "btn primary", onclick: () => void sendAll() }, svgIcon(ICON.upload), "Send to Cardputer");
  const saveBtn = h("button", { class: "btn", onclick: () => void saveAll() }, svgIcon(ICON.download), "Save to PC");
  const clearBtn = h("button", { class: "btn", onclick: () => removeAll() }, "Clear list");
  const modeSel = h("select", { class: "input media-select", "aria-label": "Where to save" },
    h("option", { value: "next" }, "Save next to the original"),
    h("option", { value: "folder" }, "Save in a folder I choose"),
  );
  const folderLbl = h("span", { class: "muted media-folder" });
  const hint = h("div", { class: "muted media-conn" });

  modeSel.addEventListener("change", () => {
    saveMode = modeSel.value as "next" | "folder";
    renderActions();
  });

  el.append(
    drop,
    h("section", { class: "card" },
      h("div", { class: "card-head" }, h("h2", null, "Quality")),
      presetBox,
      presetHint,
    ),
    h("section", { class: "card media-files" },
      h("div", { class: "card-head" }, h("h2", null, "Files"), summary),
      listBox,
      h("div", { class: "media-actions" }, sendBtn, saveBtn, modeSel, folderLbl, h("span", { class: "grow" }), clearBtn),
      hint,
    ),
  );

  function renderPresets() {
    clear(presetBox);
    for (const p of PRESETS) {
      const b = h("button", { class: `seg-btn${p.id === preset ? " active" : ""}`, title: p.hint, disabled: busy }, p.label);
      b.addEventListener("click", () => {
        preset = p.id;
        renderPresets();
        items.forEach(refreshRow);
        renderActions();
      });
      presetBox.append(b);
    }
    presetHint.textContent = PRESETS.find((p) => p.id === preset)!.hint;
  }

  // ---- adding files ----
  async function choose() {
    const paths = await api.pickAudioFiles();
    if (paths.length) await add(paths);
  }

  async function add(paths: string[]) {
    const fresh: Item[] = [];
    for (const path of paths) {
      if (items.some((i) => i.path === path)) continue;
      const it: Item = { id: `m${Date.now().toString(36)}${++seq}`, path, stem: stemOf(path), state: "probing", tags: mergeTags({}, stemOf(path)), frac: 0, sending: false };
      items.push(it);
      fresh.push(it);
    }
    renderList();
    for (const it of fresh) {
      try {
        if (!hasAudioExtension(it.path)) {
          const st = await api.localFileInfo(it.path).catch(() => null);
          if (st?.is_dir) throw { code: "media", message: "This is a folder. Drop the music files themselves." };
        }
        const info = await api.mediaProbe(it.path);
        it.info = info;
        it.tags = mergeTags(info.tags, it.stem);
        it.state = "ready";
      } catch (e) {
        it.state = "error";
        it.error = friendly(e);
      }
      renderList();
    }
  }

  function removeItem(it: Item) {
    if (it.state === "converting") return;
    items = items.filter((i) => i !== it);
    discard(it);
    renderList();
  }

  function removeAll() {
    for (const it of [...items]) if (it.state !== "converting") removeItem(it);
  }

  function discard(it: Item) {
    if (it.result && !it.sending) void api.mediaDiscard(it.result.outPath).catch(() => {});
    if (!it.sending) {
      it.result = undefined;
      it.resultKey = undefined;
    }
  }

  // ---- list rendering ----
  function targetPath(it: Item): string {
    return devicePathFor(it.tags, it.stem);
  }

  function sizeText(it: Item): string {
    const info = it.info;
    if (!info) return "";
    if (it.result && it.resultKey === key(it)) {
      const r = it.result;
      return `${formatBytes(info.size)} → ${formatBytes(r.size)} (${r.copied ? "copied unchanged" : `${r.channels === 1 ? "mono" : "stereo"} ${r.kbps} kbps ${r.rate / 1000} kHz`}), upload about ${formatUploadTime(r.size)}${r.lowered ? ", level lowered to avoid clipping" : ""}`;
    }
    const est = estimateSize(preset, info.durationMs, info.isMp3, info.size);
    return `${formatBytes(info.size)} → about ${formatBytes(est)}, upload about ${formatUploadTime(est)}`;
  }

  function refreshRow(it: Item) {
    const u = it.ui;
    if (!u) return;
    const info = it.info;
    u.sub.textContent = info
      ? `${info.format}, ${formatDuration(info.durationMs)}, ${info.channels === 1 ? "mono" : info.channels === 2 ? "stereo" : `${info.channels} ch`} ${(info.rate / 1000).toFixed(info.rate % 1000 ? 1 : 0)} kHz. ${sizeText(it)}`
      : "";
    u.target.textContent = it.state === "ready" || it.state === "converting" ? `Cardputer: ${targetPath(it)}` : "";
    const run = it.state === "converting";
    u.meter.classList.toggle("hidden", !run);
    u.fill.style.width = `${formatPercent(it.frac, 1)}%`;
    u.cancel.classList.toggle("hidden", !run);
    u.remove.disabled = run;
    u.status.className = `media-status${it.state === "error" ? " bad" : it.note ? " good" : ""}`;
    u.status.textContent = it.state === "probing" ? "Reading..." : it.state === "error" ? it.error ?? "Failed" : run ? `Converting ${formatPercent(it.frac, 1)}%` : it.note ?? "";
  }

  function renderList() {
    clear(listBox);
    if (!items.length) listBox.append(h("div", { class: "empty" }, "No files yet. Drop some music on this window or press Choose files."));
    for (const it of items) {
      const inTitle = h("input", { class: "input media-in", value: it.tags.title, placeholder: "Title", "aria-label": "Title" });
      const inArtist = h("input", { class: "input media-in", value: it.tags.artist, placeholder: "Artist (folder name)", "aria-label": "Artist" });
      const inAlbum = h("input", { class: "input media-in", value: it.tags.album, placeholder: "Album", "aria-label": "Album" });
      const bind = (inp: HTMLInputElement, f: (v: string) => void) =>
        inp.addEventListener("input", () => {
          f(inp.value);
          refreshRow(it);
        });
      bind(inTitle, (v) => (it.tags.title = v));
      bind(inArtist, (v) => (it.tags.artist = v));
      bind(inAlbum, (v) => (it.tags.album = v));
      const editable = it.state === "ready";
      const fill = h("div", { class: "meter-fill" });
      const meter = h("div", { class: "meter hidden" }, fill);
      const status = h("div", { class: "media-status" });
      const sub = h("div", { class: "muted media-sub" });
      const target = h("div", { class: "muted media-target" });
      const cancel = h("button", { class: "btn", onclick: () => it.convId && void api.cancelTransfer(it.convId) }, "Cancel");
      const remove = h("button", { class: "icon-btn", title: "Remove from the list", "aria-label": "Remove", onclick: () => removeItem(it) }, svgIcon(ICON.x));
      const row = h("div", { class: `media-row ${it.state}` },
        h("div", { class: "media-main" },
          h("div", { class: "media-name" }, svgIcon(ICON.music), h("span", { class: "nm" }, it.info?.name ?? it.stem)),
          sub,
          editable ? h("div", { class: "media-tags" }, inTitle, inArtist, inAlbum) : null,
          target,
          meter,
          status,
        ),
        h("div", { class: "media-side" }, cancel, remove),
      );
      it.ui = { row, sub, status, fill, meter, target, cancel, remove };
      listBox.append(row);
      refreshRow(it);
    }
    renderActions();
  }

  function renderActions() {
    const ready = items.filter((i) => i.state === "ready");
    const connected = ctx.connected();
    const hasSd = connected && !!ctx.hello().sd;
    sendBtn.disabled = busy || !ready.length || !hasSd;
    saveBtn.disabled = busy || !ready.length;
    clearBtn.disabled = busy || !items.length;
    modeSel.disabled = busy;
    folderLbl.textContent = saveMode === "folder" ? (saveFolder ?? "No folder chosen yet") : "";
    hint.textContent = !connected
      ? "Connect your Cardputer (Device tab) to send music to it. Saving to the PC works without it."
      : !hasSd
        ? "The Cardputer has no microSD card in it, so there is nowhere to put music."
        : `Music goes to ${MUSIC_ROOT}/<artist>/<title>.mp3 on the card.`;
    const est = ready.reduce((n, i) => n + (i.result && i.resultKey === key(i) ? i.result.size : estimateSize(preset, i.info!.durationMs, i.info!.isMp3, i.info!.size)), 0);
    summary.textContent = ready.length ? `${ready.length} file${ready.length === 1 ? "" : "s"}, about ${formatBytes(est)}, upload about ${formatUploadTime(est)}` : "";
  }

  // ---- conversion ----
  async function convert(it: Item): Promise<MediaConverted> {
    if (it.result && it.resultKey === key(it)) return it.result;
    discard(it);
    it.state = "converting";
    it.frac = 0;
    it.note = undefined;
    it.convId = `c${Date.now().toString(36)}${++seq}`;
    refreshRow(it);
    try {
      const k = key(it);
      const r = await api.mediaConvert(it.convId, it.path, preset, { ...it.tags });
      it.result = r;
      it.resultKey = k;
      return r;
    } finally {
      it.state = "ready";
      it.convId = undefined;
      refreshRow(it);
    }
  }

  const unProgress = api.onMediaProgress((id, frac) => {
    const it = find(id);
    if (!it) return;
    it.frac = frac;
    refreshRow(it);
  });

  function setBusy(b: boolean) {
    busy = b;
    renderPresets();
    renderActions();
  }

  function fail(it: Item, e: unknown) {
    const a = toApiError(e);
    it.note = a.code === "cancelled" ? "Cancelled" : undefined;
    if (a.code !== "cancelled") {
      it.state = "error";
      it.error = friendly(e);
      renderList();
      toast(`${it.info?.name ?? it.stem}: ${friendly(e)}`, "error");
    } else refreshRow(it);
  }

  // ---- send to the device ----
  async function dirEntries(dir: string): Promise<Set<string> | null> {
    try {
      return new Set((await api.ls(dir)).map((e) => e.n.toLowerCase()));
    } catch {
      return null;
    }
  }

  async function ensureDir(dir: string): Promise<Set<string>> {
    let names = await dirEntries(dir);
    if (!names) {
      await api.mkdir(dir);
      names = new Set();
    }
    return names;
  }

  async function sendAll() {
    if (busy) return;
    if (!ctx.connected()) {
      toast("Connect your Cardputer first (Device tab).", "error");
      return;
    }
    if (!ctx.hello().sd) {
      toast("The Cardputer has no microSD card.", "error");
      return;
    }
    const todo = items.filter((i) => i.state === "ready");
    if (!todo.length) return;
    setBusy(true);
    let sent = 0;
    try {
      await ensureDir(MUSIC_ROOT);
      const used = new Set<string>();
      const dirs = new Map<string, Set<string>>();
      for (const it of todo) {
        const path = devicePathFor(it.tags, it.stem, used);
        const dir = path.slice(0, path.lastIndexOf("/"));
        const name = path.slice(path.lastIndexOf("/") + 1);
        try {
          let names = dirs.get(dir);
          if (!names) {
            names = await ensureDir(dir);
            dirs.set(dir, names);
          }
          if (names.has(name.toLowerCase())) {
            const ok = await confirmDialog({ title: "Replace this song?", body: h("div", null, h("code", null, path), " is already on the Cardputer."), ok: "Replace", cancel: "Skip", danger: true });
            if (!ok) {
              it.note = "Skipped (already on the Cardputer)";
              refreshRow(it);
              continue;
            }
          }
          const r = await convert(it);
          it.sending = true;
          it.note = "Waiting to upload...";
          refreshRow(it);
          ctx.queue.add({
            kind: "put",
            name,
            total: r.size,
            run: async (id) => {
              it.note = "Uploading...";
              refreshRow(it);
              try {
                const n = await api.putFile(id, r.outPath, path);
                it.note = `Sent to ${path}`;
                return n;
              } catch (e) {
                it.note = toApiError(e).code === "cancelled" ? "Upload cancelled" : `Upload failed: ${friendly(e)}`;
                throw e;
              } finally {
                it.sending = false;
                if (it.result === r) {
                  it.result = undefined;
                  it.resultKey = undefined;
                }
                void api.mediaDiscard(r.outPath).catch(() => {});
                refreshRow(it);
                renderActions();
              }
            },
            cancel: (id) => api.cancelTransfer(id),
          });
          sent++;
        } catch (e) {
          fail(it, e);
          if (toApiError(e).code === "cancelled") break;
          if (["nosd", "disconnected", "timeout"].includes(toApiError(e).code)) break;
        }
      }
    } catch (e) {
      toast(friendly(e), "error");
    } finally {
      setBusy(false);
    }
    if (sent) toast(`${sent} song${sent === 1 ? "" : "s"} queued for upload. Watch the Transfers bar below.`, "ok");
  }

  // ---- save to the PC ----
  async function saveAll() {
    if (busy) return;
    const todo = items.filter((i) => i.state === "ready");
    if (!todo.length) return;
    if (saveMode === "folder" && !saveFolder) {
      saveFolder = await api.pickFolder();
      renderActions();
      if (!saveFolder) return;
    }
    setBusy(true);
    let saved = 0;
    const used = new Set<string>();
    try {
      for (const it of todo) {
        try {
          const dir = saveMode === "folder" ? saveFolder! : dirOf(it.path);
          let name = localNameFor(it.tags, it.stem);
          let dest = joinLocal(dir, name);
          // Never write over the file we are converting from: pick another name instead of asking.
          if (dest.toLowerCase() === it.path.toLowerCase()) {
            name = name.replace(/\.mp3$/, " (converted).mp3");
            dest = joinLocal(dir, name);
          }
          let n = 2;
          while (used.has(dest.toLowerCase())) dest = joinLocal(dir, name.replace(/\.mp3$/, ` (${n++}).mp3`));
          used.add(dest.toLowerCase());
          let overwrite = false;
          if (await api.localExists(dest)) {
            const ok = await confirmDialog({ title: "Replace this file?", body: h("div", null, h("code", null, dest), " already exists."), ok: "Replace", cancel: "Skip", danger: true });
            if (!ok) {
              it.note = "Skipped (file exists)";
              refreshRow(it);
              continue;
            }
            overwrite = true;
          }
          const r = await convert(it);
          await api.mediaSave(r.outPath, dest, overwrite);
          discard(it);
          it.note = `Saved to ${dest}`;
          refreshRow(it);
          saved++;
        } catch (e) {
          fail(it, e);
          if (toApiError(e).code === "cancelled") break;
        }
      }
    } finally {
      setBusy(false);
    }
    if (saved) toast(`${saved} file${saved === 1 ? "" : "s"} saved.`, "ok");
  }

  // ---- drag and drop ----
  let unDrop: (() => void) | null = null;
  void api.onFileDrop((paths, over) => {
    if (el.offsetParent === null) return;
    drop.classList.toggle("dropping", over);
    if (paths.length && !busy) void add(paths);
  }).then((u) => (unDrop = u));

  // The device can come and go while this tab keeps its list: keep the Send button honest.
  const timer = window.setInterval(() => {
    if (el.offsetParent !== null) renderActions();
  }, 1500);

  renderPresets();
  renderList();
  return () => {
    unDrop?.();
    void unProgress.then((u) => u());
    clearInterval(timer);
    for (const it of items) discard(it);
  };
}
