// micro:bit-style MicroPython programs -> a Moth OS game: the program is translated to Luau on the PC (python.ts) and
// runs on the native micro:bit runtime of the firmware (game_mb.cpp); microbit.luau is only its game loop.
// Honest limits are listed in docs/MICROBIT.md.
import { MICROBIT_PRELUDE } from "./microbit_prelude.ts";
import { type Dialect, PyError, translate } from "./python.ts";

export const MICROBIT_MODULE = "microbit";

/** What the firmware's mb.open can make (game_mb.cpp kFuncs, kLibs and the special names). The program opens only
 * the names it uses (library members one by one), because each one costs script memory on the device. */
export const NATIVE_NAMES = new Set([
  "str", "int", "float", "bool", "abs", "round", "min", "max", "sum", "len", "range", "sleep", "running_time", "temperature",
  "panic", "reset", "__str", "__list", "__get", "__set", "__add", "__mul", "__div", "__floordiv", "__mod", "__in", "__truthy",
  "__iter_of", "__enumerate", "__loop", "__sleep_s", "__time_s", "__ticks_diff", "Image", "__print",
]);
const TUNES = ["BA_DING", "POWER_UP", "POWER_DOWN", "JUMP_UP", "JUMP_DOWN", "WAWAWAWAA", "PRELUDE", "BIRTHDAY"];
const BUTTON = ["is_pressed", "was_pressed", "get_presses"];
export const LIB_MEMBERS: Record<string, string[]> = {
  display: ["show", "scroll", "clear", "set_pixel", "get_pixel", "on", "off", "is_on", "read_light_level"],
  accelerometer: ["get_x", "get_y", "get_z", "get_values", "current_gesture", "is_gesture", "was_gesture"],
  compass: ["heading", "calibrate", "is_calibrated"],
  random: ["randint", "randrange", "random", "uniform", "choice", "seed"],
  music: ["play", "pitch", "stop", "set_tempo", "reset", ...TUNES],
  button_a: BUTTON,
  button_b: BUTTON,
};

/** The mb.open list of a converted program, and the library members it uses that Moth OS does not have. */
export function nativeNames(lua: string): { names: string[]; unknown: Array<{ line: number; name: string }> } {
  const names = new Set<string>();
  const unknown: Array<{ line: number; name: string }> = [];
  lua.split("\n").forEach((text, i) => {
    const code = text.replace(/"(?:[^"\\\n]|\\.)*"/g, '""');
    for (const tok of code.match(/[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)?/g) ?? []) {
      const [root, member] = tok.split(".");
      if (LIB_MEMBERS[root]) {
        if (!member) names.add(root);
        else if (LIB_MEMBERS[root].includes(member)) names.add(tok);
        else unknown.push({ line: i + 1, name: tok });
      } else if (NATIVE_NAMES.has(root)) names.add(root);
    }
  });
  // a whole library already has every member
  return { names: [...names].filter((n) => !(n.includes(".") && names.has(n.split(".")[0]))).sort(), unknown };
}

const dialect: Dialect = {
  modules: new Set(["display", "button_a", "button_b", "accelerometer", "random", "music", "Image", "compass", "math", "microbit"]),
  boolCalls: new Set(["button_a.is_pressed", "button_b.is_pressed", "button_a.was_pressed", "button_b.was_pressed", "accelerometer.is_gesture",
    "accelerometer.was_gesture", "display.is_on", "bool"]),
  renames: new Map([
    ["time.sleep", "__sleep_s"], ["utime.sleep", "__sleep_s"], ["time.sleep_ms", "sleep"], ["utime.sleep_ms", "sleep"],
    ["time.ticks_ms", "running_time"], ["utime.ticks_ms", "running_time"], ["time.time", "__time_s"], ["utime.time", "__time_s"],
    ["time.ticks_diff", "__ticks_diff"], ["utime.ticks_diff", "__ticks_diff"],
    ["math.pi", "math.pi"], ["math.sqrt", "math.sqrt"],
    // the VM's own print exists when the program is loaded (its import is bound then), so Python's print gets its own name
    ["print", "__print"],
  ]),
  signatures: new Map([
    ["display.scroll", ["text", "delay", "wait", "loop", "monospace"]],
    ["display.show", ["image", "delay", "wait", "loop", "clear"]],
    ["music.play", ["music", "wait", "loop"]],
    ["music.pitch", ["frequency", "duration", "wait"]],
    ["round", ["number", "ndigits"]],
    ["print", []],
  ]),
  transparent: new Set(["microbit"]),
};

export interface MicrobitResult {
  ok: boolean;
  /** main.luau: the program, statement for statement on its Python line */
  main: string;
  /** microbit.luau: the runtime module */
  runtime: string;
  /** the program reads the motion sensor (game.json "sensors": true) */
  sensors: boolean;
  problems: Array<{ line: number; message: string }>;
}

export function convertMicrobit(src: string): MicrobitResult {
  try {
    const t = translate(src, dialect);
    const sensors = t.used.has("accelerometer") || t.used.has("temperature");
    const lines = t.lines.length ? t.lines.slice() : [""];
    const decl = t.moduleNames.length ? `local ${t.moduleNames.map((n) => (["end", "local", "then", "function", "nil", "repeat", "until", "elseif", "do", "goto", "continue", "type", "export", "typeof"].includes(n) || n.startsWith("__") ? n + "_" : n)).join(", ")}; ` : "";
    // line 1 also loads the runtime and opens the program's coroutine; the last line closes it
    const nat = nativeNames(lines.join("\n"));
    if (nat.unknown.length) {
      return { ok: false, main: "", runtime: "", sensors: false,
        problems: nat.unknown.map((u) => ({ line: u.line, message: `${u.name} is not available on Moth OS (see docs/MICROBIT.md)` })) };
    }
    lines[0] = `require("${MICROBIT_MODULE}"); mb.open("${nat.names.join(" ")}"); ${decl}__start(function() ${lines[0]}`;
    lines[lines.length - 1] += ` end, ${sensors ? "true" : "false"})`;
    const main = lines.join("\n") + "\n";
    return { ok: true, main, runtime: MICROBIT_PRELUDE, sensors, problems: [] };
  } catch (e) {
    if (e instanceof PyError) return { ok: false, main: "", runtime: "", sensors: false, problems: [{ line: e.line, message: e.message }] };
    throw e;
  }
}

/** A first program for a new micro:bit project. */
export const MICROBIT_STARTER = `# micro:bit program for Moth OS.
# Button A = key A (or left), button B = key B (or right). Tilt the Cardputer for the accelerometer.
from microbit import *

display.scroll("Hello!")
while True:
    if button_a.is_pressed():
        display.show(Image.HAPPY)
    elif button_b.is_pressed():
        display.show(Image.SAD)
    else:
        display.show(Image.HEART)
    sleep(100)
`;
