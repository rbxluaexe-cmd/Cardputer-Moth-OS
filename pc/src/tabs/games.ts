// The Games tab: projects (Documents/JANUS Games), scene editor, script editor, packaging and Send to device.
import type { AppCtx } from "../ctx.ts";
import { defaultScene, type Scene } from "../games/model.ts";
import { serializeScene } from "../games/project.ts";
import {
  buildPackage, checkFileStem, checkProjectName, DEVICE_GAMES, luacName, NEW_GAME_NAME, NEW_MICROBIT_NAME, newGameFiles, newMicrobitFiles, newScratchFiles, sendPackage, type GameMeta, type Package,
} from "../games/project.ts";
import { loadProject, Saver, scenePath, sceneText, scriptPath, type OpenProject } from "../games/session.ts";
import type { ScenePane } from "../games/scenepane.ts";
import type { ScriptPane } from "../games/scriptpane.ts";
import { clear, h } from "../lib/dom.ts";
import { friendly } from "../lib/errors.ts";
import { formatBytes } from "../lib/format.ts";
import { confirmDialog, promptDialog, toast } from "../lib/ui.ts";
import type { ProjectInfo } from "../types.ts";

export function mountGames(el: HTMLElement, ctx: AppCtx) {
  const api = ctx.api;
  let closeProject: (() => Promise<void>) | null = null;

  const root = h("div", { class: "g-root" });
  el.append(root);
  void showList();

  // ---------------------------------------------------------------- project list
  async function showList() {
    if (closeProject) await closeProject();
    closeProject = null;
    clear(root);
    const box = h("div", { class: "g-projects" });
    root.append(
      h("section", { class: "card" },
        h("div", { class: "card-head" }, h("h2", null, "Your games"),
          h("div", { class: "row" },
            h("button", { class: "btn", title: "Convert a Scratch 3 project (.sb3) into a Moth OS game", onclick: () => pickSb3.click() }, "Import Scratch"),
            h("button", { class: "btn", title: "A MicroPython program for the BBC micro:bit, converted to run on the Cardputer", onclick: () => void create(true) }, "New micro:bit project"),
            h("button", { class: "btn primary", onclick: () => void create() }, "New game"))),
        h("p", { class: "muted", id: "g-root-path" }, "Games are folders in Documents/Moth Games."),
        box,
      ),
    );
    api.gamesRoot().then((p) => {
      const n = root.querySelector("#g-root-path");
      if (n) n.textContent = `Games are folders in ${p}`;
    }).catch(() => {});
    let projects: ProjectInfo[] = [];
    try {
      projects = await api.gamesList();
    } catch (e) {
      box.append(h("div", { class: "notice" }, friendly(e)));
      return;
    }
    if (!projects.length) box.append(h("div", { class: "muted" }, "No games yet. Press New game to start with a ground, a ball and a script."));
    for (const p of projects) {
      box.append(
        h("div", { class: "g-project" },
          h("div", null, h("strong", null, p.name), h("div", { class: "muted" }, p.modified ? `Changed ${new Date(p.modified * 1000).toLocaleString()}` : "")),
          h("div", { class: "row" },
            h("button", { class: "btn primary", onclick: () => void open(p.name) }, "Open"),
            h("button", { class: "btn", onclick: () => void rename(p.name) }, "Rename"),
            h("button", { class: "btn danger", onclick: () => void remove(p.name) }, "Delete"),
          ),
        ),
      );
    }
  }

  // ---------------------------------------------------------------- Scratch import
  const pickSb3 = h("input", { type: "file", accept: ".sb3", class: "hidden" }) as HTMLInputElement;
  el.append(pickSb3);
  pickSb3.addEventListener("change", () => {
    const f = pickSb3.files?.[0];
    pickSb3.value = "";
    if (f) void importScratch(f);
  });

  async function importScratch(file: File) {
    const { importSb3 } = await import("../convert/scratch.ts");
    const { rasterize } = await import("../convert/raster.ts");
    const base = file.name.replace(/\.sb3$/i, "").replace(/[\\/:*?"<>|]/g, "").trim().slice(0, 40) || "Scratch game";
    toast(`Converting ${file.name}...`, "info");
    let r;
    try {
      r = await importSb3(new Uint8Array(await file.arrayBuffer()), rasterize, base);
    } catch (e) {
      toast(`Could not read ${file.name}: ${friendly(e)}`, "error");
      return;
    }
    if (!r.ok) {
      await confirmDialog({
        title: "This Scratch project cannot be converted",
        body: h("div", null, h("ul", null, ...r.problems.map((p) => h("li", null, `${p.where}: ${p.message}`))), h("p", { class: "muted" }, "See docs/SCRATCH.md for what Moth OS can run.")),
        ok: "OK",
      });
      return;
    }
    const name = await promptDialog({
      title: "Import Scratch project", label: "Game name", value: base, ok: "Create",
      validate: checkProjectName,
    });
    if (!name) return;
    try {
      await api.gamesCreate(name, newScratchFiles(name, r.main, r.sheet));
    } catch (e) {
      toast(friendly(e), "error");
      return;
    }
    if (r.warnings.length) {
      await confirmDialog({
        title: "Converted, with differences",
        body: h("div", null, h("p", null, `${r.stats.sprites} sprites, ${r.stats.costumes} costumes (${formatBytes(r.stats.sheetBytes)} of pictures). On the Cardputer:`), h("ul", null, ...r.warnings.map((w) => h("li", null, w)))),
        ok: "Open the game",
      });
    }
    await open(name);
  }

  async function create(microbit = false) {
    const name = await promptDialog({ title: microbit ? "New micro:bit project" : "New game", label: "Name", value: microbit ? NEW_MICROBIT_NAME : NEW_GAME_NAME, ok: "Create", validate: checkProjectName });
    if (!name) return;
    try {
      await api.gamesCreate(name, microbit ? newMicrobitFiles(name) : newGameFiles(name));
      await open(name);
    } catch (e) {
      toast(friendly(e), "error");
    }
  }

  async function rename(old: string) {
    const name = await promptDialog({ title: "Rename game", label: "New name", value: old, ok: "Rename", validate: (v) => checkProjectName(v) ?? null });
    if (!name || name === old) return;
    try {
      await api.gamesRename(old, name);
      await showList();
    } catch (e) {
      toast(friendly(e), "error");
    }
  }

  async function remove(name: string) {
    const where = await api.gamesRoot().catch(() => "Documents/Moth Games");
    const ok = await confirmDialog({
      title: `Delete "${name}"?`,
      body: h("div", null, h("p", null, "This deletes the game's folder with its scenes and scripts. It cannot be undone."), h("p", { class: "muted" }, `${where}\\${name}`), h("p", { class: "muted" }, "Nothing else is touched, and the copy on the Cardputer stays.")),
      ok: "Delete game",
      danger: true,
    });
    if (!ok) return;
    try {
      await api.gamesDelete(name);
      toast(`Deleted ${name}.`, "ok");
    } catch (e) {
      toast(friendly(e), "error");
    }
    await showList();
  }

  // ---------------------------------------------------------------- one project
  async function open(name: string) {
    if (closeProject) await closeProject();
    closeProject = null;
    clear(root);
    root.append(h("div", { class: "muted" }, "Opening..."));
    let project: OpenProject;
    try {
      project = await loadProject(api, name);
    } catch (e) {
      toast(friendly(e), "error");
      return showList();
    }
    if (!project.scenes.size) {
      const sc = defaultScene("main");
      project.scenes.set("main", sc);
      await api.gamesWrite(name, scenePath("main"), sceneText(sc)).catch(() => {});
    }
    if (!project.scenes.has(project.meta.start)) project.meta.start = [...project.scenes.keys()].sort()[0];
    let curScene = project.scenes.has("main") ? "main" : project.meta.start;
    const microbit = !!project.meta.microbit;
    const scratch = !!project.meta.scratch;
    const saver = new Saver(api, name);
    const saveMeta = () => saver.schedule("game.json", () => JSON.stringify(project.meta, null, 2) + "\n");

    const saveState = h("span", { class: "muted g-save" }, "Saved");
    saver.onState = () => {
      saveState.textContent = saver.state === "saved" ? "Saved" : saver.state === "saving" ? "Saving..." : `Not saved: ${saver.error}`;
      saveState.classList.toggle("bad", saver.state === "error");
    };

    let scenePane: ScenePane | null = null;
    let scriptPane: ScriptPane | null = null;
    const panes = new Map<string, HTMLElement>();
    const tabs = h("div", { class: "seg" });
    const body = h("div", { class: "g-bodywrap" });
    let active = microbit || scratch ? "scripts" : "scene";

    const sceneSel = h("select", { class: "input media-select", "aria-label": "Scene" });
    const sceneBar = h("div", { class: "g-scenebar" });
    const renderSceneSel = () => {
      clear(sceneSel);
      for (const s of [...project.scenes.keys()].sort()) sceneSel.append(h("option", { value: s, selected: s === curScene }, s === project.meta.start ? `${s} (start)` : s));
    };
    sceneSel.addEventListener("change", () => {
      curScene = sceneSel.value;
      scenePane?.reload();
    });
    sceneBar.append(
      h("span", { class: "muted" }, "Scene"), sceneSel,
      h("button", { class: "btn", onclick: () => void newScene() }, "New scene"),
      h("button", { class: "btn", title: "The device starts with this scene", onclick: () => { project.meta.start = curScene; saveMeta(); renderSceneSel(); } }, "Make start scene"),
    );

    async function newScene() {
      const stem = await promptDialog({
        title: "New scene", label: "Name", value: "level2", ok: "Create",
        validate: (v) => checkFileStem(v) ?? (project.scenes.has(v) ? "That scene exists" : null),
      });
      if (!stem) return;
      const sc = defaultScene(stem);
      project.scenes.set(stem, sc);
      curScene = stem;
      saver.schedule(scenePath(stem), () => sceneText(sc));
      renderSceneSel();
      scenePane?.reload();
    }

    const sceneHost = {
      getScene: (): Scene => project.scenes.get(curScene)!,
      changed: () => {
        const s = curScene;
        saver.schedule(scenePath(s), () => sceneText(project.scenes.get(s)!));
      },
    };

    async function ensure(tab: string) {
      if (panes.has(tab)) return;
      if (tab === "scene") {
        const { createScenePane } = await import("../games/scenepane.ts");
        scenePane = await createScenePane(sceneHost);
        panes.set(tab, h("div", { class: "g-tabpane" }, sceneBar, scenePane.el));
      } else if (tab === "scripts") {
        const { createScriptPane } = await import("../games/scriptpane.ts");
        scriptPane = await createScriptPane({
          api,
          docs: microbit ? "microbit" : scratch ? "scratch" : "game",
          scripts: project.scripts,
          changed: (f) => saver.schedule(scriptPath(f), () => project.scripts.get(f) ?? ""),
          removed: (f) => void api.gamesRemoveFile(name, scriptPath(f)).catch((e) => toast(friendly(e), "error")),
        });
        panes.set(tab, h("div", { class: "g-tabpane" }, scriptPane.el));
      } else if (tab === "game") {
        panes.set(tab, h("div", { class: "g-tabpane" }, gamePane()));
      } else {
        panes.set(tab, h("div", { class: "g-tabpane" }, sendPane()));
      }
      body.append(panes.get(tab)!);
    }

    async function show(tab: string) {
      active = tab;
      renderTabs();
      try {
        await ensure(tab);
      } catch (e) {
        toast(`Could not open this tab: ${friendly(e)}`, "error");
      }
      for (const [id, p] of panes) p.hidden = id !== active;
      if (tab === "scene") { renderSceneSel(); scenePane?.shown(); }
      if (tab === "scripts") scriptPane?.shown();
      if (tab === "send") refreshSend?.();
    }

    function renderTabs() {
      clear(tabs);
      const list = microbit ? [["scripts", "Program"], ["game", "Game"], ["send", "Send to device"]]
        : scratch ? [["scripts", "Scripts"], ["game", "Game"], ["send", "Send to device"]]
        : [["scene", "Scene"], ["scripts", "Scripts"], ["game", "Game"], ["send", "Send to device"]];
      for (const [id, label] of list) {
        const b = h("button", { class: `seg-btn${active === id ? " active" : ""}` }, label);
        b.addEventListener("click", () => void show(id));
        tabs.append(b);
      }
    }

    // ---- Game tab (game.json) ----
    function gamePane(): HTMLElement {
      const m = project.meta;
      const text = (key: "name" | "author" | "version", label: string) => {
        const i = h("input", { class: "input", value: m[key], "aria-label": label });
        i.addEventListener("change", () => { m[key] = i.value.trim(); saveMeta(); });
        return h("label", { class: "field" }, h("span", null, label), i);
      };
      const start = h("select", { class: "input" });
      const script = h("select", { class: "input" });
      const fill = () => {
        clear(start);
        for (const s of [...project.scenes.keys()].sort()) start.append(h("option", { value: s, selected: s === m.start }, s));
        clear(script);
        const files = [...project.scripts.keys()].sort();
        for (const f of files) script.append(h("option", { value: luacName(f.replace(/\.py$/, ".luau")), selected: luacName(f.replace(/\.py$/, ".luau")) === m.script }, f));
        if (!files.length) script.append(h("option", { value: m.script }, "(no scripts yet)"));
      };
      start.addEventListener("change", () => { m.start = start.value; saveMeta(); });
      script.addEventListener("change", () => { m.script = script.value; saveMeta(); });
      const wrap = h("section", { class: "card g-gamecard" },
        h("h2", null, "Game"),
        h("p", { class: "muted" }, microbit ? "This becomes game.json on the device. A micro:bit project runs scripts/main.py, converted to Luau when you send it." : "This becomes game.json on the device."),
        text("name", "Name"), text("author", "Author"), text("version", "Version"),
        h("label", { class: "field" }, h("span", null, "Start scene"), start),
        h("label", { class: "field" }, h("span", null, "Main script"), script),
      );
      wrap.addEventListener("focusin", fill);
      fill();
      return wrap;
    }

    // ---- Send tab ----
    let refreshSend: (() => void) | null = null;
    function sendPane(): HTMLElement {
      const out = h("div", { class: "g-sendout" });
      const buildBtn = h("button", { class: "btn" }, "Check and build");
      const sendBtn = h("button", { class: "btn primary", disabled: true }, "Send to device");
      const hint = h("div", { class: "muted" });
      let pkg: Package | null = null;

      const setHint = () => {
        hint.textContent = ctx.connected()
          ? `Writes ${DEVICE_GAMES}/${name}/ on the Cardputer's card.`
          : "Connect the Cardputer first (the Device tab shows how). You can still build and check here.";
      };
      refreshSend = setHint;

      async function build(): Promise<Package | null> {
        await saver.flush();
        const input = {
          name,
          meta: { ...project.meta, name: project.meta.name || name } as GameMeta,
          scenes: [...project.scenes].map(([n, scene]) => ({ name: n, scene })),
          scripts: [...project.scripts].map(([n, source]) => ({ name: n, source })),
          data: [...project.data].map(([n, bytes]) => ({ name: n, bytes })),
        };
        return buildPackage(input, (s) => api.compileLuau(s), (s) => api.j3dExport(serializeScene(s)));
      }

      function show(p: Package) {
        clear(out);
        if (p.problems.length) {
          out.append(h("h3", null, "Fix these first"));
          for (const pr of p.problems) out.append(h("div", { class: "g-problem static" }, h("strong", null, `${pr.file}${pr.line ? ":" + pr.line : ""}`), " ", pr.message));
        } else {
          out.append(h("div", { class: "g-compile ok" }, "Everything compiles."));
        }
        const total = p.files.reduce((a, f) => a + f.bytes.length, 0);
        out.append(
          h("h3", null, `Package: ${p.files.length} files, ${formatBytes(total)}`),
          h("table", { class: "g-filetable" }, h("tbody", null, ...p.files.map((f) => h("tr", null, h("td", null, f.path), h("td", { class: "muted" }, formatBytes(f.bytes.length)))))),
        );
      }

      buildBtn.addEventListener("click", async () => {
        buildBtn.disabled = true;
        try {
          pkg = await build();
          if (pkg) show(pkg);
          sendBtn.disabled = !pkg || pkg.problems.length > 0;
        } catch (e) {
          toast(friendly(e), "error");
        } finally {
          buildBtn.disabled = false;
        }
      });

      sendBtn.addEventListener("click", async () => {
        if (!ctx.connected()) {
          toast("The Cardputer is not connected.", "error");
          return;
        }
        sendBtn.disabled = true;
        buildBtn.disabled = true;
        try {
          const p = await build();
          if (!p) return;
          show(p);
          if (p.problems.length) return;
          let exists = false;
          try {
            await api.ls(`${DEVICE_GAMES}/${name}`);
            exists = true;
          } catch { /* not there yet */ }
          if (exists && !(await confirmDialog({ title: "Replace the game on the device?", body: `${DEVICE_GAMES}/${name} already exists. Files with the same names are overwritten; other files stay.`, ok: "Replace" }))) return;
          const progress = h("div", { class: "muted" }, "Sending...");
          out.prepend(progress);
          const bytes = await sendPackage(api, name, p, (done, total, path) => (progress.textContent = path ? `Sending ${path} (${done + 1} of ${total})...` : "Done."));
          progress.remove();
          toast(`Sent ${p.files.length} files (${formatBytes(bytes)}) to ${DEVICE_GAMES}/${name}/`, "ok");
        } catch (e) {
          toast(`Send failed: ${friendly(e)}`, "error");
        } finally {
          buildBtn.disabled = false;
          sendBtn.disabled = !pkg || pkg.problems.length > 0;
        }
      });
      setHint();
      return h("section", { class: "card g-send" },
        h("h2", null, "Send to device"),
        h("p", { class: "muted" }, "Compiles every script with the same Luau version as the device, then writes game.json, the .luac files and the scenes."),
        h("div", { class: "row" }, buildBtn, sendBtn),
        hint, out,
      );
    }

    // ---- shell ----
    clear(root);
    const back = h("button", { class: "btn", onclick: () => void showList() }, "All games");
    root.append(h("div", { class: "g-head" }, back, h("h2", null, name), saveState, h("span", { class: "grow" }), tabs), body);
    if (project.broken.size) {
      root.insertBefore(h("div", { class: "notice" }, "Some scenes could not be read and were left alone: " + [...project.broken].map(([n, why]) => `${n} (${why})`).join("; ")), body);
    }
    closeProject = async () => {
      await saver.flush();
      scenePane?.dispose();
      scriptPane?.dispose();
    };
    await show(active);
  }
}
