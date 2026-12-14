// Scratch 3 (.sb3) -> a Moth OS game: main.luau (the project's scripts, one Luau function per Scratch script, run by
// the firmware's native `scratch` library: game.json "scratch": true, game_scratch.cpp) and a sprite sheet with every
// costume at its starting size.
//
// Supported: the green flag, key presses, broadcasts, "when backdrop switches to"; motion, looks (costumes, say,
// show/hide, layers), control (wait, repeat, forever, if, wait until, repeat until, stop), sensing (keys, touching a
// sprite or the edge, distance, timer, "of"), operators, variables, lists and custom blocks. Not supported (the
// converter says so with the sprite's name): clones, pen, "ask and wait", touching a colour and the extensions.
// Drawn differently: backdrops are one colour each; sprites turn only left/right, and a sprite made bigger than its
// starting size is scaled up pixel by pixel (the costumes are drawn once, at the starting size).
import { encodeJsp, JSP_MAX_BYTES, SPRITE_MAX_H, SPRITE_MAX_W, JSP_MAX_SPRITES, type RgbaImage } from "./jsp.ts";
import { luaString } from "./python.ts";
import { readZip } from "./zip.ts";

/** Stage units -> screen pixels (the 480x360 stage is drawn 180x135, centred on the 240x135 screen). */
export const STAGE_SCALE = 0.375;

export interface CostumeInfo {
  /** index in the sprite sheet */
  index: number;
  w: number;
  h: number;
  /** rotation centre in screen pixels from the top-left corner */
  cx: number;
  cy: number;
}
export interface ScratchProblem {
  where: string;
  message: string;
}
export interface ScratchCode {
  ok: boolean;
  main: string;
  problems: ScratchProblem[];
  warnings: string[];
}

type Block = { opcode: string; next: string | null; parent: string | null; inputs: Record<string, any[]>; fields: Record<string, any[]>; shadow?: boolean; topLevel?: boolean; mutation?: Record<string, any> };
type Target = {
  isStage: boolean; name: string; variables: Record<string, [string, unknown]>; lists: Record<string, [string, unknown[]]>;
  blocks: Record<string, Block | unknown[]>; costumes: Array<{ name: string; md5ext?: string; assetId: string; dataFormat: string; bitmapResolution?: number; rotationCenterX: number; rotationCenterY: number }>;
  currentCostume: number; layerOrder?: number; visible?: boolean; x?: number; y?: number; size?: number; direction?: number; rotationStyle?: string;
};

const BOOLEAN_OPS = new Set([
  "operator_gt", "operator_lt", "operator_equals", "operator_and", "operator_or", "operator_not", "operator_contains",
  "sensing_touchingobject", "sensing_keypressed", "sensing_mousedown", "data_listcontainsitem", "argument_reporter_boolean",
]);
const QUIET = new Map<string, string>([
  ["looks_seteffectto", "graphic effects are not drawn"], ["looks_changeeffectby", "graphic effects are not drawn"],
  ["looks_cleargraphiceffects", "graphic effects are not drawn"],
  ["sound_play", "sounds are not played"], ["sound_playuntildone", "sounds are not played"], ["sound_stopallsounds", "sounds are not played"],
  ["sound_seteffectto", "sounds are not played"], ["sound_changeeffectby", "sounds are not played"], ["sound_cleareffects", "sounds are not played"],
  ["sound_setvolumeto", "sounds are not played"], ["sound_changevolumeby", "sounds are not played"],
  ["motion_setrotationstyle", ""], ["looks_setsizeto", ""], ["looks_changesizeby", ""], ["sensing_setdragmode", "dragging needs a mouse"],
]);
const NOT_SUPPORTED: Array<[RegExp, string]> = [
  [/^control_(create_clone_of|delete_this_clone|start_as_clone)/, "clones are not supported"],
  [/^pen_/, "the pen is not supported"],
  [/^sensing_(askandwait|answer)$/, "\"ask and wait\" is not supported (no text input in games)"],
  [/^sensing_(touchingcolor|coloristouchingcolor)$/, "touching a colour is not supported (use touching a sprite)"],
  [/^(music|videoSensing|text2speech|translate|makeymakey|microbit|ev3|boost|wedo2|gdxfor)_/, "Scratch extensions are not supported"],
];

/** deepest nesting of blocks the converter follows (the Luau compiler and the JS stack have limits too) */
const MAX_NEST = 200;

const isNumText = (v: unknown) => typeof v === "number" || (typeof v === "string" && /^\s*-?(\d+\.?\d*|\.\d+)(e[+-]?\d+)?\s*$/i.test(v));

