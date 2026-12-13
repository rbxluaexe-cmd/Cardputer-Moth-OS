// Piano roll: a canvas editing a monophonic list of notes (GNote). Click empty space to add a note, drag to move,
// drag the right edge to resize, right-click or Delete to remove. Arrow keys nudge the selected note.
import { isBlack, noteName, TICKS_PER_WHOLE, type GNote } from "./jrt.ts";

const ROW_H = 12;
const GUTTER_W = 46;
const EDGE_PX = 6;
const MIN_TICKS = 6;
const MIDI_LO = 24;
const MIDI_HI = 108;

export interface RollOpts {
  onChange: (notes: GNote[]) => void;
  /** Called when the user clicks a pitch (new note or the key gutter) so the editor can sound it. */
  onAudition: (midi: number) => void;
}

type Drag =
  | { mode: "move"; note: GNote; dx: number; start0: number; midi0: number }
  | { mode: "resize"; note: GNote; start0: number; ticks0: number };

export class Roll {
  readonly el: HTMLElement;
  private gutter = document.createElement("canvas");
  private canvas = document.createElement("canvas");
  private scroller = document.createElement("div");
  private notes: GNote[] = [];
  private sel: GNote | null = null;
  private drag: Drag | null = null;
  private playhead: number | null = null;
  private lo = 48;
  private hi = 96;
  /** Pixels per tick. */
  ppt = 1;
  /** Snap size and default length for new notes, in ticks. */
  snap = 12;
  newLen = 24;

  private o: RollOpts;

  constructor(o: RollOpts) {
    this.o = o;
    this.el = document.createElement("div");
    this.el.className = "rt-roll";
    this.scroller.className = "rt-roll-scroll";
    this.scroller.appendChild(this.canvas);
    const flex = document.createElement("div");
    flex.className = "rt-roll-flex";
    flex.append(this.gutter, this.scroller);
    this.el.appendChild(flex);
    this.canvas.tabIndex = 0;
    this.canvas.setAttribute("aria-label", "Piano roll");
    this.canvas.addEventListener("pointerdown", (e) => this.down(e));
    this.canvas.addEventListener("pointermove", (e) => this.move(e));
    this.canvas.addEventListener("pointerup", (e) => this.up(e));
    this.canvas.addEventListener("pointercancel", () => this.cancel());
    this.canvas.addEventListener("contextmenu", (e) => {
      e.preventDefault();
      const n = this.hit(e)?.note;
      if (n) this.remove(n);
    });
    this.canvas.addEventListener("keydown", (e) => this.key(e));
    this.gutter.addEventListener("pointerdown", (e) => {
      const r = this.gutter.getBoundingClientRect();
      this.o.onAudition(this.hi - Math.floor((e.clientY - r.top) / ROW_H));
    });
  }

  setNotes(notes: GNote[], keepSel = false) {
    this.notes = notes.map((n) => ({ ...n }));
    if (!keepSel) this.sel = null;
    this.fit();
    this.draw();
    this.centre();
  }

  /** Scroll vertically so the notes (or C5 when empty) are in the middle. */
  private centre() {
    let mid = 72;
    if (this.notes.length) mid = Math.round(this.notes.reduce((a, n) => a + n.midi, 0) / this.notes.length);
    this.el.scrollTop = Math.max(0, (this.hi - mid) * ROW_H - (this.el.clientHeight || 330) / 2);
  }

  getNotes(): GNote[] {
    return this.notes.map((n) => ({ ...n }));
  }

  setPlayhead(tick: number | null) {
    this.playhead = tick;
    if (tick !== null) {
      const x = tick * this.ppt;
      const s = this.scroller;
      if (x > s.scrollLeft + s.clientWidth - 30 || x < s.scrollLeft) s.scrollLeft = Math.max(0, x - 40);
    }
    this.draw();
  }

  setZoom(ppt: number) {
    this.ppt = ppt;
    this.fit();
    this.draw();
  }

  private endTick(): number {
    return this.notes.reduce((a, n) => Math.max(a, n.start + n.ticks), 0);
  }

  /** Pitch range: at least C3..C7, wider when the notes need it; size both canvases. */
  private fit() {
    let lo = 48;
    let hi = 96;
    for (const n of this.notes) {
      lo = Math.min(lo, n.midi - 2);
      hi = Math.max(hi, n.midi + 2);
    }
    this.lo = Math.max(MIDI_LO, lo);
    this.hi = Math.min(MIDI_HI, hi);
    const bars = Math.max(4, Math.ceil((this.endTick() + TICKS_PER_WHOLE * 1.5) / TICKS_PER_WHOLE));
    const w = Math.ceil(bars * TICKS_PER_WHOLE * this.ppt);
    const h = (this.hi - this.lo + 1) * ROW_H;
    const dpr = window.devicePixelRatio || 1;
    for (const [c, cw] of [[this.canvas, w], [this.gutter, GUTTER_W]] as const) {
      c.width = Math.round(cw * dpr);
      c.height = Math.round(h * dpr);
      c.style.width = `${cw}px`;
      c.style.height = `${h}px`;
    }
  }

