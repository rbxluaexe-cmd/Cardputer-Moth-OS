// STUDIO Media: the now-playing screen.
#include <stdio.h>
#include <string.h>
#include "jx_widgets.h"
#include "media_player.h"
#include "media_ui.h"

namespace studio::mplayer {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr uint32_t kVolShowMs = 1300, kFlashMs = 700, kEqStepMs = 80, kMarqueeStepMs = 45;

class NowPlaying : public Screen {
public:
    const char *title() const override { return "Now playing"; }
    bool fullscreen() const override { return false; }

    void enter() override { invalidate(); }

    bool key(const KeyEvent &e) override
    {
        Player &P = player();
        if (e.key == K_G0) return false;
        const bool first = e.flags & KF_DOWN;
        Nav n = nav_rep(e);
        switch (n) {
            case Nav::Left: P.seek_rel(-10000); flash_ = -1; flash_ms_ = kFlashMs; invalidate(); return true;
            case Nav::Right: P.seek_rel(10000); flash_ = 1; flash_ms_ = kFlashMs; invalidate(); return true;
            case Nav::Up: P.volume_delta(5); vol_ms_ = kVolShowMs; invalidate(); return true;
            case Nav::Down: P.volume_delta(-5); vol_ms_ = kVolShowMs; invalidate(); return true;
            case Nav::Ok: P.toggle(); invalidate(); return true;
            case Nav::Back: pop(); return true;
            default: break;
        }
        if (!first) return (e.flags & KF_REPEAT) != 0;
        if (e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN)) return false;
        switch (e.ch) {
            case ' ': P.toggle(); break;
            case 'n': case 'N': P.next(); mq_ms_ = 0; break;
            case 'p': case 'P': P.prev(); mq_ms_ = 0; break;
            case 's': case 'S': P.toggle_shuffle(); break;
            case 'r': case 'R': P.cycle_repeat(); break;
            default: return false;
        }
        invalidate();
        return true;
    }

