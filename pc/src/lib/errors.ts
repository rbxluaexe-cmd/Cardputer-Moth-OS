import type { ApiError } from "../types.ts";

const TEXT: Record<string, string> = {
  badarg: "The device did not understand that request.",
  notfound: "That file or folder no longer exists.",
  exists: "Something with that name already exists.",
  nospace: "The device is out of space.",
  io: "A read or write error occurred.",
  crc: "The data was damaged in transit. Please try again.",
  timeout: "The device did not answer in time.",
  busy: "The device is busy. Try again in a moment.",
  nosd: "There is no SD card in the device.",
  denied: "That location is not allowed.",
  toolong: "That name or path is too long.",
  unknown: "The device does not know that command (older firmware?).",
  disconnected: "The device is not connected.",
  cancelled: "Cancelled.",
};

export function toApiError(e: unknown): ApiError {
  if (e && typeof e === "object" && "code" in e && "message" in e) {
    const o = e as { code: unknown; message: unknown };
    return { code: String(o.code), message: String(o.message) };
  }
  return { code: "io", message: typeof e === "string" ? e : e instanceof Error ? e.message : String(e) };
}

/** One readable sentence for the UI. */
export function friendly(e: unknown): string {
  const a = toApiError(e);
  // Messages made on the PC side (cannot open port, no Cardputer found...) are already readable.
  if (a.code === "nohello") return a.message;
  if (a.code === "notfound" && a.message.startsWith("No Cardputer")) return a.message;
  if (a.code === "io" && a.message) return `${TEXT.io} (${a.message})`;
  return TEXT[a.code] ?? (a.message || "Something went wrong.");
}
