#include "notes_textarea.h"
#include <stdlib.h>
#include <string.h>

using namespace jx;

namespace school {

namespace {
constexpr int kNoWrapWidth = 1 << 28;

bool is_cont(unsigned char c) { return (c & 0xC0) == 0x80; }

// Length of a valid UTF-8 sequence starting at p (0 = invalid / truncated).
size_t valid_seq(const unsigned char *p, size_t avail)
{
    unsigned char c = p[0];
    if (c < 0x80) return 1;
    size_t l;
    if (c >= 0xC2 && c <= 0xDF) l = 2;
    else if (c >= 0xE0 && c <= 0xEF) l = 3;
    else if (c >= 0xF0 && c <= 0xF4) l = 4;
    else return 0;
    if (avail < l) return 0;
    for (size_t i = 1; i < l; i++)
        if (!is_cont(p[i])) return 0;
    if (c == 0xE0 && p[1] < 0xA0) return 0;   // overlong
    if (c == 0xF0 && p[1] < 0x90) return 0;
    if (c == 0xF4 && p[1] > 0x8F) return 0;
    return l;
}
}  // namespace

TextArea::TextArea(size_t capacity, int max_lines) : cap_(capacity > 60000 ? 60000 : capacity), max_lines_(max_lines)
{
    if (max_lines_ < 4) max_lines_ = 4;
    buf_ = (char *)malloc(cap_ + 1);
    starts_ = (uint16_t *)malloc(sizeof(uint16_t) * (size_t)max_lines_);
    if (buf_) buf_[0] = 0;
    if (starts_) starts_[0] = 0;
    memset(ascii_, 0, sizeof ascii_);
}

TextArea::~TextArea()
{
    free(buf_);
    free(starts_);
}

// ------------------------------------------------------------------ configuration
void TextArea::set_font(const Font *f)
{
    if (f == font_) return;
    font_ = f;
    memset(ascii_, 0, sizeof ascii_);
    layout_dirty_ = true;
}

void TextArea::set_wrap(bool wrap)
{
    if (wrap == wrap_) return;
    wrap_ = wrap;
    layout_dirty_ = true;
}

void TextArea::set_view(int w, int h, int row_pitch, int text_dy)
{
    view_w_ = w < 16 ? 16 : w;
    view_h_ = h;
    pitch_ = row_pitch < 4 ? 4 : row_pitch;
    text_dy_ = text_dy;
    rows_ = view_h_ / pitch_;
    if (rows_ < 1) rows_ = 1;
}

// ------------------------------------------------------------------ metrics
size_t TextArea::seq_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if (c >= 0xF0) return 4;
    if (c >= 0xE0) return 3;
    if (c >= 0xC0) return 2;
    return 1;
}

size_t TextArea::prev_boundary(size_t off) const
{
    if (off == 0) return 0;
    do { off--; } while (off > 0 && is_cont((unsigned char)buf_[off]));
    return off;
}

size_t TextArea::next_boundary(size_t off) const
{
    if (off >= len_) return len_;
    size_t n = off + seq_len((unsigned char)buf_[off]);
    return n > len_ ? len_ : n;
}

int TextArea::char_w(size_t i, size_t l) const
{
    if (!font_) return 6;
    unsigned char c = (unsigned char)buf_[i];
    if (c == '\n') return 0;
    if (c >= 32 && c < 127) {
        uint8_t &a = const_cast<uint8_t &>(ascii_[c - 32]);
        if (!a) {
            int w = Canvas::textWidthN(*font_, buf_ + i, 1);
            a = (uint8_t)(w < 1 ? 1 : (w > 255 ? 255 : w));
        }
        return a;
    }
    return Canvas::textWidthN(*font_, buf_ + i, l);
}

int TextArea::width_between(size_t a, size_t b) const
{
    int w = 0;
    while (a < b) {
        size_t l = seq_len((unsigned char)buf_[a]);
        w += char_w(a, l);
        a += l;
    }
    return w;
}

