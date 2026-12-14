/**
 * moth.conf and theme files: the same rules as the firmware (firmware/components/jx_core/userconf.cpp), so the
 * editor can point at a problem before the file goes to the device. Keep the key table in step with kKeys there.
 */

export const CONF_PATH = "/sd/janus/moth.conf";
export const THEME_DIR = "/sd/janus/themes";

type KeyKind = { kind: "int"; lo: number; hi: number } | { kind: "bool" } | { kind: "colour" } | { kind: "choice"; choices: string[] } | { kind: "text"; max: number };

export interface ConfKey {
  key: string;
  type: KeyKind;
  help: string;
}

export const CONF_KEYS: ConfKey[] = [
  { key: "boot.screen", type: { kind: "choice", choices: ["logo", "log", "off"] }, help: "logo = Moth splash, log = boot messages, off = fastest" },
  { key: "led.mode", type: { kind: "choice", choices: ["off", "status"] }, help: "status = light up for card, USB, IR, errors; off = never" },
  { key: "led.brightness", type: { kind: "int", lo: 1, hi: 100 }, help: "1..100 %" },
  { key: "led.charging", type: { kind: "bool" }, help: "show charging / charged while on USB" },
  { key: "led.sd", type: { kind: "colour" }, help: "colour for microSD activity" },
  { key: "led.link", type: { kind: "colour" }, help: "colour for Moth Link (USB) activity" },
  { key: "led.ir", type: { kind: "colour" }, help: "colour when an IR code is sent" },
  { key: "led.error", type: { kind: "colour" }, help: "colour for errors" },
  { key: "led.charge_colour", type: { kind: "colour" }, help: "colour while charging" },
  { key: "led.full", type: { kind: "colour" }, help: "colour when charged" },
  { key: "led.low", type: { kind: "colour" }, help: "low battery blink" },
  { key: "display.brightness", type: { kind: "int", lo: 10, hi: 100 }, help: "10..100 %" },
  { key: "display.dim_after", type: { kind: "int", lo: 0, hi: 3600 }, help: "seconds, 0 = never" },
  { key: "power.sleep_after", type: { kind: "int", lo: 0, hi: 7200 }, help: "seconds, 0 = never" },
  { key: "sound.volume", type: { kind: "int", lo: 0, hi: 100 }, help: "0..100 %" },
  { key: "sound.key_sounds", type: { kind: "bool" }, help: "on | off" },
  { key: "clock.24h", type: { kind: "bool" }, help: "on | off" },
  { key: "clock.timezone", type: { kind: "text", max: 63 }, help: "POSIX TZ, e.g. CET-1CEST,M3.5.0,M10.5.0/3" },
  { key: "theme", type: { kind: "text", max: 23 }, help: "a file name in /sd/janus/themes (without .theme), or default" },
  { key: "startup.app", type: { kind: "text", max: 15 }, help: "Moth OS Lite: open this app after boot (notes, files, ...), or home" },
  { key: "startup.system", type: { kind: "choice", choices: ["last", "school", "studio"] }, help: "dual boot: system the menu starts" },
  { key: "startup.menu_wait", type: { kind: "int", lo: 0, hi: 10 }, help: "dual boot: seconds the menu waits, 0 = until a key" },
];

const COLOUR_NAMES: Record<string, number> = {
  off: 0x000000, black: 0x000000, white: 0xffffff, red: 0xff0000, green: 0x00ff00, blue: 0x0000ff, cyan: 0x00ffff,
  magenta: 0xff00ff, purple: 0xa020f0, yellow: 0xffff00, orange: 0xff6a00, pink: 0xff60a0, ember: 0xff6a2b, amber: 0xffb15c,
};

export interface ConfLine {
  line: number;
  /** null: a line without '=' */
  key: string | null;
  value: string;
}

/** Splits moth.conf text into key/value lines, like the device does. */
export function parseConf(text: string): ConfLine[] {
  const out: ConfLine[] = [];
  if (text.startsWith("﻿")) text = text.slice(1);
  text.split("\n").forEach((raw, i) => {
    let line = raw.replace(/\r$/, "");
    const eq = line.indexOf("=");
    let vstart = -1;
    if (eq >= 0) {
      vstart = eq + 1;
      while (line[vstart] === " " || line[vstart] === "\t") vstart++;
    }
    for (let h = 0; h < line.length; h++) {
      if (line[h] !== "#" || h === vstart) continue;
      const lead = line.slice(0, h).trim() === "";
      if (lead || line[h - 1] === " " || line[h - 1] === "\t") {
        line = line.slice(0, h);
        break;
      }
    }
    const t = line.trim();
    if (!t) return;
    const e = t.indexOf("=");
    if (e < 0) out.push({ line: i + 1, key: null, value: t });
    else out.push({ line: i + 1, key: t.slice(0, e).trim().toLowerCase(), value: t.slice(e + 1).trim() });
  });
  return out;
}

export function parseColour(s: string): number | null {
  const n = COLOUR_NAMES[s.toLowerCase()];
  if (n !== undefined) return n;
  let h = s;
  if (h.startsWith("#")) h = h.slice(1);
  else if (/^0x/i.test(h)) h = h.slice(2);
  if (!/^[0-9a-f]+$/i.test(h)) return null;
  if (h.length === 6) return parseInt(h, 16);
  if (h.length === 3) return parseInt(h.split("").map((c) => c + c).join(""), 16);
  return null;
}

function parseBool(s: string): boolean | null {
  const v = s.toLowerCase();
  if (["on", "yes", "true", "1"].includes(v)) return true;
  if (["off", "no", "false", "0"].includes(v)) return false;
  return null;
}

function parseIntLoose(s: string): number | null {
  const m = /^(-?\d+)[ %s]*$/.exec(s);
  return m ? parseInt(m[1], 10) : null;
}

