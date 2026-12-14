// DialogScreen: modal box with a title, a message and 1-3 buttons.
// No text is ever lost: the message wraps, and scrolls (Up/Down) when it does not fit.
#include <new>
#include "widget_util.h"

namespace jx::ui {
using namespace wu;

namespace {
constexpr int kPad = 12, kVpad = 8, kBtnH = 20, kGapMsgBtn = 8;
constexpr int kBoxW = 208, kBoxWideW = 228;  // the wide box is used only when the message needs it
constexpr int kBarW = 7;                      // room for the scroll bar right of the text when it scrolls
}  // namespace

DialogScreen::DialogScreen(const char *title, const char *message, const char *const *buttons, int n_buttons,
                           ResultFn cb, void *ctx, int default_button)
    : nbtn_(clampi(n_buttons, 1, 3)), sel_i_(0), cb_(cb), ctx_(ctx)
{
    copy(title_, sizeof title_, title);
    size_t n = message ? strlen(message) : 0;
    msg_ = new (std::nothrow) char[n + 1];
    if (msg_) copy(msg_, n + 1, message);
    for (int i = 0; i < 3; i++) copy(btn_[i], sizeof btn_[i], (buttons && i < nbtn_) ? buttons[i] : "");
    sel_i_ = clampi(default_button, 0, nbtn_ - 1);
    open_.snap(0);
    sel_.snap((float)sel_i_);
    scroll_.snap(0);
}

DialogScreen::~DialogScreen() { delete[] msg_; }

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

void DialogScreen::scroll_to(int line)
{
    line = clampi(line, 0, max_top_);
    if (line == top_line_) return;
    top_line_ = line;
    scroll_.start((float)(line * line_h_), 140, theme().ease);
    invalidate();
}

bool DialogScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    const bool scrolls = max_top_ > 0;
    switch (nv) {
        case Nav::Up:
            if (scrolls) { scroll_to(top_line_ - 1); return true; }
            [[fallthrough]];
        case Nav::Left:
            if (sel_i_ > 0) { sel_i_--; sel_.start((float)sel_i_, 130, theme().ease_pop); invalidate(); }
            return true;
        case Nav::Down:
            if (scrolls) { scroll_to(top_line_ + 1); return true; }
            [[fallthrough]];
        case Nav::Right:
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
    m |= scroll_.step(dt);
    if (m || !open_.done() || !sel_.done() || !scroll_.done()) invalidate();
}

// Pick the font and box that show the whole message, in this order: the theme's message font in the normal box,
// the small font (SCHOOL's message font is bigger), the small font in the wide box; if even that is too tall, the
// wide box scrolls.
DialogScreen::Layout DialogScreen::layout(Rect a) const
{
    const Theme &th = theme();
    const Font &ft = *th.f_bold;
    const int fixed = kVpad + ft.line_height + 3 + kGapMsgBtn + kBtnH + kVpad;
    const int avail = a.h - 6 - fixed;
    const char *msg = msg_ ? msg_ : "";
    const Font *fonts[3] = {bold(th) ? th.f_small : th.f_body, th.f_small, th.f_small};
    const int widths[3] = {kBoxW, kBoxW, kBoxWideW};
    Layout l{};
    for (int i = 0; i < 3; i++) {
        if (i == 1 && fonts[1] == fonts[0]) continue;
        l.font = fonts[i];
        l.box_w = widths[i];
        l.text_w = widths[i] - 2 * kPad;
        l.lines = Canvas::textBoxMeasure(*l.font, l.text_w, msg);
        if (l.lines < 1) l.lines = 1;
        l.vis = l.lines;
        if (l.lines * l.font->line_height <= avail) return l;
    }
    // still too tall: scroll, with room for the bar beside the text
    l.text_w = kBoxWideW - 2 * kPad - kBarW;
    l.lines = Canvas::textBoxMeasure(*l.font, l.text_w, msg);
    l.vis = avail / l.font->line_height;
    if (l.vis < 1) l.vis = 1;
    if (l.vis > l.lines) l.vis = l.lines;
    return l;
}

void DialogScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const Font &ft = *th.f_bold, &fb = *th.f_body;
    const Layout L = layout(a);
    const Font &fm = *L.font;
    const int lh = fm.line_height;
    max_top_ = L.lines - L.vis;
    line_h_ = lh;
    if (top_line_ > max_top_) {  // layout changed (theme): keep the scroll position valid
        top_line_ = max_top_;
        scroll_.snap((float)(top_line_ * lh));
    }
    const int bw = L.box_w;
    const int bh = kVpad + ft.line_height + 3 + L.vis * lh + kGapMsgBtn + kBtnH + kVpad;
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
    int ty = fy + kVpad + (bd ? 3 : 0);
    // title: one line; titles are short by design, an overlong one scrolls (marquee) instead of being cut
    if (bd) {
        char up[36];
        upper(up, sizeof up, title_);
        c.fillRect(fx + kPad, ty + 4, 3, ft.line_height - 9, th.accent2);
        if (al) draw_marquee(c, ft, fx + kPad + 8, ty, bw - 2 * kPad - 8, up, th.text, Align::Left, al);
    } else if (al) {
        draw_marquee(c, ft, fx + kPad, ty, bw - 2 * kPad, title_, th.text, Align::Left, al);
    }
    ty += ft.line_height + 3;
    // message: the whole text laid out, shifted by the scroll and clipped to the visible lines
    {
        Color mc = mixf(th.surface, th.text_dim, k);
        if (!bd) mc = mixf(th.surface, mixf(th.text, th.text_dim, 0.25f), k);
        const Rect view = {(int16_t)(fx + kPad), (int16_t)ty, (int16_t)L.text_w, (int16_t)(L.vis * lh)};
        const int sy = iround(scroll_.value);
        c.pushClip(view);
        c.textBox(fm, Rect{view.x, (int16_t)(ty - sy), view.w, (int16_t)(L.lines * lh)}, msg_ ? msg_ : "", mc);
        c.popClip();
        if (L.lines > L.vis) {
            // scroll bar in the gap right of the text (same look as the lists')
            const int total = L.lines * lh, vis = L.vis * lh;
            int th_h = view.h * vis / total;
            if (th_h < 8) th_h = 8;
            float f = clampf(scroll_.value / (float)(total - vis), 0, 1);
            int by = view.y + iround((view.h - th_h) * f);
            int bx = fx + bw - kPad + 1;
            if (bd) {
                c.fillRect(bx + 1, view.y, 1, view.h, th.line);
                c.fillRect(bx, by, 3, th_h, th.accent2);
            } else {
                c.vline(bx + 1, view.y, view.h, th.line);
                c.fillRoundRect(bx, by, 3, th_h, 1, th.accent);
            }
        }
    }
    // buttons
    int by = fy + bh - kVpad - kBtnH;
    int gap = 8;
    int bwid = (bw - 2 * kPad - gap * (nbtn_ - 1)) / nbtn_;
    float sx = sel_.value;
    for (int i = 0; i < nbtn_; i++) {
        int bx = fx + kPad + i * (bwid + gap);
        float selv = 1.0f - clampf(fabsf(sx - i), 0, 1);
        if (bd) {
            chamfer(c, (float)bx, (float)by, (float)bwid, (float)kBtnH, 5, mixf(th.surface2, th.accent, selv));
            if (selv < 0.6f) chamfer_outline(c, bx + 0.5f, by + 0.5f, bwid - 1.0f, kBtnH - 1.0f, 5, th.line, 1.0f);
        } else {
            if (selv > 0.02f) c.fillRoundRect(bx, by, bwid, kBtnH, kBtnH / 2, th.accent, u8(255 * selv));
            if (selv < 0.98f) c.roundRect(bx, by, bwid, kBtnH, kBtnH / 2, mixf(th.line, th.accent, selv), 1);
        }
        Color tc = mixf(th.text, th.on_accent, selv);
        char buf[18];
        if (bd) upper(buf, sizeof buf, btn_[i]);
        else copy(buf, sizeof buf, btn_[i]);
        c.textClip(fb, bx + 6, by + (kBtnH - fb.line_height) / 2, bwid - 12, buf, tc, Align::Center);
    }
    c.popClip();
}

}  // namespace jx::ui
