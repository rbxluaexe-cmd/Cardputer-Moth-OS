// A small ZIP reader for Scratch .sb3 files: stored and deflated entries, read from the central directory.
// Inflating uses DecompressionStream("deflate-raw"): WebView2 / Chromium and Node 18+ have it.

export class ZipError extends Error {}

/** Most bytes readZip unpacks in all (a zip bomb stops here instead of filling the PC's memory). */
export const ZIP_MAX_TOTAL = 64 * 1024 * 1024;

/** Inflates, giving up once more than `max` bytes come out. Throws ZipError when the data is damaged or too big. */
async function inflateRaw(data: Uint8Array, max: number, name: string): Promise<Uint8Array> {
  const reader = new Blob([data as BlobPart]).stream().pipeThrough(new DecompressionStream("deflate-raw")).getReader();
  const parts: Uint8Array[] = [];
  let size = 0;
  try {
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      size += value.length;
      if (size > max) throw new ZipError(`The zip unpacks to more than ${Math.floor(ZIP_MAX_TOTAL / 1048576)} MB (at ${name})`);
      parts.push(value);
    }
  } catch (e) {
    void reader.cancel().catch(() => {});
    if (e instanceof ZipError) throw e;
    throw new ZipError(`The zip entry ${name} is damaged`);
  }
  const out = new Uint8Array(size);
  let p = 0;
  for (const x of parts) {
    out.set(x, p);
    p += x.length;
  }
  return out;
}

/** Every file in the archive (folders left out), by its path inside the zip. `want` picks the files to unpack
 * (default: all). At most ZIP_MAX_TOTAL bytes are unpacked in all. */
export async function readZip(bytes: Uint8Array, want: (name: string) => boolean = () => true): Promise<Map<string, Uint8Array>> {
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  // end of central directory: the last 22+ bytes, signature 0x06054b50
  let eocd = -1;
  for (let i = bytes.length - 22; i >= Math.max(0, bytes.length - 22 - 65535); i--) {
    if (dv.getUint32(i, true) === 0x06054b50) {
      eocd = i;
      break;
    }
  }
  if (eocd < 0) throw new ZipError("This is not a zip file (a Scratch 3 .sb3 is one)");
  const count = dv.getUint16(eocd + 10, true);
  let p = dv.getUint32(eocd + 16, true);
  const dec = new TextDecoder();
  const out = new Map<string, Uint8Array>();
  let total = 0;
  for (let n = 0; n < count; n++) {
    if (p + 46 > bytes.length || dv.getUint32(p, true) !== 0x02014b50) throw new ZipError("The zip's file list is damaged");
    const method = dv.getUint16(p + 10, true);
    const csize = dv.getUint32(p + 20, true);
    const nameLen = dv.getUint16(p + 28, true);
    const extraLen = dv.getUint16(p + 30, true);
    const commentLen = dv.getUint16(p + 32, true);
    const local = dv.getUint32(p + 42, true);
    const name = dec.decode(bytes.subarray(p + 46, p + 46 + nameLen));
    p += 46 + nameLen + extraLen + commentLen;
    if (name.endsWith("/") || !want(name)) continue;
    if (local + 30 > bytes.length || dv.getUint32(local, true) !== 0x04034b50) throw new ZipError(`The zip entry ${name} is damaged`);
    const start = local + 30 + dv.getUint16(local + 26, true) + dv.getUint16(local + 28, true);
    if (start + csize > bytes.length) throw new ZipError(`The zip entry ${name} is cut short (the file is incomplete)`);
    const raw = bytes.subarray(start, start + csize);
    let data: Uint8Array;
    if (method === 0) {
      if (total + raw.length > ZIP_MAX_TOTAL) throw new ZipError(`The zip unpacks to more than ${Math.floor(ZIP_MAX_TOTAL / 1048576)} MB`);
      data = raw.slice();
    } else if (method === 8) data = await inflateRaw(raw, ZIP_MAX_TOTAL - total, name);
    else throw new ZipError(`The zip entry ${name} uses a compression this reader does not know (${method})`);
    total += data.length;
    out.set(name, data);
  }
  return out;
}

function crc32(b: Uint8Array): number {
  let c = 0xffffffff;
  for (let i = 0; i < b.length; i++) {
    c ^= b[i];
    for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xedb88320 & -(c & 1));
  }
  return ~c >>> 0;
}

/** A zip with the files stored (not compressed): for tests and fixtures. */
export function writeZipStore(files: Array<[string, Uint8Array]>): Uint8Array {
  const enc = new TextEncoder();
  const parts: Uint8Array[] = [];
  const central: Uint8Array[] = [];
  let off = 0;
  for (const [name, data] of files) {
    const nb = enc.encode(name);
    const crc = crc32(data);
    const loc = new Uint8Array(30 + nb.length);
    const dv = new DataView(loc.buffer);
    dv.setUint32(0, 0x04034b50, true); dv.setUint16(4, 20, true); dv.setUint32(14, crc, true);
    dv.setUint32(18, data.length, true); dv.setUint32(22, data.length, true); dv.setUint16(26, nb.length, true);
    loc.set(nb, 30);
    const cen = new Uint8Array(46 + nb.length);
    const cv = new DataView(cen.buffer);
    cv.setUint32(0, 0x02014b50, true); cv.setUint16(4, 20, true); cv.setUint16(6, 20, true); cv.setUint32(16, crc, true);
    cv.setUint32(20, data.length, true); cv.setUint32(24, data.length, true); cv.setUint16(28, nb.length, true); cv.setUint32(42, off, true);
    cen.set(nb, 46);
    parts.push(loc, data);
    central.push(cen);
    off += loc.length + data.length;
  }
  const csize = central.reduce((a, c) => a + c.length, 0);
  const end = new Uint8Array(22);
  const ev = new DataView(end.buffer);
  ev.setUint32(0, 0x06054b50, true); ev.setUint16(8, files.length, true); ev.setUint16(10, files.length, true);
  ev.setUint32(12, csize, true); ev.setUint32(16, off, true);
  const all = [...parts, ...central, end];
  const out = new Uint8Array(all.reduce((a, p) => a + p.length, 0));
  let p = 0;
  for (const x of all) { out.set(x, p); p += x.length; }
  return out;
}
