import type { AppCtx } from "../ctx.ts";
import { clear, h, ICON, svgIcon } from "../lib/dom.ts";
import { friendly } from "../lib/errors.ts";
import { formatBytes } from "../lib/format.ts";
import { confirmDialog, toast } from "../lib/ui.ts";
import type { Df, Hello } from "../types.ts";

function stat(label: string, value: string, sub = "") {
  return h("div", { class: "stat" }, h("div", { class: "stat-label" }, label), h("div", { class: "stat-value" }, value), sub ? h("div", { class: "stat-sub" }, sub) : null);
}

/** Off until USB drive mode works on the device (it is hidden there too). */
const DRIVE_MODE_READY = false;

export function mountDevice(el: HTMLElement, ctx: AppCtx): () => void {
  const info = h("div", { class: "stats" });
  const shotBox = h("div", { class: "shot-box" }, h("div", { class: "muted" }, "No screenshot yet."));
  const timeNote = h("div", { class: "muted" });
  let shotUrl: string | null = null;
  let shotBytes: Uint8Array | null = null;
  let df: Df | null = null;

  const render = (hl: Hello) => {
    clear(info);
    const spaceText = (s: { free: number; total: number } | null | undefined) =>
      s ? `${formatBytes(s.free)} free of ${formatBytes(s.total)}` : "No card";
    const dev = hl.time ? new Date(hl.time * 1000) : null;
    info.append(
      stat("System", hl.app, `firmware ${hl.ver}`),
      stat("Battery", `${hl.bat_pct}%`, `${(hl.bat_mv / 1000).toFixed(2)} V${hl.usb ? ", on USB" : ""}`),
      stat("Free memory", formatBytes(hl.heap)),
      stat("Device clock", dev && hl.time_valid ? dev.toLocaleString() : "Not set", hl.tz ? `zone ${hl.tz}` : ""),
      stat("Internal storage", spaceText(df?.data)),
      stat("SD card", hl.sd ? spaceText(df?.sd) : "No card"),
    );
  };

  const reload = async () => {
    try {
      const hl = await ctx.refreshHello();
      df = await ctx.api.df().catch(() => null);
      render(hl);
    } catch (e) {
      toast(friendly(e), "error");
    }
  };

  const btn = (icon: string, label: string, fn: (b: HTMLButtonElement) => Promise<void>, cls = "btn") => {
    const b = h("button", { class: cls }, svgIcon(icon), label);
    b.addEventListener("click", async () => {
      b.disabled = true;
      try {
        await fn(b);
      } catch (e) {
        toast(friendly(e), "error");
      } finally {
        b.disabled = false;
      }
    });
    return b;
  };

  const setTime = btn(ICON.clock, "Set time from this PC", async () => {
    const r = await ctx.api.setTime();
    timeNote.textContent = `Sent ${new Date(r.epoch * 1000).toLocaleString()} and zone ${r.iana} (${r.tz}).`;
    toast("Device clock set", "ok");
    await reload();
  }, "btn primary");

  const takeShot = btn(ICON.camera, "Screenshot", async () => {
    shotBytes = await ctx.api.shot();
    if (shotUrl) URL.revokeObjectURL(shotUrl);
    shotUrl = URL.createObjectURL(new Blob([shotBytes as BlobPart], { type: "image/png" }));
    clear(shotBox);
    shotBox.append(h("img", { class: "shot", src: shotUrl, alt: "Device screen", width: 720, height: 405 }));
    saveBtn.disabled = false;
  });

  const saveBtn = btn(ICON.download, "Save PNG", async () => {
    if (!shotBytes) return;
    const p = await ctx.api.pickSavePath("janus-screen.png");
    if (!p) return;
    await ctx.api.saveLocalFile(p, shotBytes);
    toast("Screenshot saved", "ok");
  });
  saveBtn.disabled = true;

  const drive = btn(ICON.usb, "Open USB drive mode", async () => {
    const ok = await confirmDialog({
      title: "Open USB drive mode?",
      body: h("div", null,
        h("p", null, "The Cardputer will show its SD card to this PC as a USB drive. Use it for big files."),
        h("p", null, "While it is in drive mode the link to this app is off. When you are done, eject the drive on the PC and press ESC on the device; it restarts and you can connect again."),
      ),
      ok: "Restart into drive mode",
    });
    if (!ok) return;
    await ctx.api.drive();
    ctx.leave("The device restarted into USB drive mode. Eject the drive when you are done, then connect again.");
  });

  el.append(
    h("section", { class: "card" }, h("div", { class: "card-head" }, h("h2", null, "Device"), btn(ICON.refresh, "Refresh", reload)), info),
    h("div", { class: "cols" },
      h("section", { class: "card" }, h("h2", null, "Clock"), h("p", { class: "muted" }, "Sends this PC's time and time zone to the device in one go."), h("div", { class: "row" }, setTime), timeNote),
      // USB drive mode is hidden on the device until its exit is fixed (a wrong exit can leave the USB port dead until
      // the device is switched off and on: docs/dev/PROGRESS.md), so the app does not offer it either.
      ...(DRIVE_MODE_READY ? [h("section", { class: "card" }, h("h2", null, "USB drive"), h("p", { class: "muted" }, "Large files are much faster as a plain USB drive than over this link."), h("div", { class: "row" }, drive))] : []),
    ),
    h("section", { class: "card" }, h("div", { class: "card-head" }, h("h2", null, "Screen"), h("div", { class: "row" }, takeShot, saveBtn)), shotBox),
  );

  render(ctx.hello());
  void reload();
  const timer = setInterval(() => { if (!document.hidden && el.offsetParent !== null) void reload(); }, 15000);
  return () => {
    clearInterval(timer);
    if (shotUrl) URL.revokeObjectURL(shotUrl);
  };
}
