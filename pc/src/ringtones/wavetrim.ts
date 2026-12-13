// Waveform with two draggable trim handles. Works in milliseconds of the source file; at most `maxMs` between them.
export interface TrimOpts {
  maxMs: number;
  onChange: (startMs: number, endMs: number) => void;
}

const HANDLE_PX = 8;

export class WaveTrim {
  readonly el: HTMLElement;
  private canvas = document.createElement("canvas");
  private peaks: Float32Array = new Float32Array(0);
  private durMs = 0;
  private a = 0;
  private b = 0;
  private drag: "a" | "b" | "region" | null = null;
  private grab = 0;
  private marker: number | null = null;

  private o: TrimOpts;

  constructor(o: TrimOpts) {
    this.o = o;
    this.el = document.createElement("div");
    this.el.className = "rt-wave";
    this.el.appendChild(this.canvas);
    this.canvas.addEventListener("pointerdown", (e) => this.down(e));
    this.canvas.addEventListener("pointermove", (e) => this.move(e));
    this.canvas.addEventListener("pointerup", (e) => {
      this.drag = null;
      if (this.canvas.hasPointerCapture(e.pointerId)) this.canvas.releasePointerCapture(e.pointerId);
    });
    new ResizeObserver(() => this.draw()).observe(this.el);
  }

  /** `mono` is one channel (or a mix) at `rate`; it is reduced to one min/max column per pixel on draw. */
  setAudio(mono: Float32Array, rate: number) {
    this.durMs = (mono.length / rate) * 1000;
    const cols = 1200;
    const per = Math.max(1, Math.floor(mono.length / cols));
    this.peaks = new Float32Array(cols);
    for (let c = 0; c < cols; c++) {
      let m = 0;
      const s = c * per;
      const e = Math.min(mono.length, s + per);
      for (let i = s; i < e; i++) m = Math.max(m, Math.abs(mono[i]));
      this.peaks[c] = m;
    }
    this.a = 0;
    this.b = Math.min(this.durMs, this.o.maxMs);
    this.draw();
    this.o.onChange(this.a, this.b);
  }

  clear() {
    this.peaks = new Float32Array(0);
    this.durMs = 0;
    this.a = this.b = 0;
    this.draw();
  }

  get durationMs() {
    return this.durMs;
  }
  get range(): [number, number] {
    return [this.a, this.b];
  }

  setRange(a: number, b: number, notify = false) {
    a = Math.max(0, Math.min(a, this.durMs));
    b = Math.max(a, Math.min(b, this.durMs));
    this.a = a;
    this.b = b;
    this.draw();
    if (notify) this.o.onChange(a, b);
  }

  /** A thin cursor while the converted sound plays (ms within the selection), or null. */
  setMarker(ms: number | null) {
    this.marker = ms === null ? null : this.a + ms;
    this.draw();
  }

  private msAt(e: PointerEvent): number {
    const r = this.canvas.getBoundingClientRect();
    return Math.max(0, Math.min(1, (e.clientX - r.left) / r.width)) * this.durMs;
  }

  private down(e: PointerEvent) {
    if (!this.durMs) return;
    const r = this.canvas.getBoundingClientRect();
    const px = (ms: number) => (ms / this.durMs) * r.width;
    const x = e.clientX - r.left;
    const da = Math.abs(x - px(this.a));
    const db = Math.abs(x - px(this.b));
    if (Math.min(da, db) <= HANDLE_PX + 4) this.drag = da <= db ? "a" : "b";
    else if (x > px(this.a) && x < px(this.b)) {
      this.drag = "region";
      this.grab = this.msAt(e) - this.a;
    } else {
      this.drag = x < px(this.a) ? "a" : "b";
      this.moveTo(this.msAt(e));
    }
    this.canvas.setPointerCapture(e.pointerId);
  }

  private move(e: PointerEvent) {
    if (!this.drag) {
      const r = this.canvas.getBoundingClientRect();
      const x = e.clientX - r.left;
      const near = [this.a, this.b].some((ms) => Math.abs(x - (ms / (this.durMs || 1)) * r.width) <= HANDLE_PX + 4);
      this.canvas.style.cursor = near ? "ew-resize" : "grab";
      return;
    }
    this.moveTo(this.msAt(e));
  }

  private moveTo(ms: number) {
    const minLen = 50;
    if (this.drag === "a") {
      this.a = Math.max(0, Math.min(ms, this.b - minLen));
      if (this.b - this.a > this.o.maxMs) this.b = this.a + this.o.maxMs;
    } else if (this.drag === "b") {
      this.b = Math.min(this.durMs, Math.max(ms, this.a + minLen));
      if (this.b - this.a > this.o.maxMs) this.a = this.b - this.o.maxMs;
    } else if (this.drag === "region") {
      const len = this.b - this.a;
      this.a = Math.max(0, Math.min(this.durMs - len, ms - this.grab));
      this.b = this.a + len;
    }
    this.draw();
    this.o.onChange(this.a, this.b);
  }

  draw() {
    const dpr = window.devicePixelRatio || 1;
    const w = Math.max(10, this.el.clientWidth || 600);
    const h = 120;
    this.canvas.width = Math.round(w * dpr);
    this.canvas.height = Math.round(h * dpr);
    this.canvas.style.width = `${w}px`;
    this.canvas.style.height = `${h}px`;
    const g = this.canvas.getContext("2d");
    if (!g) return;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    const css = getComputedStyle(this.el);
    const accent = css.getPropertyValue("--accent").trim() || "#6a7384";
    const accent2 = css.getPropertyValue("--accent-2").trim() || "#b9bfcb";
    g.fillStyle = "#0f1015";
    g.fillRect(0, 0, w, h);
    if (!this.durMs) {
      g.fillStyle = "#777b88";
      g.font = "13px system-ui, sans-serif";
      g.textAlign = "center";
      g.fillText("Choose an audio file to see its waveform", w / 2, h / 2);
      return;
    }
    const xa = (this.a / this.durMs) * w;
    const xb = (this.b / this.durMs) * w;
    g.fillStyle = "rgba(255,255,255,0.07)";
    g.fillRect(xa, 0, xb - xa, h);
    const cols = this.peaks.length;
    for (let x = 0; x < w; x++) {
      const p = this.peaks[Math.min(cols - 1, Math.floor((x / w) * cols))];
      const half = Math.max(1, p * (h / 2 - 4));
      g.fillStyle = x >= xa && x <= xb ? accent : "#4b4f5d";
      g.fillRect(x, h / 2 - half, 1, half * 2);
    }
    g.fillStyle = "#2a2e3b";
    g.fillRect(0, h / 2, w, 1);
    g.fillStyle = accent2;
    for (const x of [xa, xb]) {
      g.fillRect(x - 1, 0, 2, h);
      g.fillRect(x - HANDLE_PX / 2, 0, HANDLE_PX, 14);
      g.fillRect(x - HANDLE_PX / 2, h - 14, HANDLE_PX, 14);
    }
    if (this.marker !== null) {
      g.fillStyle = "#ffffff";
      g.fillRect((this.marker / this.durMs) * w, 0, 2, h);
    }
  }
}
