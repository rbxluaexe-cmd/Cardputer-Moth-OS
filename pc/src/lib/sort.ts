import type { Entry } from "../types.ts";

export type SortKey = "name" | "size" | "date";
export interface SortSpec {
  key: SortKey;
  desc: boolean;
}

const byName = (a: Entry, b: Entry) =>
  a.n.localeCompare(b.n, undefined, { numeric: true, sensitivity: "base" });

/** Folders always first; then the chosen key (ties fall back to the name, ascending). */
export function sortEntries(entries: Entry[], spec: SortSpec): Entry[] {
  const sign = spec.desc ? -1 : 1;
  return [...entries].sort((a, b) => {
    if (a.d !== b.d) return b.d - a.d;
    let c = 0;
    if (spec.key === "name") return byName(a, b) * sign;
    if (spec.key === "size") c = a.s - b.s;
    else c = a.t - b.t;
    return c !== 0 ? c * sign : byName(a, b);
  });
}
