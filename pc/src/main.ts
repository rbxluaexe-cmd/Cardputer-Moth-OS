import "./styles.css";
import { createApi } from "./api.ts";
import type { AppCtx } from "./ctx.ts";
import { clear, h, ICON, svgIcon } from "./lib/dom.ts";
import { friendly } from "./lib/errors.ts";
import { TransferQueue } from "./lib/queue.ts";
import { toast } from "./lib/ui.ts";
import { mountRingtones } from "./ringtones/index.ts";
import { mountCustomize } from "./tabs/customize.ts";
import { mountDevice } from "./tabs/device.ts";
import { mountDock } from "./tabs/dock.ts";
import { mountFiles } from "./tabs/files.ts";
import { mountGames } from "./tabs/games.ts";
import { mountMedia } from "./tabs/media.ts";
import type { Hello, PortInfo } from "./types.ts";

const api = createApi();
const queue = new TransferQueue();

interface TabDef {
  id: string;
  label: string;
  icon: string;
  needsDevice: boolean;
  mount: (el: HTMLElement, ctx: AppCtx) => void | (() => void);
}

const TABS: TabDef[] = [
  { id: "device", label: "Device", icon: ICON.device, needsDevice: true, mount: mountDevice },
  { id: "files", label: "Files", icon: ICON.folder, needsDevice: true, mount: mountFiles },
  { id: "ringtones", label: "Ringtones", icon: ICON.music, needsDevice: true, mount: (el, c) => mountRingtones(el, c.api) },
  { id: "media", label: "Media", icon: ICON.film, needsDevice: false, mount: (el, c) => mountMedia(el, c) },
  { id: "games", label: "Games", icon: ICON.game, needsDevice: false, mount: (el, c) => mountGames(el, c) },
  { id: "customize", label: "Customize", icon: ICON.edit, needsDevice: true, mount: mountCustomize },
];

const root = document.getElementById("app")!;
const rail = h("nav", { class: "rail" });
const stage = h("main", { class: "stage" });
const dock = h("div", { class: "dock hidden" });
root.append(rail, h("div", { class: "main" }, stage, dock));
mountDock(dock, queue);

let session: { hello: Hello } | null = null;
let current = "device";
let panes = new Map<string, HTMLElement>();
let cleanups: Array<() => void> = [];
let notice = "";
let manualLeave = false;
const triedAuto = new Set<string>();
let portTimer: number | undefined;

function setFace(app: string | null) {
  const face = app === "SCHOOL" ? "school" : app === "STUDIO" ? "studio" : "neutral";
  document.documentElement.dataset.face = face;
}

function renderRail() {
  clear(rail);
  rail.append(
    h("div", { class: "brand" }, h("img", { src: "/icon.png", alt: "", class: "brand-mark", width: 34, height: 34 }), h("div", null, h("div", { class: "brand-name" }, "Moth"), h("div", { class: "brand-sub" }, "Link"))),
  );
  for (const t of TABS) {
    const locked = t.needsDevice && !session;
    rail.append(
      h("button", { class: `nav${current === t.id ? " active" : ""}${locked ? " locked" : ""}`, onclick: () => selectTab(t.id) }, svgIcon(t.icon, 18), t.label),
    );
  }
  rail.append(h("div", { class: "grow" }));
  if (session) {
    const hl = session.hello;
    rail.append(
      h("div", { class: "chip" },
        h("div", { class: "chip-top" }, h("span", { class: "dot on" }), h("strong", null, `Cardputer ${hl.app}`)),
        h("div", { class: "chip-sub" }, `${hl.bat_pct}% battery${hl.usb ? ", USB" : ""}`),
        h("button", { class: "link", onclick: () => leave() }, "Disconnect"),
      ),
    );
  } else {
    rail.append(h("div", { class: "chip" }, h("div", { class: "chip-top" }, h("span", { class: "dot" }), h("strong", null, "Not connected"))));
  }
}

function selectTab(id: string) {
  current = id;
  renderRail();
  showStage();
}

function showStage() {
  const def = TABS.find((t) => t.id === current)!;
  if (def.needsDevice && !session) {
    clear(stage);
    stage.append(connectScreen());
    startPortWatch();
    return;
  }
  stopPortWatch();
  clear(stage);
  stage.append(h("header", { class: "page-head" }, h("h1", null, def.label), h("div", { class: "stripe" })));
  for (const [id, pane] of panes) pane.hidden = id !== current;
  const pane = panes.get(current);
  if (pane) stage.append(pane);
  else if (!def.needsDevice) {
    const p = h("div", { class: "pane" });
    def.mount(p, ctxFor());
    panes.set(def.id, p);
    stage.append(p);
  }
  for (const p of panes.values()) if (!p.isConnected) stage.append(p);
  for (const [id, p] of panes) p.hidden = id !== current;
}

/** Tabs that work without a device keep their pane (and their file list) across connect and disconnect. */
function keepOffline(): Map<string, HTMLElement> {
  const keep = new Map<string, HTMLElement>();
  for (const t of TABS) if (!t.needsDevice) {
    const p = panes.get(t.id);
    if (p) keep.set(t.id, p);
  }
  return keep;
}

function ctxFor(): AppCtx {
  return {
    api,
    queue,
    connected: () => session !== null,
    hello: () => session!.hello,
    refreshHello: async () => {
      const hl = await api.hello();
      if (session) {
        session.hello = hl;
        setFace(hl.app);
        renderRail();
      }
      return hl;
    },
    leave,
  };
}

