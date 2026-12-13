import type { ProgressEvent } from "../types.ts";
import { friendly, toApiError } from "./errors.ts";

export type JobState = "queued" | "running" | "done" | "error" | "cancelled";

export interface Job {
  id: string;
  kind: "get" | "put";
  name: string;
  total: number;
  done: number;
  bps: number;
  state: JobState;
  error?: string;
}

export interface JobSpec {
  kind: "get" | "put";
  name: string;
  total: number;
  /** Does the transfer. Progress arrives separately through `QueueRunner.progress`. */
  run: (id: string) => Promise<unknown>;
  /** Asks the backend to stop a running transfer. */
  cancel: (id: string) => Promise<unknown>;
  /** Called after a job finished successfully (e.g. refresh the listing). */
  onDone?: () => void;
}

/** Runs transfers one after another (the link carries one at a time) and tracks their state. */
export class TransferQueue {
  jobs: Job[] = [];
  private specs = new Map<string, JobSpec>();
  private listeners: Array<() => void> = [];
  private running = false;
  private seq = 0;

  onChange(cb: () => void) {
    this.listeners.push(cb);
  }

  private notify() {
    this.listeners.forEach((f) => f());
  }

  add(spec: JobSpec): Job {
    const job: Job = {
      id: `t${Date.now().toString(36)}${++this.seq}`,
      kind: spec.kind,
      name: spec.name,
      total: spec.total,
      done: 0,
      bps: 0,
      state: "queued",
    };
    this.jobs.push(job);
    this.specs.set(job.id, spec);
    this.notify();
    void this.pump();
    return job;
  }

  progress(e: ProgressEvent) {
    const j = this.jobs.find((x) => x.id === e.id);
    if (!j || j.state !== "running") return;
    j.done = e.done;
    if (e.total > 0) j.total = e.total;
    j.bps = e.bps;
    this.notify();
  }

  async cancel(id: string) {
    const j = this.jobs.find((x) => x.id === id);
    if (!j) return;
    if (j.state === "queued") {
      j.state = "cancelled";
      this.notify();
    } else if (j.state === "running") {
      await this.specs.get(id)?.cancel(id);
    }
  }

  /** Cancels everything (used when the device goes away). */
  failAll(message: string) {
    for (const j of this.jobs) {
      if (j.state === "queued") {
        j.state = "error";
        j.error = message;
      }
    }
    this.notify();
  }

  clearFinished() {
    this.jobs = this.jobs.filter((j) => j.state === "queued" || j.state === "running");
    this.notify();
  }

  get busy(): boolean {
    return this.jobs.some((j) => j.state === "queued" || j.state === "running");
  }

  private async pump() {
    if (this.running) return;
    this.running = true;
    try {
      for (;;) {
        const job = this.jobs.find((j) => j.state === "queued");
        if (!job) break;
        const spec = this.specs.get(job.id)!;
        job.state = "running";
        this.notify();
        try {
          await spec.run(job.id);
          job.state = "done";
          job.done = job.total = Math.max(job.total, job.done);
          spec.onDone?.();
        } catch (e) {
          const a = toApiError(e);
          if (a.code === "cancelled") job.state = "cancelled";
          else {
            job.state = "error";
            job.error = friendly(a);
          }
        }
        this.specs.delete(job.id);
        this.notify();
      }
    } finally {
      this.running = false;
    }
  }
}
