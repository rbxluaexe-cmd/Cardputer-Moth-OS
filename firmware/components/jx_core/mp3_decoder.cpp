#include "mp3_decoder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_util.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "esp_log.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#include "third_party/minimp3.h"
#pragma GCC diagnostic pop

static const char *TAG = "jx.mp3";

namespace jx::mp3 {

static constexpr size_t kInBuf = 4096;
static constexpr size_t kStackBytes = 18 * 1024;  // minimp3 keeps ~16 KB of scratch on the stack

struct Stream {
    StreamBufferHandle_t sb;
    volatile uint32_t rate;
    volatile bool ready, failed, stop, done, eof;
    bool loop;
    uint32_t start_ms;
    volatile uint32_t len_ms;
    volatile uint16_t kbps;
    volatile uint8_t channels;
    char path[160];
};

static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }

// Reads the first frame: length (Xing/Info or VBRI header, else file size / bitrate) and where start_ms is.
// Returns the byte offset to start decoding at, or -1 if no MP3 frame is found in the first 4 KB after the tag.
static long probe(Stream *s, FILE *f, long start, mp3dec_t *dec, uint8_t *in)
{
    fseek(f, 0, SEEK_END);
    long end = ftell(f);
    uint8_t t[3];
    if (end >= 128 && !fseek(f, end - 128, SEEK_SET) && fread(t, 1, 3, f) == 3 && !memcmp(t, "TAG", 3)) end -= 128;
    fseek(f, start, SEEK_SET);
    size_t n = fread(in, 1, kInBuf, f);
    mp3dec_frame_info_t info;
    mp3dec_init(dec);
    int spf = mp3dec_decode_frame(dec, in, (int)n, nullptr, &info);  // header only, no decoding
    if (spf <= 0 || info.hz <= 0) return -1;
    const long first = start + info.frame_offset;
    const uint8_t *fr = in + info.frame_offset;
    const size_t fbytes = (size_t)(info.frame_bytes - info.frame_offset);
    s->channels = (uint8_t)info.channels;
    uint32_t frames = 0, bytes = 0;
    const uint8_t *toc = nullptr;
    for (size_t i = 4; i + 12 <= fbytes && i < 64; i++) {  // Xing / Info sits after the side info
        if (!memcmp(fr + i, "Xing", 4) || !memcmp(fr + i, "Info", 4)) {
            uint32_t flags = be32(fr + i + 4);
            size_t q = i + 8;
            if ((flags & 1) && q + 4 <= fbytes) { frames = be32(fr + q); q += 4; }
            if ((flags & 2) && q + 4 <= fbytes) { bytes = be32(fr + q); q += 4; }
            if ((flags & 4) && q + 100 <= fbytes) toc = fr + q;
            break;
        }
    }
    if (!frames && fbytes > 36 + 18 && !memcmp(fr + 36, "VBRI", 4)) {
        bytes = be32(fr + 36 + 10);
        frames = be32(fr + 36 + 14);
    }
    const long audio = (bytes ? (long)bytes : end - first);
    if (frames) {
        s->len_ms = (uint32_t)((uint64_t)frames * (uint64_t)spf * 1000ull / (uint64_t)info.hz);
        s->kbps = s->len_ms ? (uint16_t)((uint64_t)audio * 8ull / s->len_ms) : (uint16_t)info.bitrate_kbps;
    } else if (info.bitrate_kbps > 0) {
        s->len_ms = (uint32_t)((uint64_t)(end - first) * 8ull / (uint64_t)info.bitrate_kbps);
        s->kbps = (uint16_t)info.bitrate_kbps;
    }
    if (!s->start_ms || !s->len_ms) return first;
    if (s->start_ms >= s->len_ms) return end;  // past the end: ends at once
    double pct = 100.0 * s->start_ms / s->len_ms;
    double frac;
    if (toc) {
        int a = (int)pct;
        double fa = toc[a], fb = a < 99 ? toc[a + 1] : 256.0;
        frac = (fa + (fb - fa) * (pct - a)) / 256.0;
    } else {
        frac = pct / 100.0;
    }
    return first + (long)(frac * (double)audio);
}

