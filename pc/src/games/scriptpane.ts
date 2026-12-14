// The Scripts tab: file list, CodeMirror editor, live compile (errors with line numbers), API reference panel.
import { clear, h } from "../lib/dom.ts";
import { confirmDialog, promptDialog } from "../lib/ui.ts";
import type { DeviceApi } from "../types.ts";
import { checkFileStem } from "./project.ts";
import { convertMicrobit } from "../convert/microbit.ts";

export interface ScriptPaneHost {
  api: DeviceApi;
  scripts: Map<string, string>;
  /** a script's text changed or a file was added/removed (persist it) */
  changed(file: string): void;
  removed(file: string): void;
  /** the reference shown on the right (default: the game API) */
  docs?: "game" | "microbit" | "scratch";
}

export interface ScriptPane {
  el: HTMLElement;
  shown(): void;
  dispose(): void;
}

export async function createScriptPane(host: ScriptPaneHost): Promise<ScriptPane> {
  const [{ createScriptEditor }, { renderDocs }] = await Promise.all([import("./scripteditor.ts"), import("./docspane.ts")]);
  let current: string | null = null;
  let timer: ReturnType<typeof setTimeout> | undefined;
  let seq = 0;

  const list = h("div", { class: "g-files" });
  const editorHost = h("div", { class: "g-editor" });
  const status = h("div", { class: "g-compile" });
  const problems = h("div", { class: "g-problems" });
  const docs = h("aside", { class: "g-docs-wrap" }, h("h3", null, host.docs === "microbit" ? "micro:bit on Moth OS" : host.docs === "scratch" ? "Scratch on Moth OS" : "API reference"), renderDocs(host.docs));
  const empty = h("div", { class: "g-empty muted" }, "No script open. Add one with New script.");
  const centre = h("div", { class: "g-centre" }, empty, editorHost, status, problems);
  const el = h("div", { class: "g-scripts" }, h("div", { class: "g-side" }, h("h3", null, "Scripts"), list), centre, docs);

  const editor = createScriptEditor(editorHost, "", (text) => {
    if (!current) return;
    host.scripts.set(current, text);
    host.changed(current);
    scheduleCompile();
  });

  function renderList() {
    clear(list);
    for (const f of [...host.scripts.keys()].sort()) {
      const b = h("button", { class: `g-obj${f === current ? " active" : ""}` }, h("span", null, f));
      b.addEventListener("click", () => open(f));
      list.append(b);
    }
    list.append(
      h("div", { class: "row" },
        h("button", { class: "btn", onclick: () => void newScript() }, "New script"),
        h("button", { class: "btn danger", disabled: !current, onclick: () => void del() }, "Delete"),
      ),
    );
  }

  function open(file: string | null) {
    current = file;
    editorHost.classList.toggle("hidden", !file);
    empty.classList.toggle("hidden", !!file);
    if (file) {
      editor.setLanguage(file.endsWith(".py") ? "python" : "luau");
      editor.setText(host.scripts.get(file) ?? "");
      void compileNow();
    } else {
      clear(status);
      clear(problems);
    }
    renderList();
  }

  async function newScript() {
    const stem = await promptDialog({
      title: "New script", label: "Name (without .luau)", value: "level", ok: "Create",
      validate: (v) => checkFileStem(v) ?? (host.scripts.has(`${v}.luau`) ? "That script exists" : null),
    });
    if (!stem) return;
    const file = `${stem}.luau`;
    host.scripts.set(file, `-- ${file}\n`);
    host.changed(file);
    open(file);
  }

  async function del() {
    if (!current) return;
    const ok = await confirmDialog({ title: "Delete script", body: `Delete ${current} from this game? This cannot be undone.`, ok: "Delete", danger: true });
    if (!ok) return;
    const f = current;
    host.scripts.delete(f);
    host.removed(f);
    open([...host.scripts.keys()].sort()[0] ?? null);
  }

  function scheduleCompile() {
    clearTimeout(timer);
    status.textContent = "Checking...";
    timer = setTimeout(() => void compileNow(), 600);
  }

  async function compileNow() {
    if (!current) return;
    const mine = ++seq;
    const file = current;
    let r;
    let what = "";
    try {
      let source = host.scripts.get(file) ?? "";
      if (file.endsWith(".py")) {
        // a micro:bit program: convert it the way Send to device does, then compile the Luau (same line numbers)
        const c = convertMicrobit(source);
        if (!c.ok) {
          r = { ok: false, bytecode: new Uint8Array(), errors: c.problems };
        } else {
          source = c.main;
          what = " (converted from Python)";
        }
      }
      r ??= await host.api.compileLuau(source);
    } catch (e) {
      if (mine === seq) status.textContent = `Could not run the compiler: ${(e as { message?: string })?.message ?? String(e)}`;
      return;
    }
    if (mine !== seq) return; // a newer edit is being checked
    clear(problems);
    status.className = `g-compile ${r.ok ? "ok" : "bad"}`;
    if (r.ok) {
      status.textContent = `Compiles${what}: ${r.bytecode.length} bytes of bytecode (version ${r.bytecode[0]}).`;
      editor.setIssues([]);
    } else {
      status.textContent = `${r.errors.length} error${r.errors.length === 1 ? "" : "s"}`;
      editor.setIssues(r.errors);
      for (const e of r.errors) {
        const row = h("button", { class: "g-problem" }, h("strong", null, e.line ? `Line ${e.line}` : "Error"), " ", e.message);
        row.addEventListener("click", () => e.line && editor.goToLine(e.line));
        problems.append(row);
      }
    }
  }

  const names = [...host.scripts.keys()].sort();
  open(names.includes("main.py") ? "main.py" : names.includes("main.luau") ? "main.luau" : (names[0] ?? null));

  return {
    el,
    shown: () => editor.focus(),
    dispose() {
      clearTimeout(timer);
      editor.destroy();
    },
  };
}
