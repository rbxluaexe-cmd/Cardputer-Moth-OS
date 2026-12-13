// The Scene tab: object list, three.js viewport with gizmo, inspector, scene settings and the triangle counter.
import { clear, h } from "../lib/dom.ts";
import { toast } from "../lib/ui.ts";
import {
  addObject, budgetState, DEVICE_LIMITS, duplicateObject, hex, meshOf, paintFace, paintObject, parseHex, removeObject, renameObject,
  sceneProblems, sceneStats, SceneError, type Scene, type SceneObject, type Vec3,
} from "./model.ts";
import { parseObj } from "./obj.ts";
import { makePrimitive, PRIMITIVES, type Primitive } from "./primitives.ts";
import type { SceneView } from "./view3d.ts";

export interface ScenePaneHost {
  getScene(): Scene;
  /** the scene changed (persist it) */
  changed(): void;
}

export interface ScenePane {
  el: HTMLElement;
  /** call when the scene object was replaced (another scene chosen) */
  reload(): void;
  /** call after the pane became visible */
  shown(): void;
  dispose(): void;
}

const f3 = (n: number) => String(Math.round(n * 1000) / 1000);

export async function createScenePane(host: ScenePaneHost): Promise<ScenePane> {
  const { SceneView } = await import("./view3d.ts");
  let view: SceneView | null = null;
  let selected: string | null = null;
  let paint = false;
  let paintColour = 0xff3030;

  const el = h("div", { class: "g-scene" });
  const counters = h("div", { class: "g-counters" });
  const toolbar = h("div", { class: "g-toolbar" });
  const list = h("div", { class: "g-objlist" });
  const adders = h("div", { class: "g-adders" });
  const inspector = h("div", { class: "g-inspector" });
  const settings = h("div", { class: "g-settings" });
  const viewport = h("div", { class: "g-viewport" });
  const side = h("div", { class: "g-side" }, h("h3", null, "Add"), adders, h("h3", null, "Objects"), list);
  const right = h("div", { class: "g-right" }, inspector, settings);
  el.append(counters, toolbar, h("div", { class: "g-body" }, side, viewport, right));

  const scene = () => host.getScene();
  const obj = () => scene().objects.find((o) => o.name === selected) ?? null;
  const touch = () => {
    host.changed();
    renderCounters();
  };

  // ---- counters ----
  function renderCounters() {
    const st = sceneStats(scene());
    const L = DEVICE_LIMITS;
    const cell = (label: string, value: number | string, limit: string, state: "ok" | "warn" | "over") =>
      h("div", { class: `g-counter ${state}` }, h("span", null, label), h("strong", null, String(value)), h("span", { class: "muted" }, `/ ${limit}`));
    clear(counters);
    counters.append(
      cell("Triangles in scene", st.triangles, String(L.sceneTris), budgetState(st.triangles, L.sceneTris)),
      cell("In view of the start camera", st.visible, String(L.visibleTris), budgetState(st.visible, L.visibleTris)),
      cell("Memory", `${(st.bytes / 1024).toFixed(1)} KB`, `${L.sceneBytes / 1024} KB`, budgetState(st.bytes, L.sceneBytes)),
      cell("Objects", st.objects, String(L.objects), budgetState(st.objects, L.objects)),
      cell("Tags", st.tags, String(L.tags), budgetState(st.tags, L.tags)),
    );
    const why = sceneProblems(scene(), st);
    if (why.length) counters.append(h("div", { class: "g-compile bad g-why" }, "Too big for the device: " + why.join("; ") + ". Send to device is blocked until this is fixed."));
  }

  // ---- toolbar ----
  function renderToolbar() {
    clear(toolbar);
    const modes: Array<[string, "translate" | "rotate" | "scale"]> = [["Move", "translate"], ["Rotate", "rotate"], ["Scale", "scale"]];
    const seg = h("div", { class: "seg" });
    let mode: "translate" | "rotate" | "scale" = "translate";
    const paintBtn = h("button", { class: "btn", title: "Click faces of the model to colour them one by one" }, "Paint faces");
    const colourIn = h("input", { type: "color", value: hex(paintColour), class: "g-colour", "aria-label": "Paint colour" });
    const draw = () => {
      clear(seg);
      for (const [label, m] of modes) {
        const b = h("button", { class: `seg-btn${!paint && mode === m ? " active" : ""}` }, label);
        b.addEventListener("click", () => {
          mode = m;
          paint = false;
          view?.setPaintMode(false);
          view?.setMode(m);
          draw();
        });
        seg.append(b);
      }
      paintBtn.classList.toggle("primary", paint);
    };
    paintBtn.addEventListener("click", () => {
      paint = !paint;
      view?.setPaintMode(paint);
      draw();
    });
    colourIn.addEventListener("input", () => (paintColour = parseHex(colourIn.value)));
    const snap = h("input", { type: "checkbox", id: "g-snap" });
    snap.addEventListener("change", () => view?.setSnap(snap.checked));
    const through = h("input", { type: "checkbox", id: "g-through" });
    through.addEventListener("change", () => view?.setFromStartCamera(through.checked));
    draw();
    toolbar.append(
      seg, paintBtn, colourIn,
      h("label", { class: "g-check" }, snap, "Snap"),
      h("span", { class: "grow" }),
      h("button", { class: "btn", onclick: () => view?.frame(selected ?? undefined) }, "Frame"),
      h("button", { class: "btn", title: "Use the current orbit view as the camera the game starts with", onclick: useViewAsStart }, "Set start camera from view"),
      h("label", { class: "g-check" }, through, "Look through start camera"),
    );
  }

  function useViewAsStart() {
    if (!view) return;
    const v = view.currentViewAsStart();
    const c = scene().camera;
    c.pos = v.pos;
    c.yaw = v.yaw;
    c.pitch = v.pitch;
    view.refreshStartCamera();
    touch();
    renderSettings();
  }

  // ---- add ----
  function renderAdders() {
    clear(adders);
    for (const p of PRIMITIVES.filter((x) => x.id !== "terrain")) adders.append(h("button", { class: "btn", onclick: () => add(p.id) }, p.label));
    const seed = h("input", { class: "input g-num", type: "number", value: "1", title: "Terrain seed", "aria-label": "Terrain seed" });
    const cells = h("input", { class: "input g-num", type: "number", min: 1, max: 60, value: "8", title: "Terrain cells per side (2 x cells x cells triangles)", "aria-label": "Terrain cells" });
    const terr = h("button", { class: "btn", onclick: () => add("terrain", { seed: Number(seed.value) || 0, cells: Number(cells.value) || 8 }) }, "Terrain grid");
    const file = h("input", { type: "file", accept: ".obj", class: "hidden" });
    file.addEventListener("change", async () => {
      const f = file.files?.[0];
      file.value = "";
      if (f) await importObj(f);
    });
    adders.append(
      h("div", { class: "g-terrain" }, terr, h("span", { class: "muted" }, "seed"), seed, h("span", { class: "muted" }, "cells"), cells),
      h("button", { class: "btn", onclick: () => file.click() }, "Import OBJ..."),
      file,
    );
  }

  function placeInFront(o: SceneObject) {
    // drop new things at the orbit target-ish: on the ground, a little off the middle so they do not overlap
    const n = scene().objects.length;
    o.pos = [((n % 5) - 2) * 1.5, 0, Math.floor(n / 5) * -1.5];
  }

  function add(kind: Primitive, opts: { seed?: number; cells?: number } = {}) {
    const colours: Record<Primitive, number> = { cube: 0xb98b52, plane: 0x4f9d4a, ramp: 0x9aa3b0, pyramid: 0xd9b24a, cylinder: 0x7aa0d0, sphere: 0xff7a2a, terrain: 0x4f9d4a };
    const body = makePrimitive(kind, { color: colours[kind], ...opts });
    const o = addObject(scene(), kind, body, colours[kind], { twoSided: kind === "plane" });
    if (kind === "plane") o.scale = [10, 1, 10];
    if (kind !== "terrain") placeInFront(o);
    view?.rebuild(scene());
    select(o.name);
    touch();
    renderList();
  }

  async function importObj(f: File) {
    try {
      const text = await f.text();
      const r = parseObj(text, DEVICE_LIMITS.sceneTris);
      const base = f.name.replace(/\.obj$/i, "").replace(/[^A-Za-z0-9_ .-]/g, "_").slice(0, 40) || "model";
      const o = addObject(scene(), base, r.mesh, 0xb0b4bc);
      placeInFront(o);
      view?.rebuild(scene());
      select(o.name);
      touch();
      renderList();
      toast(`Imported ${r.triangles} triangles, ${r.vertices} vertices${r.notes.length ? " (" + r.notes.join(", ") + ")" : ""}.`, "ok");
    } catch (e) {
      toast(e instanceof SceneError ? e.message : `Could not read that file: ${String(e)}`, "error");
    }
  }

  // ---- object list + inspector ----
  function renderList() {
    clear(list);
    const objs = scene().objects;
    if (!objs.length) list.append(h("div", { class: "muted" }, "Nothing yet. Add a shape above."));
    for (const o of objs) {
      const tri = (meshOf(scene(), o)?.triangles.length ?? 0) / 3;
      const row = h("button", { class: `g-obj${o.name === selected ? " active" : ""}` }, h("span", null, o.name), h("span", { class: "muted" }, `${tri}`));
      row.addEventListener("click", () => select(o.name, true));
      list.append(row);
    }
  }

  function select(name: string | null, fromList = false) {
    selected = name;
    if (fromList) view?.select(name, false);
    else if (name) view?.select(name, false);
    renderList();
    renderInspector();
  }

  function vecRow(label: string, v: Vec3, step: number, apply: (v: Vec3) => void): HTMLElement {
    const ins = [0, 1, 2].map((i) => {
      const inp = h("input", { class: "input g-vec", type: "number", step, value: f3(v[i]), "aria-label": `${label} ${"xyz"[i]}` });
      inp.addEventListener("change", () => {
        const n = Number(inp.value);
        if (!Number.isFinite(n)) {
          inp.value = f3(v[i]);
          return;
        }
        const nv: Vec3 = [v[0], v[1], v[2]];
        nv[i] = n;
        apply(nv);
      });
      return inp;
    });
    return h("div", { class: "g-field" }, h("span", null, label), ...ins);
  }

  function renderInspector() {
    clear(inspector);
    const o = obj();
    inspector.append(h("h3", null, "Object"));
    if (!o) {
      inspector.append(h("div", { class: "muted" }, "Click an object in the view or the list."));
      return;
    }
    const sync = () => {
      view?.refreshObject(o);
      touch();
    };
    const name = h("input", { class: "input", value: o.name, spellcheck: "false", "aria-label": "Object name" });
    const err = h("div", { class: "field-error" });
    name.addEventListener("change", () => {
      const bad = renameObject(scene(), o.name, name.value.trim());
      if (bad) {
        err.textContent = bad;
        name.value = o.name;
        return;
      }
      err.textContent = "";
      selected = o.name;
      view?.rebuild(scene());
      renderList();
      touch();
    });
    const colour = h("input", { type: "color", value: hex(o.color), class: "g-colour", "aria-label": "Object colour" });
    colour.addEventListener("input", () => {
      paintObject(scene(), o, parseHex(colour.value));
      sync();
    });
    const two = h("input", { type: "checkbox", checked: o.twoSided });
    two.addEventListener("change", () => {
      o.twoSided = two.checked;
      sync();
    });
    const tags = h("input", { class: "input", value: o.tags.join(" "), placeholder: "solid enemy ...", "aria-label": "Tags" });
    tags.addEventListener("change", () => {
      o.tags = [...new Set(tags.value.split(/[\s,]+/).filter((t) => /^[A-Za-z0-9_]{1,15}$/.test(t)))].slice(0, 8);
      tags.value = o.tags.join(" ");
      touch();
    });
    const tri = (meshOf(scene(), o)?.triangles.length ?? 0) / 3;
    inspector.append(
      name, err,
      vecRow("Position", o.pos, 0.1, (v) => { o.pos = v; sync(); renderInspector(); }),
      vecRow("Rotation", o.rot, 5, (v) => { o.rot = v; sync(); renderInspector(); }),
      vecRow("Scale", o.scale, 0.1, (v) => { o.scale = v; sync(); renderInspector(); }),
      h("div", { class: "g-field" }, h("span", null, "Colour"), colour, h("span", { class: "muted" }, "paints all faces")),
      h("label", { class: "g-check" }, two, "Draw both sides"),
      h("div", { class: "g-field" }, h("span", null, "Tags"), tags),
      h("div", { class: "muted" }, `${tri} triangles`),
      h("div", { class: "row" },
        h("button", { class: "btn", onclick: () => {
          const c = duplicateObject(scene(), o.name);
          if (c) { view?.rebuild(scene()); select(c.name); touch(); renderList(); }
        } }, "Duplicate"),
        h("button", { class: "btn danger", onclick: () => {
          removeObject(scene(), o.name);
          selected = null;
          view?.rebuild(scene());
          select(null);
          touch();
        } }, "Delete"),
      ),
    );
  }

  // ---- scene settings ----
  function renderSettings() {
    clear(settings);
    const s = scene();
    const e = s.env;
    const c = s.camera;
    const envChanged = () => {
      view?.refreshEnv();
      touch();
    };
    const colourField = (label: string, get: () => number, set: (n: number) => void) => {
      const i = h("input", { type: "color", value: hex(get()), class: "g-colour", "aria-label": label });
      i.addEventListener("input", () => { set(parseHex(i.value)); envChanged(); });
      return h("div", { class: "g-field" }, h("span", null, label), i);
    };
    const numField = (label: string, get: () => number, set: (n: number) => void, step = 1, after: () => void = envChanged) => {
      const i = h("input", { class: "input g-vec", type: "number", step, value: f3(get()), "aria-label": label });
      i.addEventListener("change", () => {
        const n = Number(i.value);
        if (Number.isFinite(n)) { set(n); after(); } else i.value = f3(get());
      });
      return h("div", { class: "g-field" }, h("span", null, label), i);
    };
    const fog = h("input", { type: "checkbox", checked: e.fogOn });
    fog.addEventListener("change", () => { e.fogOn = fog.checked; envChanged(); });
    const camChanged = () => {
      view?.refreshStartCamera();
      touch();
    };
    settings.append(
      h("h3", null, "Scene"),
      colourField("Sky colour", () => e.sky, (n) => (e.sky = n)),
      colourField("Ambient light", () => e.ambient, (n) => (e.ambient = n)),
      colourField("Sun colour", () => e.lightColor, (n) => (e.lightColor = n)),
      vecRow("Light direction", e.light, 0.1, (v) => { e.light = v; envChanged(); renderSettings(); }),
      h("label", { class: "g-check" }, fog, "Fog"),
      numField("Fog near", () => e.fogNear, (n) => (e.fogNear = Math.max(0, Math.min(n, e.fogFar - 0.1)))),
      numField("Fog far", () => e.fogFar, (n) => (e.fogFar = Math.max(n, e.fogNear + 0.1))),
      h("h3", null, "Start camera"),
      vecRow("Position", c.pos, 0.5, (v) => { c.pos = v; camChanged(); renderSettings(); }),
      numField("Yaw", () => c.yaw, (n) => (c.yaw = n), 5, camChanged),
      numField("Pitch", () => c.pitch, (n) => (c.pitch = Math.max(-89, Math.min(89, n))), 5, camChanged),
      numField("Field of view", () => c.fov, (n) => (c.fov = Math.max(10, Math.min(160, n))), 5, camChanged),
    );
  }

  // ---- 3D view ----
  const pendingPaint = (o: SceneObject, face: number) => {
    if (paintFace(scene(), o, face, paintColour)) {
      view?.refreshObject(o);
      touch();
    }
  };
  try {
    view = new SceneView(viewport, {
      onSelect: (n) => select(n),
      onTransform: (o) => {
        touch();
        if (o.name === selected) renderInspector();
      },
      onFace: pendingPaint,
    });
  } catch (e) {
    viewport.append(h("div", { class: "notice" }, `The 3D view could not start (WebGL is needed): ${String(e)}`));
  }

  renderToolbar();
  renderAdders();
  renderSettings();
  const reload = () => {
    selected = null;
    view?.rebuild(scene());
    view?.frame();
    renderList();
    renderInspector();
    renderSettings();
    renderCounters();
  };
  reload();

  return {
    el,
    reload,
    shown: () => view?.invalidate(),
    dispose: () => view?.dispose(),
  };
}