    void update(uint32_t dt) override
    {
        Player &P = player();
        if (P.tick(dt)) invalidate();
        if (!P.has_track()) { pop(Transition::None); return; }
        const uint32_t t0 = now_ms_;
        now_ms_ += dt;
        if (vol_ms_) { vol_ms_ = vol_ms_ > dt ? vol_ms_ - dt : 0; invalidate(); }
        if (flash_ms_) { flash_ms_ = flash_ms_ > dt ? flash_ms_ - dt : 0; invalidate(); }
        if (P.disp() == Disp::Playing || P.disp() == Disp::Loading) {
            if (now_ms_ / kEqStepMs != t0 / kEqStepMs) invalidate();
        }
        if (overflow_) {
            mq_ms_ += dt;
            if (now_ms_ / kMarqueeStepMs != t0 / kMarqueeStepMs) invalidate();
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        Player &P = player();
        const Disp d = P.disp();
        const Font &fs = *th.f_small;
        const int x0 = a.x + 6, w = a.w - 12;
        int y = a.y + 3;

        // title (marquee when it does not fit)
        {
            const char *t = P.title();
            int tw = Canvas::textWidth(*th.f_bold, t);
            overflow_ = tw > w;
            if (!overflow_) {
                c.text(*th.f_bold, x0, y, t, th.text);
                mq_ms_ = 0;
            } else {
                const int gap = 36, period = tw + gap;
                const uint32_t hold_ms = 1400;
                int off = 0;
                if (mq_ms_ > hold_ms) off = (int)((mq_ms_ - hold_ms) * 38 / 1000);
                if (off >= period) { mq_ms_ = 0; off = 0; }
                c.pushClip({(int16_t)x0, (int16_t)y, (int16_t)w, 22});
                c.text(*th.f_bold, x0 - off, y, t, th.text);
                if (off > 0) c.text(*th.f_bold, x0 - off + period, y, t, th.text);
                c.popClip();
            }
        }
        y += 22;
        // artist / album
        {
            char s[140];
            const char *ar = P.artist(), *al = P.album();
            if (ar[0] && al[0]) snprintf(s, sizeof s, "%s  \xC2\xB7  %s", ar, al);
            else if (ar[0]) snprintf(s, sizeof s, "%s", ar);
            else if (al[0]) snprintf(s, sizeof s, "%s", al);
            else snprintf(s, sizeof s, "Unknown artist");
            draw_marquee(c, fs, x0, y, w, s, ar[0] || al[0] ? th.accent2 : th.text_dim);  // long: scrolls, no "..."
        }
        y += 21;
        // progress bar
        {
            const uint32_t len = P.len_ms(), pos = P.pos_ms();
            const int bh = 7;
            c.fillRect(x0, y, w, bh, th.surface2);
            float f = len ? (float)pos / (float)len : 0;
            if (f > 1) f = 1;
            int fw = (int)(f * w + 0.5f);
            if (fw > 0) c.fillRect(x0, y, fw, bh, th.accent);
            if (len || d == Disp::Playing || d == Disp::Paused) {
                int hx = x0 + fw - 1;
                if (hx < x0) hx = x0;
                if (hx > x0 + w - 3) hx = x0 + w - 3;
                c.fillRect(hx, y - 2, 3, bh + 4, th.accent2);
            }
            char a1[16], a2[16];
            fmt_time(a1, sizeof a1, pos);
            if (len) fmt_time(a2, sizeof a2, len);
            else snprintf(a2, sizeof a2, "--:--");
            int ty = y + bh + 3;
            c.text(fs, x0, ty, a1, th.text);
            c.text(fs, x0 + w, ty, a2, th.text_dim, Align::Right);
            if (flash_ms_) {
                c.text(fs, x0 + w / 2, ty, flash_ < 0 ? "<< 10 s" : "10 s >>", th.accent2, Align::Center);
            } else if (P.queue_size() > 1) {
                char q[48];
                snprintf(q, sizeof q, "%d / %d", P.queue_pos() + 1, P.queue_size());
                c.text(fs, x0 + w / 2, ty, q, th.text_dim, Align::Center);
            }
        }
        y += bh_total();

        // status row: button glyph + state, spectrum, shuffle / repeat, volume
        {
            const bool err = d == Disp::Error || P.gave_up();
            const bool play = d == Disp::Playing || d == Disp::Loading;
            Color bcol = err ? th.danger : (d == Disp::Paused || d == Disp::Stopped || d == Disp::Finished) ? th.surface2 : th.accent;
            Color gcol = (bcol == th.surface2) ? th.text : th.on_accent;
            c.fillRect(x0, y, 22, 20, bcol);
            if (err) {
                c.line((float)x0 + 6, (float)y + 6, (float)x0 + 16, (float)y + 14, gcol, 2.2f);
                c.line((float)x0 + 16, (float)y + 6, (float)x0 + 6, (float)y + 14, gcol, 2.2f);
            } else if (play) draw_pause_glyph(c, (float)x0 + 11, (float)y + 10, 5.5f, gcol);
            else draw_play_glyph(c, (float)x0 + 11.5f, (float)y + 10, 5.5f, gcol);
            const char *lab = "";
            Color lc = th.text;
            switch (d) {
                case Disp::Loading: lab = "LOADING"; lc = th.text_dim; break;
                case Disp::Playing: lab = "PLAYING"; break;
                case Disp::Paused: lab = "PAUSED"; lc = th.text_dim; break;
                case Disp::Stopped: lab = "STOPPED"; lc = th.text_dim; break;
                case Disp::Finished: lab = "FINISHED"; lc = th.text_dim; break;
                case Disp::Error: lab = "Cannot play this file"; lc = th.danger; break;
                default: break;
            }
            if (P.gave_up()) { lab = "Too many errors"; lc = th.danger; }
            int lx = x0 + 28;
            if (err) {
                c.textClip(*th.f_small, lx, y + 2, 118, lab, lc);
            } else {
                int lw = c.textClip(*th.f_bold, lx, y - 1, 100, lab, lc);
                if (d == Disp::Playing || d == Disp::Loading || d == Disp::Paused)
                    draw_eq(c, lx + lw + 8, y + 3, 15, 14, now_ms_, d == Disp::Playing, th.accent2);
            }
            // right group
            const Color on = th.accent2, off = th.text_dim;
            int rx = x0 + w;
            char v[8];
            snprintf(v, sizeof v, "%d", P.volume());
            rx -= c.text(fs, rx, y + 3, v, th.text, Align::Right);
            // mini level
            rx -= 4;
            c.fillRect(rx - 24, y + 8, 24, 5, th.surface2);
            c.fillRect(rx - 24, y + 8, P.volume() * 24 / 100, 5, th.text);
            rx -= 24 + 14;
            draw_repeat_icon(c, (float)rx - 7, (float)y + 10, P.repeat() == Repeat::Off ? off : on, P.repeat() == Repeat::One);
            rx -= 20;
            draw_shuffle_icon(c, (float)rx - 8, (float)y + 10, P.shuffle() ? on : off);
        }

        // key hints
        {
            static const KeyHint h[] = {{"<>", "seek"}, {"^v", "vol"}, {"N P", "skip"}, {"S R", ""}};
            draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 4);
        }

        // volume overlay
        if (vol_ms_) {
            float k = vol_ms_ > 260 ? 1.0f : (float)vol_ms_ / 260.0f;
            int pw = 116, ph = 54, px = a.x + (a.w - pw) / 2, py = a.y + 26;
            c.fillRect(px - 2, py - 2, pw + 4, ph + 4, th.bg);
            c.fillRect(px, py, pw, ph, th.surface);
            c.rect(px, py, pw, ph, th.accent, 2);
            char s[8];
            snprintf(s, sizeof s, "%d", P.volume());
            c.text(*th.f_title, px + pw / 2, py + 4, s, th.text, Align::Center);
            c.fillRect(px + 10, py + 38, pw - 20, 8, th.surface2);
            c.fillRect(px + 10, py + 38, (pw - 20) * P.volume() / 100, 8, th.accent);
            c.text(fs, px + 8, py + 6, "VOL", th.text_dim);
            (void)k;
        }
    }

private:
    static int bh_total() { return 7 + 3 + 15 + 6; }

    uint32_t now_ms_ = 0, mq_ms_ = 0, vol_ms_ = 0, flash_ms_ = 0;
    int flash_ = 0;
    bool overflow_ = false;
};

}  // namespace

Screen *make_now_playing() { return new NowPlaying(); }

}  // namespace studio::mplayer
