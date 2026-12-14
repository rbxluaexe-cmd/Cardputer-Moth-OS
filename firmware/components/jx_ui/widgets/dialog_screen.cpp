// DialogScreen: modal box with a title, a message and 1-3 buttons.
#include <stdlib.h>
#include "widget_util.h"

namespace jx::ui {
using namespace wu;

DialogScreen::DialogScreen(const char *title, const char *message, const char *const *buttons, int n_buttons,
                           ResultFn cb, void *ctx, int default_button)
    : nbtn_(clampi(n_buttons, 1, 3)), sel_i_(0), cb_(cb), ctx_(ctx)
{
    copy(title_, sizeof title_, title);
    msg_ = strdup(message ? message : "");
    for (int i = 0; i < 3; i++) copy(btn_[i], sizeof btn_[i], (buttons && i < nbtn_) ? buttons[i] : "");
    sel_i_ = clampi(default_button, 0, nbtn_ - 1);
    open_.snap(0);
    sel_.snap((float)sel_i_);
}

DialogScreen::~DialogScreen() { free(msg_); }

void DialogScreen::enter()
{
    const Theme &th = theme();
    open_.snap(0);
    open_.start(1, (uint16_t)(th.anim_ms * 0.9f), th.ease_pop);
    invalidate();
}

void DialogScreen::finish(int choice)
{
    ResultFn cb = cb_;
    void *ctx = ctx_;
    pop();  // deletes this
    if (cb) cb(ctx, choice);
}

bool DialogScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    if (max_scroll_ > 0 && (nv == Nav::Up || nv == Nav::Down)) {  // a long message: Up/Down scroll it
        int s = clampi(scroll_ + (nv == Nav::Down ? 1 : -1), 0, max_scroll_);
        if (s != scroll_) { scroll_ = s; invalidate(); }
        return true;
    }
    switch (nv) {
        case Nav::Left:
        case Nav::Up:
            if (sel_i_ > 0) { sel_i_--; sel_.start((float)sel_i_, 130, theme().ease_pop); invalidate(); }
            return true;
        case Nav::Right:
        case Nav::Down:
        case Nav::Tab:
            if (sel_i_ < nbtn_ - 1) { sel_i_++; sel_.start((float)sel_i_, 130, theme().ease_pop); invalidate(); }
            return true;
        case Nav::Ok: finish(sel_i_); return true;
        case Nav::Back: finish(-1); return true;
        default: break;
    }
    return true;  // modal: swallow everything else
}

void DialogScreen::update(uint32_t dt)
{
    bool m = open_.step(dt);
    m |= sel_.step(dt);
    if (m || !open_.done() || !sel_.done()) invalidate();
}

// number of lines `text` needs when word-wrapped to `w` px
static int wrap_lines(const Font &f, const char *text, int w)
{
    int lines = 1, x = 0;
    const char *p = text;
    int space = Canvas::textWidth(f, " ");
    while (*p) {
        while (*p == ' ') p++;
        const char *q = p;
        while (*q && *q != ' ' && *q != '\n') q++;
        int ww = Canvas::textWidthN(f, p, (size_t)(q - p));
        if (x > 0 && x + space + ww > w) { lines++; x = 0; }
        x += (x > 0 ? space : 0) + ww;
        if (*q == '\n') { lines++; x = 0; q++; }
        p = q;
    }
    return lines;
}

void DialogScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const Font &ft = *th.f_bold, &fm = bd ? *th.f_small : *th.f_body, &fb = *th.f_body;
    const int pad = 12, vpad = 8, BH = 20;
    int bw = 208;
    int fixed = vpad + ft.line_height + 3 + 8 + BH + vpad;
    int max_lines = (a.h - 6 - fixed) / fm.line_height;
    if (max_lines < 1) max_lines = 1;
    int total = wrap_lines(fm, msg_, bw - 2 * pad);
    if (total > max_lines) {  // wider box, then scroll what still does not fit
        bw = a.w - 12;
        total = wrap_lines(fm, msg_, bw - 2 * pad);
    }
    int lines = total > max_lines ? max_lines : total;
    max_scroll_ = total - lines;
    if (scroll_ > max_scroll_) scroll_ = max_scroll_;
    int bh = fixed + lines * fm.line_height;
    float k = open_.value;
    float sc = 0.78f + 0.22f * k;
    int w = iround(bw * sc), h = iround(bh * sc);
    int cxm = a.x + a.w / 2, cym = a.y + a.h / 2;
    int x = cxm - w / 2, y = cym - h / 2;
    int fx = cxm - bw / 2, fy = cym - bh / 2;  // full-size frame (content layout)
    uint8_t al = u8(255 * clampf(k * 1.8f - 0.2f, 0, 1));

    // frame
    if (bd) {
        chamfer(c, (float)x + 2, (float)y + 3, (float)w, (float)h, 8, th.bg, 160);
        chamfer(c, (float)x, (float)y, (float)w, (float)h, 8, th.surface);
        chamfer_outline(c, (float)x + 0.5f, (float)y + 0.5f, (float)w - 1, (float)h - 1, 8, th.line, 1.0f);
        c.fillRect(x + 6, y, w - 22, 3, th.accent);
    } else {
        c.fillRoundRect(x, y + 2, w, h, th.radius, th.line, 140);
        c.fillRoundRect(x, y, w, h, th.radius, th.surface);
        c.roundRect(x, y, w, h, th.radius, th.line, 1);
    }

    c.pushClip({(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h});
    int ty = fy + vpad + (bd ? 3 : 0);
    // title
    if (bd) {
        char up[36];
        upper(up, sizeof up, title_);
        c.fillRect(fx + pad, ty + 4, 3, ft.line_height - 9, th.accent2);
        c.text(ft, fx + pad + 8, ty, up, th.text, Align::Left, al);
    } else {
        c.text(ft, fx + pad, ty, title_, th.text, Align::Left, al);
    }
    ty += ft.line_height + 3;
    // message
    {
        Color mc = mixf(th.surface, th.text_dim, k);
        if (!bd) mc = mixf(th.surface, mixf(th.text, th.text_dim, 0.25f), k);
        int mw = bw - 2 * pad - (max_scroll_ ? 6 : 0);
        Rect view{(int16_t)(fx + pad), (int16_t)ty, (int16_t)mw, (int16_t)(lines * fm.line_height)};
        if (!max_scroll_) {
            c.textBox(fm, view, msg_, mc);
        } else {
            c.pushClip(view);
            c.textBox(fm, Rect{view.x, (int16_t)(ty - scroll_ * fm.line_height), view.w, (int16_t)((max_scroll_ + lines) * fm.line_height)}, msg_, mc);
            c.popClip();
            // scroll bar
            int trk = lines * fm.line_height, th_h = trk * lines / (lines + max_scroll_);
            if (th_h < 6) th_h = 6;
            int ty2 = ty + (trk - th_h) * scroll_ / max_scroll_;
            c.fillRoundRect(fx + bw - pad - 2, ty, 2, trk, 1, th.line);
            c.fillRoundRect(fx + bw - pad - 3, ty2, 4, th_h, 2, th.accent);
        }
    }
    // buttons
    int by = fy + bh - vpad - BH;
    int gap = 8;
    int bwid = (bw - 2 * pad - gap * (nbtn_ - 1)) / nbtn_;
    float sx = sel_.value;
    for (int i = 0; i < nbtn_; i++) {
        int bx = fx + pad + i * (bwid + gap);
        float selv = 1.0f - clampf(fabsf(sx - i), 0, 1);
        if (bd) {
            chamfer(c, (float)bx, (float)by, (float)bwid, (float)BH, 5, mixf(th.surface2, th.accent, selv));
            if (selv < 0.6f) chamfer_outline(c, bx + 0.5f, by + 0.5f, bwid - 1.0f, BH - 1.0f, 5, th.line, 1.0f);
        } else {
            if (selv > 0.02f) c.fillRoundRect(bx, by, bwid, BH, BH / 2, th.accent, u8(255 * selv));
            if (selv < 0.98f) c.roundRect(bx, by, bwid, BH, BH / 2, mixf(th.line, th.accent, selv), 1);
        }
        Color tc = mixf(th.text, th.on_accent, selv);
        char buf[18];
        if (bd) upper(buf, sizeof buf, btn_[i]);
        else copy(buf, sizeof buf, btn_[i]);
        c.textClip(fb, bx + 6, by + (BH - fb.line_height) / 2, bwid - 12, buf, tc, Align::Center);
    }
    c.popClip();
}

}  // namespace jx::ui
