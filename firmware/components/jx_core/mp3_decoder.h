// Internal: MP3 decode task feeding a PCM stream buffer (minimp3). Only used by sound.cpp.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace jx::mp3 {
struct Stream;
// Starts the decoder task (needs ~40 KB RAM while playing). nullptr on failure (no memory / no file).
// start_ms > 0 starts decoding there (exact for CBR, by the Xing table for VBR, else by the average bitrate).
Stream *open(const char *path, bool loop, uint32_t start_ms = 0);
// true once the first frame is decoded; *rate then holds the sample rate. Sets *failed if decoding cannot start.
bool ready(Stream *s, uint32_t *rate, bool *failed);
// Track facts, valid once ready() (0 = unknown): length, bitrate (Xing average for VBR), channels in the file.
void stats(Stream *s, uint32_t *len_ms, uint16_t *kbps, uint8_t *channels);
// Non-blocking read of up to `frames` stereo frames (int16 L/R). Returns frames read.
size_t read(Stream *s, int16_t *stereo, size_t frames);
// Decoder has finished and every frame was consumed.
bool finished(Stream *s);
// Stops the task (waits for it) and frees everything.
void close(Stream *s);
}  // namespace jx::mp3
