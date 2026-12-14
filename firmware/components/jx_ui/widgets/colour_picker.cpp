// ColourPickerScreen: a big swatch, three rounded R/G/B sliders with their values, and a row of preset chips.
// Every change is shown at once (the swatch here, and the caller's preview: the status LED).
#include <stdio.h>
#include "widget_util.h"

namespace jx::ui {
using namespace wu;

namespace {
constexpr int kMaxPresets = 12;
constexpr int kChipW = 18, kChipH = 14, kChipGap = 4;
int chan(uint32_t rgb, int ch) { return (int)((rgb >> (16 - 8 * ch)) & 0xFF); }
uint32_t with_chan(uint32_t rgb, int ch, int v)
{
    int sh = 16 - 8 * ch;
    return (rgb & ~(0xFFu << sh)) | ((uint32_t)clampi(v, 0, 255) << sh);
}
// Perceived brightness 0..255 (to pick a readable edge for very dark colours).
int luma(uint32_t rgb) { return (chan(rgb, 0) * 3 + chan(rgb, 1) * 6 + chan(rgb, 2)) / 10; }
}  // namespace

ColourPickerScreen::ColourPickerScreen(const char *title, uint32_t rgb, const Preset *presets, int n_presets,
                                       PreviewFn preview, DoneFn done, CancelFn cancel, void *ctx)
    : rgb_(rgb & 0xFFFFFF), orig_(rgb & 0xFFFFFF), pre_(presets), npre_(clampi(n_presets, 0, kMaxPresets)),
      preview_(preview), done_(done), cancel_(cancel), ctx_(ctx)
{
    copy(title_, sizeof title_, title);
    for (int ch = 0; ch < 3; ch++) knob_[ch].snap((float)chan(rgb_, ch));
    int p = preset_of(rgb_);
    chip_ = p < 0 ? 0 : p;
    // A preset colour starts on the chips; a custom one (from moth.conf, say) on the sliders.
    focus_ = (p >= 0 || npre_ == 0) && npre_ > 0 ? 3 : 0;
    focus_t_.snap((float)focus_);
    chip_t_.snap((float)chip_);
}

void ColourPickerScreen::enter()
{
    // Here, not in the constructor: the screen below may switch its own preview off when it is covered.
    if (preview_) preview_(ctx_, rgb_);
}

ColourPickerScreen::~ColourPickerScreen()
{
    if (!finished_) {  // went away without ENTER or ESC (G0 home): same as cancel
        if (preview_) preview_(ctx_, orig_);
        if (cancel_) cancel_(ctx_);
    }
}

int ColourPickerScreen::preset_of(uint32_t rgb) const
{
    for (int i = 0; i < npre_; i++)
        if ((pre_[i].rgb & 0xFFFFFF) == rgb) return i;
    return -1;
}

void ColourPickerScreen::set(uint32_t rgb, bool animate)
{
    rgb &= 0xFFFFFF;
    if (rgb == rgb_) return;
    rgb_ = rgb;
    for (int ch = 0; ch < 3; ch++) {
        if (animate) knob_[ch].start((float)chan(rgb_, ch), 120, Ease::OutCubic);
        else knob_[ch].snap((float)chan(rgb_, ch));
    }
    anim_ = true;
    invalidate();
    if (preview_) preview_(ctx_, rgb_);
}

void ColourPickerScreen::set_channel(int ch, int v) { set(with_chan(rgb_, ch, v), false); }

void ColourPickerScreen::move_focus(int to)
{
    int n = npre_ > 0 ? 4 : 3;
    to = ((to % n) + n) % n;
    if (to == focus_) return;
    focus_ = to;
    ntyped_ = 0;
    if (focus_ == 3) {  // landing on the chips: start on the preset that matches, if any
        int p = preset_of(rgb_);
        if (p >= 0) { chip_ = p; chip_t_.snap((float)chip_); }
    }
    focus_t_.start((float)focus_, 140, Ease::OutCubic);
    anim_ = true;
    invalidate();
}

void ColourPickerScreen::finish(bool ok)
{
    finished_ = true;
    uint32_t v = rgb_, o = orig_;
    PreviewFn pv = preview_;
    DoneFn d = done_;
    CancelFn cb = cancel_;
    void *ctx = ctx_;
    pop();
    if (ok) {
        if (d) d(ctx, v);
    } else {
        if (pv) pv(ctx, o);
        if (cb) cb(ctx);
    }
}

bool ColourPickerScreen::key(const KeyEvent &e)
{
    bool down = e.flags & KF_DOWN;
    if (down && !(e.flags & KF_REPEAT)) rep_ = 0;
    // Digits type a channel value (on the sliders); Backspace takes the last typed digit back.
    if (down && focus_ < 3 && e.ch >= '0' && e.ch <= '9' && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) {
        int d = e.ch - '0';
        int v = ntyped_ ? typed_ * 10 + d : d;
        if (v > 255) { v = d; ntyped_ = 0; }  // "26" then "7": start again with 7
        typed_ = v;
        ntyped_++;
        set_channel(focus_, v);
        if (ntyped_ >= 3 || v * 10 > 255) ntyped_ = 0;  // nothing more can follow: the next digit starts anew
        else invalidate();
        return true;
    }
    if (down && ntyped_ && e.key == K_BACKSPACE) {
        typed_ /= 10;
        ntyped_--;
        set_channel(focus_, typed_);
        invalidate();
        return true;
    }
    Nav n = nav_rep(e, false);
    switch (n) {
        case Nav::Up: move_focus(focus_ - 1); return true;
        case Nav::Down:
        case Nav::Tab: move_focus(focus_ + 1); return true;
        case Nav::Left:
        case Nav::Right: {
            int dir = n == Nav::Right ? 1 : -1;
            ntyped_ = 0;
            if (focus_ == 3) {
                if (e.flags & KF_REPEAT) return true;  // one preset per press: holding would race past them
                chip_ = (chip_ + dir + npre_) % npre_;
                chip_t_.start((float)chip_, 120, Ease::OutCubic);
                set(pre_[chip_].rgb);
            } else {
                if (e.flags & KF_REPEAT) rep_++;
                int step = rep_ < 10 ? 1 : rep_ < 25 ? 4 : 12;  // hold: faster the longer it is held
                set_channel(focus_, chan(rgb_, focus_) + dir * step);
            }
            return true;
        }
        case Nav::Ok: finish(true); return true;
        case Nav::Back: finish(false); return true;
        default: return down;  // swallow other keys: nothing behind this screen should react
    }
}

void ColourPickerScreen::update(uint32_t dt)
{
    bool m = focus_t_.step(dt);
    m |= chip_t_.step(dt);
    for (auto &k : knob_) m |= k.step(dt);
    if (m || anim_) invalidate();
    anim_ = m;
}

void ColourPickerScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const Font &fs = *th.f_small;
    const Color col = hex(rgb_);
    const int dark = luma(rgb_) < 48;

