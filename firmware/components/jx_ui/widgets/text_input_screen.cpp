// TextInputScreen: single-line editor with cursor, password masking and placeholder.
#include "widget_util.h"

namespace jx::ui {
using namespace wu;

static constexpr uint32_t kRevealMs = 900;

TextInputScreen::TextInputScreen(const char *prompt, const char *initial, int max_len, DoneFn done, CancelFn cancel,
                                 void *ctx, bool password, const char *placeholder)
    : max_(clampi(max_len, 1, 127)), pw_(password), done_(done), cancel_(cancel), ctx_(ctx)
{
    copy(prompt_, sizeof prompt_, prompt);
    copy(hint_, sizeof hint_, placeholder);
    copy(buf_, (size_t)max_ + 1, initial);
    len_ = (int)strlen(buf_);
    cur_ = len_;
}

bool TextInputScreen::blink_on() const { return ((t_ms_ - last_key_ms_) % 1000) < 560; }

void TextInputScreen::insert(char ch)
{
    if (len_ >= max_) return;
    memmove(buf_ + cur_ + 1, buf_ + cur_, (size_t)(len_ - cur_ + 1));
    buf_[cur_++] = ch;
    len_++;
    last_type_ms_ = t_ms_;
    revealing_ = true;
}
void TextInputScreen::erase(int at)
{
    if (at < 0 || at >= len_) return;
    memmove(buf_ + at, buf_ + at + 1, (size_t)(len_ - at));
    len_--;
}

bool TextInputScreen::key(const KeyEvent &e)
{
    if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
    last_key_ms_ = t_ms_;
    invalidate();
    Nav nv = nav_rep(e, true);
    switch (nv) {
        case Nav::Left: if (cur_ > 0) cur_--; return true;
        case Nav::Right: if (cur_ < len_) cur_++; return true;
        case Nav::Up: cur_ = 0; return true;
        case Nav::Down: cur_ = len_; return true;
        case Nav::Ok: {
            DoneFn d = done_;
            void *ctx = ctx_;
            char tmp[128];
            memcpy(tmp, buf_, sizeof tmp);
            pop();
            if (d) d(ctx, tmp);
            return true;
        }
        case Nav::Back: {
            CancelFn cb = cancel_;
            void *ctx = ctx_;
            pop();
            if (cb) cb(ctx);
            return true;
        }
        default: break;
    }
    if (e.key == K_BACKSPACE) {
        if (cur_ > 0) { erase(cur_ - 1); cur_--; }
        return true;
    }
    if (e.key == K_DEL) {
        erase(cur_);
        return true;
    }
    if (e.ch >= 32 && e.ch < 127) {
        insert(e.ch);
        return true;
    }
    return true;
}

void TextInputScreen::update(uint32_t dt)
{
    t_ms_ += dt;
    bool b = blink_on();
    if (b != last_blink_) { last_blink_ = b; invalidate(); }
    if (revealing_ && t_ms_ - last_type_ms_ >= kRevealMs) { revealing_ = false; invalidate(); }
}

void TextInputScreen::draw(Canvas &c, Rect a)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const Font &f = *th.f_body;
    const int fx = a.x + 12, fw = a.w - 24, fh = 34, fy = a.y + 32;

    // prompt
    if (bd) {
        char up[sizeof prompt_];
        upper(up, sizeof up, prompt_);
        c.fillRect(fx, a.y + 10, 3, 11, th.accent2);
        draw_marquee(c, *th.f_small, fx + 8, a.y + 8, fw - 8, up, th.accent2);
    } else {
        draw_marquee(c, *th.f_body, fx + 2, a.y + 8, fw - 4, prompt_, th.text_dim);
    }

    // field
    if (bd) {
        c.fillRect(fx, fy, fw, fh, th.surface);
        c.rect(fx, fy, fw, fh, th.line, 1);
        c.fillRect(fx, fy + fh - 3, fw, 3, th.accent);
        c.fillRect(fx, fy, 3, fh - 3, th.accent);
    } else {
        c.fillRoundRect(fx, fy + 1, fw, fh, th.radius, mixf(th.bg, th.line, 0.5f));
        c.fillRoundRect(fx, fy, fw, fh, th.radius, th.surface);
        c.roundRect(fx, fy, fw, fh, th.radius, th.line, 1);
        c.fillRoundRect(fx + 12, fy + fh - 5, fw - 24, 2, 1, th.accent);
    }

    const int ix = fx + (bd ? 12 : 12), iw = fw - 24;
    const int ty = fy + (fh - 5 - f.line_height) / 2 + 1;
    c.pushClip({(int16_t)ix, (int16_t)fy, (int16_t)iw, (int16_t)(fh - 4)});
    int cursor_px;
    if (!pw_) {
        cursor_px = Canvas::textWidthN(f, buf_, (size_t)cur_);
        int off = cursor_px > iw - 6 ? cursor_px - (iw - 6) : 0;
        if (len_ == 0) {
            if (hint_[0]) c.textClip(f, ix + 5, ty, iw - 5, hint_, mixf(th.surface, th.text_dim, bd ? 0.8f : 0.7f));
        } else {
            c.text(f, ix - off, ty, buf_, th.text);
        }
        cursor_px = cursor_px - off;
    } else {
        const int pitch = 10;
        cursor_px = cur_ * pitch;
        int off = cursor_px > iw - 8 ? cursor_px - (iw - 8) : 0;
        if (len_ == 0 && hint_[0]) c.textClip(f, ix + 5, ty, iw - 5, hint_, mixf(th.surface, th.text_dim, bd ? 0.8f : 0.7f));
        bool reveal = revealing_ && (t_ms_ - last_type_ms_ < kRevealMs);
        for (int i = 0; i < len_; i++) {
            int x = ix + i * pitch - off;
            if (x < ix - pitch || x > ix + iw) continue;
            if (reveal && i == cur_ - 1) {
                char s[2] = {buf_[i], 0};
                c.text(f, x + pitch / 2, ty, s, th.text, Align::Center);
            } else if (bd) {
                c.fillRect(x + 1, ty + f.line_height / 2 - 3, 6, 6, th.text);
            } else {
                c.fillRoundRect(x + 1, ty + f.line_height / 2 - 3, 6, 6, 3, th.text);
            }
        }
        cursor_px -= off;
    }
    if (last_blink_) {
        int cx = ix + cursor_px + (pw_ ? 0 : 1);
        if (bd) c.fillRect(cx, ty + 1, 3, f.line_height - 2, th.accent2);
        else c.fillRoundRect(cx, ty + 1, 2, f.line_height - 2, 1, th.accent);
    }
    c.popClip();

    // counter + hints
    char cnt[12];
    int n = 0, v = len_;
    char tmp[6];
    int tn = 0;
    do { tmp[tn++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (tn) cnt[n++] = tmp[--tn];
    cnt[n++] = '/';
    v = max_;
    tn = 0;
    do { tmp[tn++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (tn) cnt[n++] = tmp[--tn];
    cnt[n] = 0;
    c.text(*th.f_small, fx + fw - 2, fy + fh + 5, cnt, len_ >= max_ ? th.warn : th.text_dim, Align::Right);
    if (pw_) c.text(*th.f_small, fx + 2, fy + fh + 5, "hidden", th.text_dim);

    static const KeyHint hints[] = {{"ENTER", "ok"}, {"ESC", "cancel"}, {"<>", "Fn move"}};
    draw_key_hints(c, a, a.y + a.h - 18, hints, 3);
}

}  // namespace jx::ui
