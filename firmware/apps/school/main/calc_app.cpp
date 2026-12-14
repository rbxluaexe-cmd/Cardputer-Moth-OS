// Scientific calculator: expression line + paper-tape history. The maths lives in calc_engine.cpp.
// Storage: /data/school/calc.txt (text: mode, ans, variables, last 40 entries; damaged lines are skipped).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calc_engine.h"
#include "calc_help.h"
#include "jx_core.h"
#include "jx_widgets.h"
#include "school_apps.h"

namespace school {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kMaxHist = 40;
constexpr int kExprMax = 95;
constexpr size_t kFileCap = 8192;
constexpr const char *kDir = "/data/school";
constexpr const char *kPath = "/data/school/calc.txt";

struct Entry {
    char expr[kExprMax + 1];
    double val;
    calc::Formatted f;
    long fn, fd;  // fraction (fd > 1 when the value is a simple fraction)
};

struct NumStyle {
    const Font *main, *ten, *sup;
};

// ---------------------------------------------------------------- number drawing
// Plain numbers are one string; scientific ones are "mantissa x10" with the exponent raised and smaller.
int number_width(const NumStyle &st, const calc::Formatted &f)
{
    int w = Canvas::textWidth(*st.main, f.mant);
    if (!f.sci) return w;
    char ex[12];
    snprintf(ex, sizeof ex, "%d", f.exp);
    return w + 4 + 7 + 2 + Canvas::textWidth(*st.ten, "10") + 1 + Canvas::textWidth(*st.sup, ex);
}

// Draws right-aligned at x_right with the text baseline at `base`; returns the width.
int draw_number(Canvas &c, const NumStyle &st, int x_right, int base, const calc::Formatted &f, Color col)
{
    int w = number_width(st, f);
    int x = x_right - w;
    int mw = Canvas::textWidth(*st.main, f.mant);
    c.text(*st.main, x, base - st.main->ascent, f.mant, col);
    if (f.sci) {
        char ex[12];
        snprintf(ex, sizeof ex, "%d", f.exp);
        x += mw + 4;
        float cy = (float)(base - st.ten->ascent * 0.35f);
        c.line((float)x + 0.5f, cy - 3.0f, (float)x + 6.0f, cy + 2.5f, col, 1.3f);
        c.line((float)x + 0.5f, cy + 2.5f, (float)x + 6.0f, cy - 3.0f, col, 1.3f);
        x += 7 + 2;
        c.text(*st.ten, x, base - st.ten->ascent, "10", col);
        x += Canvas::textWidth(*st.ten, "10") + 1;
        c.text(*st.sup, x, base - 7 - st.sup->ascent, ex, col);
    }
    return w;
}

void fill_entry(Entry &e)
{
    calc::format_number(e.val, e.f);
    e.fn = 0;
    e.fd = 0;
    long n, d;
    if (calc::to_fraction(e.val, &n, &d)) {
        e.fn = n;
        e.fd = d;
    }
}

// ---------------------------------------------------------------- the screen
class CalcScreen : public Screen {
public:
    CalcScreen()
    {
        hist_ = new Entry[kMaxHist];
        storage::ensure_dir(kDir);
        load();
        refresh_preview();
    }
    ~CalcScreen() override
    {
        save();
        delete[] hist_;
    }

    const char *title() const override { return "Calculator"; }

    void enter() override
    {
        if (damaged_) {
            damaged_ = false;
            toast("Saved history was damaged");
        }
        invalidate();
    }
    void leave() override { save(); }

    void update(uint32_t dt) override
    {
        t_ms_ += dt;
        bool b = blink_on();
        if (b != last_blink_) {
            last_blink_ = b;
            invalidate();
        }
    }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        const bool down = (e.flags & KF_DOWN) != 0;
        last_key_ms_ = t_ms_;
        invalidate();
        if (e.key == K_G0) return false;