// ------------------------------------------------------------------ layout cache
size_t TextArea::line_end_of(size_t s) const
{
    const int width = wrap_w_;
    int x = 0;
    size_t i = s, brk = s;
    while (i < len_) {
        unsigned char c = (unsigned char)buf_[i];
        if (c == '\n') return i + 1;
        size_t l = seq_len(c);
        int w = char_w(i, l);
        if (x + w > width && i > s && c != ' ') return brk > s ? brk : i;   // spaces may hang over the edge
        x += w;
        i += l;
        if (c == ' ') brk = i;
    }
    return len_;
}

void TextArea::rewrap_all()
{
    lines_overflow_ = false;
    nl_ = 0;
    size_t s = 0;
    for (;;) {
        if (nl_ >= max_lines_) { lines_overflow_ = true; break; }
        starts_[nl_++] = (uint16_t)s;
        size_t e = line_end_of(s);
        if (e <= s) break;
        if (e >= len_ && buf_[e - 1] != '\n') break;
        s = e;
    }
    if (nl_ < 1) nl_ = 1;
}

void TextArea::ensure_layout()
{
    int want = wrap_ ? (view_w_ - 2) : kNoWrapWidth;
    if (!layout_dirty_ && want == wrap_w_ && font_ == wrap_font_ && wrap_ == wrap_mode_) return;
    wrap_w_ = want;
    wrap_font_ = font_;
    wrap_mode_ = wrap_;
    layout_dirty_ = false;
    rewrap_all();
    if (cur_ > len_) cur_ = len_;
    ensure_visible();
}

int TextArea::line_of(size_t off) const
{
    int lo = 0, hi = nl_ - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) >> 1;
        if (starts_[mid] <= off) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

size_t TextArea::line_text_end(int line) const
{
    size_t s = starts_[line];
    size_t e = (line + 1 < nl_) ? starts_[line + 1] : len_;
    if (e > s && buf_[e - 1] == '\n') e--;
    return e;
}

size_t TextArea::last_caret(int line) const
{
    if (line >= nl_ - 1) return len_;
    size_t s = starts_[line], e = starts_[line + 1];
    if (e <= s) return s;
    size_t p = prev_boundary(e);
    return p < s ? s : p;
}

size_t TextArea::offset_at_x(int line, int x) const
{
    size_t pos = starts_[line], maxp = last_caret(line);
    int acc = 0;
    while (pos < maxp) {
        size_t l = seq_len((unsigned char)buf_[pos]);
        int w = char_w(pos, l);
        if (x < acc + w / 2) break;
        acc += w;
        pos += l;
    }
    return pos;
}

// ------------------------------------------------------------------ content
bool TextArea::set_text(const char *utf8, size_t n)
{
    if (!ok()) return false;
    len_ = 0;
    buf_[0] = 0;
    cur_ = 0;
    scroll_ = hscroll_ = 0;
    bool fits = true;
    const unsigned char *p = (const unsigned char *)utf8;
    size_t i = 0;
    while (i < n && fits) {
        unsigned char c = p[i];
        if (c == '\r') {
            i++;
            if (i < n && p[i] == '\n') continue;  // CRLF: the \n follows
            c = '\n';
            i--;                                  // lone CR counts as a newline (handled below, i++ again)
        }
        if (c == '\n') {
            if (len_ + 1 > cap_) { fits = false; break; }
            buf_[len_++] = '\n';
            i++;
        } else if (c == '\t') {
            if (len_ + (size_t)tab_spaces_ > cap_) { fits = false; break; }
            for (int k = 0; k < tab_spaces_; k++) buf_[len_++] = ' ';
            i++;
        } else if (c < 32 || c == 127) {
            i++;                                  // other control characters are dropped
        } else if (c < 0x80) {
            if (len_ + 1 > cap_) { fits = false; break; }
            buf_[len_++] = (char)c;
            i++;
        } else {
            size_t l = valid_seq(p + i, n - i);
            if (!l) {
                if (len_ + 1 > cap_) { fits = false; break; }
                buf_[len_++] = '?';
                i++;
            } else {
                if (len_ + l > cap_) { fits = false; break; }
                memcpy(buf_ + len_, p + i, l);
                len_ += l;
                i += l;
            }
        }
    }
    buf_[len_] = 0;
    if (!fits) {
        len_ = 0;
        buf_[0] = 0;
    }
    layout_dirty_ = true;
    ensure_layout();
    if (lines_overflow_) {  // too many lines for the cache: refuse like a size overflow
        len_ = 0;
        buf_[0] = 0;
        layout_dirty_ = true;
        ensure_layout();
        return false;
    }
    want_x_ = 0;
    return fits;
}

