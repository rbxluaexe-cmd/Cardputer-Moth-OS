import type { AppCtx } from "../ctx.ts";
import { checkConf, CONF_PATH, confTemplate, MOTH_THEME, parseThemeText, THEME_DIR, THEME_SLOTS, themeFileName, themeText } from "../lib/conf.ts";
import type { ThemeDef, ThemeSlot } from "../lib/conf.ts";
import { clear, h, ICON, svgIcon } from "../lib/dom.ts";
import { friendly, toApiError } from "../lib/errors.ts";
import { toast } from "../lib/ui.ts";

const SLOT_LABEL: Record<ThemeSlot, string> = {
  bg: "Background", bg2: "Background dots", surface: "Cards", surface2: "Pressed cards", text: "Text", text_dim: "Dim text",
  line: "Lines", accent: "Accent", accent2: "Second accent", on_accent: "Text on accent", ok: "OK", warn: "Warning", danger: "Danger",
};

const enc = new TextEncoder();
const dec = new TextDecoder();

/**
 * Customize: edit /sd/janus/moth.conf (boot screen, status light, display, sound, clock, startup) and make themes,
 * then send them to the device and apply them without a restart.
 */
export function mountCustomize(el: HTMLElement, ctx: AppCtx): () => void {
  // ---------------- moth.conf editor
  const editor = h("textarea", { class: "input conf-editor", spellcheck: "false", rows: 18 }) as HTMLTextAreaElement;
  const lint = h("div", { class: "conf-lint" });
  const status = h("div", { class: "muted cz-note" });

  const relint = () => {
    clear(lint);
    const r = checkConf(editor.value);
    if (!r.problems.length) {
      lint.append(h("div", { class: "ok-text" }, `${r.applied} setting${r.applied === 1 ? "" : "s"}, no problems.`));
      return;
    }
    for (const p of r.problems.slice(0, 6)) lint.append(h("div", { class: "field-error" }, `Line ${p.line}: ${p.message}`));
    if (r.problems.length > 6) lint.append(h("div", { class: "field-error" }, `...and ${r.problems.length - 6} more`));
  };
  editor.addEventListener("input", relint);

  const load = async () => {
    try {
      const b = await ctx.api.getBytes(CONF_PATH);
      editor.value = b.length ? dec.decode(b) : confTemplate();
      status.textContent = b.length ? `Loaded ${CONF_PATH} from the device.` : `There is no ${CONF_PATH} yet: this is a starting file. Nothing is on the device until you send it.`;
    } catch (e) {
      if (toApiError(e).code !== "notfound") throw e;
      editor.value = confTemplate();
      status.textContent = `There is no ${CONF_PATH} yet: this is a starting file. Nothing is on the device until you send it.`;
    }
    relint();
  };

  const send = async (apply: boolean) => {
    const r = checkConf(editor.value);
    if (r.problems.length) toast(`Sending with ${r.problems.length} problem(s): the device skips those lines.`, "info");
    await ctx.api.mkdir("/sd/janus").catch(() => {});
    await ctx.api.putBytes(CONF_PATH, enc.encode(editor.value));
    if (!apply) {
      status.textContent = "Saved. The device applies it at its next start (or press Save and apply).";
      toast("moth.conf saved on the card", "ok");
      return;
    }
    const rep = await ctx.api.confApply();
    const bad = rep.unknown + rep.bad;
    status.textContent = `Applied ${rep.applied} setting${rep.applied === 1 ? "" : "s"}${bad ? `, ${bad} skipped (${rep.problem})` : ""}. Boot screen changes show at the next start.`;
    toast(bad ? "Applied, with problems" : "Applied on the device", bad ? "info" : "ok");
  };

  // ---------------- theme maker
  let theme: ThemeDef = { name: "My theme", colours: { ...MOTH_THEME }, radius: 6, pattern: "dots" };
  const nameIn = h("input", { class: "input", value: theme.name, maxlength: 23 }) as HTMLInputElement;
  const radiusIn = h("input", { type: "range", min: 0, max: 12, value: theme.radius }) as HTMLInputElement;
  const dotsIn = h("input", { type: "checkbox", checked: true }) as HTMLInputElement;
  const swatches = h("div", { class: "theme-grid" });
  const preview = h("div", { class: "theme-preview" });
  const fileNote = h("div", { class: "muted cz-note" });
  const onDevice = h("div", { class: "row" });

  const renderPreview = () => {
    const c = theme.colours;
    const r = `${theme.radius}px`;
    const bgImg = theme.pattern === "dots" ? `radial-gradient(${c.bg2} 1px, transparent 1.5px)` : "none";
    clear(preview);
    preview.setAttribute("style", `background:${c.bg};background-image:${bgImg};background-size:16px 16px;color:${c.text}`);
    preview.append(
      h("div", { class: "tp-status", style: `color:${c.text_dim};border-bottom:1px solid ${c.line}` }, h("span", null, "Settings"), h("span", null, "12:30  87%")),
      h("div", { class: "tp-item", style: `background:${c.accent};color:${c.on_accent};border-radius:${r}` }, "Customize", h("span", null, "›")),
      h("div", { class: "tp-item", style: `background:${c.surface};border-radius:${r}` }, "Status light", h("span", { style: `color:${c.accent2}` }, "Blue")),
      h("div", { class: "tp-item", style: `background:${c.surface2};border-radius:${r}` }, "Boot screen", h("span", { style: `color:${c.text_dim}` }, "Moth logo")),
      h("div", { class: "tp-dots" }, ...(["ok", "warn", "danger"] as const).map((k) => h("span", { style: `background:${c[k]}` }))),
    );
    const file = themeFileName(theme.name);
    fileNote.textContent = file ? `Saved as ${THEME_DIR}/${file}.theme` : "Give the theme a name with letters or digits.";
  };

  const renderSwatches = () => {
    clear(swatches);
    for (const s of THEME_SLOTS) {
      const inp = h("input", { type: "color", value: theme.colours[s].toLowerCase() }) as HTMLInputElement;
      inp.addEventListener("input", () => {
        theme.colours[s] = inp.value.toUpperCase();
        renderPreview();
      });
      swatches.append(h("label", { class: "swatch" }, inp, h("span", null, SLOT_LABEL[s])));
    }
  };

  nameIn.addEventListener("input", () => { theme.name = nameIn.value; renderPreview(); });
  radiusIn.addEventListener("input", () => { theme.radius = Number(radiusIn.value); renderPreview(); });
  dotsIn.addEventListener("change", () => { theme.pattern = dotsIn.checked ? "dots" : "none"; renderPreview(); });

  const setTheme = (t: ThemeDef) => {
    theme = t;
    nameIn.value = t.name;
    radiusIn.value = String(t.radius);
    dotsIn.checked = t.pattern === "dots";
    renderSwatches();
    renderPreview();
  };

  const listDeviceThemes = async () => {
    clear(onDevice);
    let names: string[] = [];
    try {
      names = (await ctx.api.ls(THEME_DIR)).filter((e) => !e.d && e.n.toLowerCase().endsWith(".theme")).map((e) => e.n.slice(0, -6));
    } catch {
      /* no folder yet */
    }
    onDevice.append(btn(ICON.home, "Use built-in theme", async () => {
      await ctx.api.confTheme("default");
      toast("Built-in theme back on", "ok");
    }));
    for (const n of names) {
      onDevice.append(
        btn(ICON.check, `Use ${n}`, async () => {
          await ctx.api.confTheme(n);
          toast(`Theme ${n} is on`, "ok");
        }),
        btn(ICON.edit, `Edit ${n}`, async () => {
          setTheme(parseThemeText(dec.decode(await ctx.api.getBytes(`${THEME_DIR}/${n}.theme`))));
          if (!theme.name) { theme.name = n; nameIn.value = n; }
        }),
      );
    }
  };

  const sendTheme = async () => {
    const file = themeFileName(theme.name);
    if (!file || file === "default") throw new Error("Give the theme a name (not \"default\").");
    await ctx.api.mkdir("/sd/janus").catch(() => {});
    await ctx.api.mkdir(THEME_DIR).catch(() => {});
    await ctx.api.putBytes(`${THEME_DIR}/${file}.theme`, enc.encode(themeText(theme)));
    await ctx.api.confTheme(file);
    toast(`Theme ${theme.name} is on the device`, "ok");
    await listDeviceThemes();
  };

  function btn(icon: string, label: string, fn: () => Promise<void>, cls = "btn") {
    const b = h("button", { class: cls }, svgIcon(icon), label);
    b.addEventListener("click", async () => {
      b.disabled = true;
      try {
        await fn();
      } catch (e) {
        toast(friendly(e), "error");
      } finally {
        b.disabled = false;
      }
    });
    return b;
  }

  el.append(
    h("section", { class: "card" },
      h("div", { class: "card-head" }, h("h2", null, "Settings file (moth.conf)"),
        h("div", { class: "row" },
          btn(ICON.refresh, "Reload from device", load),
          btn(ICON.file, "Start from example", async () => { editor.value = confTemplate(); relint(); }),
        )),
      h("p", { class: "muted cz-gap" }, "Plain text on the card, like a Linux config file: boot screen, status light colours, display, sound, clock and startup. The device applies it at boot when it changed, or right away with Save and apply."),
      editor, lint,
      h("div", { class: "row" },
        btn(ICON.upload, "Save and apply", () => send(true), "btn primary"),
        btn(ICON.upload, "Save only", () => send(false)),
      ),
      status,
    ),
    h("section", { class: "card" },
      h("div", { class: "card-head" }, h("h2", null, "Theme maker"),
        h("div", { class: "row" }, btn(ICON.refresh, "Moth colours", async () => setTheme({ name: theme.name, colours: { ...MOTH_THEME }, radius: 6, pattern: "dots" })))),
      h("p", { class: "muted" }, "Pick colours for the device's screens. Fonts and layout stay the same. Sending saves the theme on the card and switches to it at once."),
      h("div", { class: "theme-maker" },
        h("div", null,
          h("label", { class: "field" }, h("span", null, "Name"), nameIn),
          swatches,
          h("div", { class: "row" }, h("label", { class: "row" }, "Corners", radiusIn), h("label", { class: "row" }, dotsIn, "Dotted background")),
        ),
        h("div", null, preview, fileNote),
      ),
      h("div", { class: "row" }, btn(ICON.upload, "Send to device and use", sendTheme, "btn primary")),
      h("h3", { class: "cz-h3" }, "Themes on the device"),
      onDevice,
    ),
  );

  renderSwatches();
  renderPreview();
  void load().catch((e) => toast(friendly(e), "error"));
  void listDeviceThemes();
  return () => {};
}