        Nav nv = nav_rep(e, true);
        const bool plain_tick = (e.key == '`' && e.ch == '`');
        if (nv == Nav::Back || plain_tick) {
            if (!down) return true;
            if (pick_ >= 0) {
                pick_ = -1;
                return true;
            }
            save();
            pop();
            return true;
        }
        switch (nv) {
            case Nav::Left:
                pick_ = -1;
                if (e.mods & MOD_SHIFT) cur_ = 0;
                else if (cur_ > 0) cur_--;
                return true;
            case Nav::Right:
                pick_ = -1;
                if (e.mods & MOD_SHIFT) cur_ = len_;
                else if (cur_ < len_) cur_++;
                return true;
            case Nav::Up:
                if (nh_ == 0) return true;
                if (pick_ < 0) {
                    pick_ = nh_ - 1;
                    top_ = nh_ > rows_visible() ? nh_ - rows_visible() : 0;
                } else if (pick_ > 0) {
                    pick_--;
                }
                return true;
            case Nav::Down:
                if (pick_ >= 0) {
                    pick_++;
                    if (pick_ >= nh_) pick_ = -1;
                }
                return true;
            case Nav::Ok:
                if (!down) return true;
                if (pick_ >= 0) copy_pick((e.mods & MOD_SHIFT) != 0);
                else submit();
                return true;
            case Nav::Tab:
                if (!down) return true;
                ctx_.deg = !ctx_.deg;
                refresh_preview();
                save();
                return true;
            default: break;
        }
        if (e.key == K_BACKSPACE) {
            pick_ = -1;
            if (cur_ > 0) {
                memmove(in_ + cur_ - 1, in_ + cur_, (size_t)(len_ - cur_ + 1));
                cur_--;
                len_--;
                edited();
            }
            return true;
        }
        if (e.key == K_DEL) {
            if (!down) return true;
            if (pick_ >= 0) {
                remove_pick();
            } else {
                len_ = cur_ = 0;
                in_[0] = 0;
                edited();
            }
            return true;
        }
        if (e.key == K_F1 || e.ch == '?') {
            if (down) open_help();
            return true;
        }
        if (e.ch >= 32 && e.ch < 127) {
            pick_ = -1;
            type_char(e.ch);
        }
        return true;
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool bd = th.icons == IconStyle::Solid;
        const int pad = 6;
        const int in_h = 28, in_y = a.y + a.h - in_h - 3;
        const int info_y = in_y - 16;
        const int tape_y = a.y + 2, tape_h = info_y - 2 - tape_y;
        const int tape_w = a.w - 2 * pad;

        // ---- tape
        card(c, a.x + pad, tape_y, tape_w, tape_h, th, bd);
        const int R = rows_visible_for(tape_h);
        if (nh_ == 0) {
            draw_empty(c, th, a.x + pad, tape_y, tape_w, tape_h);
        } else {
            int first = nh_ > R ? nh_ - R : 0;
            if (pick_ >= 0) {
                if (pick_ < top_) top_ = pick_;
                if (pick_ >= top_ + R) top_ = pick_ - R + 1;
                if (top_ > nh_ - 1) top_ = nh_ - 1;
                if (top_ < 0) top_ = 0;
                first = top_;
            }
            int shown = nh_ - first < R ? nh_ - first : R;
            c.pushClip({(int16_t)(a.x + pad), (int16_t)tape_y, (int16_t)tape_w, (int16_t)tape_h});
            const int slot0 = R - shown;  // newest entries sit at the bottom like a paper tape
            for (int i = 0; i < shown; i++) {
                int ry = tape_y + 2 + (slot0 + i) * kRowH;
                draw_row(c, th, bd, a.x + pad, ry, tape_w, hist_[first + i], first + i == pick_);
            }
            c.popClip();
            if (nh_ > R) {  // slim scroll bar on the card edge
                const int bh = tape_h - 12;
                int th_h = bh * R / nh_;
                if (th_h < 6) th_h = 6;
                int ty = tape_y + 6 + (bh - th_h) * first / (nh_ - R);
                c.fillRoundRect(a.x + a.w - pad - 5, ty, 2, th_h, 1, th.line);
            }
        }

