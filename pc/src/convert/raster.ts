// Draws a Scratch costume (SVG, PNG or JPEG) at a scale with the browser's own image decoder and a canvas.
import type { RgbaImage } from "./jsp.ts";

const MIME: Record<string, string> = { svg: "image/svg+xml", png: "image/png", jpg: "image/jpeg", jpeg: "image/jpeg", gif: "image/gif", bmp: "image/bmp" };

export async function rasterize(bytes: Uint8Array, dataFormat: string, scale: number): Promise<RgbaImage> {
  const url = URL.createObjectURL(new Blob([bytes as BlobPart], { type: MIME[dataFormat] ?? "application/octet-stream" }));
  try {
    const img = new Image();
    img.src = url;
    await img.decode();
    // an SVG without width/height decodes at 0 x 0 in some engines: fall back to its viewBox or 100 x 100
    const nw = img.naturalWidth || 100, nh = img.naturalHeight || 100;
    // never a canvas bigger than 4096 x 4096 (a damaged size would ask for gigabytes): the caller sees the image is
    // too big for a sprite and asks again at a smaller scale
    const s = Math.min(scale, 4096 / nw, 4096 / nh);
    const w = Math.max(1, Math.round(nw * s)), h = Math.max(1, Math.round(nh * s));
    const c = document.createElement("canvas");
    c.width = w;
    c.height = h;
    const g = c.getContext("2d")!;
    g.imageSmoothingQuality = "high";
    g.drawImage(img, 0, 0, w, h);
    return { w, h, rgba: g.getImageData(0, 0, w, h).data };
  } finally {
    URL.revokeObjectURL(url);
  }
}
