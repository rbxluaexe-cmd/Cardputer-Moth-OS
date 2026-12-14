// Sound: one task owns the codec. One "voice" (JRT synth / WAV / MP3) + short UI blips are mixed into
// 256-frame stereo chunks. Codec is powered while something plays and kIdleOffMs after. Every cut is faded out.
#include "jx_core.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <ctype.h>
#include <sys/stat.h>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "jx_hal.h"
#include "jrt.h"
#include "mp3_decoder.h"

static const char *TAG = "jx.sound";

namespace jx::sound {

static constexpr int kChunk = 256;            // frames per write (1 KB)
static constexpr uint32_t kSynthRate = 22050;
static constexpr int kMaxNotes = 640;         // 2.5 KB while a JRT plays
static constexpr size_t kMaxJrtFile = 8192;
// The codec stays powered this long after the last sound. Powering its analog side down (and up) clicks, so
// it should not happen after every key click: typing keeps the codec on, a pause turns it off.
static constexpr uint32_t kIdleOffMs = 4000;
static constexpr int kFadeMs = 4;             // fade-out wherever a sound is cut (stop, pause, end of file, swap)
static constexpr int kLoopGapMs = 450;

enum CmdType : uint8_t { C_PLAY, C_STOP, C_BLIP, C_TONE, C_SETVOL, C_MUSIC, C_PAUSE, C_RESUME, C_SEEK, C_RELEASE };
struct Cmd {
    uint8_t type, loop, vol, blip;
    uint16_t hz, ms;
    uint32_t ramp_ms;  // C_MUSIC / C_SEEK: position in ms
    char path[kMaxPath];
};

static QueueHandle_t s_q;
static std::atomic<bool> s_playing{false};
static std::atomic<bool> s_ui_on{false};
static std::atomic<int> s_voice_vol{100};  // software gain 0..100 (set_voice_volume)

// ---- task-owned state ----
static bool s_powered;
static uint32_t s_rate = kSynthRate;
static int16_t s_out[kChunk * 2];
// De-click. A sound cut at a non-zero sample makes the speaker cone jump back to rest: a pop. So wherever a
// sound is cut, its last value goes into s_tail and the next chunk ramps it down to zero over kFadeMs.
static int16_t s_last[2];  // last frame of the voice (music / ringtone, without blips) sent to the codec
static int s_tail[2];      // fade-outs due in the next chunk

static int fade_frames()
{
    int n = (int)(s_rate * kFadeMs / 1000);
    return n < 1 ? 1 : n > kChunk ? kChunk : n;
}

static inline int16_t clamp16(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

// Adds a ramp from (l, r) down to zero over frames [from, from + fade_frames()) of out. "Adds": a sound that
// starts in the same chunk (fading in) crossfades with the end of the old one.
static void add_ramp(int16_t *out, int from, int frames, int l, int r)
{
    if (!l && !r) return;
    int n = fade_frames();
    for (int i = 0; i < n && from + i < frames; i++) {
        int k = n - i;  // n .. 1
        int j = from + i;
        out[2 * j] = clamp16(out[2 * j] + l * k / (n + 1));
        out[2 * j + 1] = clamp16(out[2 * j + 1] + r * k / (n + 1));
    }
}

static void cut_voice()  // the voice stops where it is: fade it out in the next chunk
{
    s_tail[0] += s_last[0];
    s_tail[1] += s_last[1];
    s_last[0] = s_last[1] = 0;
}

static bool tail_due() { return s_tail[0] || s_tail[1]; }

static int sys_volume()
{
    int v = settings::get_i("vol", 60);
    return v < 0 ? 0 : v > 100 ? 100 : v;
}

// ======================= oscillator =======================
struct Osc { float ph = 0, lp = 0; };

static inline float blep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

static inline float osc_next(Osc &o, jrt::Wave w, float inc)
{
    float x;
    switch (w) {
        case jrt::Sine: x = sinf(6.2831853f * o.ph); break;
        case jrt::Triangle: x = 4.0f * fabsf(o.ph - 0.5f) - 1.0f; break;
        case jrt::Saw: x = 2.0f * o.ph - 1.0f - blep(o.ph, inc); break;
        case jrt::Pulse25: {
            float p2 = o.ph + 0.75f; if (p2 >= 1.0f) p2 -= 1.0f;
            x = (o.ph < 0.25f ? 1.0f : -1.0f) + blep(o.ph, inc) - blep(p2, inc);
            break;
        }
        case jrt::Square:
        default: {
            float p2 = o.ph + 0.5f; if (p2 >= 1.0f) p2 -= 1.0f;
            x = (o.ph < 0.5f ? 1.0f : -1.0f) + blep(o.ph, inc) - blep(p2, inc);
            break;
        }
    }
    o.ph += inc;
    if (o.ph >= 1.0f) o.ph -= 1.0f;
    if (w == jrt::Square || w == jrt::Saw || w == jrt::Pulse25) {  // take the edge off: less harsh on a tiny speaker
        o.lp += 0.5f * (x - o.lp);
        return o.lp;
    }
    return x;
}

// ======================= voice =======================
enum class Kind : uint8_t { None, Synth, Wav, Mp3 };

struct EnvP { float a_ms, d_ms, s, r_ms; };
static const EnvP kEnv[] = {
    {4, 160, 0.55f, 60},   // (EnvAuto unused) placeholder index 0
    {4, 160, 0.55f, 60},   // Pluck
    {40, 120, 0.80f, 140}, // Pad
    {2, 700, 0.00f, 80},   // Bell
    {6, 10, 1.00f, 30},    // Organ
};

struct Voice {
    Kind kind = Kind::None;
    bool loop = false;
    uint8_t vol = 0;
    uint32_t start_ms = 0, ramp_ms = 0;
    float gain = 0;  // current software gain (smoothed per chunk)
    // synth
    jrt::Note *notes = nullptr;
    jrt::Song song{};
    int count = 0, idx = 0;
    uint32_t note_frames = 0, gate_frames = 0, pos = 0, rel_frames = 0, gap = 0;
    bool gate = false, done = false;
    int stage = 0;  // 0 attack 1 decay 2 sustain 3 release
    float level = 0, a_step = 0, d_step = 0, s_lvl = 0, r_step = 0, r_cur = 0, inc = 0;
    Osc osc;
    // wav
    FILE *f = nullptr;
    long data_off = 0;
    uint32_t data_left = 0, data_len = 0;
    uint8_t ch = 0, bits = 0;
    uint8_t *raw = nullptr;
    // mp3
    mp3::Stream *mp3 = nullptr;
    bool mp3_ready = false;
    // music (music_play): position = base_ms + played frames
    bool music = false, paused = false;
    uint32_t base_ms = 0, rate = 0;
    uint64_t played = 0;
};
static Voice V;

// ---- music state, written by the sound task, read by anyone through music_info() ----
static portMUX_TYPE s_mi_mux = portMUX_INITIALIZER_UNLOCKED;
static MusicInfo s_mi = {};
static std::atomic<uint8_t> s_mstate{(uint8_t)Music::Idle};
static std::atomic<uint32_t> s_mpos{0}, s_mlen{0};

// ---- blips ----
struct Step { uint16_t hz; uint16_t ms; jrt::Wave wave; float gain; };
struct BlipState {
    bool active = false;
    int last = 0;  // last sample sent
    Step steps[4];
    int n = 0, idx = 0;
    uint32_t pos = 0, step_frames = 0;
    Osc osc;
};
static BlipState B;

static void blip_start(const Step *st, int n)
{
    if (B.active) { s_tail[0] += B.last; s_tail[1] += B.last; }  // a blip cut by the next one (key repeat)
    B.last = 0;
    for (int i = 0; i < n && i < 4; i++) B.steps[i] = st[i];
    B.n = n > 4 ? 4 : n;
    B.idx = 0;
    B.pos = 0;
    B.step_frames = 0;
    B.osc = Osc();
    B.active = n > 0;
}

static const Step kMove[] = {{1400, 16, jrt::Sine, 0.28f}};
static const Step kSelect[] = {{880, 22, jrt::Triangle, 0.38f}, {1320, 36, jrt::Triangle, 0.38f}};
static const Step kBack[] = {{880, 20, jrt::Triangle, 0.34f}, {587, 38, jrt::Triangle, 0.34f}};
static const Step kError[] = {{220, 48, jrt::Square, 0.30f}, {0, 18, jrt::Sine, 0}, {196, 64, jrt::Square, 0.30f}};
static const Step kToggle[] = {{1046, 28, jrt::Sine, 0.36f}};
static const Step kBoot[] = {{523, 70, jrt::Triangle, 0.36f}, {659, 70, jrt::Triangle, 0.36f},
                             {784, 70, jrt::Triangle, 0.36f}, {1047, 140, jrt::Triangle, 0.36f}};

static void render_blip(int16_t *out, int frames)
{
    for (int i = 0; i < frames && B.active; i++) {
        const Step &s = B.steps[B.idx];
        if (!B.step_frames) B.step_frames = (uint32_t)((uint64_t)s.ms * s_rate / 1000) + 1;
        float v = 0;
        if (s.hz) {
            float t = (float)B.pos / (float)B.step_frames;
            float att = (float)B.pos / (0.0015f * s_rate);  // 1.5 ms attack
            if (att > 1.0f) att = 1.0f;
            float dec = 1.0f - t;
            v = osc_next(B.osc, s.wave, (float)s.hz / s_rate) * s.gain * att * dec * dec;
        }
        int m = (int)(v * 32000.0f);
        B.last = m;
        int l = out[2 * i] + m, r = out[2 * i + 1] + m;
        out[2 * i] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        out[2 * i + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        if (++B.pos >= B.step_frames) {
            B.pos = 0;
            B.step_frames = 0;
            if (++B.idx >= B.n) { B.active = false; B.last = 0; }
        }
    }
}

// ======================= output =======================
// Call once the voice part of s_out is final, before blips are mixed in.
static void voice_mixed()
{
    s_last[0] = s_out[2 * kChunk - 2];
    s_last[1] = s_out[2 * kChunk - 1];
    if (tail_due()) {
        add_ramp(s_out, 0, kChunk, s_tail[0], s_tail[1]);
        s_tail[0] = s_tail[1] = 0;
    }
}

static void send_chunk()
{
    size_t w = jx::hal::audio_write(s_out, kChunk, pdMS_TO_TICKS(200));
    if (w == 0) vTaskDelay(pdMS_TO_TICKS(10));
}

// Plays the pending fade and a running blip out, then silence until the I2S DMA (6 x 256 frames) holds
// nothing else, so the clock can be changed or stopped without cutting a sound mid-wave.
static void flush_silence()
{
    cut_voice();
    for (int i = 0; i < 7 || B.active; i++) {
        memset(s_out, 0, sizeof s_out);
        voice_mixed();
        if (B.active) render_blip(s_out, kChunk);
        send_chunk();
    }
    s_last[0] = s_last[1] = 0;
}

// ======================= power =======================
static void apply_volume(int v) { jx::hal::audio_set_volume((uint8_t)v); }

static void power_off()
{
    if (!s_powered) return;
    flush_silence();  // normally the DMA already plays zeros here; this makes sure
    jx::hal::audio_power(false);
    s_powered = false;
    s_tail[0] = s_tail[1] = 0;
}

static bool ensure_power(uint32_t rate)
{
    if (s_powered && rate == s_rate) return true;
    // New sample rate: the HAL stops the I2S channel to change its clock. Let the old sound fade out and the DMA
    // run empty first, or its last ~70 ms are cut off mid-wave.
    if (s_powered) flush_silence();
    if (jx::hal::audio_power(true, rate) != ESP_OK) {
        ESP_LOGW(TAG, "audio_power failed (audio not initialised?)");
        s_powered = false;
        return false;
    }
    s_rate = rate;
    bool fresh = !s_powered;
    s_powered = true;
    if (fresh) {
        apply_volume(V.kind != Kind::None && V.vol ? V.vol : sys_volume());
        memset(s_out, 0, sizeof s_out);  // 2 chunks of silence so the amp settles before the first sound
        jx::hal::audio_write(s_out, kChunk, pdMS_TO_TICKS(100));
        jx::hal::audio_write(s_out, kChunk, pdMS_TO_TICKS(100));
    }
    return true;
}

// ======================= voice control =======================
static void voice_free()
{
    if (V.notes) { free(V.notes); V.notes = nullptr; }
    if (V.f) { fclose(V.f); V.f = nullptr; }
    if (V.raw) { free(V.raw); V.raw = nullptr; }
    if (V.mp3) { mp3::close(V.mp3); V.mp3 = nullptr; }
    V.kind = Kind::None;
}

// How a voice ends, for the music state: replaced/stopped -> Idle, played to the end -> Ended.
static void end_voice(Music music_after = Music::Idle)
{
    bool was = V.kind != Kind::None;
    if (V.music) {
        s_mstate = (uint8_t)music_after;
        V.music = V.paused = false;
    }
    voice_free();
    if (was) cut_voice();  // fade out from wherever the sound was cut
    if (was && s_powered) apply_volume(sys_volume());
    if (!s_q || uxQueueMessagesWaiting(s_q) == 0) s_playing = false;
}

static uint32_t ticks_to_frames(uint32_t ticks)
{
    uint64_t f = (uint64_t)ticks * s_rate * 5ull / ((uint64_t)V.song.tempo * 4ull);
    return f ? (uint32_t)f : 1;
}

static void synth_begin_note()
{
    const jrt::Note &n = V.notes[V.idx];
    V.note_frames = ticks_to_frames(n.ticks);
    uint32_t rel = V.rel_frames < V.note_frames / 4 ? V.rel_frames : V.note_frames / 4;
    V.gate_frames = V.note_frames - rel;
    V.pos = 0;
    if (n.midi) {
        V.inc = 440.0f * exp2f(((int)n.midi - 69) / 12.0f) / (float)s_rate;
        V.gate = true;
        V.stage = 0;
    } else {
        V.gate = false;
        V.stage = 3;
        V.r_cur = V.level / (float)V.note_frames;  // a rest: whatever still sounds is gone by its end
    }
}

static bool start_synth(const char *text, size_t len, bool loop)
{
    V.notes = (jrt::Note *)malloc(sizeof(jrt::Note) * kMaxNotes);
    if (!V.notes) { ESP_LOGW(TAG, "no memory for ringtone"); return false; }
    V.count = jrt::parse(text, len, &V.song, V.notes, kMaxNotes);
    if (V.count <= 0) { ESP_LOGW(TAG, "ringtone has no playable notes"); free(V.notes); V.notes = nullptr; return false; }
    if (V.song.skipped) ESP_LOGW(TAG, "ringtone: %d bad token(s) skipped", V.song.skipped);
    if (!ensure_power(kSynthRate)) { free(V.notes); V.notes = nullptr; return false; }
    const EnvP &e = kEnv[V.song.env];
    float fs = (float)s_rate;
    V.a_step = 1.0f / (e.a_ms * fs / 1000.0f);
    V.d_step = (1.0f - e.s) / (e.d_ms * fs / 1000.0f);
    V.s_lvl = e.s;
    V.r_step = 1.0f / (e.r_ms * fs / 1000.0f);
    V.rel_frames = (uint32_t)(e.r_ms * fs / 1000.0f);
    V.idx = 0;
    V.level = 0;
    V.done = false;
    V.gap = 0;
    V.osc = Osc();
    V.loop = loop;
    synth_begin_note();
    V.kind = Kind::Synth;
    return true;
}

static bool render_synth(int16_t *out, int frames)
{
    const float amp = 0.55f * 32767.0f;
    for (int i = 0; i < frames; i++) {
        int16_t s = 0;
        if (V.done) {
        } else if (V.gap) {
            if (--V.gap == 0) { V.idx = 0; synth_begin_note(); }
        } else {
            if (V.pos >= V.note_frames) {
                if (++V.idx >= V.count) {
                    if (V.loop) { V.gap = (uint32_t)((uint64_t)kLoopGapMs * s_rate / 1000); V.level = 0; V.stage = 3; }
                    else { V.done = true; }
                } else {
                    synth_begin_note();
                }
            }
            if (!V.done && !V.gap) {
                if (V.gate && V.pos >= V.gate_frames) {
                    // Release, reaching exactly zero at the end of the note. The fixed release rate left short
                    // notes still sounding at the note end; the last note of a song (or of a loop) then stopped
                    // at a non-zero level: a click.
                    V.gate = false;
                    V.stage = 3;
                    uint32_t left = V.note_frames - V.pos;
                    float r = V.level / (float)(left ? left : 1);
                    V.r_cur = r > V.r_step ? r : V.r_step;
                }
                switch (V.stage) {
                    case 0: V.level += V.a_step; if (V.level >= 1.0f) { V.level = 1.0f; V.stage = V.s_lvl < 1.0f ? 1 : 2; } break;
                    case 1: V.level -= V.d_step; if (V.level <= V.s_lvl) { V.level = V.s_lvl; V.stage = 2; } break;
                    case 3: V.level -= V.r_cur; if (V.level < 0) V.level = 0; break;
                    default: break;
                }
                float x = V.level > 0.0001f ? osc_next(V.osc, V.song.wave, V.inc) : 0.0f;
                s = (int16_t)(x * V.level * amp);
                V.pos++;
            }
        }
        out[2 * i] = out[2 * i + 1] = s;
    }
    return V.done;
}

// ---- WAV ----
static bool start_wav(const char *path, bool loop)
{
    FILE *f = fopen(path, "rb");
    if (!f) { ESP_LOGW(TAG, "cannot open %s", path); return false; }
    uint8_t h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        ESP_LOGW(TAG, "%s: not a WAV file", path);
        fclose(f);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 12, SEEK_SET);
    uint16_t fmt = 0, ch = 0, bits = 0;
    uint32_t rate = 0;
    bool got_fmt = false;
    for (int i = 0; i < 24; i++) {
        uint8_t ck[8];
        if (fread(ck, 1, 8, f) != 8) break;
        uint32_t sz = ck[4] | (ck[5] << 8) | (ck[6] << 16) | ((uint32_t)ck[7] << 24);
        if (!memcmp(ck, "fmt ", 4) && sz >= 16) {
            uint8_t b[16];
            if (fread(b, 1, 16, f) != 16) break;
            fmt = b[0] | (b[1] << 8);
            ch = b[2] | (b[3] << 8);
            rate = b[4] | (b[5] << 8) | (b[6] << 16) | ((uint32_t)b[7] << 24);
            bits = b[14] | (b[15] << 8);
            got_fmt = true;
            long skip = (long)sz - 16 + (sz & 1);
            if (skip) fseek(f, skip, SEEK_CUR);
        } else if (!memcmp(ck, "data", 4)) {
            long off = ftell(f);
            if (!got_fmt) break;
            if ((fmt != 1 && fmt != 0xFFFE) || (bits != 8 && bits != 16) || ch < 1 || ch > 8 || rate < 8000 || rate > 48000) {
                ESP_LOGW(TAG, "%s: unsupported WAV (fmt %u, %u ch, %u bit, %u Hz). Use PCM 8/16-bit, 8-48 kHz",
                         path, fmt, ch, bits, (unsigned)rate);
                fclose(f);
                return false;
            }
            if (sz == 0 || (long)sz > fsize - off) sz = (uint32_t)(fsize - off);
            V.raw = (uint8_t *)malloc(kChunk * ch * (bits / 8));
            if (!V.raw) { ESP_LOGW(TAG, "no memory for WAV buffer"); fclose(f); return false; }
            V.f = f;
            V.data_off = off;
            V.data_len = V.data_left = sz;
            V.ch = (uint8_t)ch;
            V.bits = (uint8_t)bits;
            V.rate = rate;
            if (V.music) {
                const uint32_t fb = (uint32_t)ch * (bits / 8);
                s_mlen = (uint32_t)((uint64_t)sz / fb * 1000ull / rate);
                uint64_t skip = (uint64_t)V.base_ms * rate / 1000ull * fb;
                if (skip > sz) skip = sz;
                fseek(f, off + (long)skip, SEEK_SET);
                V.data_left = sz - (uint32_t)skip;
                portENTER_CRITICAL(&s_mi_mux);
                s_mi.kbps = (uint16_t)(rate * fb * 8 / 1000);
                s_mi.channels = (uint8_t)ch;
                s_mi.rate = rate;
                portEXIT_CRITICAL(&s_mi_mux);
            }
            if (!ensure_power(rate)) { voice_free(); return false; }
            V.loop = loop;
            V.kind = Kind::Wav;
            return true;
        } else {
            fseek(f, (long)sz + (sz & 1), SEEK_CUR);
        }
    }
    ESP_LOGW(TAG, "%s: WAV has no usable data chunk", path);
    fclose(f);
    return false;
}

static bool render_wav(int16_t *out, int frames, int *valid)
{
    const int fb = V.ch * (V.bits / 8);  // bytes per frame
    int got = 0;
    bool ended = false;
    while (got < frames) {
        size_t want = (size_t)(frames - got) * fb;
        if (want > V.data_left) want = V.data_left;
        size_t n = want ? fread(V.raw, 1, want, V.f) : 0;
        int nf = (int)(n / fb);
        V.data_left -= (uint32_t)(nf * fb);
        for (int i = 0; i < nf; i++) {
            const uint8_t *p = V.raw + i * fb;
            int16_t l, r;
            if (V.bits == 16) {
                l = (int16_t)(p[0] | (p[1] << 8));
                r = V.ch > 1 ? (int16_t)(p[2] | (p[3] << 8)) : l;
            } else {
                l = (int16_t)((p[0] - 128) << 8);
                r = V.ch > 1 ? (int16_t)((p[1] - 128) << 8) : l;
            }
            out[2 * (got + i)] = l;
            out[2 * (got + i) + 1] = r;
        }
        got += nf;
        if (nf == 0 || V.data_left == 0) {
            if (V.loop && V.data_len) {
                fseek(V.f, V.data_off, SEEK_SET);
                V.data_left = V.data_len;
                if (nf == 0 && want == 0 && got == 0) break;  // safety against empty files
            } else {
                ended = true;
                break;
            }
        }
    }
    if (got < frames) memset(out + 2 * got, 0, (size_t)(frames - got) * 4);
    *valid = got;
    return ended;
}

// ---- MP3 ----
static bool start_mp3(const char *path, bool loop)
{
    V.mp3 = mp3::open(path, loop, V.music ? V.base_ms : 0);
    if (!V.mp3) return false;
    V.mp3_ready = false;
    V.loop = loop;
    V.kind = Kind::Mp3;
    return true;
}

static std::atomic<uint32_t> s_underruns{0};  // chunks the decoder could not fill in time (console: music stat)

static bool render_mp3(int16_t *out, int frames, int *valid)
{
    size_t n = mp3::read(V.mp3, out, (size_t)frames);
    if (n < (size_t)frames && !mp3::finished(V.mp3)) s_underruns++;
    if (n < (size_t)frames) memset(out + 2 * n, 0, ((size_t)frames - n) * 4);
    *valid = (int)n;
    return n == 0 && mp3::finished(V.mp3);
}

// ---- starting a voice from a path ----
static bool has_ext(const char *p, const char *ext)
{
    size_t lp = strlen(p), le = strlen(ext);
    if (lp < le) return false;
    for (size_t i = 0; i < le; i++)
        if (tolower((unsigned char)p[lp - le + i]) != ext[i]) return false;
    return true;
}

static bool start_voice(const Cmd &c)
{
    // Music replacing music (next track, seek) goes straight to Loading: an "Idle" in between made the Media app
    // think an alarm had taken over (measured 2026-12-13: the queue stopped after a seek with the app closed).
    end_voice(c.type == C_MUSIC ? Music::Loading : Music::Idle);
    s_playing = true;
    V.music = c.type == C_MUSIC;
    V.paused = false;
    V.base_ms = V.music ? c.ramp_ms : 0;
    V.played = 0;
    V.rate = 0;
    if (V.music) {
        s_mstate = (uint8_t)Music::Loading;
        s_mpos = V.base_ms;
        s_mlen = 0;
        portENTER_CRITICAL(&s_mi_mux);
        memcpy(s_mi.path, c.path, sizeof s_mi.path);
        s_mi.kbps = 0;
        s_mi.channels = 0;
        s_mi.rate = 0;
        portEXIT_CRITICAL(&s_mi_mux);
    }
    V.vol = c.vol;
    V.start_ms = jx::hal::millis();
    V.ramp_ms = c.ramp_ms;
    bool ok = false;
    const jrt::Builtin *b = jrt::builtin_find(c.path);
    if (V.music) {
        if (has_ext(c.path, ".wav")) ok = start_wav(c.path, false);
        else if (has_ext(c.path, ".mp3")) ok = start_mp3(c.path, false);
    } else if (b && !strncmp(c.path, "built-in:", 9)) {
        ok = start_synth(b->text, strlen(b->text), c.loop);
    } else if (has_ext(c.path, ".wav")) {
        ok = start_wav(c.path, c.loop);
    } else if (has_ext(c.path, ".mp3")) {
        ok = start_mp3(c.path, c.loop);
    } else {  // .jrt or unknown: read as text
        FILE *f = fopen(c.path, "rb");
        if (!f) {
            ESP_LOGW(TAG, "cannot open %s", c.path);
        } else {
            char *txt = (char *)malloc(kMaxJrtFile + 1);
            if (txt) {
                size_t n = fread(txt, 1, kMaxJrtFile, f);
                txt[n] = 0;
                ok = start_synth(txt, n, c.loop);
                free(txt);
            }
            fclose(f);
        }
    }
    if (!ok) {
        ESP_LOGW(TAG, "could not play %s", c.path);
        if (V.kind == Kind::None) voice_free();
        if (V.music) { s_mstate = (uint8_t)Music::Error; V.music = false; }
        end_voice();
        return false;
    }
    if (V.music && V.kind == Kind::Wav) s_mstate = (uint8_t)Music::Playing;
    V.gain = 0;
    if (V.kind != Kind::Mp3) apply_volume(V.vol ? V.vol : sys_volume());
    ESP_LOGI(TAG, "playing %s (loop=%d)", c.path, (int)c.loop);
    return true;
}

// ======================= task =======================
static void handle(const Cmd &c)
{
    switch (c.type) {
        case C_PLAY: start_voice(c); break;
        case C_MUSIC: start_voice(c); break;
        case C_STOP: end_voice(); break;
        case C_PAUSE:
            if (V.music && !V.paused) {
                V.paused = true;
                s_mstate = (uint8_t)Music::Paused;
                cut_voice();
            }
            break;
        case C_RESUME:
            if (V.music && V.paused) {
                V.paused = false;
                s_mstate = (uint8_t)(V.kind == Kind::Mp3 && !V.mp3_ready ? Music::Loading : Music::Playing);
                V.gain = 0;  // fade back in
                if (V.rate && !ensure_power(V.rate)) end_voice(Music::Error);
            }
            break;
        case C_SEEK:
            if (V.music) {
                Cmd again = {};
                again.type = C_MUSIC;
                again.vol = V.vol;
                again.ramp_ms = c.ramp_ms;
                portENTER_CRITICAL(&s_mi_mux);
                memcpy(again.path, s_mi.path, sizeof again.path);
                portEXIT_CRITICAL(&s_mi_mux);
                bool was_paused = V.paused;
                start_voice(again);  // reopen at the new position (decoders cannot jump in place)
                if (was_paused && V.music) { V.paused = true; s_mstate = (uint8_t)Music::Paused; }
            }
            break;
        case C_BLIP: {
            if (!s_ui_on) break;
            switch ((Blip)c.blip) {
                case Blip::Move: blip_start(kMove, 1); break;
                case Blip::Select: blip_start(kSelect, 2); break;
                case Blip::Back: blip_start(kBack, 2); break;
                case Blip::Error: blip_start(kError, 3); break;
                case Blip::Toggle: blip_start(kToggle, 1); break;
                case Blip::Boot: blip_start(kBoot, 4); break;
            }
            if (B.active && !ensure_power(V.kind == Kind::None ? kSynthRate : s_rate)) B.active = false;
            break;
        }
        case C_TONE: {
            Step st = {c.hz, c.ms, jrt::Sine, 0.5f * (c.vol / 100.0f)};
            blip_start(&st, 1);
            if (!ensure_power(V.kind == Kind::None ? kSynthRate : s_rate)) B.active = false;
            break;
        }
        case C_RELEASE:  // someone else (the microphone) wants the codec: power down now if nothing sounds
            if ((V.kind == Kind::None || V.paused) && !B.active) power_off();
            break;
        case C_SETVOL:
            if (V.kind != Kind::None) { V.vol = c.vol; if (s_powered) apply_volume(c.vol ? c.vol : sys_volume()); }
            break;
    }
}

static void render_chunk()
{
    memset(s_out, 0, sizeof s_out);
    bool ended = false;
    int valid = kChunk;  // frames of signal; a file that ends (or an MP3 underrun) leaves the rest at zero
    switch (V.kind) {
        case Kind::Synth: ended = render_synth(s_out, kChunk); break;
        case Kind::Wav: ended = render_wav(s_out, kChunk, &valid); break;
        case Kind::Mp3: {
            if (!V.mp3_ready) {
                uint32_t rate = 0;
                bool failed = false;
                if (mp3::ready(V.mp3, &rate, &failed)) {
                    V.mp3_ready = true;
                    V.rate = rate;
                    if (V.music) {
                        uint32_t len;
                        uint16_t kbps;
                        uint8_t ch;
                        mp3::stats(V.mp3, &len, &kbps, &ch);
                        s_mlen = len;
                        portENTER_CRITICAL(&s_mi_mux);
                        s_mi.kbps = kbps;
                        s_mi.channels = ch;
                        s_mi.rate = rate;
                        portEXIT_CRITICAL(&s_mi_mux);
                        if (!V.paused) s_mstate = (uint8_t)Music::Playing;
                    }
                    if (!ensure_power(rate)) { ended = true; break; }
                    apply_volume(V.vol ? V.vol : sys_volume());
                } else if (failed || jx::hal::millis() - V.start_ms > 3000) {
                    ESP_LOGW(TAG, "MP3 could not be decoded");
                    if (V.music) { end_voice(Music::Error); return; }
                    ended = true;
                } else if (!B.active && !tail_due()) {
                    vTaskDelay(pdMS_TO_TICKS(5));
                    return;
                }
                valid = 0;  // still decoding: silence (with the old sound's fade-out, if one is due)
            }
            if (V.mp3_ready) ended = render_mp3(s_out, kChunk, &valid);
            break;
        }
        default: break;
    }
    if (V.kind != Kind::None) {
        // software gain: voice volume + optional alarm ramp, interpolated across the chunk (no zipper noise)
        float target = s_voice_vol.load() / 100.0f;
        if (V.ramp_ms) {
            uint32_t el = jx::hal::millis() - V.start_ms;
            float r = el >= V.ramp_ms ? 1.0f : 0.08f + 0.92f * ((float)el / (float)V.ramp_ms);
            target *= r;
        }
        // V.gain is 0 on the first chunk after a start or a resume: the sound fades in over that chunk
        // (6-12 ms) instead of starting with a jump.
        float g0 = V.gain, g1 = target;
        for (int i = 0; i < kChunk; i++) {
            float g = g0 + (g1 - g0) * (float)i / kChunk;
            s_out[2 * i] = (int16_t)(s_out[2 * i] * g);
            s_out[2 * i + 1] = (int16_t)(s_out[2 * i + 1] * g);
        }
        V.gain = g1 > 0 ? g1 : 0.0001f;
        if (valid == 0) cut_voice();  // ended (or ran dry) right at the start of this chunk
        else if (valid < kChunk) add_ramp(s_out, valid, kChunk, s_out[2 * valid - 2], s_out[2 * valid - 1]);
    }
    if (V.music && V.rate && (V.kind == Kind::Wav || V.mp3_ready)) {
        V.played += kChunk;
        uint32_t pos = V.base_ms + (uint32_t)(V.played * 1000ull / V.rate);
        uint32_t len = s_mlen;
        s_mpos = len && pos > len ? len : pos;
    }
    voice_mixed();
    if (B.active) render_blip(s_out, kChunk);
    if (s_powered) send_chunk();
    else vTaskDelay(pdMS_TO_TICKS(10));
    if (ended) end_voice(V.music ? Music::Ended : Music::Idle);
}

static void sound_task(void *)
{
    Cmd c;
    for (;;) {
        if (!s_powered) s_tail[0] = s_tail[1] = 0;
        bool active = (V.kind != Kind::None && !V.paused) || B.active || tail_due();
        if (!active) {
            if (xQueueReceive(s_q, &c, s_powered ? pdMS_TO_TICKS(kIdleOffMs) : portMAX_DELAY) == pdTRUE) handle(c);
            else power_off();
            continue;
        }
        while (xQueueReceive(s_q, &c, 0) == pdTRUE) handle(c);
        if ((V.kind == Kind::None || V.paused) && !B.active && !tail_due()) continue;
        if (V.paused) {  // paused music: only the pause's fade-out and blips
            memset(s_out, 0, sizeof s_out);
            voice_mixed();
            if (B.active) render_blip(s_out, kChunk);
            if (s_powered) send_chunk();
            continue;
        }
        render_chunk();
    }
}

// ======================= public API =======================
void init()
{
    if (s_q) return;
    jx::hal::audio_init();
    s_q = xQueueCreate(6, sizeof(Cmd));
    if (!s_q) { ESP_LOGE(TAG, "no memory for queue"); return; }
    if (xTaskCreatePinnedToCore(sound_task, "sound", 5120, nullptr, 15, nullptr, 1) != pdPASS)
        ESP_LOGE(TAG, "cannot create sound task");
    jx::hal::audio_set_volume((uint8_t)sys_volume());
}

static void send(const Cmd &c)
{
    if (s_q) xQueueSend(s_q, &c, 0);
}

void blip(Blip b)
{
    if (!s_ui_on || !s_q) return;
    Cmd c = {};
    c.type = C_BLIP;
    c.blip = (uint8_t)b;
    send(c);
}

void set_ui_sounds(bool on) { s_ui_on = on; }

void tone(uint16_t hz, uint16_t ms, uint8_t vol)
{
    Cmd c = {};
    c.type = C_TONE;
    c.hz = hz;
    c.ms = ms < 5 ? 5 : ms > 3000 ? 3000 : ms;
    c.vol = vol > 100 ? 100 : vol;
    send(c);
}

bool play_ramp(const char *ringtone, bool loop, uint8_t vol, uint32_t ramp_ms)
{
    if (!s_q || !ringtone || !*ringtone) return false;
    Cmd c = {};
    c.type = C_PLAY;
    c.loop = loop;
    c.vol = vol > 100 ? 100 : vol;
    c.ramp_ms = ramp_ms;
    if (strlen(ringtone) >= sizeof c.path) { ESP_LOGW(TAG, "ringtone path too long"); return false; }
    if (!strncmp(ringtone, "built-in:", 9)) {
        if (!jrt::builtin_find(ringtone)) { ESP_LOGW(TAG, "no built-in ringtone '%s'", ringtone + 9); return false; }
        strcpy(c.path, ringtone);
    } else {
        if (!strncmp(ringtone, "/sd", 3) && jx::hal::sd_mount() != jx::hal::SdState::Mounted) {
            ESP_LOGW(TAG, "cannot play %s: %s", ringtone, jx::hal::sd_state_text());
            return false;
        }
        struct stat st;
        if (stat(ringtone, &st) != 0 || S_ISDIR(st.st_mode)) { ESP_LOGW(TAG, "file not found: %s", ringtone); return false; }
        strcpy(c.path, ringtone);
    }
    s_voice_vol = 100;
    s_playing = true;
    if (xQueueSend(s_q, &c, pdMS_TO_TICKS(50)) != pdTRUE) { s_playing = false; return false; }
    return true;
}

bool play(const char *ringtone, bool loop, uint8_t vol) { return play_ramp(ringtone, loop, vol, 0); }

void set_voice_volume(uint8_t v_0_100) { s_voice_vol = v_0_100 > 100 ? 100 : v_0_100; }

// ---- music ----
bool music_play(const char *path, uint32_t start_ms, uint8_t vol)
{
    if (!s_q || !path || !*path) return false;
    Cmd c = {};
    c.type = C_MUSIC;
    c.vol = vol > 100 ? 100 : vol;
    c.ramp_ms = start_ms;
    if (strlen(path) >= sizeof c.path) { ESP_LOGW(TAG, "path too long"); return false; }
    if (!has_ext(path, ".mp3") && !has_ext(path, ".wav")) { s_mstate = (uint8_t)Music::Error; return false; }
    if (!strncmp(path, "/sd", 3) && jx::hal::sd_mount() != jx::hal::SdState::Mounted) {
        s_mstate = (uint8_t)Music::Error;
        return false;
    }
    strcpy(c.path, path);
    s_voice_vol = 100;
    s_playing = true;
    s_mstate = (uint8_t)Music::Loading;
    s_mpos = start_ms;
    if (xQueueSend(s_q, &c, pdMS_TO_TICKS(50)) != pdTRUE) { s_playing = false; s_mstate = (uint8_t)Music::Error; return false; }
    return true;
}

void music_pause(bool pause)
{
    if (!s_q) return;
    Cmd c = {};
    c.type = pause ? C_PAUSE : C_RESUME;
    if (pause && s_mstate == (uint8_t)Music::Playing) s_mstate = (uint8_t)Music::Paused;  // shows at once
    xQueueSend(s_q, &c, pdMS_TO_TICKS(50));
}

void music_seek(uint32_t ms)
{
    if (!s_q) return;
    Cmd c = {};
    c.type = C_SEEK;
    c.ramp_ms = ms;
    s_mpos = ms;  // the bar moves at once; decoding catches up
    xQueueSend(s_q, &c, pdMS_TO_TICKS(50));
}

void music_set_volume(uint8_t v)
{
    if (!s_q) return;
    Cmd c = {};
    c.type = C_SETVOL;
    c.vol = v > 100 ? 100 : v == 0 ? 1 : v;  // 0 would mean "system volume"
    xQueueSend(s_q, &c, pdMS_TO_TICKS(50));
}

uint32_t music_underruns() { return s_underruns; }

MusicInfo music_info()
{
    MusicInfo m;
    portENTER_CRITICAL(&s_mi_mux);
    m = s_mi;
    portEXIT_CRITICAL(&s_mi_mux);
    m.state = (Music)s_mstate.load();
    m.pos_ms = s_mpos;
    m.len_ms = s_mlen;
    return m;
}

void stop()
{
    if (!s_q) return;
    Cmd c = {};
    c.type = C_STOP;
    xQueueSend(s_q, &c, pdMS_TO_TICKS(50));
    s_playing = false;
}

bool playing() { return s_playing; }

bool release_codec(uint32_t wait_ms)
{
    if (!s_q) return !jx::hal::audio_is_on();
    if (!jx::hal::audio_is_on()) return true;
    Cmd c = {};
    c.type = C_RELEASE;
    if (xQueueSend(s_q, &c, pdMS_TO_TICKS(50)) != pdTRUE) return false;
    for (uint32_t t = 0; t < wait_ms && jx::hal::audio_is_on(); t += 10) vTaskDelay(pdMS_TO_TICKS(10));
    return !jx::hal::audio_is_on();
}

int builtins(const char **names, int max)
{
    int n = jrt::builtin_count();
    if (n > max) n = max;
    for (int i = 0; i < n; i++) names[i] = jrt::builtin(i).key;
    return n;
}

const char *display_name(const char *ringtone, char *buf, size_t cap)
{
    if (!buf || !cap) return "";
    buf[0] = 0;
    if (!ringtone) return buf;
    if (!strncmp(ringtone, "built-in:", 9)) {
        snprintf(buf, cap, "%s", ringtone + 9);
        if (buf[0] >= 'a' && buf[0] <= 'z') buf[0] -= 32;
        return buf;
    }
    const char *base = strrchr(ringtone, '/');
    base = base ? base + 1 : ringtone;
    snprintf(buf, cap, "%s", base);
    char *dot = strrchr(buf, '.');
    if (dot && dot != buf) *dot = 0;
    return buf;
}

}  // namespace jx::sound