  private css(name: string, fallback: string): string {
    return getComputedStyle(this.el).getPropertyValue(name).trim() || fallback;
  }

  draw() {
    const dpr = window.devicePixelRatio || 1;
    const accent = this.css("--accent", "#6a7384");
    const accent2 = this.css("--accent-2", "#b9bfcb");
    const ink = this.css("--ink", "#17181d");
    const w = this.canvas.width / dpr;
    const h = this.canvas.height / dpr;
    const g = this.canvas.getContext("2d");
    if (!g) return;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, w, h);
    const rowY = (m: number) => (this.hi - m) * ROW_H;
    for (let m = this.hi; m >= this.lo; m--) {
      g.fillStyle = isBlack(m) ? "#efede6" : "#fbfaf7";
      g.fillRect(0, rowY(m), w, ROW_H);
      if (m % 12 === 0) {
        g.fillStyle = "#d9d6cc";
        g.fillRect(0, rowY(m) + ROW_H - 1, w, 1);
      }
    }
    const end = Math.ceil(w / this.ppt);
    const sn = Math.max(this.snap, 6);
    for (let t = 0; t <= end; t += sn) {
      const bar = t % TICKS_PER_WHOLE === 0;
      const beat = t % (TICKS_PER_WHOLE / 4) === 0;
      if (!bar && !beat && sn * this.ppt < 5) continue;
      g.fillStyle = bar ? "#9d9a90" : beat ? "#cfccc2" : "#e6e3da";
      g.fillRect(Math.round(t * this.ppt), 0, 1, h);
    }
    for (const n of this.notes) {
      const x = n.start * this.ppt;
      const nw = Math.max(3, n.ticks * this.ppt - 1);
      const y = rowY(n.midi);
      g.fillStyle = accent;
      g.fillRect(x, y + 1, nw, ROW_H - 2);
      g.fillStyle = "rgba(255,255,255,0.28)";
      g.fillRect(x, y + 1, nw, 2);
      if (n === this.sel) {
        g.strokeStyle = ink;
        g.lineWidth = 2;
        g.strokeRect(x + 1, y + 2, nw - 2, ROW_H - 4);
      }
      g.fillStyle = accent2;
      g.fillRect(x + nw - 3, y + 2, 2, ROW_H - 4);
    }
    if (this.playhead !== null) {
      g.fillStyle = ink;
      g.fillRect(Math.round(this.playhead * this.ppt), 0, 2, h);
    }
    // gutter
    const gg = this.gutter.getContext("2d");
    if (!gg) return;
    gg.setTransform(dpr, 0, 0, dpr, 0, 0);
    gg.clearRect(0, 0, GUTTER_W, h);
    gg.font = "10px system-ui, sans-serif";
    gg.textBaseline = "middle";
    for (let m = this.hi; m >= this.lo; m--) {
      const y = rowY(m);
      gg.fillStyle = isBlack(m) ? ink : "#ffffff";
      gg.fillRect(0, y, GUTTER_W, ROW_H);
      gg.fillStyle = "#cfccc2";
      gg.fillRect(0, y + ROW_H - 1, GUTTER_W, 1);
      if (m % 12 === 0 || !isBlack(m)) {
        gg.fillStyle = isBlack(m) ? "#fff" : m % 12 === 0 ? "#17181d" : "#9a9ca6";
        if (m % 12 === 0 || m % 12 === 7) gg.fillText(noteName(m), 5, y + ROW_H / 2);
      }
    }
    gg.fillStyle = "#cfccc2";
    gg.fillRect(GUTTER_W - 1, 0, 1, h);
  }

  // ---------------------------------------------------------------- interaction
  private pos(e: PointerEvent): { x: number; tick: number; midi: number } {
    const r = this.canvas.getBoundingClientRect();
    const x = e.clientX - r.left;
    const midi = this.hi - Math.floor((e.clientY - r.top) / ROW_H);
    return { x, tick: x / this.ppt, midi: Math.max(MIDI_LO, Math.min(MIDI_HI, midi)) };
  }

  private hit(e: PointerEvent | MouseEvent): { note: GNote; edge: boolean } | null {
    const r = this.canvas.getBoundingClientRect();
    const x = e.clientX - r.left;
    const midi = this.hi - Math.floor((e.clientY - r.top) / ROW_H);
    for (let i = this.notes.length - 1; i >= 0; i--) {
      const n = this.notes[i];
      if (n.midi !== midi) continue;
      const x0 = n.start * this.ppt;
      const x1 = (n.start + n.ticks) * this.ppt;
      if (x >= x0 && x <= x1 + 1) return { note: n, edge: x1 - x <= Math.min(EDGE_PX, (x1 - x0) / 2) };
    }
    return null;
  }

  private down(e: PointerEvent) {
    if (e.button !== 0) return;
    this.canvas.focus();
    const p = this.pos(e);
    const hit = this.hit(e);
    if (hit) {
      this.sel = hit.note;
      this.drag = hit.edge
        ? { mode: "resize", note: hit.note, start0: hit.note.start, ticks0: hit.note.ticks }
        : { mode: "move", note: hit.note, dx: p.tick - hit.note.start, start0: hit.note.start, midi0: hit.note.midi };
      if (!hit.edge) this.o.onAudition(hit.note.midi);
    } else {
      const start = Math.max(0, Math.floor(p.tick / this.snap) * this.snap);
      const n: GNote = { start, ticks: this.newLen, midi: p.midi };
      this.notes.push(n);
      this.sel = n;
      this.drag = { mode: "move", note: n, dx: p.tick - start, start0: start, midi0: p.midi };
      this.o.onAudition(p.midi);
    }
    this.canvas.setPointerCapture(e.pointerId);
    this.draw();
  }

  private move(e: PointerEvent) {
    if (!this.drag) {
      const h = this.hit(e);
      this.canvas.style.cursor = h ? (h.edge ? "ew-resize" : "grab") : "crosshair";
      return;
    }
    const p = this.pos(e);
    const d = this.drag;
    if (d.mode === "move") {
      const s = Math.max(0, Math.round((p.tick - d.dx) / this.snap) * this.snap);
      if (s !== d.note.start || p.midi !== d.note.midi) {
        d.note.start = s;
        if (p.midi !== d.note.midi) this.o.onAudition(p.midi);
        d.note.midi = p.midi;
        this.fitKeepScroll();
      }
    } else {
      const end = Math.max(d.start0 + MIN_TICKS, Math.round(p.tick / this.snap) * this.snap);
      d.note.ticks = Math.max(MIN_TICKS, end - d.start0);
      this.fitKeepScroll();
    }
  }

  private fitKeepScroll() {
    const l = this.scroller.scrollLeft;
    this.fit();
    this.scroller.scrollLeft = l;
    this.draw();
  }

  private up(e: PointerEvent) {
    if (!this.drag) return;
    const d = this.drag;
    this.drag = null;
    if (this.canvas.hasPointerCapture(e.pointerId)) this.canvas.releasePointerCapture(e.pointerId);
    this.commit(d.note);
  }

  private cancel() {
    this.drag = null;
    this.draw();
  }

  /** The edited note wins: others are cut, shortened or dropped where they overlap it. */
  private commit(n: GNote) {
    const ns = n.start;
    const ne = n.start + n.ticks;
    const out: GNote[] = [];
    for (const o of this.notes) {
      if (o === n) continue;
      const os = o.start;
      const oe = o.start + o.ticks;
      if (oe <= ns || os >= ne) out.push(o);
      else if (os < ns) out.push({ ...o, ticks: ns - os });
      else if (oe > ne) out.push({ ...o, start: ne, ticks: oe - ne });
    }
    out.push(n);
    out.sort((a, b) => a.start - b.start);
    this.notes = out;
    this.fit();
    this.draw();
    this.o.onChange(this.getNotes());
  }

  private remove(n: GNote) {
    this.notes = this.notes.filter((x) => x !== n);
    if (this.sel === n) this.sel = null;
    this.fit();
    this.draw();
    this.o.onChange(this.getNotes());
  }

  private key(e: KeyboardEvent) {
    const n = this.sel;
    if (!n) return;
    let used = true;
    if (e.key === "Delete" || e.key === "Backspace") {
      this.remove(n);
      e.preventDefault();
      return;
    }
    if (e.key === "ArrowUp") n.midi = Math.min(MIDI_HI, n.midi + (e.shiftKey ? 12 : 1));
    else if (e.key === "ArrowDown") n.midi = Math.max(MIDI_LO, n.midi - (e.shiftKey ? 12 : 1));
    else if (e.key === "ArrowLeft") n.start = Math.max(0, n.start - this.snap);
    else if (e.key === "ArrowRight") n.start += this.snap;
    else used = false;
    if (!used) return;
    e.preventDefault();
    if (e.key === "ArrowUp" || e.key === "ArrowDown") this.o.onAudition(n.midi);
    this.commit(n);
  }
}
