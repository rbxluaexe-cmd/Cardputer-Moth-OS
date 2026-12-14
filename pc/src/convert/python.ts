// A small Python 3 subset -> Luau translator, for micro:bit-style MicroPython programs (microbit.ts).
//
// What it covers: assignments (also a, b = b, a and +=), if / elif / else, while, for over range() / lists /
// strings / enumerate(), def with default values, return, break, continue, pass, global, imports (dropped),
// numbers, strings (also f-strings), True / False / None, lists, dicts, indexing (0-based, like Python),
// arithmetic, comparisons (also chained), and / or / not, in / not in, x if c else y.
// What it refuses, with the line: classes, try / except, with, lambda, yield, slices, list comprehensions,
// *args / **kwargs, decorators, nested functions that assign outer variables (nonlocal).
//
// The Luau output keeps every statement on the line it had in the Python file, so an error on the device
// ("main.luau:12: ...") points at line 12 of the Python program.

export interface PyProblem {
  line: number;
  message: string;
}
export class PyError extends Error {
  line: number;
  constructor(line: number, message: string) {
    super(message);
    this.line = line;
  }
}

// ---------------------------------------------------------------- tokens
type TokKind = "name" | "num" | "str" | "fstr" | "op" | "nl" | "indent" | "dedent" | "eof";
interface Tok {
  k: TokKind;
  v: string;
  line: number;
}

const OPS = ["**=", "//=", ">>=", "<<=", "...", "**", "//", "==", "!=", "<=", ">=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "->", ">>", "<<",
  "(", ")", "[", "]", "{", "}", ",", ":", ".", ";", "=", "+", "-", "*", "/", "%", "<", ">", "&", "|", "^", "~", "@"];

function unescape(body: string, line: number, raw: boolean): string {
  if (raw) return body;
  let out = "";
  for (let i = 0; i < body.length; i++) {
    const c = body[i];
    if (c !== "\\") {
      out += c;
      continue;
    }
    const n = body[++i];
    if (n === undefined) break;
    const simple: Record<string, string> = { n: "\n", t: "\t", r: "\r", "\\": "\\", "'": "'", '"': '"', "0": "\0", a: "\x07", b: "\b", f: "\f", v: "\v", "\n": "" };
    if (n in simple) out += simple[n];
    else if (n === "x") {
      out += String.fromCharCode(parseInt(body.substr(i + 1, 2), 16));
      i += 2;
    } else if (n === "u") {
      out += String.fromCharCode(parseInt(body.substr(i + 1, 4), 16));
      i += 4;
    } else out += "\\" + n;
  }
  void line;
  return out;
}

