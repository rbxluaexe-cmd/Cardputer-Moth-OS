// STUDIO Lab: sound meter (ES8311 microphone). Level in dBFS with peak hold, history, 32-band spectrum.
// The mic is read on a worker task (mic_read blocks); the UI takes the latest published block. Nothing is recorded.
#include <atomic>
#include <math.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kN = 256, kBands = 32, kHist = 114;

struct Pub { float rms_db; uint8_t band[kBands]; };  // band: 0..255 = -90..-20 dBFS

// Owned by the worker while it runs; the screen frees it after loop_stop().
struct Ctx {
    std::atomic<int> cur{0};
    std::atomic<uint32_t> seq{0};
    std::atomic<bool> lost{false};
    Pub pub[2];
    float re[kN], im[kN], tc[kN / 2], ts[kN / 2];
    uint8_t edge[kBands + 1];
    int16_t buf[kN];
    uint32_t last_ok;

    Ctx()
    {
        for (int k = 0; k < kN / 2; k++) { tc[k] = cosf(6.2831853f * (float)k / kN); ts[k] = sinf(6.2831853f * (float)k / kN); }
        // log-spaced band edges over bins 1..128 (62.5 Hz per bin), every band at least one bin wide
        edge[0] = 1;
        for (int b = 0; b < kBands; b++) {
            float r = powf(128.0f / (float)edge[b], 1.0f / (float)(kBands - b));
            int e = (int)((float)edge[b] * r + 0.5f);
            edge[b + 1] = (uint8_t)(e < edge[b] + 1 ? edge[b] + 1 : e);
        }
        edge[kBands] = 128 > edge[kBands - 1] ? 128 : (uint8_t)(edge[kBands - 1] + 1);
        last_ok = lab::ms();
    }

    void fft()
    {
        for (int i = 1, j = 0; i < kN; i++) {
            int bit = kN >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
        }
        for (int len = 2; len <= kN; len <<= 1) {
            const int half = len / 2, stp = kN / len;
            for (int i = 0; i < kN; i += len)
                for (int k = 0; k < half; k++) {
                    const float wr = tc[k * stp], wi = -ts[k * stp];
                    const float xr = re[i + k + half] * wr - im[i + k + half] * wi;
                    const float xi = re[i + k + half] * wi + im[i + k + half] * wr;
                    re[i + k + half] = re[i + k] - xr;
                    im[i + k + half] = im[i + k] - xi;
                    re[i + k] += xr;
                    im[i + k] += xi;
                }
        }
    }

    void step()
    {
        size_t n = jx::lab::mic_read(buf, kN, 60);
        if (n == 0 || !jx::lab::mic_active()) {
            if (!jx::lab::mic_active() || lab::ms() - last_ok > 200) { lost = true; lab::sleep_ms(20); }
            return;
        }
        last_ok = lab::ms();
        for (size_t i = n; i < kN; i++) buf[i] = 0;
        double sum = 0;
        for (int i = 0; i < kN; i++) sum += (double)buf[i] * buf[i];
        Pub &p = pub[1 - cur.load()];
        p.rms_db = 20.0f * log10f((float)sqrt(sum / kN) / 32768.0f + 1e-9f);
        for (int i = 0; i < kN; i++) {  // Hann window (cos from the twiddle table)
            const float cs = i < kN / 2 ? tc[i] : (i == kN / 2 ? -1.0f : tc[kN - i]);
            re[i] = (float)buf[i] / 32768.0f * (0.5f - 0.5f * cs);
            im[i] = 0;
        }
        fft();
        for (int b = 0; b < kBands; b++) {
            float m = 0;
            for (int k = edge[b]; k < edge[b + 1]; k++) m = fmaxf(m, re[k] * re[k] + im[k] * im[k]);
            const float db = 10.0f * log10f(m + 1e-12f) - 36.12f;  // |X| * 4 / N: 0 dB = full-scale sine
            int v = (int)((db + 90.0f) * (255.0f / 70.0f));
            p.band[b] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
        cur.store(1 - cur.load());
        seq.fetch_add(1);
    }
};

void step_fn(void *p) { ((Ctx *)p)->step(); }

class SoundScreen : public Exp {
public:
    SoundScreen() : Exp("Sound")
    {
        gain_ = settings::get_i("mic_gain", 21);
        gain_ = gain_ < 0 ? 0 : gain_ > 30 ? 30 : gain_ - gain_ % 3;
    }
    ~SoundScreen() override { halt(); }