/** project.json -> main.luau. `costumes` gives each sprite's costumes as drawn (sheet index, size, centre); `backdrops` one colour each. */
export function generateScratch(project: any, costumes: Map<string, CostumeInfo[]>, backdrops: number[], title = "Scratch project"): ScratchCode {
  const problems: ScratchProblem[] = [];
  const warnings = new Set<string>();
  const targets: Target[] = arr(project?.targets).filter((t) => t && typeof t === "object");
  const stage = targets.find((t) => t.isStage);
  if (!stage) return { ok: false, main: "", problems: [{ where: "project", message: "This is not a Scratch 3 project (no stage)" }], warnings: [] };
  const out: string[] = [];
  const emit = (s: string) => out.push(s);
  emit(`-- ${comment(title)}: converted from Scratch by Moth Link. You can edit it as Luau; R is the firmware's Scratch runtime.`);
  emit(`local R = scratch.open("@@NAMES@@")`);
  emit(`local V, L, n, s = R.vars, R.lists, R.n, R.s`);
  const bd = arr(stage.costumes).map((c, i) => `{${luaString(c?.name ?? "")}, 0x${(backdrops[i] ?? 0xffffff).toString(16).padStart(6, "0")}}`);
  emit(`R.backdrops = {${bd.join(", ")}}`);
  emit(`R.backdrop(${int(stage.currentCostume) + 1})`);
  for (const [name, value] of decls(stage.variables)) emit(`V[${luaString(name)}] = ${lit(value)}`);
  for (const [name, items] of decls(stage.lists)) emit(`L[${luaString(name)}] = {${arr(items).map(lit).join(", ")}}`);

  let t = 0;
  const spriteVar = new Map<string, string>();
  const ordered = [...targets].sort((a, b) => (a.isStage ? -1 : b.isStage ? 1 : (a.layerOrder ?? 0) - (b.layerOrder ?? 0)));
  for (const target of ordered) {
    const sv = target.isStage ? "STAGE" : `S${++t}`;
    spriteVar.set(target.name, sv);
    const where = target.isStage ? "Stage" : target.name;
    const cs = target.isStage ? [] : (costumes.get(target.name) ?? []);
    const cl = cs.map((c, i) => `{${luaString(arr(target.costumes)[i]?.name ?? String(i + 1))}, ${c.w}, ${c.h}, ${num(round1(c.cx))}, ${num(round1(c.cy))}, ${c.index}}`);
    emit("");
    emit(`-- ${comment(where)}`);
    emit(`local ${sv} = R.sprite({name = ${luaString(target.name)}, stage = ${!!target.isStage}, x = ${num(target.x ?? 0)}, y = ${num(target.y ?? 0)}, ` +
      `dir = ${num(target.direction ?? 90)}, size = ${num(target.size ?? 100)}, size0 = ${num(target.size ?? 100)}, visible = ${target.isStage ? false : target.visible !== false}, ` +
      `style = ${luaString(target.rotationStyle ?? "all around")}, costume = ${int(target.currentCostume) + 1}, costumes = {${cl.join(", ")}}})`);
    if (target.isStage) emit(`R.stage = STAGE`);
    if (!target.isStage) {
      for (const [name, value] of decls(target.variables)) emit(`${sv}.v[${luaString(name)}] = ${lit(value)}`);
      for (const [name, items] of decls(target.lists)) emit(`${sv}.l[${luaString(name)}] = {${arr(items).map(lit).join(", ")}}`);
    }
    const g = new Gen(target, stage, where, problems, warnings);
    const body = g.target(sv);
    for (const line of body) emit(line);
  }

  // variable monitors that are shown on the stage
  const mons: string[] = [];
  for (const m of Array.isArray(project.monitors) ? project.monitors : []) {
    if (m?.opcode !== "data_variable" && m?.opcode !== "data_listcontents") continue;
    const name = m.params?.VARIABLE ?? m.params?.LIST;
    if (typeof name !== "string") continue;
    const owner = m.spriteName ? spriteVar.get(m.spriteName) : undefined;
    const list = m.opcode === "data_listcontents" ? `, list = ${owner ? `${owner}.l` : "L"}[${luaString(name)}]` : "";
    mons.push(`{name = ${luaString(name)}, label = ${luaString(m.spriteName ? `${m.spriteName}: ${name}` : name)}, x = ${Math.round(30 + int(m.x) * STAGE_SCALE)}, ` +
      `y = ${Math.round(int(m.y) * STAGE_SCALE)}, on = ${!!m.visible}${owner ? `, S = ${owner}` : ""}${list}}`);
  }
  emit("");
  if (mons.length) emit(`R.monitors = {${mons.join(", ")}}`);
  emit(`function start() R.start_project() end`);
  emit(`function update(dt) R.update(dt) end`);
  // open only the runtime functions the program calls (each costs script memory on the device)
  let main = out.join("\n") + "\n";
  const used = new Set(["n", "s", "sprite", "hat", "backdrop", "start_project", "update"]);
  for (const m of main.matchAll(/\bR\.([a-z_]+)\(/g)) used.add(m[1]);
  main = main.replace("@@NAMES@@", [...used].sort().join(" "));
  return { ok: problems.length === 0, main, problems, warnings: [...warnings] };
}

/** text for a one-line Luau comment: a line break in a sprite name must not end the comment and start code */
const comment = (x: unknown) => String(x).replace(/[\u0000-\u001f\u007f\u2028\u2029]/g, " ");
const round1 = (x: number) => Math.round(x * 10) / 10;
/** project.json values that should be lists / whole numbers / [name, value] declarations, whatever the file holds */
const arr = (x: unknown): any[] => (Array.isArray(x) ? x : []);
const positive = (x: unknown, def: number) => (Number(x) > 0 && Number.isFinite(Number(x)) ? Number(x) : def);
const int = (x: unknown) => (Number.isFinite(Number(x)) ? Math.trunc(Number(x)) : 0);
function decls(x: unknown): Array<[string, any]> {
  if (!x || typeof x !== "object") return [];
  return Object.values(x).filter((v): v is unknown[] => Array.isArray(v)).map((v) => [String(v[0] ?? ""), v[1]]);
}
function num(x: unknown): string {
  const v = Number(x);
  return Number.isFinite(v) ? String(round1(v) === v ? v : Math.round(v * 1000) / 1000) : "0";
}
/** a Scratch value as a Luau literal, exactly: 0.0001 stays 0.0001 and "007" stays text (say shows 007); the runtime
 * reads number-like text as a number where a number is needed, as Scratch does */
function lit(v: unknown): string {
  if (typeof v === "boolean") return String(v);
  if (typeof v === "number") return Number.isFinite(v) ? String(v) : "0";
  if (typeof v === "string" && isNumText(v) && String(Number(v)) === v) return v;
  return luaString(String(v ?? ""));
}

/** Luau for one target's scripts. */
class Gen {
  private t: Target;
  private stage: Target;
  private where: string;
  private problems: ScratchProblem[];
  private warnings: Set<string>;
  private procs = new Map<string, { fn: string; args: string[] }>();
  /** argument name -> Luau parameter, inside a custom block's definition */
  private params: Map<string, string> | null = null;

  constructor(t: Target, stage: Target, where: string, problems: ScratchProblem[], warnings: Set<string>) {
    this.t = t;
    this.stage = stage;
    this.where = where;
    this.problems = problems;
    this.warnings = warnings;
  }

  private block(id: unknown): Block | null {
    if (typeof id !== "string" || !this.t.blocks || typeof this.t.blocks !== "object") return null;
    const b = this.t.blocks[id];
    return b && typeof b === "object" && !Array.isArray(b) ? ({ ...b, opcode: String((b as Block).opcode ?? "") } as Block) : null;
  }
  private fail(msg: string) {
    if (!this.problems.some((p) => p.where === this.where && p.message === msg)) this.problems.push({ where: this.where, message: msg });
  }

  target(sv: string): string[] {
    const lines: string[] = [];
    const tops = Object.entries(this.t.blocks ?? {}).filter(([, b]) => b && typeof b === "object" && !Array.isArray(b) && (b as Block).topLevel) as Array<[string, Block]>;
    // custom blocks first, so every script can call them
    const defs = tops.filter(([, b]) => b.opcode === "procedures_definition");
    for (const [, d] of defs) {
      const proto = this.block(d.inputs?.custom_block?.[1]);
      const code = proto?.mutation?.proccode;
      if (!proto || typeof code !== "string") continue;
      const names: string[] = safeJson(proto.mutation?.argumentnames);
      this.procs.set(code, { fn: `P${this.procs.size + 1}`, args: safeJson(proto.mutation?.argumentids) });
      void names;
    }
    if (this.procs.size) lines.push(`local ${[...this.procs.values()].map((p) => p.fn).join(", ")}`);
    for (const [, d] of defs) {
      const proto = this.block(d.inputs?.custom_block?.[1]);
      const p = proto && this.procs.get(proto.mutation?.proccode);
      if (!proto || !p) continue;
      const names: string[] = safeJson(proto.mutation?.argumentnames);
      this.params = new Map(names.map((nm, i) => [nm, `a${i + 1}`]));
      lines.push(`${p.fn} = function(S${names.map((_, i) => `, a${i + 1}`).join("")})`, ...this.stack(d.next, 1), "end");
      this.params = null;
    }
    for (const [, b] of tops) {
      const f = this.fields(b);
      let hat: string | null = null;
      if (b.opcode === "event_whenflagclicked") hat = `"flag", nil`;
      else if (b.opcode === "event_whenkeypressed") hat = `"key", ${luaString(String(f.KEY_OPTION ?? "space"))}`;
      else if (b.opcode === "event_whenbroadcastreceived") hat = `"msg", ${luaString(String(f.BROADCAST_OPTION ?? ""))}`;
      else if (b.opcode === "event_whenbackdropswitchesto") hat = `"backdrop", ${luaString(String(f.BACKDROP ?? ""))}`;
      else if (b.opcode === "control_start_as_clone") this.fail("clones are not supported");
      else if (b.opcode === "event_whenthisspriteclicked" || b.opcode === "event_whenstageclicked") this.warnings.add("\"when this sprite / the stage is clicked\" never runs (no mouse)");
      else if (b.opcode === "event_whengreaterthan") this.warnings.add("\"when loudness / timer >\" never runs");
      if (hat) lines.push(`R.hat(${sv}, ${hat}, function(S)`, ...this.stack(b.next, 1), "end)");
    }
    return lines;
  }

  private fields(b: Block): Record<string, unknown> {
    const o: Record<string, unknown> = {};
    for (const [k, v] of Object.entries(b.fields ?? {})) o[k] = Array.isArray(v) ? v[0] : v;
    return o;
  }

  /** blocks being converted right now (a block met again inside itself means the file links blocks in a loop) */
  private onPath = new Set<string>();
  private nest = 0;
  /** runs `f` for block `id`, or fails (and gives `none`) when the block is already being converted or nests too deeply */
  private enter<T>(id: string, none: T, f: () => T): T {
    if (this.onPath.has(id)) {
      this.fail("the blocks of a script link back to themselves (the project file is damaged)");
      return none;
    }
    if (this.nest >= MAX_NEST) {
      this.fail(`blocks are nested more than ${MAX_NEST} deep`);
      return none;
    }
    this.onPath.add(id);
    this.nest++;
    try {
      return f();
    } finally {
      this.nest--;
      this.onPath.delete(id);
    }
  }

  stack(id: string | null, depth: number): string[] {
    const pad = "  ".repeat(depth);
    const out: string[] = [];
    const chain: string[] = [];
    let cur = typeof id === "string" ? id : null;
    let b = this.block(cur);
    while (b && cur) {
      if (this.onPath.has(cur)) {
        this.fail("the blocks of a script link back to themselves (the project file is damaged)");
        break;
      }
      // a block stays "on the path" until the whole chain is done, so a chain that comes back to itself stops
      const lines = this.enter(cur, [] as string[], () => this.stmt(b!, depth));
      for (const l of lines) out.push(pad + l);
      this.onPath.add(cur);
      chain.push(cur);
      cur = typeof b.next === "string" ? b.next : null;
      b = this.block(cur);
    }
    for (const c of chain) this.onPath.delete(c);
    return out;
  }

  private sub(b: Block, name: string, depth: number): string[] {
    const v = b.inputs?.[name];
    return v ? this.stack(typeof v[1] === "string" ? v[1] : null, depth + 1) : [];
  }

  /** a variable or list reference: the sprite's own, else the stage's (by id, then by name) */
  private ref(name: string, id: string | undefined, list: boolean): string {
    const own = (list ? this.t.lists : this.t.variables) ?? {};
    const glob = (list ? this.stage.lists : this.stage.variables) ?? {};
    const local = !this.t.isStage && ((id && own[id]) || decls(own).some((v) => v[0] === name));
    if (local) return `S.${list ? "l" : "v"}[${luaString(name)}]`;
    if (!(id && glob[id]) && !decls(glob).some((v) => v[0] === name)) this.warnings.add(`the variable "${name}" was not declared; it starts empty`);
    return `${list ? "L" : "V"}[${luaString(name)}]`;
  }

  private varField(b: Block, key = "VARIABLE"): string {
    const f = b.fields?.[key];
    return this.ref(String(f?.[0] ?? ""), f?.[1], false);
  }
  private listField(b: Block): string {
    const f = b.fields?.LIST;
    return `(${this.ref(String(f?.[0] ?? ""), f?.[1], true)} or {})`;
  }

  /** an input as a Luau expression (any Scratch value) */
  in(b: Block, name: string): string {
    const v = b.inputs?.[name];
    if (!v) return '""';
    const val = v[1];
    if (typeof val === "string") {
      const ib = this.block(val);
      return ib ? this.enter(val, '""', () => this.expr(ib)) : '""';
    }
    if (Array.isArray(val)) {
      const [k, x, id] = val;
      if (k === 12) return this.ref(String(x), id, false);
      if (k === 13) return `R.listtext(${this.ref(String(x), id, true)})`;
      return lit(x);
    }
    return '""';
  }
  /** an input used as a number */
  N(b: Block, name: string): string {
    const e = this.in(b, name);
    return /^-?[\d.]+(e[+-]?\d+)?$/i.test(e) ? e : `n(${e})`;
  }
  /** an input used as a condition */
  C(b: Block, name: string): string {
    const v = b.inputs?.[name];
    const ib = v && typeof v[1] === "string" ? this.block(v[1]) : null;
    if (!ib) return "false";
    const e = this.enter(v[1], "false", () => this.expr(ib));
    return BOOLEAN_OPS.has(ib.opcode) ? e : `R.b(${e})`;
  }

  expr(b: Block): string {
    const op = b.opcode;
    const f = this.fields(b);
    if (b.shadow && Object.keys(b.fields ?? {}).length === 1 && Object.keys(b.inputs ?? {}).length === 0) return lit(Object.values(f)[0]);
    for (const [re, why] of NOT_SUPPORTED) if (re.test(op)) { this.fail(why); return '""'; }
    const I = (k: string) => this.in(b, k);
    const N = (k: string) => this.N(b, k);
    const C = (k: string) => this.C(b, k);
    switch (op) {
      case "motion_xposition": return "S.x";
      case "motion_yposition": return "S.y";
      case "motion_direction": return "S.dir";
      case "looks_costumenumbername": return `R.costumeof(S, ${luaString(String(f.NUMBER_NAME ?? "number"))})`;
      case "looks_backdropnumbername": return `R.backdropof(${luaString(String(f.NUMBER_NAME ?? "number"))})`;
      case "looks_size": return "S.size";
      case "sensing_touchingobject": return `R.touch(S, ${I("TOUCHINGOBJECTMENU")})`;
      case "sensing_keypressed": return `R.key(${I("KEY_OPTION")})`;
      case "sensing_distanceto": return `R.dist(S, ${I("DISTANCETOMENU")})`;
      case "sensing_timer": return "R.timer()";
      case "sensing_of": return `R.of(${I("OBJECT")}, ${luaString(String(f.PROPERTY ?? ""))})`;
      case "sensing_mousedown": this.warnings.add("there is no mouse: \"mouse down\" is always false"); return "false";
      case "sensing_mousex": case "sensing_mousey": this.warnings.add("there is no mouse: mouse x / y are 0"); return "0";
      case "sensing_loudness": this.warnings.add("loudness is always 0"); return "0";
      case "sensing_current": case "sensing_dayssince2000": this.warnings.add("the date and time blocks give 0"); return "0";
      case "sensing_username": return '""';
      case "operator_add": return `(${N("NUM1")} + ${N("NUM2")})`;
      case "operator_subtract": return `(${N("NUM1")} - ${N("NUM2")})`;
      case "operator_multiply": return `(${N("NUM1")} * ${N("NUM2")})`;
      case "operator_divide": return `(${N("NUM1")} / ${N("NUM2")})`;
      case "operator_random": return `R.rand(${I("FROM")}, ${I("TO")})`;
      case "operator_gt": return `R.lt(${I("OPERAND2")}, ${I("OPERAND1")})`;
      case "operator_lt": return `R.lt(${I("OPERAND1")}, ${I("OPERAND2")})`;
      case "operator_equals": return `R.eq(${I("OPERAND1")}, ${I("OPERAND2")})`;
      case "operator_and": return `(${C("OPERAND1")} and ${C("OPERAND2")})`;
      case "operator_or": return `(${C("OPERAND1")} or ${C("OPERAND2")})`;
      case "operator_not": return `not ${C("OPERAND")}`;
      case "operator_join": return `(s(${I("STRING1")}) .. s(${I("STRING2")}))`;
      case "operator_letter_of": return `R.letter(${I("LETTER")}, ${I("STRING")})`;
      case "operator_length": return `#s(${I("STRING")})`;
      case "operator_contains": return `R.has(${I("STRING1")}, ${I("STRING2")})`;
      case "operator_mod": return `R.mod(${I("NUM1")}, ${I("NUM2")})`;
      case "operator_round": return `math.round(${N("NUM")})`;
      case "operator_mathop": return `R.math(${luaString(String(f.OPERATOR ?? "abs"))}, ${I("NUM")})`;
      case "data_variable": return this.varField(b);
      case "data_listcontents": return `R.listtext(${this.listField(b)})`;
      case "data_itemoflist": return `R.item(${this.listField(b)}, ${I("INDEX")})`;
      case "data_itemnumoflist": return `R.find(${this.listField(b)}, ${I("ITEM")})`;
      case "data_lengthoflist": return `#${this.listField(b)}`;
      case "data_listcontainsitem": return `(R.find(${this.listField(b)}, ${I("ITEM")}) > 0)`;
      case "argument_reporter_string_number":
      case "argument_reporter_boolean": {
        const p = this.params?.get(String(f.VALUE ?? ""));
        return p ?? (op === "argument_reporter_boolean" ? "false" : "0");
      }
    }
    this.fail(`the block "${op}" is not supported`);
    return '""';
  }

  stmt(b: Block, depth: number): string[] {
    const op = b.opcode;
    const f = this.fields(b);
    for (const [re, why] of NOT_SUPPORTED) if (re.test(op)) { this.fail(why); return []; }
    if (QUIET.has(op)) {
      const why = QUIET.get(op)!;
      if (why) this.warnings.add(why);
      if (op === "motion_setrotationstyle") return [`S.style = ${luaString(String(f.STYLE ?? "all around"))}`];
      if (op === "looks_setsizeto") return [`S.size = ${this.N(b, "SIZE")}`];
      if (op === "looks_changesizeby") return [`S.size = S.size + ${this.N(b, "CHANGE")}`];
      return [];
    }
    const I = (k: string) => this.in(b, k);
    const N = (k: string) => this.N(b, k);
    const C = (k: string) => this.C(b, k);
    const pad = "  ".repeat(depth);
    const block = (head: string, body: string[], tail = "end") => [head, ...body.map((l) => l.slice(pad.length)), tail];
    switch (op) {
      case "motion_movesteps": return [`R.move(S, ${I("STEPS")})`];
      case "motion_turnright": return [`R.dir(S, S.dir + ${N("DEGREES")})`];
      case "motion_turnleft": return [`R.dir(S, S.dir - ${N("DEGREES")})`];
      case "motion_goto": return [`R.to(S, ${I("TO")})`];
      case "motion_gotoxy": return [`R.go(S, ${I("X")}, ${I("Y")})`];
      case "motion_glideto": return [`R.glideto(S, ${I("SECS")}, ${I("TO")})`];
      case "motion_glidesecstoxy": return [`R.glide(S, ${I("SECS")}, ${I("X")}, ${I("Y")})`];
      case "motion_pointindirection": return [`R.dir(S, ${I("DIRECTION")})`];
      case "motion_pointtowards": return [`R.towards(S, ${I("TOWARDS")})`];
      case "motion_changexby": return [`R.go(S, S.x + ${N("DX")}, S.y)`];
      case "motion_setx": return [`R.go(S, ${I("X")}, S.y)`];
      case "motion_changeyby": return [`R.go(S, S.x, S.y + ${N("DY")})`];
      case "motion_sety": return [`R.go(S, S.x, ${I("Y")})`];
      case "motion_ifonedgebounce": return ["R.bounce(S)"];
      case "looks_sayforsecs": case "looks_thinkforsecs": return [`R.say(S, ${I("MESSAGE")})`, `R.wait(${I("SECS")})`, `R.say(S, "")`];
      case "looks_say": case "looks_think": return [`R.say(S, ${I("MESSAGE")})`];
      case "looks_switchcostumeto": return [`R.costume(S, ${I("COSTUME")})`];
      case "looks_nextcostume": return [`R.costume(S, "next costume")`];
      case "looks_switchbackdropto": return [`R.backdrop(${I("BACKDROP")})`];
      case "looks_switchbackdroptoandwait": return [`R.backdrop(${I("BACKDROP")})`, "R.yield()"];
      case "looks_nextbackdrop": return [`R.backdrop("next backdrop")`];
      case "looks_show": return ["S.visible = true"];
      case "looks_hide": return ["S.visible = false"];
      case "looks_gotofrontback": return [`R.layer(S, ${f.FRONT_BACK !== "back"})`];
      case "looks_goforwardbackwardlayers": return [`R.layers(S, ${f.FORWARD_BACKWARD === "backward" ? `-(${N("NUM")})` : N("NUM")})`];
      case "event_broadcast": return [`R.broadcast(${I("BROADCAST_INPUT")})`];
      case "event_broadcastandwait": return [`R.broadcastwait(${I("BROADCAST_INPUT")})`];
      case "control_wait": return [`R.wait(${I("DURATION")})`];
      case "control_repeat": return block(`for _ = 1, math.round(${N("TIMES")}) do`, [...this.sub(b, "SUBSTACK", depth), pad + "  R.yield()"]);
      case "control_forever": return block("while true do", [...this.sub(b, "SUBSTACK", depth), pad + "  R.yield()"]);
      case "control_if": return block(`if ${C("CONDITION")} then`, this.sub(b, "SUBSTACK", depth));
      case "control_if_else": return [...block(`if ${C("CONDITION")} then`, this.sub(b, "SUBSTACK", depth), "else"), ...this.sub(b, "SUBSTACK2", depth).map((l) => l.slice(pad.length)), "end"];
      case "control_wait_until": return [`while not ${C("CONDITION")} do R.yield() end`];
      case "control_repeat_until": return block(`while not ${C("CONDITION")} do`, [...this.sub(b, "SUBSTACK", depth), pad + "  R.yield()"]);
      case "control_stop": {
        const o = String(f.STOP_OPTION ?? "all");
        if (o === "all") return ["R.stopall()"];
        if (o === "this script") return ["do return end"];
        return ["R.stopothers(S)"];
      }
      case "data_setvariableto": return [`${this.varField(b)} = ${I("VALUE")}`];
      case "data_changevariableby": { const v = this.varField(b); return [`${v} = n(${v}) + ${N("VALUE")}`]; }
      case "data_showvariable": case "data_hidevariable": return [`R.monitor(${luaString(String(b.fields?.VARIABLE?.[0] ?? ""))}, ${op === "data_showvariable"})`];
      case "data_showlist": case "data_hidelist": return [`R.monitor(${luaString(String(b.fields?.LIST?.[0] ?? ""))}, ${op === "data_showlist"})`];
      case "data_addtolist": { const l = this.listField(b); return [`table.insert(${l}, ${I("ITEM")})`]; }
      case "data_deleteoflist": return [`R.del(${this.listField(b)}, ${I("INDEX")})`];
      case "data_deletealloflist": return [`table.clear(${this.listField(b)})`];
      case "data_insertatlist": return [`R.ins(${this.listField(b)}, ${I("INDEX")}, ${I("ITEM")})`];
      case "data_replaceitemoflist": return [`R.rep(${this.listField(b)}, ${I("INDEX")}, ${I("ITEM")})`];
      case "sensing_resettimer": return ["R.resettimer()"];
      case "procedures_call": {
        const p = this.procs.get(b.mutation?.proccode);
        if (!p) { this.fail(`the custom block "${b.mutation?.proccode}" has no definition`); return []; }
        return [`${p.fn}(S${p.args.map((a) => `, ${this.in(b, a)}`).join("")})`];
      }
    }
    if (b.opcode.startsWith("event_when") || b.opcode === "procedures_definition") return [];
    this.fail(`the block "${op}" is not supported`);
    return [];
  }
}

function safeJson(x: unknown): string[] {
  try {
    const v = JSON.parse(String(x ?? "[]"));
    return Array.isArray(v) ? v.map(String) : [];
  } catch {
    return [];
  }
}

// ---------------------------------------------------------------- .sb3 import

/** Draws one costume at `scale` (output pixels per asset pixel). The browser does it with a canvas. */
export type Rasterizer = (bytes: Uint8Array, dataFormat: string, scale: number) => Promise<RgbaImage>;

export interface ScratchImport {
  ok: boolean;
  problems: ScratchProblem[];
  warnings: string[];
  /** scripts/main.luau */
  main: string;
  /** the sprite sheet (sprites.jsp) */
  sheet: Uint8Array;
  /** costumes drawn, sheet bytes */
  stats: { sprites: number; costumes: number; sheetBytes: number; scale: number };
}

export async function importSb3(bytes: Uint8Array, rasterize: Rasterizer, title = "Scratch project"): Promise<ScratchImport> {
  const fail = (message: string): ScratchImport => ({ ok: false, problems: [{ where: "project", message }], warnings: [], main: "", sheet: new Uint8Array(), stats: { sprites: 0, costumes: 0, sheetBytes: 0, scale: 1 } });
  let files: Map<string, Uint8Array>;
  try {
    // sounds are not played on the device: they are not unpacked
    files = await readZip(bytes, (name) => !/\.(wav|mp3)$/i.test(name));
  } catch (e) {
    return fail((e as Error).message);
  }
  const pj = files.get("project.json");
  if (!pj) return fail("project.json is missing: this is not a Scratch 3 project (.sb3)");
  let project: any;
  try {
    project = JSON.parse(new TextDecoder().decode(pj));
  } catch {
    return fail("project.json is not valid JSON");
  }
  const targets: Target[] = arr(project?.targets).filter((t) => t && typeof t === "object");
  const sprites = targets.filter((t) => !t.isStage);
  const stage = targets.find((t) => t.isStage);
  if (!stage) return fail("This is not a Scratch 3 project (no stage)");
  const problems: ScratchProblem[] = [];
  const warnings: string[] = [];
  const asset = (c: Target["costumes"][number]) => files.get(c.md5ext ?? `${c.assetId}.${c.dataFormat}`);

  // costumes at their starting size, shrunk together if the sheet would not fit on the device
  let shrink = 1;
  let images: RgbaImage[] = [];
  let infos = new Map<string, CostumeInfo[]>();
  const tooBig = new Set<string>();
  for (let attempt = 0; attempt < 4; attempt++) {
    images = [];
    infos = new Map();
    for (const sp of sprites) {
      const list: CostumeInfo[] = [];
      for (const c of arr(sp.costumes)) {
        if (!c || typeof c !== "object") continue;
        const data = asset(c);
        if (!data) {
          problems.push({ where: sp.name, message: `the costume "${c.name}" is missing from the file` });
          continue;
        }
        const res = c.dataFormat === "svg" ? 1 : positive(c.bitmapResolution, 1);
        let scale = (STAGE_SCALE * (positive(sp.size, 100) / 100) * shrink) / res;
        let img: RgbaImage | null = null;
        try {
          // a costume bigger than a device sprite (480 x 270 pixels) is drawn smaller until it fits
          for (let t = 0; t < 6; t++) {
            img = await rasterize(data, c.dataFormat, scale);
            if (img.w <= SPRITE_MAX_W && img.h <= SPRITE_MAX_H) break;
            scale *= Math.min(SPRITE_MAX_W / img.w, SPRITE_MAX_H / img.h) * 0.98;
            img = null;
            tooBig.add(sp.name);
          }
        } catch (e) {
          problems.push({ where: sp.name, message: `the costume "${c.name}" could not be drawn (${(e as Error)?.message || "not a picture this app can read"})` });
          continue;
        }
        if (!img) {
          problems.push({ where: sp.name, message: `the costume "${c.name}" is too big to draw` });
          continue;
        }
        list.push({ index: images.length, w: img.w, h: img.h, cx: c.rotationCenterX * scale, cy: c.rotationCenterY * scale });
        images.push(img);
      }
      infos.set(sp.name, list);
    }
    if (problems.length) return { ...fail(""), problems };
    if (images.length > JSP_MAX_SPRITES) return fail(`${images.length} costumes: the device takes ${JSP_MAX_SPRITES}`);
    const size = 8 + images.reduce((a, i) => a + 8 + i.w * i.h * 2, 0);
    if (size <= JSP_MAX_BYTES) break;
    shrink *= Math.sqrt(JSP_MAX_BYTES / size) * 0.95;
    if (attempt === 3) return fail("The costumes do not fit in the device's 40 KB for sprites, even shrunk");
  }
  if (tooBig.size) warnings.push(`some costumes are bigger than the screen and were drawn smaller (${[...tooBig].join(", ")})`);
  if (shrink < 1) warnings.push(`the costumes were drawn at ${Math.round(shrink * 100)}% to fit the device's 40 KB for sprites`);
  if (!images.length) images.push({ w: 1, h: 1, rgba: new Uint8Array(4) });

  // backdrops: one colour each, the average of the picture
  const colours: number[] = [];
  for (const c of arr(stage.costumes)) {
    const data = c && typeof c === "object" ? asset(c) : undefined;
    let col = 0xffffff;
    if (data) {
      const res = c.dataFormat === "svg" ? 1 : positive(c.bitmapResolution, 1);
      try {
        col = average(await rasterize(data, c.dataFormat, 24 / 480 / res));
      } catch {
        warnings.push(`the backdrop "${c.name}" could not be drawn: it is shown white`);
      }
    }
    colours.push(col);
  }
  if (arr(stage.costumes).length) warnings.push("backdrops are shown as one colour each (a full picture does not fit in memory)");
  if (sprites.some((s) => (s.rotationStyle ?? "all around") === "all around")) warnings.push("sprites do not rotate on screen (left-right flipping works)");

  let code: ScratchCode;
  try {
    code = generateScratch(project, infos, colours, title);
  } catch (e) {
    // a shape of project.json the converter does not expect: say so instead of a bare script error
    return fail(`project.json is damaged or not from Scratch 3 (${(e as Error)?.message ?? e})`);
  }
  const sheet = encodeJsp(images);
  return {
    ok: code.ok, problems: code.problems, warnings: [...warnings, ...code.warnings], main: code.main, sheet,
    stats: { sprites: sprites.length, costumes: images.length, sheetBytes: sheet.length, scale: shrink },
  };
}

function average(img: RgbaImage): number {
  let r = 0, g = 0, b = 0, n = 0;
  for (let i = 0; i < img.w * img.h; i++) {
    const a = img.rgba[i * 4 + 3];
    if (a < 128) continue;
    r += img.rgba[i * 4];
    g += img.rgba[i * 4 + 1];
    b += img.rgba[i * 4 + 2];
    n++;
  }
  if (!n) return 0xffffff;
  return (Math.round(r / n) << 16) | (Math.round(g / n) << 8) | Math.round(b / n);
}
