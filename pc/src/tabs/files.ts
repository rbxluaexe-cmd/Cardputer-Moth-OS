import type { AppCtx } from "../ctx.ts";
import { clear, h, ICON, svgIcon } from "../lib/dom.ts";
import { friendly } from "../lib/errors.ts";
import { formatBytes, formatDate } from "../lib/format.ts";
import { breadcrumbs, join, localBaseName, parent, ROOTS, validateName } from "../lib/paths.ts";
import { sortEntries, type SortKey, type SortSpec } from "../lib/sort.ts";
import { confirmDialog, promptDialog, toast } from "../lib/ui.ts";
import type { Df, Entry } from "../types.ts";

export function mountFiles(el: HTMLElement, ctx: AppCtx): () => void {
  const api = ctx.api;
  let cwd = "/data";
  let entries: Entry[] = [];
  let sort: SortSpec = { key: "name", desc: false };
  let df: Df | null = null;
  let loading = false;
  let unDrop: (() => void) | null = null;

  const hasSd = () => !!ctx.hello().sd;

  const rootTabs = h("div", { class: "seg" });
  const crumbs = h("div", { class: "crumbs" });
  const space = h("div", { class: "space" });
  const list = h("div", { class: "filelist" });
  const dropHint = h("div", { class: "drop-hint" }, svgIcon(ICON.upload, 28), h("div", null, "Drop files to upload here"));
  const wrap = h("section", { class: "card files" });

  async function load(path = cwd) {
    loading = true;
    renderList();
    try {
      const [e, d] = await Promise.all([api.ls(path), api.df().catch(() => df)]);
      cwd = path;
      entries = e;
      df = d;
    } catch (e) {
      toast(friendly(e), "error");
    }
    loading = false;
    renderAll();
  }

  function renderRoots() {
    clear(rootTabs);
    for (const r of ROOTS) {
      const disabled = r.id === "sd" && !hasSd();
      const active = cwd === r.path || cwd.startsWith(r.path + "/");
      rootTabs.append(
        h("button", { class: `seg-btn${active ? " active" : ""}`, disabled, title: disabled ? "No SD card in the device" : "", onclick: () => void load(r.path) }, r.label),
      );
    }
  }

  function renderCrumbs() {
    clear(crumbs);
    const cs = breadcrumbs(cwd);
    cs.forEach((c, i) => {
      if (i) crumbs.append(h("span", { class: "crumb-sep" }, "/"));
      crumbs.append(i === cs.length - 1 ? h("span", { class: "crumb current" }, c.label) : h("button", { class: "crumb", onclick: () => void load(c.path) }, c.label));
    });
  }

  function renderSpace() {
    clear(space);
    const s = cwd.startsWith("/sd") ? df?.sd : df?.data;
    if (!s || !s.total) return;
    const used = Math.max(0, Math.min(1, 1 - s.free / s.total));
    space.append(h("div", { class: "meter" }, h("div", { class: "meter-fill", style: `width:${(used * 100).toFixed(1)}%` })), h("span", null, `${formatBytes(s.free)} free of ${formatBytes(s.total)}`));
  }

  function sortHead(key: SortKey, label: string, cls = "") {
    const on = sort.key === key;
    return h("button", { class: `th ${cls}${on ? " on" : ""}`, onclick: () => { sort = { key, desc: on ? !sort.desc : false }; renderList(); } }, label, on ? (sort.desc ? " ▾" : " ▴") : "");
  }

  function renderList() {
    clear(list);
    list.append(h("div", { class: "tr head" }, sortHead("name", "Name", "c-name"), sortHead("size", "Size", "c-size"), sortHead("date", "Modified", "c-date"), h("span", { class: "c-act" })));
    if (cwd !== "/data" && cwd !== "/sd") {
      list.append(h("div", { class: "tr up", onclick: () => void load(parent(cwd)) }, h("span", { class: "c-name" }, svgIcon(ICON.up), " .."), h("span", { class: "c-size" }), h("span", { class: "c-date" }), h("span", { class: "c-act" })));
    }
    if (loading && !entries.length) list.append(h("div", { class: "empty" }, "Loading..."));
    else if (!entries.length) list.append(h("div", { class: "empty" }, "This folder is empty. Drop files here or press Upload."));
    for (const e of sortEntries(entries, sort)) {
      const full = join(cwd, e.n);
      const row = h("div", { class: "tr", tabindex: "0" },
        h("span", { class: "c-name" }, svgIcon(e.d ? ICON.folder : /\.(jrt|wav|mp3|ogg|flac)$/i.test(e.n) ? ICON.music : ICON.file), h("span", { class: "nm" }, e.n)),
        h("span", { class: "c-size" }, e.d ? "" : formatBytes(e.s)),
        h("span", { class: "c-date" }, formatDate(e.t)),
        h("span", { class: "c-act" },
          e.d ? null : iconBtn(ICON.download, "Download", () => void download(e)),
          iconBtn(ICON.edit, "Rename", () => void rename(e)),
          iconBtn(ICON.trash, "Delete", () => void remove(e), "danger"),
        ),
      );
      row.addEventListener("dblclick", () => { if (e.d) void load(full); });
      list.append(row);
    }
  }

  function iconBtn(icon: string, title: string, fn: () => void, cls = "") {
    const b = h("button", { class: `icon-btn ${cls}`, title, "aria-label": title }, svgIcon(icon));
    b.addEventListener("click", (ev) => { ev.stopPropagation(); fn(); });
    return b;
  }

  function renderAll() {
    renderRoots();
    renderCrumbs();
    renderSpace();
    renderList();
  }

  const exists = (name: string) => entries.some((e) => e.n.toLowerCase() === name.toLowerCase());

  async function download(e: Entry) {
    const dest = await api.pickSavePath(e.n);
    if (!dest) return;
    const devicePath = join(cwd, e.n);
    ctx.queue.add({
      kind: "get",
      name: e.n,
      total: e.s,
      run: (id) => api.getFile(id, devicePath, dest, e.s),
      cancel: (id) => api.cancelTransfer(id),
      onDone: () => toast(`Saved ${e.n}`, "ok"),
    });
  }

  async function upload(paths: string[]) {
    const dir = cwd;
    if (dir === "/") return;
    for (const p of paths) {
      try {
        const info = await api.localFileInfo(p);
        const name = localBaseName(p);
        if (info.is_dir) {
          toast(`"${name}" is a folder. Folders are not uploaded yet; add its files instead.`, "error");
          continue;
        }
        const bad = validateName(name);
        if (bad) {
          toast(`"${name}": ${bad}`, "error");
          continue;
        }
        if (exists(name)) {
          const ok = await confirmDialog({ title: "Replace file?", body: `"${name}" already exists in this folder. The old copy is kept until the new one has arrived complete.`, ok: "Replace", danger: true });
          if (!ok) continue;
        }
        ctx.queue.add({
          kind: "put",
          name,
          total: info.size,
          run: (id) => api.putFile(id, p, join(dir, name)),
          cancel: (id) => api.cancelTransfer(id),
          onDone: () => { if (cwd === dir) void load(dir); },
        });
      } catch (e) {
        toast(friendly(e), "error");
      }
    }
  }

  async function rename(e: Entry) {
    const v = await promptDialog({
      title: "Rename",
      label: "New name",
      value: e.n,
      ok: "Rename",
      validate: (x) => validateName(x) ?? (x !== e.n && exists(x) ? "That name is already used here." : null),
    });
    if (v === null || v === e.n) return;
    try {
      await api.mv(join(cwd, e.n), join(cwd, v));
      await load();
    } catch (err) {
      toast(friendly(err), "error");
    }
  }

  async function remove(e: Entry) {
    const ok = await confirmDialog({
      title: e.d ? "Delete folder?" : "Delete file?",
      body: e.d ? `"${e.n}" will be deleted. Only empty folders can be deleted.` : `"${e.n}" will be deleted from the device. This cannot be undone.`,
      ok: "Delete",
      danger: true,
    });
    if (!ok) return;
    try {
      await api.rm(join(cwd, e.n));
      await load();
    } catch (err) {
      toast(e.d ? "The folder could not be deleted. Is it empty?" : friendly(err), "error");
    }
  }

  async function newFolder() {
    const v = await promptDialog({ title: "New folder", label: "Folder name", ok: "Create", validate: (x) => validateName(x) ?? (exists(x) ? "That name is already used here." : null) });
    if (!v) return;
    try {
      await api.mkdir(join(cwd, v));
      await load();
    } catch (err) {
      toast(friendly(err), "error");
    }
  }

  wrap.append(
    h("div", { class: "files-bar" },
      rootTabs,
      h("div", { class: "row" },
        h("button", { class: "btn primary", onclick: async () => upload(await api.pickUploadFiles()) }, svgIcon(ICON.upload), "Upload"),
        h("button", { class: "btn", onclick: () => void newFolder() }, svgIcon(ICON.newfolder), "New folder"),
        h("button", { class: "btn", onclick: () => void load() }, svgIcon(ICON.refresh), "Refresh"),
      ),
    ),
    h("div", { class: "files-sub" }, crumbs, space),
    list,
    dropHint,
  );
  el.append(wrap);

  void api.onFileDrop((paths, over) => {
    if (el.offsetParent === null) return;
    wrap.classList.toggle("dropping", over);
    if (paths.length) void upload(paths);
  }).then((u) => (unDrop = u));

  renderAll();
  void load("/data");
  return () => unDrop?.();
}