int TextArea::word_count() const
{
    int words = 0;
    bool in = false;
    for (size_t i = 0; i < len_; i++) {
        unsigned char c = (unsigned char)buf_[i];
        bool sp = c <= ' ';
        if (!sp && !in) words++;
        in = !sp;
    }
    return words;
}

bool TextArea::has_text() const
{
    for (size_t i = 0; i < len_; i++)
        if ((unsigned char)buf_[i] > ' ') return true;
    return false;
}

void TextArea::first_line(char *out, size_t cap) const
{
    if (!cap) return;
    size_t i = 0;
    while (i < len_ && (unsigned char)buf_[i] <= ' ') i++;
    size_t e = i;
    while (e < len_ && buf_[e] != '\n') e++;
    while (e > i && (unsigned char)buf_[e - 1] <= ' ') e--;
    size_t n = e - i;
    if (n > cap - 1) {
        n = cap - 1;
        while (n > 0 && is_cont((unsigned char)buf_[i + n])) n--;   // do not cut a character in half
    }
    memcpy(out, buf_ + i, n);
    out[n] = 0;
}

// ------------------------------------------------------------------ editing core
bool TextArea::edit(size_t pos, size_t rem, const char *ins, size_t ilen)
{
    if (!ok()) return false;
    if (read_only_) return false;
    ensure_layout();
    if (len_ - rem + ilen > cap_) { full_hit_ = true; return false; }
    int nnl = 0;
    for (size_t i = 0; i < ilen; i++)
        if (ins[i] == '\n') nnl++;
    if (nl_ + nnl + 4 > max_lines_) { full_hit_ = true; return false; }

    const int lo = line_of(pos);
    const int L0 = lo > 0 ? lo - 1 : 0;

    memmove(buf_ + pos + ilen, buf_ + pos + rem, len_ - pos - rem);
    if (ilen) memcpy(buf_ + pos, ins, ilen);
    len_ = len_ - rem + ilen;
    buf_[len_] = 0;
    const int d = (int)ilen - (int)rem;
    const size_t edit_end = pos + ilen;

    // Phase 1: re-wrap from the line before the edit until the new line starts line up with old ones again.
    uint16_t tmp[48];
    int m = 0, j = L0, tail = -1;
    bool fallback = false;
    size_t s = starts_[L0];
    for (;;) {
        size_t e = line_end_of(s);
        if (e <= s) break;
        if (e >= len_ && buf_[e - 1] != '\n') break;   // that was the last line
        if (e >= edit_end) {
            long old = (long)e - d;
            while (j < nl_ && (long)starts_[j] < old) j++;
            if (j < nl_ && (long)starts_[j] == old) { tail = j; break; }
        }
        if (m >= 48) { fallback = true; break; }
        tmp[m++] = (uint16_t)e;
        s = e;
    }
    if (!fallback) {
        int ntail = tail >= 0 ? nl_ - tail : 0;
        int total = L0 + 1 + m + ntail;
        if (total > max_lines_) fallback = true;
        else {
            if (ntail) {
                memmove(&starts_[L0 + 1 + m], &starts_[tail], sizeof(uint16_t) * (size_t)ntail);
                for (int k = 0; k < ntail; k++) starts_[L0 + 1 + m + k] = (uint16_t)((int)starts_[L0 + 1 + m + k] + d);
            }
            memcpy(&starts_[L0 + 1], tmp, sizeof(uint16_t) * (size_t)m);
            nl_ = total;
        }
    }
    if (fallback) rewrap_all();

    cur_ = edit_end;
    after_move(false);
    wake_cursor();
    return true;
}

bool TextArea::insert(const char *utf8, size_t n)
{
    if (!n) return true;
    const unsigned char *p = (const unsigned char *)utf8;
    for (size_t i = 0; i < n;) {
        if (p[i] < 32 && p[i] != '\n') return false;
        if (p[i] == 127) return false;
        size_t l = valid_seq(p + i, n - i);
        if (!l) return false;
        i += l;
    }
    return edit(cur_, 0, utf8, n);
}

