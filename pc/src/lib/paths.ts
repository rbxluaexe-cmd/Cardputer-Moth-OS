/** Device paths are absolute and use "/" (UTF-8, FAT long names). */

export const ROOTS = [
  { id: "data", label: "Internal", path: "/data" },
  { id: "sd", label: "SD card", path: "/sd" },
] as const;

export function join(dir: string, name: string): string {
  return dir.replace(/\/+$/, "") + "/" + name;
}

export function parent(path: string): string {
  const i = path.replace(/\/+$/, "").lastIndexOf("/");
  return i <= 0 ? "/" : path.slice(0, i);
}

export function baseName(path: string): string {
  const p = path.replace(/\/+$/, "");
  return p.slice(p.lastIndexOf("/") + 1);
}

export function localBaseName(path: string): string {
  return path.slice(Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\")) + 1);
}

export interface Crumb {
  label: string;
  path: string;
}

/** Breadcrumb for a path under a root, e.g. /sd/a/b -> [SD card, a, b]. */
export function breadcrumbs(path: string): Crumb[] {
  const parts = path.split("/").filter(Boolean);
  const out: Crumb[] = [];
  let acc = "";
  parts.forEach((p, i) => {
    acc += "/" + p;
    const root = i === 0 ? ROOTS.find((r) => r.path === acc) : undefined;
    out.push({ label: root ? root.label : p, path: acc });
  });
  return out;
}

const BAD_CHARS = /[\\/:*?"<>|\u0000-\u001f]/;

/** Returns an error message, or null if the name is acceptable on FAT. */
export function validateName(name: string): string | null {
  if (!name.trim()) return "The name is empty.";
  if (name === "." || name === "..") return "That name is not allowed.";
  if (BAD_CHARS.test(name)) return 'A name cannot contain \\ / : * ? " < > |';
  if (new TextEncoder().encode(name).length > 250) return "The name is too long.";
  if (/[. ]$/.test(name)) return "A name cannot end with a dot or a space.";
  return null;
}

export function rootOf(path: string): string {
  const m = /^\/[^/]+/.exec(path);
  return m ? m[0] : "/";
}