    // ---- swatch: the colour, big ----
    const int sx = a.x + 8, sy = a.y + 5, sw = 64, sh = 68, sr = th.radius + 2;
    c.fillRoundRect(sx, sy + 2, sw, sh, sr, mixf(th.bg, 0, 0.5f));  // soft drop shadow
    c.fillRoundRect(sx, sy, sw, sh, sr, col);
    c.roundRect(sx, sy, sw, sh, sr, dark ? th.text_dim : mixf(col, th.bg, 0.35f), 1);
    if (rgb_ == 0) c.line(sx + 12.0f, sy + sh - 12.0f, sx + sw - 12.0f, sy + 12.0f, th.text_dim, 1.5f);  // "off"
    int p = preset_of(rgb_);
    char hexs[8];
    static const char kHex[] = "0123456789ABCDEF";
    hexs[0] = '#';
    for (int i = 0; i < 6; i++) hexs[1 + i] = kHex[(rgb_ >> (20 - 4 * i)) & 0xF];
    hexs[7] = 0;

    // ---- sliders ----
    static const char *const kName[3] = {"R", "G", "B"};
    static const uint32_t kTint[3] = {0xFF5A5A, 0x4CD964, 0x5A9BFF};
    const int x0 = a.x + 82, xr = a.x + a.w - 6;
    const int rowh = 20, row0 = a.y + 2;
    const int vx = xr - 4;                            // value text, right aligned
    const int tx0 = x0 + 22, tx1 = xr - 38;           // track (round caps reach 4 px past each end)
    // focus highlight: a raised row with an accent edge (glides between rows; hidden while on the chips)
    float fy = focus_t_.value;
    if (fy < 2.999f || focus_ < 3) {
        float k = clampf(3.0f - fy, 0, 1);
        int hy = row0 + iround(clampf(fy, 0, 2) * rowh);
        uint8_t al = u8(255 * k);
        c.fillRoundRect(x0 - 6, hy, xr - x0 + 6, rowh - 1, th.radius + 1, th.surface, al);
        if (k > 0.5f) c.roundRect(x0 - 6, hy, xr - x0 + 6, rowh - 1, th.radius + 1, mixf(th.accent, th.surface, 0.35f), 1);
        c.fillRoundRect(x0 - 6, hy + 3, 3, rowh - 7, 1, th.accent, al);
    }
    for (int ch = 0; ch < 3; ch++) {
        const bool on = focus_ == ch;
        const int cy = row0 + ch * rowh + rowh / 2;
        const Color tint = hex(kTint[ch]);
        c.text(fs, x0 + 1, cy - fs.line_height / 2, kName[ch], on ? tint : mixf(tint, th.text_dim, 0.45f));
        // the track: a rounded bar from black to this channel at full strength
        const int trh = 8, ty = cy - trh / 2;
        const float tcy = ty + (trh - 1) * 0.5f, tr = trh * 0.5f;
        Color lo = hex(0), hi = hex(with_chan(0, ch, 255));
        c.fillCircle((float)tx0, tcy, tr, lo);
        c.fillCircle((float)tx1, tcy, tr, hi);
        c.gradientH(tx0, ty, tx1 - tx0, trh, lo, hi);
        c.roundRect(tx0 - trh / 2, ty, tx1 - tx0 + trh, trh, trh / 2, on ? th.text_dim : th.line, 1);
        // the knob: a round handle at the value, filled with the channel's own colour
        float kx = tx0 + (tx1 - tx0) * knob_[ch].value / 255.0f;
        float kr = on ? 6.5f : 5.5f;
        c.fillCircle(kx, tcy + 1.5f, kr + 0.5f, 0, 110);  // shadow
        c.fillCircle(kx, tcy, kr, on ? th.accent : th.text);
        c.fillCircle(kx, tcy, kr - 2.0f, hex(with_chan(0, ch, chan(rgb_, ch))));
        // value, right aligned beside the track
        char v[4];
        int n = chan(rgb_, ch);
        snprintf(v, sizeof v, "%d", n);
        Color vc = on ? th.text : th.text_dim;
        if (on && ntyped_) {  // typing: the digits in the accent colour over an underline
            int w = Canvas::textWidth(fs, v);
            c.hline(vx - w, cy + fs.line_height / 2, w, th.accent);
            vc = th.accent;
        }
        c.text(fs, vx, cy - fs.line_height / 2, v, vc, Align::Right);
    }