bool TextArea::newline() { return edit(cur_, 0, "\n", 1); }

bool TextArea::backspace()
{
    if (cur_ == 0) return false;
    size_t p = prev_boundary(cur_);
    return edit(p, cur_ - p, "", 0);
}

bool TextArea::del()
{
    if (cur_ >= len_) return false;
    size_t n = next_boundary(cur_);
    return edit(cur_, n - cur_, "", 0);
}

bool TextArea::insert_tab()
{
    char sp[8];
    int n = tab_spaces_;
    memset(sp, ' ', sizeof sp);
    return edit(cur_, 0, sp, (size_t)n);
}

// ------------------------------------------------------------------ movement
void TextArea::after_move(bool keep_want)
{
    ensure_layout();
    if (!keep_want) want_x_ = width_between(starts_[line_of(cur_)], cur_);
    ensure_visible();
}

void TextArea::set_cursor(size_t off)
{
    if (off > len_) off = len_;
    while (off > 0 && off < len_ && is_cont((unsigned char)buf_[off])) off--;
    cur_ = off;
    after_move(false);
}

void TextArea::left()
{
    cur_ = prev_boundary(cur_);
    after_move(false);
    wake_cursor();
}

void TextArea::right()
{
    cur_ = next_boundary(cur_);
    after_move(false);
    wake_cursor();
}

void TextArea::up(int lines)
{
    ensure_layout();
    int l = line_of(cur_), t = l - lines;
    if (t < 0) {
        cur_ = 0;
        after_move(false);
    } else {
        cur_ = offset_at_x(t, want_x_);
        after_move(true);
    }
    wake_cursor();
}

void TextArea::down(int lines)
{
    ensure_layout();
    int l = line_of(cur_), t = l + lines;
    if (t > nl_ - 1) {
        cur_ = len_;
        after_move(false);
    } else {
        cur_ = offset_at_x(t, want_x_);
        after_move(true);
    }
    wake_cursor();
}

void TextArea::page(int dir)
{
    ensure_layout();
    int row = line_of(cur_) - scroll_;
    int n = rows_ > 2 ? rows_ - 1 : 1;
    if (dir < 0) up(n);
    else down(n);
    scroll_ = line_of(cur_) - row;   // keep the cursor on the same screen row
    ensure_visible();
}

void TextArea::line_start()
{
    ensure_layout();
    cur_ = starts_[line_of(cur_)];
    after_move(false);
    wake_cursor();
}

void TextArea::line_end()
{
    ensure_layout();
    cur_ = last_caret(line_of(cur_));
    after_move(false);
    wake_cursor();
}

void TextArea::word_left()
{
    size_t p = cur_;
    while (p > 0 && (unsigned char)buf_[prev_boundary(p)] <= ' ') p = prev_boundary(p);
    while (p > 0 && (unsigned char)buf_[prev_boundary(p)] > ' ') p = prev_boundary(p);
    cur_ = p;
    after_move(false);
    wake_cursor();
}

void TextArea::word_right()
{
    size_t p = cur_;
    while (p < len_ && (unsigned char)buf_[p] > ' ') p = next_boundary(p);
    while (p < len_ && (unsigned char)buf_[p] <= ' ') p = next_boundary(p);
    cur_ = p;
    after_move(false);
    wake_cursor();
}

void TextArea::doc_start()
{
    cur_ = 0;
    after_move(false);
    wake_cursor();
}

void TextArea::doc_end()
{
    cur_ = len_;
    after_move(false);
    wake_cursor();
}

void TextArea::ensure_visible()
{
    if (!ok()) return;
    int cl = line_of(cur_);
    int ctx = rows_ >= 6 ? 2 : (rows_ >= 3 ? 1 : 0);
    if (cl < scroll_ + ctx) scroll_ = cl - ctx;
    if (cl > scroll_ + rows_ - 1 - ctx) scroll_ = cl - (rows_ - 1 - ctx);
    int maxs = nl_ - rows_;
    if (scroll_ > maxs) scroll_ = maxs;
    if (scroll_ < 0) scroll_ = 0;
    if (cl < scroll_) scroll_ = cl;
    if (cl > scroll_ + rows_ - 1) scroll_ = cl - rows_ + 1;
    if (!wrap_) {
        int x = width_between(starts_[cl], cur_);
        int w = view_w_ - 4;
        if (x < hscroll_ + 8) hscroll_ = x - 24;
        if (x > hscroll_ + w - 8) hscroll_ = x - w + 24;
        if (hscroll_ < 0) hscroll_ = 0;
    } else {
        hscroll_ = 0;
    }
}