static void task(void *arg)
{
    Stream *s = (Stream *)arg;
    mp3dec_t *dec = (mp3dec_t *)malloc(sizeof(mp3dec_t));
    uint8_t *in = (uint8_t *)malloc(kInBuf);
    int16_t *pcm = (int16_t *)malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(int16_t));
    FILE *f = fopen(s->path, "rb");
    if (!dec || !in || !pcm || !f) {
        ESP_LOGW(TAG, "cannot start decoder (mem/file) for %s", s->path);
        s->failed = true;
    } else {
        // Skip an ID3v2 tag at the start, if any (+10 more bytes when the tag has a footer).
        long start = 0;
        uint8_t h[10];
        if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3))
            start = 10 + (((h[6] & 0x7F) << 21) | ((h[7] & 0x7F) << 14) | ((h[8] & 0x7F) << 7) | (h[9] & 0x7F)) +
                    ((h[5] & 0x10) ? 10 : 0);
        long from = probe(s, f, start, dec, in);
        if (from < 0) from = start;  // let the loop below look further (it gives up after 200 bad frames)
        fseek(f, from, SEEK_SET);
        mp3dec_init(dec);
        size_t have = 0;
        bool feof_seen = false;
        int bad_frames = 0;
        while (!s->stop) {
            if (!feof_seen && have < kInBuf) {
                size_t n = fread(in + have, 1, kInBuf - have, f);
                have += n;
                if (n == 0) feof_seen = true;
            }
            if (have == 0 || (feof_seen && have < 4)) {
                if (s->loop && s->ready) {
                    fseek(f, start, SEEK_SET);
                    mp3dec_init(dec);
                    have = 0;
                    feof_seen = false;
                    continue;
                }
                break;
            }
            mp3dec_frame_info_t info;
            int samples = mp3dec_decode_frame(dec, in, (int)have, pcm, &info);
            if (samples > 0 && info.channels >= 1 && info.channels <= 2) {
                bad_frames = 0;
                if (info.channels == 1)
                    for (int i = samples - 1; i >= 0; i--) pcm[2 * i] = pcm[2 * i + 1] = pcm[i];
                if (!s->ready) { s->rate = (uint32_t)info.hz; s->ready = true; }
                const uint8_t *p = (const uint8_t *)pcm;
                size_t left = (size_t)samples * 4;
                while (left && !s->stop) {
                    size_t sent = xStreamBufferSend(s->sb, p, left, pdMS_TO_TICKS(40));
                    p += sent;
                    left -= sent;
                }
            } else if (!s->ready && ++bad_frames > 200) {
                ESP_LOGW(TAG, "no MP3 frames found in %s", s->path);
                s->failed = true;
                break;
            }
            size_t used = info.frame_bytes > 0 ? (size_t)info.frame_bytes : 0;
            if (used == 0) {
                if (feof_seen) break;          // incomplete last frame
                used = have >= kInBuf ? 1 : 0;  // buffer full but no frame: slide by one byte
            }
            if (used > have) used = have;
            memmove(in, in + used, have - used);
            have -= used;
        }
        s->eof = true;
    }
    if (f) fclose(f);
    free(dec);
    free(in);
    free(pcm);
    s->done = true;
    vTaskDelete(nullptr);
}

Stream *open(const char *path, bool loop, uint32_t start_ms)
{
    Stream *s = (Stream *)calloc(1, sizeof(Stream));
    if (!s) return nullptr;
    s->sb = xStreamBufferCreate(6144, 1);
    if (!s->sb) { free(s); return nullptr; }
    jx_cpy(s->path, sizeof s->path, path);
    s->loop = loop;
    s->start_ms = start_ms;
    if (xTaskCreate(task, "mp3dec", kStackBytes, s, 12, nullptr) != pdPASS) {
        ESP_LOGW(TAG, "not enough RAM for the MP3 decoder task");
        vStreamBufferDelete(s->sb);
        free(s);
        return nullptr;
    }
    return s;
}

bool ready(Stream *s, uint32_t *rate, bool *failed)
{
    *failed = s->failed || (s->done && !s->ready);
    if (s->ready) *rate = s->rate;
    return s->ready;
}

void stats(Stream *s, uint32_t *len_ms, uint16_t *kbps, uint8_t *channels)
{
    *len_ms = s->len_ms;
    *kbps = s->kbps;
    *channels = s->channels;
}

size_t read(Stream *s, int16_t *stereo, size_t frames)
{
    return xStreamBufferReceive(s->sb, stereo, frames * 4, 0) / 4;
}

bool finished(Stream *s) { return s->done && xStreamBufferIsEmpty(s->sb); }

void close(Stream *s)
{
    if (!s) return;
    s->stop = true;
    for (int i = 0; i < 100 && !s->done; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (!s->done) { ESP_LOGE(TAG, "decoder did not stop"); return; }  // leak rather than crash
    vTaskDelay(pdMS_TO_TICKS(5));
    vStreamBufferDelete(s->sb);
    free(s);
}

}  // namespace jx::mp3
