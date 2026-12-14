// STUDIO Lab: base screen, drawing helpers and the Lab home list.
#include <string.h>
#include "jx_core.h"
#include "lab_app.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

static uint32_t s_once;

Exp::Exp(const char *title)
{
    snprintf(title_, sizeof title_, "%s", title);
    power::hold("lab");
}
Exp::~Exp() { power::release("lab"); }

void Exp::set_title(const char *t)
{
    if (strcmp(t, title_)) { snprintf(title_, sizeof title_, "%s", t); invalidate(); }
}

void Exp::once(int id, const char *msg)
{
    if (s_once & (1u << id)) return;
    s_once |= 1u << id;
    note_ = msg;
    note_ms_ = 3800;
    invalidate();
}

void Exp::update(uint32_t dt)
{
    if (!note_ms_) return;
    note_ms_ = dt >= note_ms_ ? 0 : note_ms_ - dt;
    if (!note_ms_) invalidate();
}

void Exp::foot(Canvas &c, Rect a, const KeyHint *h, int n)
{
    if (!note_ms_) { hints(c, a, h, n); return; }
    const Theme &th = theme();
    c.fillRect(a.x, a.y + kFootY - 1, a.w, 16, th.surface2);
    draw_marquee(c, *th.f_small, a.x + 6, a.y + kFootY, a.w - 12, note_, th.accent2, Align::Center);
}

void hints(Canvas &c, Rect a, const KeyHint *h, int n) { draw_key_hints(c, a, a.y + kFootY, h, n); }

void card(Canvas &c, Rect a, IconId ic, const char *head, const char *sub, Color headcol)
{
    const Theme &th = theme();
    // The card grows down to the key hints so the whole explanation shows (two lines used to cut a third off).
    const Font &fs = *th.f_small;
    const int cw = 216, cx = a.x + (a.w - cw) / 2, cy = a.y + 8;
    const int need = 44 + Canvas::textBoxMeasure(fs, cw - 20, sub) * fs.line_height + 4;
    const int ch = need < 84 ? 84 : need > kFootY - 10 ? kFootY - 10 : need;
    c.fillRect(cx, cy, cw, ch, th.surface);
    c.fillRect(cx, cy, 4, ch, th.accent);
    icon(c, ic, (float)(cx + 26), (float)(cy + 24), 28, th.accent2, 0, th.surface);
    draw_marquee(c, *th.f_small, cx + 48, cy + 16, cw - 56, head, headcol);
    c.textBox(fs, Rect{(int16_t)(cx + 12), (int16_t)(cy + 44), (int16_t)(cw - 20), (int16_t)(ch - 46)}, sub, th.text_dim);
}

void sig_bars(Canvas &c, int x, int yb, int rssi, Color on, Color off)
{
    int lv = rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : rssi > -90 ? 1 : 0;
    for (int i = 0; i < 4; i++) c.fillRect(x + i * 4, yb - 2 - i * 2, 3, 3 + i * 2, i < lv ? on : off);
}

void lock_icon(Canvas &c, int x, int y, Color col)
{
    c.roundRect(x + 1, y, 5, 6, 2, col, 1);
    c.fillRect(x, y + 4, 7, 5, col);
}

void scroll_to(int sel, int pitch, int view_h, int total_h, int *scr)
{
    int y = sel * pitch;
    if (y < *scr) *scr = y;
    if (y + pitch + 4 > *scr + view_h) *scr = y + pitch + 4 - view_h;
    int maxs = total_h - view_h;
    if (*scr > maxs) *scr = maxs;
    if (*scr < 0) *scr = 0;
}

void scrollbar(Canvas &c, Rect a, int view_h, int total_h, int scr)
{
    if (total_h <= view_h) return;
    const Theme &th = theme();
    int bh = view_h * view_h / total_h;
    if (bh < 8) bh = 8;
    int maxs = total_h - view_h;
    c.fillRect(a.x + a.w - 3, a.y, 2, view_h, th.surface2);
    c.fillRect(a.x + a.w - 3, a.y + (view_h - bh) * scr / maxs, 2, bh, th.accent2);
}

}  // namespace studio::lab

namespace studio {
using namespace jx;
using namespace jx::ui;

namespace {

struct Entry { const char *name, *sub; IconId icon; Screen *(*make)(); };
const Entry kEntries[] = {
    {"Wi-Fi", "Networks and channels", IconId::Wifi, lab::make_wifi},
    {"Bluetooth", "LE devices nearby", IconId::Bluetooth, lab::make_ble},
    {"IR remote", "Send TV codes", IconId::Infrared, lab::make_ir},
    {"Motion", "Tilt, accel, gyro", IconId::Sensor, lab::make_motion},
// Sound meter: hidden on the device until the microphone gives a real signal (2026-12-13: the ES8311 ADC reads
// only +-1 LSB dither at every PGA gain; see docs/dev/PROGRESS.md). The simulator keeps it so its scripts stay alive.
#if !defined(ESP_PLATFORM) || JANUS_LAB_SOUND
    {"Sound", "Level and spectrum", IconId::Music, lab::make_sound},
#endif
    {"Grove pins", "G1 G2, 3.3 V only", IconId::Gpio, lab::make_grove},
    {"I2C scan", "Find chips on Grove", IconId::Microbit, lab::make_i2c},
};
constexpr int kN = sizeof kEntries / sizeof kEntries[0];
constexpr int kPitch = 24, kRowH = 22;

class Home : public Screen {
public:
    const char *title() const override { return "Lab"; }
    bool animating() const override { return false; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        switch (nav_rep(e)) {
            case Nav::Up: move(-1); return true;
            case Nav::Down: move(1); return true;
            case Nav::Ok: push(kEntries[sel_].make()); return true;
            case Nav::Back: pop(); return true;
            default: return (e.flags & KF_DOWN) ? false : (e.flags & KF_REPEAT) != 0;
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const int vh = lab::kFootY - 2;
        c.pushClip({a.x, a.y, a.w, (int16_t)vh});
        for (int i = 0; i < kN; i++) {
            const int y = a.y + 2 + i * kPitch - scr_;
            const bool s = i == sel_;
            const Color fill = s ? th.accent : th.surface;
            c.fillRoundRect(a.x + 4, y, a.w - 12, kRowH, th.radius, fill);
            icon(c, kEntries[i].icon, (float)(a.x + 18), (float)(y + kRowH / 2), 16, s ? th.on_accent : th.accent2, 0, fill);
            const int nw = c.text(*th.f_bold, a.x + 34, y + 1, kEntries[i].name, s ? th.on_accent : th.text);
            if (s) draw_marquee(c, *th.f_small, a.x + 34 + nw + 8, y + 4, a.w - 12 - 34 - nw - 12, kEntries[i].sub, th.on_accent);
            else c.textClip(*th.f_small, a.x + 34 + nw + 8, y + 4, a.w - 12 - 34 - nw - 12, kEntries[i].sub, th.text_dim);
        }
        c.popClip();
        lab::scrollbar(c, a, vh, kN * kPitch + 4, scr_);
        static const KeyHint h[] = {{"ENTER", "open"}, {"ESC", "back"}};
        lab::hints(c, a, h, 2);
    }

private:
    void move(int d)
    {
        int t = sel_ + d;
        if (t < 0 || t >= kN) return;
        sel_ = t;
        lab::scroll_to(sel_, kPitch, lab::kFootY - 2, kN * kPitch + 4, &scr_);
        invalidate();
    }
    int sel_ = 0, scr_ = 0;
};

}  // namespace

jx::ui::Screen *make_lab() { return new Home(); }

}  // namespace studio