    void enter() override { once(4, "The mic is off while music plays"); }
    bool animating() const override { return ph_ == Ph::Run || ph_ == Ph::Starting; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const Nav n = nav_rep(e);
        if (n == Nav::Back) { pop(); return true; }
        if (n == Nav::Ok && (ph_ == Ph::Busy || ph_ == Ph::Paused || ph_ == Ph::Fail)) { ph_ = Ph::Starting; settle_ = 1; invalidate(); return true; }
        int d = 0;
        if (n == Nav::Up || e.ch == '+' || e.ch == '=') d = 3;
        else if (n == Nav::Down || e.ch == '-' || e.ch == '_') d = -3;
        if (d) {
            if (!(e.flags & KF_DOWN) && !(e.flags & KF_REPEAT)) return true;
            const int g = gain_ + d < 0 ? 0 : gain_ + d > 30 ? 30 : gain_ + d;
            if (g != gain_) {
                gain_ = g;
                settings::set_i("mic_gain", gain_);
                if (ph_ == Ph::Run) jx::lab::mic_set_gain(gain_);
                invalidate();
            }
            return true;
        }
        return n != Nav::None;
    }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        t_ += dt;
        if (ph_ == Ph::Starting) {
            if (settle_-- > 0) { invalidate(); return; }
            begin();
            invalidate();
            return;
        }
        if (ph_ != Ph::Run) return;
        if (ctx_->lost.load() || !jx::lab::mic_active()) { halt(); ph_ = Ph::Paused; invalidate(); return; }
        const uint32_t sq = ctx_->seq.load();
        if (sq != seq_) {
            seq_ = sq;
            const Pub &p = ctx_->pub[ctx_->cur.load()];
            level_ = p.rms_db;
            if (level_ > hold_db_) { hold_db_ = level_; hold_t_ = 0; }
            for (int b = 0; b < kBands; b++) if (p.band[b] > bar_[b]) bar_[b] = p.band[b];
            if (level_ > hist_max_) hist_max_ = level_;
        }
        hold_t_ += dt;
        if (hold_t_ > 1500) hold_db_ -= 0.04f * (float)dt;
        if (hold_db_ < level_) hold_db_ = level_;
        const int fall = (int)(dt * 160 / 1000);
        for (int b = 0; b < kBands; b++) {
            if (bar_[b] > shown_[b]) shown_[b] = bar_[b];
            else shown_[b] = shown_[b] > fall ? (uint8_t)(shown_[b] - fall) : 0;
            bar_[b] = 0;
        }
        if ((hacc_ += (int)dt) >= 60) {
            hacc_ = 0;
            head_ = (head_ + 1) % kHist;
            hist_[head_] = (uint8_t)lvl255(hist_max_);
            hist_max_ = -120;
        }
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        if (ph_ == Ph::Starting) {
            draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, (float)t_ / 1000.0f);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Starting microphone...", th.text_dim, Align::Center);
            return;
        }
        if (ph_ != Ph::Run) {
            const bool busy = ph_ == Ph::Busy;
            card(c, a, IconId::Music, busy ? "Speaker busy" : ph_ == Ph::Paused ? "Paused" : "Microphone did not start",
                 busy ? "The speaker is busy (music or an alarm). Stop it to use the microphone."
                      : ph_ == Ph::Paused ? "The speaker is in use, so the microphone was released." : "The microphone could not be started.",
                 busy || ph_ == Ph::Paused ? th.warn : th.danger);
            static const KeyHint h[] = {{"ENTER", "try again"}, {"ESC", "back"}};
            foot(c, a, h, 2);
            return;
        }
        const int x0 = a.x + 6, w = a.w - 12;
        // level bar + peak hold
        const int bw = 150;
        c.fillRect(x0, a.y + 3, bw, 9, th.surface);
        const int lw = lvl255(level_) * bw / 255;
        const Color lc = level_ > -6 ? th.danger : level_ > -20 ? th.warn : th.ok;
        c.fillRect(x0, a.y + 3, lw, 9, lc);
        const int pk = lvl255(hold_db_) * bw / 255;
        c.fillRect(x0 + (pk > bw - 2 ? bw - 2 : pk), a.y + 1, 2, 13, th.text);
        char b[24];
        snprintf(b, sizeof b, "%.0f dB", level_ < -99 ? -99.0f : level_);
        c.text(*th.f_small, x0 + bw + 8, a.y + 1, b, th.text);
        snprintf(b, sizeof b, "G%d", gain_);
        c.text(*th.f_small, x0 + w, a.y + 1, b, th.text_dim, Align::Right);
        // history
        const int hy = a.y + 17, hh = 24;
        c.fillRect(x0, hy, w, hh, th.surface);
        for (int i = 0; i < kHist; i++) {
            const int v = hist_[(head_ + 1 + i) % kHist] * (hh - 2) / 255;
            if (v > 0) c.fillRect(x0 + 1 + i * 2, hy + hh - 1 - v, 2, v, th.accent2);
        }
        // spectrum
        const int sy = a.y + 45, sh = 44;
        for (int k = 0; k < kBands; k++) {
            const int h = shown_[k] * sh / 255;
            if (h > 0) c.fillRect(x0 + k * 7, sy + sh - h, 6, h, th.accent);
            else c.fillRect(x0 + k * 7, sy + sh - 1, 6, 1, th.surface2);
        }
        c.hline(x0, sy + sh, w, th.line);
        // frequency marks: band edge -> Hz (62.5 Hz per bin)
        static const struct { int bin; const char *t; } mk[] = {{2, "125"}, {8, "500"}, {16, "1k"}, {32, "2k"}, {64, "4k"}};
        for (auto &m : mk)
            for (int k = 0; k < kBands; k++)
                if (ctx_->edge[k] >= m.bin) { c.text(*th.f_status, x0 + k * 7 + 3, sy + sh + 2, m.t, th.text_dim, Align::Center); break; }
        static const KeyHint h[] = {{"^v", "gain"}, {"ESC", "back"}};
        foot(c, a, h, 2);
    }

