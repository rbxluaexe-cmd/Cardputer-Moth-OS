import { test } from "node:test";
import assert from "node:assert/strict";
import { formatBytes, formatDate, formatEta, formatPercent, formatSpeed } from "./format.ts";
import { baseName, breadcrumbs, join, localBaseName, parent, rootOf, validateName } from "./paths.ts";
import { sortEntries } from "./sort.ts";
import { friendly, toApiError } from "./errors.ts";
import { TransferQueue } from "./queue.ts";
import { createMockApi } from "../api.mock.ts";
import type { Entry } from "../types.ts";

test("formatBytes", () => {
  assert.equal(formatBytes(0), "0 B");
  assert.equal(formatBytes(1023), "1023 B");
  assert.equal(formatBytes(1536), "1.50 KB");
  assert.equal(formatBytes(4_812_033), "4.59 MB");
  assert.equal(formatBytes(32_000_000_000), "29.8 GB");
  assert.equal(formatBytes(-1), "-");
});

test("speed, eta, percent, date", () => {
  assert.equal(formatSpeed(350_000), "342 KB/s");
  assert.equal(formatSpeed(0), "");
  assert.equal(formatEta(0, 700_000, 350_000), "2 s left");
  assert.equal(formatEta(0, 35_000_000, 350_000), "1 min 40 s left");
  assert.equal(formatPercent(50, 200), 25);
  assert.equal(formatPercent(5, 0), 100);
  assert.equal(formatDate(0), "");
  assert.match(formatDate(1_700_000_000), /^\d{4}-\d\d-\d\d \d\d:\d\d$/);
});

test("paths", () => {
  assert.equal(join("/sd/", "a b.txt"), "/sd/a b.txt");
  assert.equal(parent("/sd/a/b"), "/sd/a");
  assert.equal(parent("/sd"), "/");
  assert.equal(baseName("/sd/a/b.txt"), "b.txt");
  assert.equal(localBaseName("C:\\Users\\me\\x.png"), "x.png");
  assert.equal(rootOf("/sd/a"), "/sd");
  assert.deepEqual(breadcrumbs("/sd/a/b"), [
    { label: "SD card", path: "/sd" },
    { label: "a", path: "/sd/a" },
    { label: "b", path: "/sd/a/b" },
  ]);
  assert.equal(breadcrumbs("/data")[0].label, "Internal");
});

test("validateName", () => {
  assert.equal(validateName("Café résumé.txt"), null);
  assert.ok(validateName(""));
  assert.ok(validateName("a/b"));
  assert.ok(validateName("what?"));
  assert.ok(validateName("trailing."));
  assert.ok(validateName(".."));
  assert.ok(validateName("é".repeat(200)));
});

test("sortEntries: folders first, natural names, size and date", () => {
  const e = (n: string, d: 0 | 1, s: number, t: number): Entry => ({ n, d, s, t });
  const list = [e("b10.txt", 0, 5, 3), e("b2.txt", 0, 50, 1), e("Zdir", 1, 0, 2), e("adir", 1, 0, 9)];
  assert.deepEqual(sortEntries(list, { key: "name", desc: false }).map((x) => x.n), ["adir", "Zdir", "b2.txt", "b10.txt"]);
  assert.deepEqual(sortEntries(list, { key: "name", desc: true }).map((x) => x.n), ["Zdir", "adir", "b10.txt", "b2.txt"]);
  assert.deepEqual(sortEntries(list, { key: "size", desc: true }).map((x) => x.n), ["adir", "Zdir", "b2.txt", "b10.txt"]);
  assert.deepEqual(sortEntries(list, { key: "date", desc: false }).map((x) => x.n), ["Zdir", "adir", "b2.txt", "b10.txt"]);
});

test("errors", () => {
  assert.deepEqual(toApiError({ code: "exists", message: "x" }), { code: "exists", message: "x" });
  assert.equal(toApiError("boom").message, "boom");
  assert.match(friendly({ code: "nosd", message: "" }), /SD card/);
  assert.match(friendly({ code: "io", message: "Cannot open COM9: busy" }), /COM9/);
  assert.equal(friendly({ code: "weird", message: "raw text" }), "raw text");
});

test("TransferQueue runs jobs in order, tracks progress and cancel", async () => {
  const q = new TransferQueue();
  const order: string[] = [];
  let release!: () => void;
  const gate = new Promise<void>((r) => (release = r));
  const cancelled: string[] = [];
  const j1 = q.add({
    kind: "put",
    name: "a",
    total: 100,
    run: async () => {
      order.push("a");
      await gate;
    },
    cancel: async (id) => void cancelled.push(id),
  });
  const j2 = q.add({ kind: "put", name: "b", total: 10, run: async () => void order.push("b"), cancel: async () => {} });
  const j3 = q.add({ kind: "get", name: "c", total: 10, run: async () => { throw { code: "notfound", message: "x" }; }, cancel: async () => {} });
  await Promise.resolve();
  q.progress({ id: j1.id, kind: "put", name: "a", done: 40, total: 100, bps: 1000 });
  assert.equal(j1.done, 40);
  assert.equal(j1.state, "running");
  assert.equal(j2.state, "queued");
  await q.cancel(j2.id);
  assert.equal(j2.state, "cancelled");
  await q.cancel(j1.id);
  assert.deepEqual(cancelled, [j1.id]);
  release();
  await new Promise((r) => setTimeout(r, 20));
  assert.deepEqual(order, ["a"]);
  assert.equal(j1.state, "done");
  assert.equal(j3.state, "error");
  assert.match(j3.error ?? "", /no longer exists/);
  assert.equal(q.busy, false);
  q.clearFinished();
  assert.equal(q.jobs.length, 0);
});

test("mock api behaves like the device contract", async () => {
  const api = createMockApi({ latency: 0 });
  await assert.rejects(api.ls("/sd"), { code: "disconnected" });
  const h = await api.connect("auto");
  assert.equal(h.proto, 1);
  assert.deepEqual((await api.ls("/")).map((x) => x.n), ["data", "sd"]);
  await assert.rejects(api.ls("/etc"), { code: "denied" });
  await api.mkdir("/sd/new");
  await assert.rejects(api.mv("/sd/new", "/sd/Music"), { code: "exists" });
  await api.mv("/sd/new", "/sd/renamed");
  assert.ok((await api.ls("/sd")).some((x) => x.n === "renamed"));
  await api.rm("/sd/renamed");
});