function enter(hl: Hello) {
  session = { hello: hl };
  notice = "";
  manualLeave = false;
  setFace(hl.app);
  panes = keepOffline();
  const ctx = ctxFor();
  for (const t of TABS.filter((x) => x.needsDevice)) {
    const p = h("div", { class: "pane" });
    const c = t.mount(p, ctx);
    if (c) cleanups.push(c);
    panes.set(t.id, p);
  }
  if (current !== "files" && current !== "ringtones" && current !== "media" && current !== "games") current = "device";
  renderRail();
  showStage();
}

function leave(reason?: string) {
  if (!session) return;
  manualLeave = !reason;
  session = null;
  cleanups.forEach((f) => f());
  cleanups = [];
  panes = keepOffline();
  queue.failAll("Disconnected");
  void api.disconnect();
  setFace(null);
  notice = reason ?? "";
  renderRail();
  showStage();
}

async function connect(target: string, label: string, quiet = false) {
  try {
    const hl = await api.connect(target);
    enter(hl);
  } catch (e) {
    if (!quiet) toast(`${label}: ${friendly(e)}`, "error");
    throw e;
  }
}

function connectScreen(): HTMLElement {
  const portsBox = h("div", { class: "ports" });
  const simAddr = h("input", { class: "input", value: "127.0.0.1:7878", spellcheck: "false" });
  // Only USB ports by default: Linux lists dozens of legacy /dev/ttyS* ports that are never the Cardputer.
  let showAll = false;
  let last: PortInfo[] = [];
  const renderPorts = (ports: PortInfo[]) => {
    last = ports;
    clear(portsBox);
    const usb = ports.filter((p) => p.vid != null || p.janus);
    const shown = showAll ? ports : usb;
    if (!shown.length) portsBox.append(h("div", { class: "muted" }, usb.length || !ports.length ? "No serial ports found." : "No USB serial ports found. Is the Cardputer plugged in and switched on?"));
    const hidden = ports.length - usb.length;
    for (const p of shown) {
      const b = h("button", { class: `btn${p.janus ? " primary" : ""}` }, "Connect");
      b.addEventListener("click", async () => {
        b.disabled = true;
        try { await connect(p.name, p.name); } catch { b.disabled = false; }
      });
      portsBox.append(h("div", { class: `port${p.janus ? " janus" : ""}` }, h("div", null, h("div", { class: "port-name" }, p.name, p.janus ? h("span", { class: "tag" }, "Cardputer") : null), h("div", { class: "muted" }, p.description)), b));
    }
    if (hidden > 0) {
      const t = h("button", { class: "btn" }, showAll ? "Show USB ports only" : `Show all ports (${hidden} more)`);
      t.addEventListener("click", () => { showAll = !showAll; renderPorts(last); });
      portsBox.append(t);
    }
  };
  (screenRefresh as { fn: ((p: PortInfo[]) => void) | null }).fn = renderPorts;
  void pollPorts();
  const simBtn = h("button", { class: "btn" }, "Connect to simulator");
  simBtn.addEventListener("click", async () => {
    simBtn.disabled = true;
    try { await connect(`sim:${simAddr.value.trim() || "127.0.0.1:7878"}`, "Simulator"); } catch { simBtn.disabled = false; }
  });
  return h("div", { class: "connect" },
    h("div", { class: "plug" }, svgIcon(ICON.plug, 40)),
    h("h1", null, "Plug in your Cardputer"),
    h("p", { class: "lead" }, "Connect it with the USB-C cable and switch it on (Moth OS Lite, SCHOOL or STUDIO). It shows up below and connects with one click."),
    notice ? h("div", { class: "notice" }, notice) : null,
    h("section", { class: "card" }, h("div", { class: "card-head" }, h("h2", null, "Serial ports"), h("button", { class: "btn", onclick: () => void pollPorts() }, svgIcon(ICON.refresh), "Rescan")), portsBox),
    h("section", { class: "card" }, h("h2", null, "Simulator"), h("p", { class: "muted" }, "No device? Run the PC simulator (tools/sim/linksim) and connect to it over TCP."), h("div", { class: "row" }, simAddr, simBtn)),
    api.mode === "mock" ? h("p", { class: "muted" }, "Browser preview: this page uses a built-in fake device.") : null,
  );
}

const screenRefresh: { fn: ((p: PortInfo[]) => void) | null } = { fn: null };

async function pollPorts() {
  try {
    const ports = await api.listPorts();
    screenRefresh.fn?.(ports);
    // Plug-and-go: a Cardputer that newly appears is connected once, unless the user just disconnected.
    const j = ports.find((p) => p.janus);
    if (j && !manualLeave && !session && !triedAuto.has(j.name)) {
      triedAuto.add(j.name);
      await connect(j.name, j.name, true).catch(() => {});
    }
    if (!j) triedAuto.clear();
  } catch {
    /* keep the old list */
  }
}

function startPortWatch() {
  stopPortWatch();
  portTimer = window.setInterval(() => void pollPorts(), 2000);
}
function stopPortWatch() {
  if (portTimer !== undefined) clearInterval(portTimer);
  portTimer = undefined;
}

void api.onProgress((e) => queue.progress(e));
void api.onClosed(() => {
  if (session) {
    toast("The device was disconnected.", "error");
    leave("The connection to the device was lost.");
  }
});

// Keep the status chip fresh (battery) while connected.
setInterval(() => {
  if (session && !document.hidden) void ctxFor().refreshHello().catch(() => {});
}, 20000);

setFace(null);
renderRail();
showStage();
