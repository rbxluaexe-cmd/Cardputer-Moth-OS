// STUDIO Lab: Grove pins G1 / G2 (3.3 V only). grove_release() on leave.
#include <string.h>
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

using jx::lab::PinMode;
constexpr PinMode kModes[] = {PinMode::Off, PinMode::Input, PinMode::InputPullUp, PinMode::InputPullDown,
                              PinMode::Output, PinMode::Analog, PinMode::Pwm};
const char *const kModeName[] = {"Off", "Input", "Input pull-up", "Input pull-down", "Output", "Analog", "PWM"};
constexpr uint32_t kHz[] = {50, 1000, 10000};

class GroveScreen : public Exp {
public:
    GroveScreen() : Exp("Grove pins") {}
    ~GroveScreen() override { jx::lab::grove_release(); }

    bool animating() const override { return false; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const Nav n = nav_rep(e);
        const int p = foc_ + 1;
        switch (n) {
            case Nav::Back: pop(); return true;
            case Nav::Tab: case Nav::Left: case Nav::Right: foc_ = 1 - foc_; invalidate(); return true;
            case Nav::Ok:
                if (m_[foc_] == 4) {
                    out_[foc_] = !out_[foc_];
                    jx::lab::grove_write(p, out_[foc_]);
                } else if (m_[foc_] == 6) {
                    duty_[foc_] = duty_[foc_] ? 0 : 500;
                    jx::lab::grove_write(p, duty_[foc_]);
                }
                invalidate();
                return true;
            case Nav::Up: case Nav::Down:
                if (m_[foc_] == 6) {
                    int d = duty_[foc_] + (n == Nav::Up ? 50 : -50);
                    duty_[foc_] = d < 0 ? 0 : d > 1000 ? 1000 : d;
                    jx::lab::grove_write(p, duty_[foc_]);
                    invalidate();
                }
                return true;
            default: break;
        }
        if (!(e.flags & KF_DOWN) || (e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN))) return (e.flags & KF_REPEAT) != 0;
        if (e.ch == 'm' || e.ch == 'M') { apply((m_[foc_] + 1) % 7); return true; }
        if (e.ch == 'f' || e.ch == 'F') {
            if (m_[foc_] == 6) { hz_[foc_] = (hz_[foc_] + 1) % 3; apply(6, true); }
            return true;
        }
        return false;
    }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        if ((t_ += (int)dt) < 60) return;
        t_ = 0;
        for (int i = 0; i < 2; i++) {
            int v = (m_[i] >= 1 && m_[i] <= 5) ? jx::lab::grove_read(i + 1) : -1;
            if (v != val_[i]) { val_[i] = v; invalidate(); }
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        for (int i = 0; i < 2; i++) {
            const int y = a.y + 2 + i * 42;
            const bool f = i == foc_;
            c.fillRect(a.x + 4, y, a.w - 8, 39, th.surface);
            c.fillRect(a.x + 4, y, 4, 39, f ? th.accent : th.surface2);
            char b[40];
            snprintf(b, sizeof b, "G%d", i + 1);
            c.text(*th.f_bold, a.x + 14, y + 1, b, f ? th.accent : th.text);
            c.text(*th.f_small, a.x + 40, y + 4, kModeName[m_[i]], th.text_dim);
            const int m = m_[i];
            const Rect bar = {(int16_t)(a.x + 14), (int16_t)(y + 25), (int16_t)(a.w - 28), 8};
            if (m >= 1 && m <= 4) {
                const bool hi = val_[i] > 0;
                c.text(*th.f_bold, a.x + a.w - 12, y + 1, hi ? "HIGH" : "LOW", hi ? th.ok : th.text_dim, Align::Right);
                c.fillRoundRect(bar.x, bar.y, bar.w, bar.h, 3, th.surface2);
                if (hi) c.fillRoundRect(bar.x, bar.y, bar.w, bar.h, 3, th.ok);
            } else if (m == 5) {
                snprintf(b, sizeof b, "%d mV", val_[i] < 0 ? 0 : val_[i]);
                c.text(*th.f_bold, a.x + a.w - 12, y + 1, b, th.text, Align::Right);
                draw_progress_bar(c, bar, (float)(val_[i] < 0 ? 0 : val_[i]) / 3100.0f);
            } else if (m == 6) {
                snprintf(b, sizeof b, "%d %%  %s", duty_[i] / 10, kHz[hz_[i]] >= 1000 ? (kHz[hz_[i]] == 1000 ? "1 kHz" : "10 kHz") : "50 Hz");
                c.text(*th.f_bold, a.x + a.w - 12, y + 1, b, th.text, Align::Right);
                draw_progress_bar(c, bar, (float)duty_[i] / 1000.0f);
            } else {
                c.text(*th.f_small, a.x + 14, y + 22, "Off (floating). Press m to pick a mode", th.text_dim);
            }
        }
        c.text(*th.f_small, a.x + a.w / 2, a.y + 88, "3.3 V only. Never connect 5 V.", theme().warn, Align::Center);
        static const KeyHint h1[] = {{"m", "mode"}, {"TAB", "pin"}, {"ENTER", "toggle"}};
        static const KeyHint h0[] = {{"m", "mode"}, {"TAB", "pin"}, {"ESC", "back"}};
        static const KeyHint h2[] = {{"m", "mode"}, {"TAB", "pin"}, {"^v", "duty"}, {"f", "freq"}};
        foot(c, a, m_[foc_] == 6 ? h2 : m_[foc_] == 4 ? h1 : h0, m_[foc_] == 6 ? 4 : 3);
    }

private:
    void apply(int mi, bool keep_duty = false)
    {
        const int p = foc_ + 1;
        esp_err_t e = jx::lab::grove_mode(p, kModes[mi], kHz[hz_[foc_]]);
        if (e != ESP_OK) {
            toast("That pin mode did not start");
            jx::lab::grove_mode(p, PinMode::Off);
            m_[foc_] = 0;
        } else {
            m_[foc_] = mi;
            out_[foc_] = false;
            if (mi == 6) {
                if (!keep_duty) duty_[foc_] = 0;  // a new PWM output starts at 0 %
                jx::lab::grove_write(p, duty_[foc_]);
            }
            else if (mi == 4) jx::lab::grove_write(p, 0);
        }
        val_[foc_] = -2;
        invalidate();
    }

    int foc_ = 0, t_ = 0;
    int m_[2] = {0, 0}, val_[2] = {-2, -2}, duty_[2] = {0, 0}, hz_[2] = {1, 1};
    bool out_[2] = {false, false};
};

}  // namespace

Screen *make_grove() { return new GroveScreen(); }

}  // namespace studio::lab