        // ---- info row: DEG/RAD badge, then preview / error / pick hint
        const char *mode = ctx_.deg ? "DEG" : "RAD";
        int bw = Canvas::textWidth(*th.f_small, mode) + 12;
        Color bc = ctx_.deg ? th.accent : th.accent2;
        c.fillRoundRect(a.x + pad + 2, info_y + 1, bw, 14, bd ? 2 : 7, bc);
        c.text(*th.f_small, a.x + pad + 2 + bw / 2, info_y + 2, mode, th.on_accent, Align::Center);
        const int rx = a.x + a.w - pad - 4;
        const int base = info_y + 14;
        const int avail = rx - (a.x + pad + 2 + bw + 8);
        if (err_on_) {
            draw_marquee(c, *th.f_body, a.x + a.w - pad - 4 - avail, base - th.f_body->ascent, avail, errmsg_, th.danger, Align::Right);
        } else if (pick_ >= 0) {
            // the second hint goes when there is no room for both (never cut)
            const char *ph = "Enter: sum   Shift+Enter: result";
            if (Canvas::textWidth(*th.f_small, ph) > avail) ph = "Enter: sum";
            c.textClip(*th.f_small, rx - avail, base - th.f_small->ascent, avail, ph, th.text_dim, Align::Right);
        } else if (has_prev_) {
            NumStyle st{th.f_body, th.f_small, th.f_small};
            if (number_width(st, prev_) + 14 <= avail) {
                int w = draw_number(c, st, rx, base, prev_, th.text_dim);
                c.text(*th.f_body, rx - w - 4, base - th.f_body->ascent, "=", th.text_dim, Align::Right);
            }
        }

        // ---- input field
        const int fx = a.x + pad, fw = a.w - 2 * pad;
        if (bd) {
            c.fillRect(fx, in_y, fw, in_h, th.surface);
            c.rect(fx, in_y, fw, in_h, th.line, 1);
            c.fillRect(fx, in_y + in_h - 3, fw, 3, err_on_ ? th.danger : th.accent);
        } else {
            c.fillRoundRect(fx, in_y + 1, fw, in_h, th.radius, mix(th.bg, th.line, 128));
            c.fillRoundRect(fx, in_y, fw, in_h, th.radius, th.surface);
            c.roundRect(fx, in_y, fw, in_h, th.radius, err_on_ ? th.danger : th.line, 1);
            c.fillRoundRect(fx + 12, in_y + in_h - 4, fw - 24, 2, 1, err_on_ ? th.danger : th.accent);
        }
        const Font &f = *th.f_body;
        const int ix = fx + 10, iw = fw - 20;
        const int ty = in_y + (in_h - 4 - f.line_height) / 2 + 1;
        c.pushClip({(int16_t)ix, (int16_t)in_y, (int16_t)iw, (int16_t)(in_h)});
        int cpx = Canvas::textWidthN(f, in_, (size_t)cur_);
        int off = cpx > iw - 8 ? cpx - (iw - 8) : 0;
        int ex = 0, cw = 6;
        if (err_on_ && err_pos_ <= len_) {
            ex = Canvas::textWidthN(f, in_, (size_t)err_pos_) - off;
            if (err_pos_ < len_) cw = Canvas::textWidthN(f, in_ + err_pos_, 1);
            if (cw < 8) cw = 8;
            c.fillRoundRect(ix + ex - 1, in_y + 3, cw + 2, in_h - 9, 3, mix(th.surface, th.danger, 70));
        }
        if (len_ == 0) {
            c.text(f, ix + 3, ty, "Type a calculation", mix(th.surface, th.text_dim, 190));
        } else {
            c.text(f, ix - off, ty, in_, pick_ >= 0 ? th.text_dim : th.text);
        }
        if (err_on_ && err_pos_ <= len_) {
            float mx = (float)(ix + ex) + cw / 2.0f;
            float by = (float)(in_y + in_h - 5);
            c.fillTriangle(mx - 4.5f, by, mx + 4.5f, by, mx, by - 6.0f, th.danger);
        }
        if (last_blink_ && pick_ < 0) {
            int cx = ix + cpx - off;
            if (bd) c.fillRect(cx, ty + 1, 3, f.line_height - 2, th.accent2);
            else c.fillRoundRect(cx, ty + 1, 2, f.line_height - 2, 1, th.accent);
        }
        c.popClip();
    }

private:
    static constexpr int kRowH = 22;