    // name (or "Custom") and hex code under the sliders
    {
        const int ny = row0 + 3 * rowh + 1;
        c.text(fs, x0 + 1, ny, p >= 0 ? pre_[p].name : "Custom", th.text);
        c.text(*th.f_mono, vx, ny + (fs.line_height - th.f_mono->line_height) / 2, hexs, th.text_dim, Align::Right);
    }

    // ---- preset chips: one row across the screen ----
    if (npre_ > 0) {
        const int total = npre_ * (kChipW + kChipGap) - kChipGap;
        const int cx = a.x + (a.w - total) / 2;
        const int cyy = sy + sh + 6;
        const bool on = focus_ == 3;
        if (on) {  // cursor: a ring that glides between chips
            int hx = cx + iround(chip_t_.value * (kChipW + kChipGap));
            c.roundRect(hx - 3, cyy - 3, kChipW + 6, kChipH + 6, 5, th.accent, 2);
        }
        for (int i = 0; i < npre_; i++) {
            int x = cx + i * (kChipW + kChipGap);
            uint32_t pc = pre_[i].rgb & 0xFFFFFF;
            c.fillRoundRect(x, cyy, kChipW, kChipH, 3, hex(pc));
            if (luma(pc) < 48) {
                c.roundRect(x, cyy, kChipW, kChipH, 3, th.line, 1);
                if (pc == 0) c.line(x + 4.0f, cyy + kChipH - 4.0f, x + kChipW - 4.0f, cyy + 4.0f, th.text_dim, 1.2f);
            }
            if (pc == rgb_ && !(on && i == chip_)) c.hline(x + 4, cyy + kChipH + 3, kChipW - 8, th.text);  // chosen
        }
    }

    // ---- hints ----
    KeyHint h[3] = {{"ENTER", "save"}, {"ESC", "cancel"}, {"<>", "colour"}};
    if (focus_ < 3) h[2] = {"0-9", "type"};
    draw_key_hints(c, a, a.y + a.h - 17, h, 3);
    (void)bd;
}

}  // namespace jx::ui