export interface ConfProblem {
  line: number;
  message: string;
}

/** What the device would make of the file: how many settings it would apply, and each problem with its line. */
export function checkConf(text: string): { applied: number; problems: ConfProblem[] } {
  let applied = 0;
  const problems: ConfProblem[] = [];
  for (const l of parseConf(text)) {
    if (l.key === null) {
      problems.push({ line: l.line, message: `no '=' in "${l.value}"` });
      continue;
    }
    const def = CONF_KEYS.find((k) => k.key === l.key);
    if (!def) {
      problems.push({ line: l.line, message: `unknown key ${l.key}` });
      continue;
    }
    const v = l.value;
    let ok: boolean;
    switch (def.type.kind) {
      case "int": {
        const n = parseIntLoose(v);
        ok = n !== null && n >= def.type.lo && n <= def.type.hi;
        break;
      }
      case "bool":
        ok = parseBool(v) !== null;
        break;
      case "colour":
        ok = parseColour(v) !== null;
        break;
      case "choice": {
        const choices = def.type.choices;
        ok = choices.includes(v.toLowerCase());
        break;
      }
      case "text":
        ok = v.length > 0 && v.length <= def.type.max && (l.key !== "theme" || !/[\\/]/.test(v));
        break;
    }
    if (ok) applied++;
    else problems.push({ line: l.line, message: `bad value for ${l.key}: ${v || "(empty)"} (${def.help})` });
  }
  return { applied, problems };
}

/** A commented starting file with every key. */
export function confTemplate(): string {
  const lines = [
    "# Moth OS settings (/sd/janus/moth.conf). One \"key = value\" per line; '#' starts a comment.",
    "# The device applies this file at boot when it changed, or when you press Apply.",
    "# Settings changed on the device stay until this file changes again. Delete a line to leave that setting alone.",
    "",
  ];
  const example: Record<string, string> = {
    "boot.screen": "logo", "led.mode": "status", "led.brightness": "20", "led.charging": "on",
    "led.sd": "#2050FF", "led.link": "#00D0FF", "led.ir": "#B030FF", "led.error": "#FF1010",
    "led.charge_colour": "#FF7000", "led.full": "#30FF40", "led.low": "#FF1010",
    "display.brightness": "70", "display.dim_after": "30", "power.sleep_after": "120", "sound.volume": "60",
    "sound.key_sounds": "on", "clock.24h": "on", "clock.timezone": "CET-1CEST,M3.5.0,M10.5.0/3", theme: "default",
    "startup.app": "home", "startup.system": "last", "startup.menu_wait": "5",
  };
  let group = "";
  for (const k of CONF_KEYS) {
    const g = k.key.split(".")[0];
    if (g !== group) {
      if (group) lines.push("");
      group = g;
    }
    lines.push(`# ${k.help}`, `${k.key} = ${example[k.key] ?? ""}`);
  }
  return lines.join("\n") + "\n";
}

// ---------------- themes ----------------
export const THEME_SLOTS = ["bg", "bg2", "surface", "surface2", "text", "text_dim", "line", "accent", "accent2", "on_accent", "ok", "warn", "danger"] as const;
export type ThemeSlot = (typeof THEME_SLOTS)[number];

/** The built-in Moth theme (theme_moth in firmware/components/jx_ui/themes.cpp). */
export const MOTH_THEME: Record<ThemeSlot, string> = {
  bg: "#141515", bg2: "#272A2A", surface: "#1F2121", surface2: "#2D3030", text: "#F2F1EE", text_dim: "#8E9391",
  line: "#2E3131", accent: "#FF6A2B", accent2: "#FFB15C", on_accent: "#141515", ok: "#3DDC84", warn: "#FFC53D", danger: "#FF3D5A",
};

export interface ThemeDef {
  name: string;
  colours: Record<ThemeSlot, string>;
  radius: number;
  pattern: "dots" | "none";
}

/** File name for a theme: lower case letters, digits, - and _, at most 23 characters ("" if nothing is left). */
export function themeFileName(name: string): string {
  return name
    .toLowerCase()
    .normalize("NFKD")
    .replace(/[̀-ͯ]/g, "")
    .replace(/[^a-z0-9_-]+/g, "-")
    .replace(/^-+|-+$/g, "")
    .slice(0, 23);
}

export function themeText(t: ThemeDef): string {
  const out = [`# Moth OS theme, made in Moth Link. Copy to ${THEME_DIR}/${themeFileName(t.name) || "my-theme"}.theme`, `name = ${t.name.slice(0, 23)}`];
  for (const s of THEME_SLOTS) out.push(`${s} = ${t.colours[s].toUpperCase()}`);
  out.push(`radius = ${Math.max(0, Math.min(12, Math.round(t.radius)))}`, `pattern = ${t.pattern}`);
  return out.join("\n") + "\n";
}

/** Reads a theme file back (missing colours fall back to the Moth theme). */
export function parseThemeText(text: string): ThemeDef {
  const t: ThemeDef = { name: "", colours: { ...MOTH_THEME }, radius: 6, pattern: "dots" };
  for (const l of parseConf(text)) {
    if (!l.key) continue;
    if (l.key === "name") t.name = l.value;
    else if (l.key === "radius") {
      const n = parseIntLoose(l.value);
      if (n !== null && n >= 0 && n <= 12) t.radius = n;
    } else if (l.key === "pattern") {
      if (l.value === "dots" || l.value === "none") t.pattern = l.value;
    } else if ((THEME_SLOTS as readonly string[]).includes(l.key)) {
      const c = parseColour(l.value);
      if (c !== null) t.colours[l.key as ThemeSlot] = "#" + c.toString(16).padStart(6, "0").toUpperCase();
    }
  }
  return t;
}
