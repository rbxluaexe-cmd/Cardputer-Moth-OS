// TextArea: a reusable multi-line UTF-8 text editor widget (word wrap or no-wrap, monospace or proportional
// font, blinking cursor, remembered column, incremental re-wrap). Written for the SCHOOL Notes app and meant to
// be reused by the STUDIO code editor. Platform-free: draws through jx::Canvas, edits a fixed buffer.
//
// Model
//   * text lives in one heap buffer of `capacity` bytes (always valid UTF-8, always NUL terminated);
//   * a cache of visual line starts (uint16_t, max_lines of them) is kept in sync by every edit, which only
//     re-wraps from the edited line until the old and new wrapping agree again (usually 1-3 lines);
//   * the cursor is a byte offset that always sits on a character boundary; `want_x` is the pixel column that
//     Up/Down try to keep.
//   * drawing visits only the visible rows.
// Usage: set_font / set_wrap / set_view(width, height, row_pitch) before use (the view is the text rectangle
// that draw() later receives), set_text(), then feed key events to handle_key() and call tick(dt) each update.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "jx_gfx.h"
#include "jx_keys.h"

namespace school {

class TextArea {
public:
    enum class KeyResult : uint8_t { Ignored, Moved, Edited, Full, ReadOnly };

    // capacity: max text bytes (<= 60000). max_lines: size of the visual line cache (2 bytes each).
    TextArea(size_t capacity, int max_lines);
    ~TextArea();
    TextArea(const TextArea &) = delete;
    TextArea &operator=(const TextArea &) = delete;
    bool ok() const { return buf_ && starts_; }

    // ---- configuration (cheap; the re-wrap happens lazily) ----
    void set_font(const jx::Font *f);          // proportional or monospace, anything the Canvas can draw
    void set_wrap(bool wrap);                  // false = one visual line per text line + horizontal scroll
    void set_tab_spaces(int n) { tab_spaces_ = n < 1 ? 1 : (n > 8 ? 8 : n); }  // inserted by Tab
    // View: w x h pixels of text area, row_pitch = distance between rows, text_dy = where the font's line box
    // starts inside a row (so text can sit on ruled lines). Call again whenever the geometry changes.
    void set_view(int w, int h, int row_pitch, int text_dy = 0);
    void set_read_only(bool ro) { read_only_ = ro; }
    bool read_only() const { return read_only_; }

    // ---- content ----
    // Replaces everything. Normalises (drops \r and control characters, tabs -> spaces, invalid UTF-8 -> '?').
    // Returns false (and keeps the buffer empty) if the normalised text does not fit.
    bool set_text(const char *utf8, size_t n);
    const char *text() const { return buf_ ? buf_ : ""; }
    size_t size() const { return len_; }
    size_t capacity() const { return cap_; }
    bool full() const { return len_ >= cap_; }
    int line_count() { ensure_layout(); return nl_; }
    size_t line_start(int i) { ensure_layout(); return i < 0 ? 0 : (i >= nl_ ? len_ : starts_[i]); }  // byte offset of a visual line
    int word_count() const;
    // First non-empty line, trimmed, cut at a character boundary to fit `cap` bytes (including the NUL).
    void first_line(char *out, size_t cap) const;
    bool has_text() const;                      // any non-blank character

    // ---- cursor ----
    size_t cursor() const { return cur_; }
    void set_cursor(size_t off);                // snaps to a character boundary
    void move_to_end() { set_cursor(len_); }
    int cursor_line() { ensure_layout(); return line_of(cur_); }

    // ---- editing (all return false when refused: full or read-only) ----
    bool insert(const char *utf8, size_t n);    // at the cursor; refuses invalid UTF-8
    bool newline();
    bool backspace();                           // one character left of the cursor
    bool del();                                 // one character right of the cursor
    bool insert_tab();                          // tab_spaces spaces

    // ---- movement ----
    void left();
    void right();
    void up(int lines = 1);
    void down(int lines = 1);
    void page(int dir);                         // -1 / +1
    void line_start();
    void line_end();
    void word_left();
    void word_right();
    void doc_start();
    void doc_end();

    // Full key handling (printable characters, Enter, Backspace, Del, Tab, Fn+arrows, Shift = page,
    // Ctrl+arrows = words / document, Alt+Left/Right = line start/end). Esc is NOT consumed.
    KeyResult handle_key(const jx::KeyEvent &e);

    // Blink + "steady while typing". Returns true when the cursor visibility changed (redraw needed).
    bool tick(uint32_t dt_ms);
    void wake_cursor() { idle_ms_ = 0; blink_on_ = true; }

    // Draws the visible rows into `box` (the same rectangle geometry that was given to set_view).
    void draw(jx::Canvas &c, jx::Rect box, jx::Color text, jx::Color cursor);

    int rows() const { return rows_; }
    int first_visible_line() const { return scroll_; }
    // true once an insert was refused for lack of room since the last call (for a "Note is full" message)
    bool take_full_flag() { bool f = full_hit_; full_hit_ = false; return f; }

private:
    // layout
    void ensure_layout();
    void rewrap_all();
    size_t line_end_of(size_t s) const;          // end (exclusive) of the visual line starting at s
    int line_of(size_t off) const;
    size_t line_text_end(int line) const;        // end of the visible characters (without \n)
    size_t last_caret(int line) const;           // right-most caret offset on that line
    // metrics
    int char_w(size_t i, size_t l) const;
    int width_between(size_t a, size_t b) const;
    size_t offset_at_x(int line, int x) const;
    static size_t seq_len(unsigned char lead);
    size_t prev_boundary(size_t off) const;
    size_t next_boundary(size_t off) const;
    // editing core
    bool edit(size_t pos, size_t rem, const char *ins, size_t ilen);
    void after_move(bool keep_want);
    void ensure_visible();

    char *buf_ = nullptr;
    size_t cap_ = 0, len_ = 0, cur_ = 0;
    uint16_t *starts_ = nullptr;
    int max_lines_ = 0, nl_ = 1;
    const jx::Font *font_ = nullptr;
    bool wrap_ = true;
    int tab_spaces_ = 2;
    bool read_only_ = false;
    // view
    int view_w_ = 200, view_h_ = 100, pitch_ = 17, text_dy_ = 0, rows_ = 5;
    int wrap_w_ = 200;                           // width the cache was built for
    const jx::Font *wrap_font_ = nullptr;
    bool wrap_mode_ = true;
    bool layout_dirty_ = true;
    uint8_t ascii_[96];                          // advance cache for ' '..'~' (0 = not measured yet)
    // cursor / scroll
    int want_x_ = 0;
    int scroll_ = 0, hscroll_ = 0;
    uint32_t idle_ms_ = 0;
    bool blink_on_ = true, full_hit_ = false, lines_overflow_ = false;
};

}  // namespace school