// ------------------------------------------------------------------ keys
TextArea::KeyResult TextArea::handle_key(const KeyEvent &e)
{
    if (!(e.flags & (KF_DOWN | KF_REPEAT))) return KeyResult::Ignored;
    const bool shift = e.mods & MOD_SHIFT, ctrl = e.mods & MOD_CTRL, alt = e.mods & (MOD_ALT | MOD_OPT);
    auto edited = [&](bool ok_) {
        if (ok_) return KeyResult::Edited;
        if (read_only_) return KeyResult::ReadOnly;
        return KeyResult::Full;
    };
    switch (e.key) {
        case K_UP:
            if (ctrl) doc_start();
            else if (shift) page(-1);
            else up();
            return KeyResult::Moved;
        case K_DOWN:
            if (ctrl) doc_end();
            else if (shift) page(1);
            else down();
            return KeyResult::Moved;
        case K_LEFT:
            if (ctrl) word_left();
            else if (alt) line_start();
            else left();
            return KeyResult::Moved;
        case K_RIGHT:
            if (ctrl) word_right();
            else if (alt) line_end();
            else right();
            return KeyResult::Moved;
        case K_ENTER: return edited(newline());
        case K_BACKSPACE:
            if (!read_only_ && cur_ == 0) return KeyResult::Moved;
            return edited(backspace());
        case K_DEL:
            if (!read_only_ && cur_ >= len_) return KeyResult::Moved;
            return edited(del());
        case K_TAB: return edited(insert_tab());
        default: break;
    }
    if (e.ch >= 32 && e.ch < 127 && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN))) {
        char c = e.ch;
        return edited(edit(cur_, 0, &c, 1));
    }
    return KeyResult::Ignored;
}

bool TextArea::tick(uint32_t dt_ms)
{
    if (idle_ms_ < 3600000u) idle_ms_ += dt_ms;
    bool on = idle_ms_ < 700 ? true : (((idle_ms_ - 700) / 530) & 1) != 0;
    if (on == blink_on_) return false;
    blink_on_ = on;
    return true;
}

// ------------------------------------------------------------------ drawing
void TextArea::draw(Canvas &c, Rect box, Color text, Color cursor)
{
    if (!ok() || !font_) return;
    ensure_layout();
    ensure_visible();
    c.pushClip(box);
    for (int r = 0; r < rows_; r++) {
        int line = scroll_ + r;
        if (line >= nl_) break;
        size_t s = starts_[line], e = line_text_end(line);
        if (e <= s) continue;
        int y = box.y + r * pitch_ + text_dy_;
        if (wrap_) {
            c.textN(*font_, box.x, y, buf_ + s, e - s, text);
        } else {
            // only the characters that can be seen: skip what scrolled off to the left, stop at the right edge
            size_t i = s;
            int acc = 0;
            while (i < e) {
                size_t l = seq_len((unsigned char)buf_[i]);
                int w = char_w(i, l);
                if (acc + w > hscroll_) break;
                acc += w;
                i += l;
            }
            size_t j = i;
            int acc2 = acc;
            while (j < e && acc2 < hscroll_ + view_w_) {
                size_t l = seq_len((unsigned char)buf_[j]);
                acc2 += char_w(j, l);
                j += l;
            }
            if (j > i) c.textN(*font_, box.x + acc - hscroll_, y, buf_ + i, j - i, text);
        }
    }
    if (blink_on_) {
        int cl = line_of(cur_);
        int r = cl - scroll_;
        if (r >= 0 && r < rows_) {
            int x = box.x + width_between(starts_[cl], cur_) - hscroll_;
            int y = box.y + r * pitch_ + text_dy_ + 2;
            int h = font_->line_height - 4;
            if (h < 6) h = 6;
            c.fillRect(x, y, 2, h, cursor);
        }
    }
    c.popClip();
}

}  // namespace school
