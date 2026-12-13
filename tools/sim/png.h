#pragma once
#include <stdint.h>

// Writes an RGB8 PNG (uncompressed deflate). rgb = w*h*3 bytes. Returns true on success.
bool writePng(const char *path, int w, int h, const uint8_t *rgb);
