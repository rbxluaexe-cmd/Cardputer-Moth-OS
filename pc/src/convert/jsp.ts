// Sprite sheets for hud.sprite (docs/GAME_API.md): the .jsp file the device loads into the game arena.
//   "JSP1", u16 count, u16 0, then per sprite { u16 w, u16 h, u32 offset } (little-endian),
//   then the pixels: RGB565, big-endian (the screen's byte order), 0xF81F (magenta) = transparent.
// The device limits are in game_rt.h (kMaxSprites, kMaxSpriteBytes, w <= 480, h <= 270).

export const JSP_MAX_SPRITES = 128;
export const JSP_MAX_BYTES = 40 * 1024;
export const JSP_TRANSPARENT = 0xf81f;
/** the biggest sprite the device draws (game_rt.h) */
export const SPRITE_MAX_W = 480;
export const SPRITE_MAX_H = 270;

export interface RgbaImage {
  w: number;
  h: number;
  /** w * h * 4 bytes, as from canvas getImageData */
  rgba: Uint8Array | Uint8ClampedArray;
}

export function jspSize(images: Array<{ w: number; h: number }>): number {
  return 8 + images.length * 8 + images.reduce((n, i) => n + i.w * i.h * 2, 0);
}

/** Packs the images; pixels with alpha below 128 become transparent. Throws when a device limit is passed. */
export function encodeJsp(images: RgbaImage[]): Uint8Array {
  if (images.length === 0 || images.length > JSP_MAX_SPRITES) throw new Error(`A sprite sheet holds 1 to ${JSP_MAX_SPRITES} sprites`);
  const size = jspSize(images);
  if (size > JSP_MAX_BYTES) throw new Error(`The sprites take ${Math.ceil(size / 1024)} KB, the device takes ${JSP_MAX_BYTES / 1024} KB`);
  const out = new Uint8Array(size);
  const dv = new DataView(out.buffer);
  out.set([0x4a, 0x53, 0x50, 0x31]); // JSP1
  dv.setUint16(4, images.length, true);
  let off = 8 + images.length * 8;
  images.forEach((im, i) => {
    if (im.w < 1 || im.h < 1 || im.w > SPRITE_MAX_W || im.h > SPRITE_MAX_H) throw new Error(`Sprite ${i} is ${im.w} x ${im.h}: 1 to ${SPRITE_MAX_W} x ${SPRITE_MAX_H} pixels`);
    dv.setUint16(8 + i * 8, im.w, true);
    dv.setUint16(10 + i * 8, im.h, true);
    dv.setUint32(12 + i * 8, off, true);
    for (let p = 0; p < im.w * im.h; p++) {
      const r = im.rgba[p * 4], g = im.rgba[p * 4 + 1], b = im.rgba[p * 4 + 2], a = im.rgba[p * 4 + 3];
      let c = a < 128 ? JSP_TRANSPARENT : ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
      if (a >= 128 && c === JSP_TRANSPARENT) c = 0xf81e; // real magenta stays visible
      dv.setUint16(off, c, false);
      off += 2;
    }
  });
  return out;
}