private:
    enum class Ph : uint8_t { Starting, Run, Busy, Paused, Fail };

    static int lvl255(float db) { int v = (int)((db + 90.0f) * (255.0f / 90.0f)); return v < 0 ? 0 : v > 255 ? 255 : v; }

    void begin()
    {
        halt();
        esp_err_t e = jx::lab::mic_start(16000);
        if (e != ESP_OK) { ph_ = e == ESP_ERR_INVALID_STATE ? Ph::Busy : Ph::Fail; return; }
        jx::lab::mic_set_gain(gain_);
        ctx_ = new Ctx();
        loop_ = loop_start(step_fn, ctx_, "labmic", 4096);
        if (!loop_) { halt(); ph_ = Ph::Fail; return; }
        memset(shown_, 0, sizeof shown_);
        memset(bar_, 0, sizeof bar_);
        memset(hist_, 0, sizeof hist_);
        level_ = hold_db_ = -120;
        seq_ = 0;
        ph_ = Ph::Run;
    }

    void halt()
    {
        if (loop_) { loop_stop(loop_); loop_ = nullptr; }
        delete ctx_;
        ctx_ = nullptr;
        if (jx::lab::mic_active()) jx::lab::mic_stop();
    }

    Ph ph_ = Ph::Starting;
    Ctx *ctx_ = nullptr;
    Loop *loop_ = nullptr;
    uint8_t shown_[kBands] = {}, bar_[kBands] = {}, hist_[kHist] = {};
    float level_ = -120, hold_db_ = -120, hist_max_ = -120;
    uint32_t t_ = 0, hold_t_ = 0, seq_ = 0;
    int gain_ = 21, settle_ = 1, head_ = 0, hacc_ = 0;
};

}  // namespace

Screen *make_sound() { return new SoundScreen(); }

}  // namespace studio::lab