export function tokenize(src: string): Tok[] {
  const toks: Tok[] = [];
  const indents = [0];
  let i = 0;
  let line = 1;
  let depth = 0; // open brackets: newlines and indentation are ignored inside
  let atLineStart = true;
  const n = src.length;
  while (i < n) {
    if (atLineStart && depth === 0) {
      // measure indentation; skip blank and comment-only lines
      let col = 0;
      let j = i;
      while (j < n && (src[j] === " " || src[j] === "\t")) {
        col += src[j] === "\t" ? 8 - (col % 8) : 1;
        j++;
      }
      if (j >= n) break;
      if (src[j] === "\n" || src[j] === "\r" || src[j] === "#") {
        while (j < n && src[j] !== "\n") j++;
        i = j + 1;
        line++;
        continue;
      }
      i = j;
      atLineStart = false;
      const top = indents[indents.length - 1];
      if (col > top) {
        indents.push(col);
        toks.push({ k: "indent", v: "", line });
      } else {
        while (col < indents[indents.length - 1]) {
          indents.pop();
          toks.push({ k: "dedent", v: "", line });
        }
        if (col !== indents[indents.length - 1]) throw new PyError(line, "unindent does not match any outer indentation level");
      }
    }
    const c = src[i];
    if (c === "\n") {
      if (depth === 0) {
        toks.push({ k: "nl", v: "", line });
        atLineStart = true;
      }
      line++;
      i++;
      continue;
    }
    if (c === " " || c === "\t" || c === "\r") {
      i++;
      continue;
    }
    if (c === "#") {
      while (i < n && src[i] !== "\n") i++;
      continue;
    }
    if (c === "\\" && src[i + 1] === "\n") {
      i += 2;
      line++;
      continue;
    }
    // strings (with optional r / f / b prefixes)
    const pm = /^([rRfFbBuU]{0,2})('''|"""|'|")/.exec(src.slice(i, i + 5));
    if (pm && (pm[1] === "" || /^[A-Za-z]/.test(c))) {
      const prefix = pm[1].toLowerCase();
      const q = pm[2];
      const startLine = line;
      let j = i + pm[0].length;
      let body = "";
      for (;;) {
        if (j >= n) throw new PyError(startLine, "unterminated string");
        if (src.startsWith(q, j)) break;
        if (src[j] === "\\" && !prefix.includes("r")) {
          body += src[j] + src[j + 1];
          if (src[j + 1] === "\n") line++;
          j += 2;
          continue;
        }
        if (src[j] === "\n") {
          if (q.length === 1) throw new PyError(startLine, "unterminated string");
          line++;
        }
        body += src[j++];
      }
      i = j + q.length;
      const text = prefix.includes("f") ? body : unescape(body, startLine, prefix.includes("r"));
      toks.push({ k: prefix.includes("f") ? "fstr" : "str", v: text, line: startLine });
      continue;
    }
    if (/[A-Za-z_]/.test(c)) {
      let j = i + 1;
      while (j < n && /[A-Za-z0-9_]/.test(src[j])) j++;
      toks.push({ k: "name", v: src.slice(i, j), line });
      i = j;
      continue;
    }
    if (/[0-9]/.test(c) || (c === "." && /[0-9]/.test(src[i + 1] ?? ""))) {
      const m = /^(0[xX][0-9a-fA-F_]+|0[bB][01_]+|0[oO][0-7_]+|(\d[\d_]*)?\.?\d*([eE][+-]?\d+)?)/.exec(src.slice(i));
      const t = m![0];
      toks.push({ k: "num", v: t.replace(/_/g, ""), line });
      i += t.length;
      continue;
    }
    const op = OPS.find((o) => src.startsWith(o, i));
    if (!op) throw new PyError(line, `unexpected character '${c}'`);
    if (op === "(" || op === "[" || op === "{") depth++;
    if (op === ")" || op === "]" || op === "}") depth = Math.max(0, depth - 1);
    toks.push({ k: "op", v: op, line });
    i += op.length;
  }
  if (!atLineStart) toks.push({ k: "nl", v: "", line });
  while (indents.length > 1) {
    indents.pop();
    toks.push({ k: "dedent", v: "", line });
  }
  toks.push({ k: "eof", v: "", line });
  return toks;
}

// ---------------------------------------------------------------- AST
export type Expr =
  | { t: "name"; id: string; line: number }
  | { t: "num"; v: string; line: number }
  | { t: "str"; v: string; line: number }
  | { t: "fstr"; parts: Array<string | Expr>; line: number }
  | { t: "const"; v: "True" | "False" | "None"; line: number }
  | { t: "list"; items: Expr[]; line: number }
  | { t: "dict"; keys: Expr[]; vals: Expr[]; line: number }
  | { t: "bin"; op: string; l: Expr; r: Expr; line: number }
  | { t: "unary"; op: string; e: Expr; line: number }
  | { t: "bool"; op: "and" | "or"; l: Expr; r: Expr; line: number }
  | { t: "not"; e: Expr; line: number }
  | { t: "cmp"; ops: string[]; items: Expr[]; line: number }
  | { t: "ifexp"; c: Expr; a: Expr; b: Expr; line: number }
  | { t: "call"; f: Expr; args: Expr[]; kw: Array<[string, Expr]>; line: number }
  | { t: "attr"; o: Expr; name: string; line: number }
  | { t: "index"; o: Expr; i: Expr; line: number };

export type Stmt =
  | { t: "expr"; e: Expr; line: number }
  | { t: "assign"; targets: Expr[]; value: Expr; line: number }
  | { t: "aug"; target: Expr; op: string; value: Expr; line: number }
  | { t: "if"; c: Expr; body: Stmt[]; orelse: Stmt[]; line: number; end: number }
  | { t: "while"; c: Expr; body: Stmt[]; line: number; end: number }
  | { t: "for"; targets: string[]; iter: Expr; body: Stmt[]; line: number; end: number }
  | { t: "def"; name: string; params: Array<{ name: string; def?: Expr }>; body: Stmt[]; line: number; end: number }
  | { t: "return"; e?: Expr; line: number }
  | { t: "break" | "continue" | "pass"; line: number }
  | { t: "global"; names: string[]; line: number }
  | { t: "import"; module: string; names: string[]; line: number; from?: boolean };

// ---------------------------------------------------------------- parser
/** deepest nesting of brackets, operators and blocks (CPython stops near here too; deeper would overflow the stack) */
const MAX_DEPTH = 100;

class Parser {
  i = 0;
  depth = 0;
  toks: Tok[];
  constructor(toks: Tok[]) {
    this.toks = toks;
  }
  peek(o = 0): Tok {
    return this.toks[Math.min(this.i + o, this.toks.length - 1)];
  }
  next(): Tok {
    return this.toks[this.i++];
  }
  isOp(v: string, o = 0) {
    const t = this.peek(o);
    return t.k === "op" && t.v === v;
  }
  isName(v: string, o = 0) {
    const t = this.peek(o);
    return t.k === "name" && t.v === v;
  }
  expectOp(v: string) {
    const t = this.next();
    if (t.k !== "op" || t.v !== v) throw new PyError(t.line, `expected '${v}'` + (t.k === "eof" ? " before the end" : ""));
    return t;
  }
  expectName(): Tok {
    const t = this.next();
    if (t.k !== "name" || KEYWORDS.has(t.v)) throw new PyError(t.line, "expected a name");
    return t;
  }
  lastLine() {
    return this.toks[Math.max(0, this.i - 1)].line;
  }
  deeper<T>(f: () => T): T {
    if (++this.depth > MAX_DEPTH) throw new PyError(this.peek().line, `nested more than ${MAX_DEPTH} levels deep`);
    try {
      return f();
    } finally {
      this.depth--;
    }
  }

  program(): Stmt[] {
    const out: Stmt[] = [];
    while (this.peek().k !== "eof") {
      if (this.peek().k === "nl") {
        this.next();
        continue;
      }
      out.push(...this.statement());
    }
    return out;
  }

  block(): Stmt[] {
    return this.deeper(() => this.blockIn());
  }
  blockIn(): Stmt[] {
    this.expectOp(":");
    if (this.peek().k !== "nl") {
      // one-line body: if x: y = 1
      const s = this.simpleLine();
      return s;
    }
    this.next();
    if (this.peek().k !== "indent") throw new PyError(this.peek().line, "expected an indented block");
    this.next();
    const body: Stmt[] = [];
    while (this.peek().k !== "dedent" && this.peek().k !== "eof") {
      if (this.peek().k === "nl") {
        this.next();
        continue;
      }
      body.push(...this.statement());
    }
    if (this.peek().k === "dedent") this.next();
    return body;
  }

  statement(): Stmt[] {
    const t = this.peek();
    if (t.k === "op" && t.v === "@") throw new PyError(t.line, "decorators are not supported");
    if (t.k === "name") {
      switch (t.v) {
        case "if":
          return [this.ifStmt()];
        case "while": {
          this.next();
          const c = this.expr();
          const body = this.block();
          return [{ t: "while", c, body, line: t.line, end: this.lastLine() }];
        }
        case "for": {
          this.next();
          const targets = [this.expectName().v];
          while (this.isOp(",")) {
            this.next();
            targets.push(this.expectName().v);
          }
          if (!this.isName("in")) throw new PyError(t.line, "expected 'in'");
          this.next();
          const iter = this.exprList();
          const body = this.block();
          if (this.isName("else")) throw new PyError(this.peek().line, "for ... else is not supported");
          return [{ t: "for", targets, iter, body, line: t.line, end: this.lastLine() }];
        }
        case "def": {
          this.next();
          const name = this.expectName().v;
          this.expectOp("(");
          const params: Array<{ name: string; def?: Expr }> = [];
          while (!this.isOp(")")) {
            if (this.isOp("*") || this.isOp("**")) throw new PyError(t.line, "*args and **kwargs are not supported");
            const p = this.expectName().v;
            if (this.isOp(":")) {
              this.next();
              this.expr(); // type annotation, ignored
            }
            let def: Expr | undefined;
            if (this.isOp("=")) {
              this.next();
              def = this.expr();
            }
            params.push({ name: p, def });
            if (!this.isOp(",")) break;
            this.next();
          }
          this.expectOp(")");
          if (this.isOp("->")) {
            this.next();
            this.expr();
          }
          const body = this.block();
          return [{ t: "def", name, params, body, line: t.line, end: this.lastLine() }];
        }
        case "class":
          throw new PyError(t.line, "classes are not supported (use functions and lists)");
        case "try":
        case "except":
        case "finally":
        case "raise":
          throw new PyError(t.line, `'${t.v}' is not supported`);
        case "with":
        case "lambda":
        case "yield":
        case "async":
        case "await":
        case "nonlocal":
        case "del":
        case "assert":
          throw new PyError(t.line, `'${t.v}' is not supported`);
        case "elif":
        case "else":
          throw new PyError(t.line, `'${t.v}' without an 'if' above it`);
      }
    }
    return this.simpleLine();
  }

  ifStmt(): Stmt {
    const t = this.next(); // if / elif
    const c = this.expr();
    const body = this.block();
    let orelse: Stmt[] = [];
    if (this.isName("elif")) orelse = [this.ifStmt()];
    else if (this.isName("else")) {
      this.next();
      orelse = this.block();
    }
    return { t: "if", c, body, orelse, line: t.line, end: this.lastLine() };
  }

  simpleLine(): Stmt[] {
    const out: Stmt[] = [this.simple()];
    while (this.isOp(";")) {
      this.next();
      if (this.peek().k === "nl" || this.peek().k === "eof") break;
      out.push(this.simple());
    }
    const t = this.peek();
    if (t.k === "nl") this.next();
    else if (t.k !== "eof" && t.k !== "dedent") throw new PyError(t.line, `unexpected '${t.v || t.k}'`);
    return out;
  }

  simple(): Stmt {
    const t = this.peek();
    if (t.k === "name") {
      switch (t.v) {
        case "pass":
        case "break":
        case "continue":
          this.next();
          return { t: t.v, line: t.line };
        case "return": {
          this.next();
          const done = this.peek().k === "nl" || this.peek().k === "eof" || this.isOp(";");
          return { t: "return", e: done ? undefined : this.exprList(), line: t.line };
        }
        case "global": {
          this.next();
          const names = [this.expectName().v];
          while (this.isOp(",")) {
            this.next();
            names.push(this.expectName().v);
          }
          return { t: "global", names, line: t.line };
        }
        case "import": {
          this.next();
          const m = this.dotted();
          const names = [m];
          if (this.isName("as")) throw new PyError(t.line, "import ... as is not supported");
          while (this.isOp(",")) {
            this.next();
            names.push(this.dotted());
          }
          return { t: "import", module: m, names, line: t.line };
        }
        case "from": {
          this.next();
          const m = this.dotted();
          if (!this.isName("import")) throw new PyError(t.line, "expected 'import'");
          this.next();
          const names: string[] = [];
          if (this.isOp("*")) {
            this.next();
            names.push("*");
          } else {
            const paren = this.isOp("(");
            if (paren) this.next();
            names.push(this.expectName().v);
            while (this.isOp(",")) {
              this.next();
              if (paren && this.isOp(")")) break;
              names.push(this.expectName().v);
            }
            if (paren) this.expectOp(")");
          }
          return { t: "import", module: m, names, line: t.line, from: true };
        }
      }
    }
    const e = this.exprList();
    if (this.isOp("=")) {
      const targets = [e];
      let value: Expr = e;
      while (this.isOp("=")) {
        this.next();
        value = this.exprList();
        targets.push(value);
      }
      targets.pop();
      for (const tg of targets) checkTarget(tg);
      return { t: "assign", targets, value, line: t.line };
    }
    const aug = ["+=", "-=", "*=", "/=", "//=", "%=", "**="].find((o) => this.isOp(o));
    if (aug) {
      this.next();
      checkTarget(e);
      if (e.t === "list") throw new PyError(t.line, "cannot use += on a tuple");
      return { t: "aug", target: e, op: aug.slice(0, -1), value: this.expr(), line: t.line };
    }
    if (["&=", "|=", "^=", ">>=", "<<="].some((o) => this.isOp(o))) throw new PyError(t.line, "bit operators are not supported");
    if (this.isOp(":")) throw new PyError(t.line, "variable annotations are not supported");
    return { t: "expr", e, line: t.line };
  }

  dotted(): string {
    let s = this.expectName().v;
    while (this.isOp(".")) {
      this.next();
      s += "." + this.expectName().v;
    }
    return s;
  }

  // a, b, c  -> a tuple (list) when there is a comma
  exprList(): Expr {
    const first = this.expr();
    if (!this.isOp(",")) return first;
    const items = [first];
    while (this.isOp(",")) {
      this.next();
      if (this.atExprEnd()) break;
      items.push(this.expr());
    }
    return { t: "list", items, line: first.line };
  }
  atExprEnd() {
    const t = this.peek();
    return t.k === "nl" || t.k === "eof" || (t.k === "op" && [")", "]", "}", "=", ":", ";"].includes(t.v));
  }

  expr(): Expr {
    return this.deeper(() => this.exprIn());
  }
  exprIn(): Expr {
    const line = this.peek().line;
    if (this.isName("lambda")) throw new PyError(line, "lambda is not supported");
    const a = this.orExpr();
    if (this.isName("if")) {
      this.next();
      const c = this.orExpr();
      if (!this.isName("else")) throw new PyError(line, "expected 'else'");
      this.next();
      const b = this.expr();
      return { t: "ifexp", c, a, b, line };
    }
    return a;
  }
  orExpr(): Expr {
    let l = this.andExpr();
    while (this.isName("or")) {
      const line = this.next().line;
      l = { t: "bool", op: "or", l, r: this.andExpr(), line };
    }
    return l;
  }
  andExpr(): Expr {
    let l = this.notExpr();
    while (this.isName("and")) {
      const line = this.next().line;
      l = { t: "bool", op: "and", l, r: this.notExpr(), line };
    }
    return l;
  }
  notExpr(): Expr {
    if (this.isName("not")) {
      const line = this.next().line;
      return { t: "not", e: this.deeper(() => this.notExpr()), line };
    }
    return this.comparison();
  }
  comparison(): Expr {
    const first = this.arith();
    const ops: string[] = [];
    const items = [first];
    for (;;) {
      const t = this.peek();
      let op: string | null = null;
      if (t.k === "op" && ["==", "!=", "<", ">", "<=", ">="].includes(t.v)) {
        this.next();
        op = t.v;
      } else if (this.isName("in")) {
        this.next();
        op = "in";
      } else if (this.isName("not") && this.isName("in", 1)) {
        this.next();
        this.next();
        op = "not in";
      } else if (this.isName("is")) {
        this.next();
        if (this.isName("not")) {
          this.next();
          op = "!=";
        } else op = "==";
      }
      if (!op) break;
      ops.push(op);
      items.push(this.arith());
    }
    return ops.length ? { t: "cmp", ops, items, line: first.line } : first;
  }
  arith(): Expr {
    if (["|", "&", "^", "<<", ">>"].some((o) => this.isOp(o, 0))) throw new PyError(this.peek().line, "bit operators are not supported");
    let l = this.term();
    while (this.isOp("+") || this.isOp("-")) {
      const t = this.next();
      l = { t: "bin", op: t.v, l, r: this.term(), line: t.line };
    }
    if (["|", "&", "^", "<<", ">>"].some((o) => this.isOp(o))) throw new PyError(this.peek().line, "bit operators are not supported");
    return l;
  }
  term(): Expr {
    let l = this.factor();
    while (["*", "/", "//", "%", "@"].some((o) => this.isOp(o))) {
      const t = this.next();
      if (t.v === "@") throw new PyError(t.line, "'@' is not supported");
      l = { t: "bin", op: t.v, l, r: this.factor(), line: t.line };
    }
    return l;
  }
  factor(): Expr {
    if (this.isOp("-") || this.isOp("+")) {
      const t = this.next();
      return { t: "unary", op: t.v, e: this.deeper(() => this.factor()), line: t.line };
    }
    if (this.isOp("~")) throw new PyError(this.peek().line, "bit operators are not supported");
    return this.power();
  }
  power(): Expr {
    const b = this.postfix();
    if (this.isOp("**")) {
      const t = this.next();
      return { t: "bin", op: "**", l: b, r: this.deeper(() => this.factor()), line: t.line };
    }
    return b;
  }
  postfix(): Expr {
    let e = this.atom();
    for (;;) {
      if (this.isOp("(")) {
        const line = this.next().line;
        const args: Expr[] = [];
        const kw: Array<[string, Expr]> = [];
        while (!this.isOp(")")) {
          if (this.isOp("*") || this.isOp("**")) throw new PyError(line, "*args and **kwargs are not supported");
          if (this.peek().k === "name" && this.isOp("=", 1)) {
            const k = this.next().v;
            this.next();
            kw.push([k, this.expr()]);
          } else {
            if (kw.length) throw new PyError(line, "positional argument after a keyword argument");
            args.push(this.expr());
          }
          if (this.isName("for")) throw new PyError(line, "generator expressions are not supported");
          if (!this.isOp(",")) break;
          this.next();
        }
        this.expectOp(")");
        e = { t: "call", f: e, args, kw, line };
      } else if (this.isOp("[")) {
        const line = this.next().line;
        if (this.isOp(":")) throw new PyError(line, "slices (a[x:y]) are not supported");
        const i = this.exprList();
        if (this.isOp(":")) throw new PyError(line, "slices (a[x:y]) are not supported");
        this.expectOp("]");
        e = { t: "index", o: e, i, line };
      } else if (this.isOp(".")) {
        const line = this.next().line;
        e = { t: "attr", o: e, name: this.expectName().v, line };
      } else return e;
    }
  }
  atom(): Expr {
    const t = this.next();
    switch (t.k) {
      case "num":
        return { t: "num", v: t.v, line: t.line };
      case "str":
      case "fstr": {
        // adjacent literals join: "a" "b"
        let parts: Array<string | Expr> = t.k === "fstr" ? parseFString(t.v, t.line) : [t.v];
        let isF = t.k === "fstr";
        while (this.peek().k === "str" || this.peek().k === "fstr") {
          const n = this.next();
          parts = parts.concat(n.k === "fstr" ? parseFString(n.v, n.line) : [n.v]);
          isF ||= n.k === "fstr";
        }
        if (!isF) return { t: "str", v: parts.join(""), line: t.line };
        return { t: "fstr", parts, line: t.line };
      }
      case "name":
        if (t.v === "True" || t.v === "False" || t.v === "None") return { t: "const", v: t.v, line: t.line };
        if (KEYWORDS.has(t.v)) throw new PyError(t.line, `unexpected '${t.v}'`);
        return { t: "name", id: t.v, line: t.line };
      case "op":
        if (t.v === "(") {
          if (this.isOp(")")) {
            this.next();
            return { t: "list", items: [], line: t.line };
          }
          const e = this.exprList();
          if (this.isName("for")) throw new PyError(t.line, "generator expressions are not supported");
          this.expectOp(")");
          return e;
        }
        if (t.v === "[") {
          const items: Expr[] = [];
          while (!this.isOp("]")) {
            items.push(this.expr());
            if (this.isName("for")) throw new PyError(t.line, "list comprehensions are not supported (use a for loop and append)");
            if (!this.isOp(",")) break;
            this.next();
          }
          this.expectOp("]");
          return { t: "list", items, line: t.line };
        }
        if (t.v === "{") {
          const keys: Expr[] = [];
          const vals: Expr[] = [];
          while (!this.isOp("}")) {
            keys.push(this.expr());
            if (!this.isOp(":")) throw new PyError(t.line, "sets are not supported");
            this.next();
            vals.push(this.expr());
            if (this.isName("for")) throw new PyError(t.line, "dict comprehensions are not supported");
            if (!this.isOp(",")) break;
            this.next();
          }
          this.expectOp("}");
          return { t: "dict", keys, vals, line: t.line };
        }
        break;
    }
    throw new PyError(t.line, t.k === "eof" ? "unexpected end of the program" : t.k === "nl" ? "unexpected end of the line" : `unexpected '${t.v || t.k}'`);
  }
}

const KEYWORDS = new Set(["False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif", "else",
  "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise", "return", "try",
  "while", "with", "yield"]);

function checkTarget(e: Expr) {
  if (e.t === "name" || e.t === "index" || e.t === "attr") return;
  if (e.t === "list") {
    if (!e.items.length) throw new PyError(e.line, "cannot assign to an empty tuple or list");
    for (const i of e.items) if (i.t !== "name") throw new PyError(e.line, "only names can be unpacked (a, b = ...)");
    return;
  }
  throw new PyError(e.line, "cannot assign to this");
}

function parseFString(body: string, line: number): Array<string | Expr> {
  const parts: Array<string | Expr> = [];
  let lit = "";
  for (let i = 0; i < body.length; i++) {
    const c = body[i];
    if (c === "{" && body[i + 1] === "{") {
      lit += "{";
      i++;
    } else if (c === "}" && body[i + 1] === "}") {
      lit += "}";
      i++;
    } else if (c === "{") {
      let j = i + 1;
      let d = 1;
      while (j < body.length && d > 0) {
        if (body[j] === "{") d++;
        else if (body[j] === "}") d--;
        if (d > 0) j++;
      }
      if (d !== 0) throw new PyError(line, "f-string: '}' missing");
      let inner = body.slice(i + 1, j);
      if (/![rsa]$/.test(inner)) inner = inner.slice(0, -2);
      if (/:[^\]\)]*$/.test(inner) && !inner.includes("[")) throw new PyError(line, "f-string format specs ({x:.2f}) are not supported: use round()");
      if (lit) parts.push(unescape(lit, line, false));
      lit = "";
      try {
        const p = new Parser(tokenize(inner + "\n").map((t) => ({ ...t, line })));
        parts.push(p.expr());
        const rest = p.peek();
        if (rest.k !== "nl" && rest.k !== "eof") throw new PyError(line, `unexpected '${rest.v || rest.k}' in {${inner}}`);
      } catch (e) {
        // the expression's own line numbers start at 1: the error belongs to the f-string's line
        if (e instanceof PyError) throw new PyError(line, e.message.startsWith("f-string") ? e.message : `f-string: ${e.message}`);
        throw e;
      }
      i = j;
    } else lit += c;
  }
  if (lit) parts.push(unescape(lit, line, false));
  return parts;
}

export function parse(src: string): Stmt[] {
  return new Parser(tokenize(src.replace(/\r\n?/g, "\n"))).program();
}

// ---------------------------------------------------------------- Luau output
const LUA_RESERVED = new Set(["and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or",
  "repeat", "return", "then", "true", "until", "while", "continue", "goto", "type", "export", "typeof"]);
export function luaName(n: string): string {
  return LUA_RESERVED.has(n) || n.startsWith("__") ? n + "_" : n;
}

export function luaString(s: string): string {
  let out = '"';
  for (const ch of String(s)) {
    const c = ch.codePointAt(0)!;
    if (ch === '"') out += '\\"';
    else if (ch === "\\") out += "\\\\";
    else if (ch === "\n") out += "\\n";
    else if (ch === "\r") out += "\\r";
    else if (ch === "\t") out += "\\t";
    else if (c < 32 || c === 127) out += "\\" + c.toString().padStart(3, "0");
    else if (c > 127) out += `\\u{${c.toString(16)}}`;
    else out += ch;
  }
  return out + '"';
}

/** How the translator treats names: modules called with '.', functions known to return booleans, renames. */
export interface Dialect {
  modules: Set<string>;
  boolCalls: Set<string>; // "button_a.is_pressed" or "len" style keys
  /** module.attr -> replacement expression (e.g. "time.sleep" -> "__sleep_s") */
  renames: Map<string, string>;
  /** signatures for keyword arguments of known functions: "display.scroll" -> ["text", "delay", "wait", "loop"] */
  signatures: Map<string, string[]>;
  /** modules whose prefix is dropped: microbit.display -> display */
  transparent: Set<string>;
}

interface Scope {
  locals: Set<string>; // declared at the top of this function
  globals: Set<string>; // 'global x' inside a def
  isModule: boolean;
}

export interface Translation {
  lua: string;
  usedNames: Set<string>;
}

export class Emitter {
  lines: string[] = [];
  used = new Set<string>();
  defs = new Map<string, string[]>(); // user functions -> parameter names (keyword arguments)
  /** from random import randint: randint -> random.randint (names the program never assigns) */
  aliases = new Map<string, string>();
  /** for loops so far (each gets its own hidden loop variables) */
  private loops = 0;
  private scope: Scope = { locals: new Set(), globals: new Set(), isModule: true };
  d: Dialect;
  constructor(d: Dialect) {
    this.d = d;
  }

  put(line: number, code: string) {
    while (this.lines.length < line) this.lines.push("");
    const i = line - 1;
    this.lines[i] = this.lines[i] ? this.lines[i] + " " + code : code;
  }

  // ---- expressions ----
  dotted(e: Expr): string | null {
    if (e.t === "name") return this.aliases.get(e.id) ?? e.id;
    if (e.t === "attr") {
      const o = this.dotted(e.o);
      return o ? `${o}.${e.name}` : null;
    }
    return null;
  }
  /** microbit.display.show -> display.show (module prefixes the runtime does not need) */
  strip(path: string): string {
    for (const m of this.d.transparent) if (path.startsWith(m + ".")) return path.slice(m.length + 1);
    return path;
  }
  isBoolish(e: Expr): boolean {
    if (e.t === "cmp" || e.t === "not" || (e.t === "const" && e.v !== "None")) return true;
    if (e.t === "bool") return this.isBoolish(e.l) && this.isBoolish(e.r);
    if (e.t === "call") {
      const p = this.dotted(e.f);
      return !!p && this.d.boolCalls.has(this.strip(p));
    }
    return false;
  }
  cond(e: Expr): string {
    // Python's and / or test each side the Python way (0, "", [] and None are false; in Luau only nil and false are)
    if (e.t === "bool") return `(${this.cond(e.l)} ${e.op} ${this.cond(e.r)})`;
    return this.isBoolish(e) ? this.ex(e) : `__truthy(${this.ex(e)})`;
  }
  /** a and b / a or b as a value: Python gives back one of the two sides, chosen by Python truth */
  boolValue(e: Extract<Expr, { t: "bool" }>): string {
    const l = this.ex(e.l);
    const r = this.ex(e.r);
    // a real boolean on the left: Luau's and / or already pick the same side
    if (this.isBoolish(e.l)) return `(${l} ${e.op} ${r})`;
    const pickLeft = e.op === "or" ? "" : "not ";
    // a name or a literal can be read twice; anything else (a call) is evaluated once, in a small function
    if (e.l.t === "name" || e.l.t === "num" || e.l.t === "str" || e.l.t === "const") {
      return e.op === "or" ? `(if __truthy(${l}) then ${l} else ${r})` : `(if __truthy(${l}) then ${r} else ${l})`;
    }
    return `(function(__v) if ${pickLeft}__truthy(__v) then return __v end return ${r} end)(${l})`;
  }
  isNumLit(e: Expr) {
    return e.t === "num" || (e.t === "unary" && e.e.t === "num");
  }
  isStrLit(e: Expr) {
    return e.t === "str" || e.t === "fstr";
  }
  num(v: string): string {
    if (/^0[bB]/.test(v)) return String(parseInt(v.slice(2), 2));
    if (/^0[oO]/.test(v)) return String(parseInt(v.slice(2), 8));
    return v;
  }
  /** an expression before '.', ':' or '(': a literal needs brackets there in Luau ("".x, 0() and nil:f() do not parse) */
  prefix(e: Expr): string {
    const s = this.ex(e);
    return e.t === "str" || e.t === "num" || e.t === "const" || e.t === "dict" ? `(${s})` : s;
  }
  ex(e: Expr): string {
    switch (e.t) {
      case "num":
        return this.num(e.v);
      case "str":
        return luaString(e.v);
      case "fstr":
        return "(" + e.parts.map((p) => (typeof p === "string" ? luaString(p) : `__str(${this.ex(p)})`)).join(" .. ") + ")";
      case "const":
        return e.v === "True" ? "true" : e.v === "False" ? "false" : "nil";
      case "name": {
        const alias = this.aliases.get(e.id);
        if (alias) {
          const [m, member] = alias.split(".");
          return this.ex({ t: "attr", o: { t: "name", id: m, line: e.line }, name: member, line: e.line });
        }
        this.used.add(e.id);
        const r = this.d.renames.get(e.id);
        return r ?? luaName(e.id);
      }
      case "list":
        if (!e.items.length) return "__list({}, 0)";
        return `__list({[0] = ${e.items.map((i) => this.ex(i)).join(", ")}}, ${e.items.length})`;
      case "dict":
        return "{" + e.keys.map((k, i) => `[${this.ex(k)}] = ${this.ex(e.vals[i])}`).join(", ") + "}";
      case "unary":
        return e.op === "-" ? `(-${this.ex(e.e)})` : this.ex(e.e);
      case "not":
        return `(not ${this.cond(e.e)})`;
      case "bool":
        return this.boolValue(e);
      case "ifexp":
        return `(if ${this.cond(e.c)} then ${this.ex(e.a)} else ${this.ex(e.b)})`;
      case "bin": {
        const l = this.ex(e.l);
        const r = this.ex(e.r);
        switch (e.op) {
          case "+":
            return this.isNumLit(e.l) || this.isNumLit(e.r) ? `(${l} + ${r})` : `__add(${l}, ${r})`;
          case "-":
            return `(${l} - ${r})`;
          case "*":
            return this.isStrLit(e.l) || this.isStrLit(e.r) || e.l.t === "list" || e.r.t === "list" ? `__mul(${l}, ${r})` : `(${l} * ${r})`;
          case "/":
            return `__div(${l}, ${r})`;
          case "//":
            return `__floordiv(${l}, ${r})`;
          case "%":
            return this.isStrLit(e.l) ? `__mod(${l}, ${r})` : `(${l} % ${r})`;
          case "**":
            return `(${l} ^ ${r})`;
        }
        throw new PyError(e.line, `operator ${e.op} is not supported`);
      }
      case "cmp": {
        // chained: a < b < c -> (a < b and b < c); middle items are evaluated twice (fine for names and numbers)
        const parts: string[] = [];
        for (let i = 0; i < e.ops.length; i++) {
          const a = this.ex(e.items[i]);
          const b = this.ex(e.items[i + 1]);
          const op = e.ops[i];
          if (op === "in") parts.push(`__in(${a}, ${b})`);
          else if (op === "not in") parts.push(`(not __in(${a}, ${b}))`);
          else parts.push(`(${a} ${op === "!=" ? "~=" : op} ${b})`);
        }
        return parts.length === 1 ? parts[0] : `(${parts.join(" and ")})`;
      }
      case "index":
        return `__get(${this.ex(e.o)}, ${this.ex(e.i)})`;
      case "attr": {
        const p = this.dotted(e);
        if (p) {
          const s = this.strip(p);
          const r = this.d.renames.get(s);
          if (r) return r;
          const root = s.split(".")[0];
          if (this.d.modules.has(root)) {
            this.used.add(root);
            return s;
          }
        }
        return `${this.prefix(e.o)}.${luaName(e.name)}`;
      }
      case "call":
        return this.call(e);
    }
  }
  call(e: Extract<Expr, { t: "call" }>): string {
    const p = this.dotted(e.f);
    const key = p ? this.strip(p) : null;
    let args = e.args.slice();
    // keyword arguments -> positions (known runtime functions and the program's own defs)
    if (e.kw.length) {
      const sig = (key && (this.d.signatures.get(key) ?? this.defs.get(key))) ?? null;
      if (!sig) throw new PyError(e.line, `keyword arguments are not supported here${key ? ` (${key})` : ""}`);
      const placed: Array<Expr | undefined> = args.slice();
      for (const [k, v] of e.kw) {
        const at = sig.indexOf(k);
        if (at < 0) throw new PyError(e.line, `${key}() has no argument '${k}'`);
        placed[at] = v;
      }
      const out: string[] = [];
      for (let i = 0; i < placed.length; i++) out.push(placed[i] ? this.ex(placed[i]!) : "nil");
      return `${this.callee(e, key)}(${out.join(", ")})`;
    }
    if (key === "enumerate") return `__enumerate(${args.map((a) => this.ex(a)).join(", ")})`;
    if (key === "isinstance" || key === "type") throw new PyError(e.line, `${key}() is not supported`);
    args = args.slice();
    return `${this.callee(e, key)}(${args.map((a) => this.ex(a)).join(", ")})`;
  }
  callee(e: Extract<Expr, { t: "call" }>, key: string | null): string {
    if (key) {
      const r = this.d.renames.get(key);
      if (r) return r;
      const parts = key.split(".");
      if (parts.length === 1) {
        this.used.add(key);
        return luaName(key);
      }
      if (parts.length === 2 && this.d.modules.has(parts[0])) {
        this.used.add(parts[0]);
        return key; // module function: plain call (Image.HEART.invert() is a method call on a value, below)
      }
    }
    // method call on a value: obj.method(...) -> obj:method(...)
    if (e.f.t === "attr") return `${this.prefix(e.f.o)}:${luaName(e.f.name)}`;
    return this.prefix(e.f);
  }

  // ---- statements ----
  declare(name: string) {
    if (this.scope.globals.has(name)) return;
    this.scope.locals.add(name);
  }
  collectLocals(body: Stmt[], into: Set<string>, globals: Set<string>) {
    const visit = (ss: Stmt[]) => {
      for (const s of ss) {
        if (s.t === "global") s.names.forEach((n) => globals.add(n));
        else if (s.t === "assign") {
          for (const tg of s.targets) {
            if (tg.t === "name") into.add(tg.id);
            else if (tg.t === "list") tg.items.forEach((i) => i.t === "name" && into.add(i.id));
          }
        } else if (s.t === "aug" && s.target.t === "name") into.add(s.target.id);
        else if (s.t === "for") s.targets.forEach((n) => into.add(n));
        else if (s.t === "def") into.add(s.name);
        if (s.t === "if") {
          visit(s.body);
          visit(s.orelse);
        } else if (s.t === "while" || s.t === "for") visit(s.body);
      }
    };
    visit(body);
    for (const g of globals) into.delete(g);
  }

  stmts(ss: Stmt[]) {
    for (const s of ss) this.stmt(s);
  }
  target(tg: Expr, value: string, line: number) {
    if (tg.t === "name") this.put(line, `${luaName(tg.id)} = ${value}`);
    else if (tg.t === "index") this.put(line, `__set(${this.ex(tg.o)}, ${this.ex(tg.i)}, ${value})`);
    else if (tg.t === "attr") {
      if (["str", "num", "const", "dict"].includes(tg.o.t)) throw new PyError(line, "cannot set an attribute of a literal value");
      this.put(line, `${this.ex(tg.o)}.${luaName(tg.name)} = ${value}`);
    }
  }
  stmt(s: Stmt) {
    switch (s.t) {
      case "pass":
        return;
      case "import":
        return;
      case "global":
        return;
      case "break":
        // in a do block: Luau wants break / continue last in a block, Python allows lines after them
        this.put(s.line, "do break end");
        return;
      case "continue":
        this.put(s.line, "do continue end");
        return;
      case "expr":
        if (s.e.t !== "call") {
          if (s.e.t === "str") return; // docstring
          throw new PyError(s.line, "this line does nothing (a value on its own)");
        }
        {
          const code = this.ex(s.e);
          // a call on a literal starts with "(", which Luau would read as more of the previous statement
          this.put(s.line, code.startsWith("(") ? `do local _ = ${code} end` : code + ";");
        }
        return;
      case "return":
        this.put(s.line, s.e ? `do return ${this.ex(s.e)} end` : "do return end");
        return;
      case "assign": {
        const v = s.value;
        for (const tg of s.targets) {
          if (tg.t === "list") {
            if (v.t === "list" && v.items.length === tg.items.length && s.targets.length === 1) {
              this.put(s.line, `${tg.items.map((i) => luaName((i as { id: string }).id)).join(", ")} = ${v.items.map((i) => this.ex(i)).join(", ")}`);
            } else {
              this.put(s.line, `do local __t = ${this.ex(v)};`);
              tg.items.forEach((it, k) => this.put(s.line, `${luaName((it as { id: string }).id)} = __get(__t, ${k});`));
              this.put(s.line, "end");
            }
          } else if (s.targets.length === 1) this.target(tg, this.ex(v), s.line);
        }
        if (s.targets.length > 1) {
          this.put(s.line, `do local __v = ${this.ex(v)};`);
          for (const tg of s.targets) this.target(tg, "__v", s.line);
          this.put(s.line, "end");
        }
        return;
      }
      case "aug": {
        const tg = s.target;
        const cur: Expr = tg;
        const value: Expr = { t: "bin", op: s.op, l: cur, r: s.value, line: s.line };
        this.target(tg, this.ex(value), s.line);
        return;
      }
      case "if": {
        this.put(s.line, `if ${this.cond(s.c)} then`);
        this.stmts(s.body);
        let els = s.orelse;
        while (els.length === 1 && els[0].t === "if") {
          const ei = els[0];
          this.put(ei.line, `elseif ${this.cond(ei.c)} then`);
          this.stmts(ei.body);
          els = ei.orelse;
        }
        if (els.length) {
          this.put(els[0].line, "else");
          this.stmts(els);
        }
        this.put(s.end, "end");
        return;
      }
      case "while": {
        const c = s.c.t === "const" && s.c.v === "True" ? "true" : this.cond(s.c);
        this.put(s.line, `while ${c} do __loop();`);
        this.stmts(s.body);
        this.put(s.end, "end");
        return;
      }
      case "for": {
        const it = s.iter;
        const names = s.targets.map(luaName);
        // Luau's loop variables live only inside the loop; Python's stay set after it. The loop runs on hidden
        // names and copies them into the program's variables first thing in each pass.
        const n = ++this.loops;
        const hidden = names.map((_, k) => `__${"fg"[k] ?? "h"}${n}`);
        const copy = names.map((nm, k) => `${nm} = ${hidden[k]};`).join(" ");
        const callee = it.t === "call" ? this.dotted(it.f) : null;
        if (callee === "range" && names.length === 1 && it.t === "call" && it.args.length >= 1 && it.args.length <= 3 && !it.kw.length) {
          const a = it.args.length === 1 ? "0" : this.ex(it.args[0]);
          const b = this.ex(it.args.length === 1 ? it.args[0] : it.args[1]);
          const st = it.args[2];
          if (!st) this.put(s.line, `for ${hidden[0]} = ${a}, (${b}) - 1 do ${copy} __loop();`);
          else if (this.isNumLit(st)) {
            const neg = st.t === "unary" && st.op === "-";
            this.put(s.line, `for ${hidden[0]} = ${a}, (${b}) ${neg ? "+" : "-"} 1, ${this.ex(st)} do ${copy} __loop();`);
          } else this.put(s.line, `for ${hidden[0]} in __iter_of(range(${a}, ${b}, ${this.ex(st)})) do ${copy} __loop();`);
        } else if (callee === "enumerate" && it.t === "call") {
          if (names.length !== 2) throw new PyError(s.line, "enumerate() needs two names: for i, x in enumerate(...)");
          this.put(s.line, `for ${hidden.join(", ")} in __enumerate(${it.args.map((a) => this.ex(a)).join(", ")}) do ${copy} __loop();`);
        } else {
          if (names.length !== 1) throw new PyError(s.line, "only enumerate() can give two loop names");
          this.put(s.line, `for ${hidden[0]} in __iter_of(${this.ex(it)}) do ${copy} __loop();`);
        }
        this.stmts(s.body);
        this.put(s.end, "end");
        return;
      }
      case "def": {
        if (!this.scope.isModule) throw new PyError(s.line, "functions inside functions are not supported");
        const outer = this.scope;
        const locals = new Set<string>();
        const globals = new Set<string>();
        this.collectLocals(s.body, locals, globals);
        for (const p of s.params) locals.delete(p.name);
        this.scope = { locals, globals, isModule: false };
        const params = s.params.map((p) => luaName(p.name));
        this.put(s.line, `${luaName(s.name)} = function(${params.join(", ")})`);
        for (const p of s.params) if (p.def) this.put(s.line, `if ${luaName(p.name)} == nil then ${luaName(p.name)} = ${this.ex(p.def)} end;`);
        if (locals.size) this.put(s.line, `local ${[...locals].map(luaName).join(", ")};`);
        this.stmts(s.body);
        this.put(s.end, "end");
        this.scope = outer;
        return;
      }
    }
  }

  module(prog: Stmt[]): { body: string[]; globals: string[] } {
    const names = new Set<string>();
    this.collectLocals(prog, names, new Set());
    for (const s of prog) if (s.t === "def") this.defs.set(s.name, s.params.map((p) => p.name));
    this.scope = { locals: names, globals: new Set(), isModule: true };
    this.stmts(prog);
    return { body: this.lines, globals: [...names] };
  }
}

/** modules whose members can be imported by name (from music import play) */
const FROM_MODULES = ["random", "music", "time", "utime", "math"];

/** every name the program assigns, loops over, defines or takes as a parameter, anywhere */
function assignedNames(prog: Stmt[]): Set<string> {
  const out = new Set<string>();
  const visit = (ss: Stmt[]) => {
    for (const s of ss) {
      if (s.t === "assign") for (const tg of s.targets) (tg.t === "list" ? tg.items : [tg]).forEach((i) => i.t === "name" && out.add(i.id));
      else if (s.t === "aug" && s.target.t === "name") out.add(s.target.id);
      else if (s.t === "for") s.targets.forEach((n) => out.add(n));
      else if (s.t === "def") {
        out.add(s.name);
        s.params.forEach((p) => out.add(p.name));
      }
      if (s.t === "if") {
        visit(s.body);
        visit(s.orelse);
      } else if (s.t === "while" || s.t === "for" || s.t === "def") visit(s.body);
    }
  };
  visit(prog);
  return out;
}

/** Parses + translates; throws PyError on the first problem. */
export function translate(src: string, d: Dialect): { lines: string[]; moduleNames: string[]; used: Set<string> } {
  try {
    return translateIn(src, d);
  } catch (e) {
    // a very long chain (1 + 1 + ... thousands of times) is not nested for the parser but is for the translator
    if (e instanceof RangeError) throw new PyError(1, "an expression is too long or too deeply nested to convert");
    throw e;
  }
}
function translateIn(src: string, d: Dialect): { lines: string[]; moduleNames: string[]; used: Set<string> } {
  const prog = parse(src);
  for (const s of prog) {
    if (s.t === "import") {
      const ok = ["microbit", "random", "music", "time", "utime", "math", "speech", "radio"];
      for (const n of [s.module]) if (!ok.includes(n.split(".")[0])) throw new PyError(s.line, `module '${n}' is not available on Moth OS`);
      if (s.module === "speech" || s.module === "radio") throw new PyError(s.line, `${s.module} is not available: the Cardputer has no micro:bit ${s.module}`);
    }
  }
  const em = new Emitter(d);
  // from random import randint / from time import sleep: the bare name means the module's member
  const assigned = assignedNames(prog);
  for (const s of prog) {
    if (s.t !== "import" || !s.from || !FROM_MODULES.includes(s.module)) continue;
    if (s.names.includes("*")) throw new PyError(s.line, `from ${s.module} import * is not supported: use import ${s.module} and ${s.module}.name`);
    for (const n of s.names) if (!assigned.has(n)) em.aliases.set(n, `${s.module}.${n}`);
  }
  const { body, globals } = em.module(prog);
  return { lines: body, moduleNames: globals, used: em.used };
}