    int rows_visible_for(int tape_h) const { return (tape_h - 2) / kRowH; }
    int rows_visible() const { return 3; }  // matches the layout at the standard 119 px height
    bool blink_on() const { return ((t_ms_ - last_key_ms_) % 1000) < 560; }

    static void card(Canvas &c, int x, int y, int w, int h, const Theme &th, bool bd)
    {
        if (bd) {
            c.fillRect(x, y, w, h, th.surface);
            c.rect(x, y, w, h, th.line, 1);
            c.fillRect(x, y, 3, h, th.accent2);
        } else {
            c.fillRoundRect(x, y + 1, w, h, th.radius, mix(th.bg, th.line, 128));
            c.fillRoundRect(x, y, w, h, th.radius, th.surface);
            c.roundRect(x, y, w, h, th.radius, th.line, 1);
        }
    }

    void draw_empty(Canvas &c, const Theme &th, int x, int y, int w, int h)
    {
        const int cx = x + w / 2;
        int ty = y + h / 2 - 27;
        c.text(*th.f_bold, cx, ty, "Ready when you are", th.text, Align::Center);
        c.text(*th.f_body, cx, ty + 21, "Try 2sin(30)+3^2 or 7/8", th.text_dim, Align::Center);
        static const KeyHint hints[] = {{"F1", "help"}, {"TAB", "deg/rad"}};
        Rect r{(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h};
        draw_key_hints(c, r, ty + 42, hints, 2);
    }

    void draw_row(Canvas &c, const Theme &th, bool bd, int x, int ry, int w, const Entry &e, bool sel)
    {
        const int base = ry + 17;
        Color ec = th.text_dim, rc = th.text;
        if (sel) {
            if (bd) c.fillRect(x + 3, ry, w - 6, kRowH - 1, th.accent);
            else c.fillRoundRect(x + 3, ry, w - 6, kRowH - 1, 6, th.accent);
            ec = mix(th.accent, th.on_accent, 210);
            rc = th.on_accent;
        }
        int xr = x + w - 10;
        if (e.fd > 1) {
            char fb[32];
            snprintf(fb, sizeof fb, "= %ld/%ld", e.fn, e.fd);
            int fw = Canvas::textWidth(*th.f_small, fb);
            c.text(*th.f_small, xr, base - th.f_small->ascent, fb, ec, Align::Right);
            xr -= fw + 8;
        }
        NumStyle st{th.f_title, th.f_body, th.f_small};
        int ew = Canvas::textWidth(*th.f_body, e.expr);
        int avail = xr - number_width(st, e.f) - 8 - (x + 10);
        if (avail < ew && avail < 80) st = NumStyle{th.f_bold, th.f_small, th.f_small};  // long result: make room for the sum
        int rw = draw_number(c, st, xr, base, e.f, rc);
        avail = xr - rw - 8 - (x + 10);
        if (avail > 16) {  // a long sum: the selected row scrolls it, the others fade its end
            if (sel) draw_marquee(c, *th.f_body, x + 10, base - th.f_body->ascent, avail, e.expr, ec);
            else c.textClip(*th.f_body, x + 10, base - th.f_body->ascent, avail, e.expr, ec);
        }
    }

    // ---- editing
    void edited()
    {
        err_on_ = false;
        refresh_preview();
        invalidate();
    }

    bool insert_raw(char ch)
    {
        if (len_ >= kExprMax) return false;
        memmove(in_ + cur_ + 1, in_ + cur_, (size_t)(len_ - cur_ + 1));
        in_[cur_++] = ch;
        len_++;
        return true;
    }
    void insert_str(const char *s)
    {
        for (; *s; s++)
            if (!insert_raw(*s)) break;
        edited();
    }
    void type_char(char ch)
    {
        // an operator on an empty line continues from the last answer
        if (len_ == 0 && (ch == '*' || ch == '/' || ch == '^' || ch == ':')) {
            insert_raw('a');
            insert_raw('n');
            insert_raw('s');
        }
        if (!insert_raw(ch)) toast("That's long enough", 900);
        edited();
    }

    void refresh_preview()
    {
        has_prev_ = false;
        if (len_ == 0) return;
        calc::Result r = calc::evaluate(in_, ctx_);
        if (r.err != calc::Err::None) return;
        char plain[40];
        calc::format_plain(r.value, plain, sizeof plain);
        // skip the preview when it would only repeat what was typed
        const char *s = in_;
        while (*s == ' ') s++;
        char tmp[kExprMax + 1];
        snprintf(tmp, sizeof tmp, "%.*s", (int)sizeof tmp - 1, s);
        size_t l = strlen(tmp);
        while (l > 0 && tmp[l - 1] == ' ') tmp[--l] = 0;
        if (strcmp(tmp, plain) == 0) return;
        calc::format_number(r.value, prev_);
        has_prev_ = true;
    }

    void submit()
    {
        if (len_ == 0) return;
        calc::Result r = calc::evaluate(in_, ctx_);
        if (r.err != calc::Err::None) {
            err_on_ = true;
            err_pos_ = r.pos < len_ ? r.pos : len_;
            calc::error_text(r, errmsg_, sizeof errmsg_);
            cur_ = err_pos_;
            has_prev_ = false;
            return;
        }
        if (nh_ == kMaxHist) {
            memmove(hist_, hist_ + 1, sizeof(Entry) * (size_t)(kMaxHist - 1));
            nh_--;
        }
        Entry &e = hist_[nh_++];
        snprintf(e.expr, sizeof e.expr, "%.*s", (int)sizeof e.expr - 1, in_);
        e.val = r.value;
        fill_entry(e);
        if (r.assign >= 0) {
            ctx_.vars[r.assign] = r.value;
            ctx_.set_mask |= 1u << r.assign;
        }
        ctx_.ans = r.value;
        len_ = cur_ = 0;
        in_[0] = 0;
        err_on_ = false;
        has_prev_ = false;
        save();
    }

    void copy_pick(bool result)
    {
        if (pick_ < 0 || pick_ >= nh_) return;
        const Entry &e = hist_[pick_];
        pick_ = -1;
        if (result) {
            char b[48];
            calc::format_plain(e.val, b, sizeof b);
            if (b[0] == '-') {
                insert_raw('(');
                for (const char *p = b; *p; p++) insert_raw(*p);
                insert_raw(')');
                edited();
            } else {
                insert_str(b);
            }
        } else {
            insert_str(e.expr);
        }
    }

    void remove_pick()
    {
        if (pick_ < 0 || pick_ >= nh_) return;
        memmove(hist_ + pick_, hist_ + pick_ + 1, sizeof(Entry) * (size_t)(nh_ - pick_ - 1));
        nh_--;
        if (nh_ == 0) pick_ = -1;
        else if (pick_ >= nh_) pick_ = nh_ - 1;
        save();
    }

    static void help_insert(void *self, const char *text) { static_cast<CalcScreen *>(self)->insert_str(text); }
    void open_help() { push(make_calc_help(this, &CalcScreen::help_insert), Transition::SlideUp); }

    // ---- persistence
    void load()
    {
        char *buf = new char[kFileCap];
        long n = storage::read_all(kPath, buf, kFileCap - 1);
        if (n < 0) {
            delete[] buf;
            return;
        }
        bool cut = (size_t)n >= kFileCap - 1;
        buf[n] = 0;
        if (cut) {  // drop a half-read last line
            char *nl = strrchr(buf, '\n');
            if (nl) *nl = 0;
        }
        int recognised = 0;
        for (char *line = buf; line && *line;) {
            char *next = strchr(line, '\n');
            if (next) *next++ = 0;
            size_t ll = strlen(line);
            if (ll && line[ll - 1] == '\r') line[ll - 1] = 0;
            if (parse_line(line)) recognised++;
            line = next;
        }
        if (n > 0 && recognised == 0) damaged_ = true;
        delete[] buf;
    }

    static bool parse_num(const char *s, double *out)
    {
        char *end = nullptr;
        double v = strtod(s, &end);
        if (end == s || *end != 0 || !(v == v) || isinf(v)) return false;
        *out = v;
        return true;
    }

    bool parse_line(char *line)
    {
        if (strncmp(line, "JANUS-CALC", 10) == 0) return true;
        if (strncmp(line, "mode ", 5) == 0) {
            if (strcmp(line + 5, "RAD") == 0) ctx_.deg = false;
            else if (strcmp(line + 5, "DEG") == 0) ctx_.deg = true;
            else return false;
            return true;
        }
        if (strncmp(line, "ans ", 4) == 0) {
            double v;
            if (!parse_num(line + 4, &v)) return false;
            ctx_.ans = v;
            return true;
        }
        if (strncmp(line, "var ", 4) == 0) {
            char c = line[4];
            double v;
            if (c < 'a' || c > 'z' || c == 'e' || line[5] != ' ' || !parse_num(line + 6, &v)) return false;
            ctx_.vars[c - 'a'] = v;
            ctx_.set_mask |= 1u << (c - 'a');
            return true;
        }
        if (strncmp(line, "h ", 2) == 0) {
            char *tab = strchr(line + 2, '\t');
            if (!tab) return false;
            *tab = 0;
            const char *ex = line + 2;
            size_t el = strlen(ex);
            double v;
            if (el == 0 || el > (size_t)kExprMax || !parse_num(tab + 1, &v)) return false;
            for (size_t i = 0; i < el; i++)
                if ((unsigned char)ex[i] < 32 || (unsigned char)ex[i] > 126) return false;
            if (nh_ == kMaxHist) {
                memmove(hist_, hist_ + 1, sizeof(Entry) * (size_t)(kMaxHist - 1));
                nh_--;
            }
            Entry &e = hist_[nh_++];
            snprintf(e.expr, sizeof e.expr, "%s", ex);
            e.val = v;
            fill_entry(e);
            return true;
        }
        return false;
    }

    void save()
    {
        char *buf = new char[kFileCap];
        size_t off = 0;
        char num[40];
        off += (size_t)snprintf(buf + off, kFileCap - off, "JANUS-CALC 1\nmode %s\n", ctx_.deg ? "DEG" : "RAD");
        calc::format_exact(ctx_.ans, num, sizeof num);
        off += (size_t)snprintf(buf + off, kFileCap - off, "ans %s\n", num);
        for (int i = 0; i < 26; i++) {
            if (!(ctx_.set_mask & (1u << i))) continue;
            calc::format_exact(ctx_.vars[i], num, sizeof num);
            off += (size_t)snprintf(buf + off, kFileCap - off, "var %c %s\n", 'a' + i, num);
        }
        for (int i = 0; i < nh_ && off + 200 < kFileCap; i++) {
            calc::format_exact(hist_[i].val, num, sizeof num);
            off += (size_t)snprintf(buf + off, kFileCap - off, "h %s\t%s\n", hist_[i].expr, num);
        }
        bool ok = storage::write_atomic(kPath, buf, off);
        delete[] buf;
        if (!ok && !save_warned_) {
            save_warned_ = true;
            toast("Couldn't save the history");
        } else if (ok) {
            save_warned_ = false;
        }
    }

    calc::Context ctx_;
    Entry *hist_ = nullptr;
    int nh_ = 0, pick_ = -1, top_ = 0;
    char in_[kExprMax + 2] = {0};
    int len_ = 0, cur_ = 0;
    bool err_on_ = false;
    int err_pos_ = 0;
    char errmsg_[40] = {0};
    bool has_prev_ = false;
    calc::Formatted prev_{};
    uint32_t t_ms_ = 0, last_key_ms_ = 0;
    bool last_blink_ = true, damaged_ = false, save_warned_ = false;
};

}  // namespace

Screen *make_calculator() { return new CalcScreen(); }

}  // namespace school
