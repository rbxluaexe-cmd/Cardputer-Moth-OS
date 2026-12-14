// STUDIO Files: read-only text viewer (word-wrapped, UTF-8 aware) and the info card.
#include "files_view.h"
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "files_dir.h"
#include "jx_core.h"
#include "jx_widgets.h"

namespace studio::files {
using namespace jx;
using namespace jx::ui;

size_t sanitize_text(char *b, size_t n, bool cut)
{
    size_t o = 0, i = 0;
    if (n >= 3 && (uint8_t)b[0] == 0xEF && (uint8_t)b[1] == 0xBB && (uint8_t)b[2] == 0xBF) i = 3;
    while (i < n) {
        const uint8_t c = (uint8_t)b[i];
        if (c == '\n') { b[o++] = '\n'; i++; }
        else if (c == '\r') {
            b[o++] = '\n';
            i++;
            if (i < n && b[i] == '\n') i++;
        } else if (c == '\t') { b[o++] = ' '; i++; }
        else if (c < 32 || c == 127) { b[o++] = '?'; i++; }
        else if (c < 0x80) { b[o++] = (char)c; i++; }
        else {
            int l = (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
            if (!l) { b[o++] = '?'; i++; continue; }
            if (i + (size_t)l > n) {
                if (cut) break;  // an unfinished character at the cut: drop it
                b[o++] = '?';
                i++;
                continue;
            }
            bool ok = true;
            for (int k = 1; k < l; k++)
                if (((uint8_t)b[i + (size_t)k] & 0xC0) != 0x80) ok = false;
            if (ok) {
                const uint8_t c1 = (uint8_t)b[i + 1];
                if (c == 0xE0 && c1 < 0xA0) ok = false;        // overlong
                else if (c == 0xED && c1 >= 0xA0) ok = false;  // surrogate
                else if (c == 0xF0 && c1 < 0x90) ok = false;   // overlong
                else if (c == 0xF4 && c1 >= 0x90) ok = false;  // beyond U+10FFFF
            }
            if (ok && c == 0xC2 && (uint8_t)b[i + 1] < 0xA0) {  // C1 control characters
                b[o++] = '?';
                i += 2;
            } else if (ok) {
                memmove(b + o, b + i, (size_t)l);
                o += (size_t)l;
                i += (size_t)l;
            } else { b[o++] = '?'; i++; }
        }
    }
    return o;
}

namespace {

constexpr int kTextX = 5, kTextW = 226, kMaxLines = 4096;

class TextView : public Screen {
public:
    ~TextView() override
    {
        free(buf_);
        free(lines_);
    }

    bool load(const char *path)
    {
        const char *sl = strrchr(path, '/');
        snprintf(title_, sizeof title_, "%.30s", sl ? sl + 1 : path);
        const long sz = storage::file_size(path);
        if (sz < 0) return false;
        size_t cap = kViewMax;
        if ((size_t)sz < cap) cap = (size_t)sz;
        while (cap > 0 && !buf_) {
            buf_ = (char *)malloc(cap + 1);
            if (!buf_) cap /= 2;
        }
        if (!buf_) {
            if (sz > 0) return false;
            buf_ = (char *)malloc(1);
            if (!buf_) return false;
        }
        size_t got = 0;
        if (cap) {
            FILE *f = storage::open(path, "rb");
            if (!f) return false;
            got = fread(buf_, 1, cap, f);
            fclose(f);
        }
        limit_kb_ = (int)((cap + 1023) / 1024);
        cut_ = (size_t)sz > got;
        len_ = sanitize_text(buf_, got, cut_);
        buf_[len_] = 0;
        wrap();
        return true;
    }

    const char *title() const override { return title_; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const Nav n = nav_rep(e);
        const int page = rows_ > 2 ? rows_ - 1 : 1;
        switch (n) {
            case Nav::Up: scroll_by((e.mods & MOD_FN) ? -page : -1); return true;
            case Nav::Down: scroll_by((e.mods & MOD_FN) ? page : 1); return true;
            case Nav::Left: scroll_by(-page); return true;
            case Nav::Right: scroll_by(page); return true;
            case Nav::Back: pop(); return true;
            default: break;
        }
        if (!(e.flags & KF_DOWN)) return (e.flags & KF_REPEAT) != 0;
        if (e.key == K_TAB) { top_ = 0; invalidate(); return true; }
        return false;
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const Font &f = *th.f_small;
        const int lh = f.line_height;
        const int view_h = a.h - kKeyHintH - 3;
        rows_ = view_h / lh;
        if (rows_ < 1) rows_ = 1;
        const int total = total_lines();
        const int maxtop = total > rows_ ? total - rows_ : 0;
        if (top_ > maxtop) top_ = maxtop;

        if (len_ == 0) {
            c.text(f, a.x + a.w / 2, a.y + 40, "This file is empty", th.text_dim, Align::Center);
        } else {
            c.pushClip({a.x, a.y, a.w, (int16_t)view_h});
            for (int r = 0; r < rows_ && top_ + r < total; r++) {
                const int li = top_ + r;
                const int y = a.y + 1 + r * lh;
                if (li >= nl_) {  // the "first N KB shown" note after the last line
                    char m[48];
                    if (lines_full_) snprintf(m, sizeof m, "first %d lines shown", nl_);
                    else snprintf(m, sizeof m, "first %d KB shown", limit_kb_);
                    c.text(f, a.x + a.w / 2, y, m, th.accent2, Align::Center);
                    continue;
                }
                size_t s = lines_[li], e = li + 1 < nl_ ? lines_[li + 1] : len_;
                if (e > s && buf_[e - 1] == '\n') e--;
                if (e > s) c.textN(f, a.x + kTextX, y, buf_ + s, e - s, th.text);
            }
            c.popClip();
            if (total > rows_) {  // scrollbar
                int bh = view_h * rows_ / total;
                if (bh < 8) bh = 8;
                int by = a.y + (view_h - bh) * top_ / (maxtop ? maxtop : 1);
                c.fillRect(a.x + a.w - 3, a.y, 2, view_h, th.surface2);
                c.fillRect(a.x + a.w - 3, by, 2, bh, th.accent2);
            }
        }
        static const KeyHint h[] = {{"^v", "line"}, {"<>", "page"}, {"ESC", "back"}};
        draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 3);
    }

    void enter() override
    {
        if ((cut_ || lines_full_) && !told_) {
            told_ = true;
            char m[40];
            if (lines_full_) snprintf(m, sizeof m, "First %d lines shown", nl_);
            else snprintf(m, sizeof m, "First %d KB shown", limit_kb_);
            toast(m, 2200);
        }
        invalidate();
    }

private:
    int total_lines() const { return nl_ + ((cut_ || lines_full_) ? 1 : 0); }

    void scroll_by(int d)
    {
        const int total = total_lines();
        const int maxtop = total > rows_ ? total - rows_ : 0;
        int t = top_ + d;
        if (t < 0) t = 0;
        if (t > maxtop) t = maxtop;
        if (t == top_) return;
        top_ = t;
        invalidate();
    }

    void add_line(size_t start)
    {
        if (nl_ >= kMaxLines) { lines_full_ = true; return; }
        if (nl_ >= cap_) {
            int nc = cap_ ? cap_ * 2 : 256;
            uint16_t *p = (uint16_t *)realloc(lines_, sizeof(uint16_t) * (size_t)nc);
            if (!p) { lines_full_ = true; return; }
            lines_ = p;
            cap_ = nc;
        }
        lines_[nl_++] = (uint16_t)start;
    }

    // Word wrap: a line breaks after the last space that fits, else inside the word. UTF-8 safe (the buffer was
    // sanitised, so every sequence is complete).
    void wrap()
    {
        const Font &f = *theme().f_small;
        uint8_t aw[128];
        for (int i = 0; i < 128; i++) {
            char ch = (char)(i < 32 ? '?' : i);
            aw[i] = (uint8_t)Canvas::textWidthN(f, &ch, 1);
        }
        size_t s = 0;
        while (s < len_ && !lines_full_) {
            add_line(s);
            if (lines_full_) break;
            int x = 0;
            size_t i = s, brk = 0;
            for (;;) {
                if (i >= len_) { s = len_; break; }
                const uint8_t c = (uint8_t)buf_[i];
                if (c == '\n') { s = i + 1; break; }
                size_t l = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
                if (i + l > len_) l = len_ - i;
                const int w = c < 0x80 ? aw[c] : Canvas::textWidthN(f, buf_ + i, l);
                if (x + w > kTextW && i > s) {
                    s = brk > s ? brk : i;
                    break;
                }
                x += w;
                i += l;
                if (c == ' ') brk = i;
            }
        }
    }

    char *buf_ = nullptr;
    size_t len_ = 0;
    uint16_t *lines_ = nullptr;
    int nl_ = 0, cap_ = 0, top_ = 0, rows_ = 7, limit_kb_ = 32;
    bool cut_ = false, lines_full_ = false, told_ = false;
    char title_[32] = {};
};

class InfoCard : public Screen {
public:
    explicit InfoCard(const char *path)
    {
        snprintf(path_, sizeof path_, "%s", path);
        const char *sl = strrchr(path, '/');
        snprintf(name_, sizeof name_, "%s", sl ? sl + 1 : path);
        long sz = 0;
        time_t mt = 0;
        ok_ = storage::info(path, &is_dir_, &sz, &mt);
        size_ = sz < 0 ? 0 : (uint64_t)sz;
        if (!ok_) return;
        if (is_dir_) snprintf(size_s_, sizeof size_s_, "-");
        else {
            fmt_size(size_s_, sizeof size_s_, size_);
            if (size_ >= 1024) {
                char b[16];
                snprintf(b, sizeof b, " (%lu B)", (unsigned long)size_);
                strncat(size_s_, b, sizeof size_s_ - strlen(size_s_) - 1);
            }
        }
        if (!fmt_stamp(date_, sizeof date_, mt)) snprintf(date_, sizeof date_, "unknown");
        type_label(name_, is_dir_, type_, sizeof type_);
    }

    const char *title() const override { return "File info"; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        if (nav_rep(e) == Nav::Back || nav_rep(e) == Nav::Ok) { pop(); return true; }
        return (e.flags & (KF_DOWN | KF_REPEAT)) != 0;
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const Font &f = *th.f_small;
        const int cx = a.x + 6, cw = a.w - 12, cy = a.y + 3, ch = a.h - kKeyHintH - 8;
        c.fillRect(cx, cy, cw, ch, th.surface);
        c.fillRect(cx, cy, 4, ch, th.accent);
        icon(c, is_dir_ ? IconId::Files : IconId::Info, (float)(cx + 22), (float)(cy + 17), 20, th.accent2, 0, th.surface);
        draw_marquee(c, *th.f_bold, cx + 38, cy + 3, cw - 44, name_, th.text);
        if (!ok_) {
            c.text(f, cx + 38, cy + 24, "It is gone", th.danger);
        } else {
            row(c, cx + 10, cy + 34, "Size", size_s_);
            row(c, cx + 10, cy + 34 + kRow, "Modified", date_);
            row(c, cx + 10, cy + 34 + 2 * kRow, "Type", type_);
            c.text(f, cx + 10, cy + 34 + 3 * kRow, "Path", th.text_dim);
            Rect pb{(int16_t)(cx + 58), (int16_t)(cy + 34 + 3 * kRow), (int16_t)(cw - 66), (int16_t)(ch - 34 - 3 * kRow - 1)};
            c.textBox(f, pb, path_, th.text);
        }
        static const KeyHint h[] = {{"ESC", "back"}};
        draw_key_hints(c, a, a.y + a.h - kKeyHintH - 1, h, 1);
    }

private:
    static constexpr int kRow = 14;
    void row(Canvas &c, int x, int y, const char *k, const char *v)
    {
        const Theme &th = theme();
        c.text(*th.f_small, x, y, k, th.text_dim);
        draw_marquee(c, *th.f_small, x + 54, y, a_w() - 54 - 28, v, th.text);
    }
    static int a_w() { return 240; }

    char path_[kPathCap] = {}, name_[260] = {}, size_s_[40] = {}, date_[32] = {}, type_[24] = {};
    bool ok_ = false, is_dir_ = false;
    uint64_t size_ = 0;
};

}  // namespace

Screen *make_text_view(const char *path)
{
    TextView *v = new (std::nothrow) TextView();
    if (!v) return nullptr;
    if (!v->load(path)) { delete v; return nullptr; }
    return v;
}

Screen *make_info_card(const char *path) { return new (std::nothrow) InfoCard(path); }

}  // namespace studio::files
