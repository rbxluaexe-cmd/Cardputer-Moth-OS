// JANUS widgets: list, carousel, dialog, text input, pickers and small drawing helpers.
// All of them read jx::ui::theme() at draw time, so the same code renders as SCHOOL (calm, thin, soft)
// or STUDIO (bold, chunky, snappy). Platform-free; no heap use after construction.
//
// Ownership: screens are pushed with ui::push(new XScreen(...)); the framework deletes them on pop.
// Screens that "finish" (dialog, text input, pickers) pop themselves BEFORE calling the user callback,
// so a callback may push another screen right away. Never touch the screen after the callback.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "jx_icons.h"
#include "jx_ui.h"

namespace jx::ui {

// ------------------------------------------------------------------------------------------
// key helpers
// ------------------------------------------------------------------------------------------
// nav_of() that also honours auto-repeat events (KF_REPEAT without KF_DOWN) for the four arrows only.
inline Nav nav_rep(const KeyEvent &e, bool text_mode = false)
{
    if (e.flags & KF_DOWN) return nav_of(e, text_mode);
    if (e.flags & KF_REPEAT) {
        KeyEvent d = e;
        d.flags = (uint8_t)(d.flags | KF_DOWN);
        Nav n = nav_of(d, text_mode);
        if (n == Nav::Up || n == Nav::Down || n == Nav::Left || n == Nav::Right) return n;
    }
    return Nav::None;
}

// ------------------------------------------------------------------------------------------
// small drawing helpers (theme aware)
// ------------------------------------------------------------------------------------------
constexpr int kSwitchW = 26, kSwitchH = 14;
// Toggle switch with its top-left at (x,y). anim: 0 (off) .. 1 (on); pass < 0 to use `on`.
// on_accent: the switch sits on a selected (accent coloured) row.
void draw_switch(Canvas &c, int x, int y, bool on, float anim = -1.0f, bool on_accent = false);
// Progress / level bar inside r (v = 0..1).
void draw_progress_bar(Canvas &c, Rect r, float v);
// Busy spinner centred at (cx,cy), radius r px, t in seconds.
void draw_spinner(Canvas &c, float cx, float cy, float r, float t);
// A key cap with a label, e.g. draw_key_hint(c, x, y, "ENTER", "open"). `key` may be a string of arrow tokens
// ("^v", "<>", "^", ...) which draw arrow caps. (x,y) = top-left; returns the width used. Height is 14.
int draw_key_hint(Canvas &c, int x, int y, const char *key, const char *label);
int key_hint_width(const char *key, const char *label);
constexpr int kKeyHintH = 14;
struct KeyHint { const char *key; const char *label; };
// Draws a centred row of hints whose top edge is y. Returns the total width.
int draw_key_hints(Canvas &c, Rect area, int y, const KeyHint *h, int n);
// A one-line hint made of parts joined by "  ·  " (most important first), e.g. "ENTER done  ·  ESC close".
// When it is too wide for [x, x+w) whole parts are dropped from the end; it is never cut with "...".
// y is the line top; a aligns the line in the box. Returns the width drawn.
int draw_hint_line(Canvas &c, const Font &f, int x, int y, int w, const char *text, Color col, Align a = Align::Center);
// Main text in a box (a title, a reminder): one line when it fits, else wrapped on as many lines as the box
// holds (centred vertically in it); when even that is not enough, one line in the middle that scrolls
// (draw_marquee, `loops` rounds, 0 = for ever). Never "...". Returns the number of lines drawn.
int draw_text_lines(Canvas &c, const Font &f, Rect box, const char *text, Color col, Align a = Align::Center, int loops = 3);
// Small chevron (dir 0 right, 1 left, 2 up, 3 down) centred on (cx,cy), s = half extent in px.
void draw_chevron(Canvas &c, float cx, float cy, float s, Color col, int dir, float width = 1.5f);

// ------------------------------------------------------------------------------------------
// ListScreen
// ------------------------------------------------------------------------------------------
enum class ItemKind : uint8_t { Action, Submenu, Toggle, Value };

class ListScreen : public Screen {
public:
    using SelectFn = void (*)(void *ctx, int index);
    using ToggleFn = void (*)(void *ctx, int index, bool on);
    using AdjustFn = void (*)(void *ctx, int index, int dir);  // Left/Right on a Value item (dir -1 / +1)
    using BackFn = bool (*)(void *ctx);                        // return true when handled (no pop)

    explicit ListScreen(const char *title, int capacity = 24);
    ~ListScreen() override;

    // Items. `label` must stay valid (string literal); `value` is copied (max 71 bytes; a long one fades, or scrolls on the focused row).
    int add(const char *label, ItemKind kind = ItemKind::Action, IconId icon = IconId::None, const char *value = nullptr);
    int add_toggle(const char *label, bool on, IconId icon = IconId::None);
    int add_value(const char *label, const char *value, IconId icon = IconId::None);
    int add_submenu(const char *label, IconId icon = IconId::None, const char *value = nullptr);
    void clear();

    void set_callbacks(void *ctx, SelectFn on_select, ToggleFn on_toggle = nullptr, AdjustFn on_adjust = nullptr);
    void set_back(BackFn fn) { back_ = fn; }

    // Live updates (safe to call while the screen is visible).
    void set_value(int index, const char *value);
    void set_label(int index, const char *label);
    void set_toggle(int index, bool on, bool animate = true);
    // A small colour chip (0xRRGGBB) drawn before the item's value, e.g. a colour setting. -1 = none.
    void set_swatch(int index, int32_t rgb);
    bool get_toggle(int index) const;
    void set_selected(int index, bool animate = false);
    int selected() const { return sel_; }
    int count() const { return n_; }

    // Screen
    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return anim_; }
    const char *title() const override { return title_; }

private:
    struct Item {
        const char *label;
        char value[72];
        IconId icon;
        ItemKind kind;
        bool on;
        float sw;        // switch animation 0..1
        int32_t swatch;  // 0xRRGGBB chip before the value, -1 = none
    };
    void move_to(int idx);
    void jump(int idx);
    void toggle(int idx);
    int row_h() const;
    int view_h() const;
    void ensure_visible(bool animate);
    void do_back();

    char title_[32];
    Item *items_ = nullptr;
    int cap_ = 0, n_ = 0, sel_ = 0;
    Tween hl_, scr_;
    bool anim_ = false;
    void *ctx_ = nullptr;
    SelectFn on_select_ = nullptr;
    ToggleFn on_toggle_ = nullptr;
    AdjustFn on_adjust_ = nullptr;
    BackFn back_ = nullptr;
};

// ------------------------------------------------------------------------------------------
// CarouselScreen: the home screen of each system
// ------------------------------------------------------------------------------------------
class CarouselScreen : public Screen {
public:
    using OpenFn = void (*)(void *ctx, int index);
    explicit CarouselScreen(int capacity = 12);
    ~CarouselScreen() override;

    int add(const char *label, const char *subtitle, IconId icon);  // strings are copied (23 / 31 bytes)
    void set_subtitle(int index, const char *subtitle);
    void set_on_open(void *ctx, OpenFn fn) { ctx_ = ctx; on_open_ = fn; }
    void select(int index, bool animate = false);
    int selected() const;
    int count() const { return n_; }

    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return true; }  // idle icon animation

private:
    struct Item {
        char label[24];
        char sub[32];
        IconId icon;
    };
    void go(int delta);
    void school(Canvas &c, Rect a);
    void studio(Canvas &c, Rect a);

    Item *items_ = nullptr;
    int cap_ = 0, n_ = 0;
    int cur_ = 0;  // unbounded target index (wraps through modulo)
    Tween pos_, press_;
    float sel_t_ = 0, t_ = 0;
    void *ctx_ = nullptr;
    OpenFn on_open_ = nullptr;
};

// ------------------------------------------------------------------------------------------
// DialogScreen: modal, 1-3 buttons
// ------------------------------------------------------------------------------------------
class DialogScreen : public Screen {
public:
    using ResultFn = void (*)(void *ctx, int choice);  // choice = button index, -1 = cancelled
    // `buttons` strings are copied (max 15 bytes each).
    DialogScreen(const char *title, const char *message, const char *const *buttons, int n_buttons,
                 ResultFn cb, void *ctx, int default_button = 0);
    ~DialogScreen() override;

    void enter() override;
    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return !open_.done() || !sel_.done(); }
    bool modal() const override { return true; }

private:
    void finish(int choice);
    char title_[32], btn_[3][16];
    char *msg_;                  // any length: a long message wraps and scrolls (Up/Down)
    int nbtn_, sel_i_;
    int scroll_ = 0, max_scroll_ = 0;
    ResultFn cb_;
    void *ctx_;
    Tween open_, sel_;
};

// ------------------------------------------------------------------------------------------
// TextInputScreen
// ------------------------------------------------------------------------------------------
class TextInputScreen : public Screen {
public:
    using DoneFn = void (*)(void *ctx, const char *text);
    using CancelFn = void (*)(void *ctx);
    // prompt shown above the field; initial may be nullptr; max_len <= 127.
    TextInputScreen(const char *prompt, const char *initial, int max_len, DoneFn done, CancelFn cancel, void *ctx,
                    bool password = false, const char *placeholder = nullptr);

    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    const char *text() const { return buf_; }

private:
    void insert(char ch);
    void erase(int at);
    bool blink_on() const;
    char prompt_[48], hint_[32], buf_[128];
    int len_ = 0, cur_ = 0, max_ = 32;
    bool pw_ = false, last_blink_ = true, revealing_ = false;
    uint32_t t_ms_ = 0, last_key_ms_ = 0, last_type_ms_ = 0;
    DoneFn done_;
    CancelFn cancel_;
    void *ctx_;
};

// ------------------------------------------------------------------------------------------
// Pickers
// ------------------------------------------------------------------------------------------
class TimePickerScreen : public Screen {
public:
    using DoneFn = void (*)(void *ctx, int hour, int minute);
    using CancelFn = void (*)(void *ctx);
    TimePickerScreen(const char *title, int hour, int minute, DoneFn done, CancelFn cancel, void *ctx, int minute_step = 1);

    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return anim_; }
    const char *title() const override { return title_; }

private:
    void change(int dir);
    char title_[32];
    int val_[2], max_[2], step_, focus_ = 0, typed_ = 0;
    char old_[2][3];
    int roll_dir_[2] = {0, 0};
    Tween roll_[2], focus_t_;
    bool anim_ = false;
    DoneFn done_;
    CancelFn cancel_;
    void *ctx_;
};

class DaysPickerScreen : public Screen {
public:
    using DoneFn = void (*)(void *ctx, uint8_t mask);  // bit 0 = Monday ... bit 6 = Sunday
    using CancelFn = void (*)(void *ctx);
    DaysPickerScreen(const char *title, uint8_t mask, DoneFn done, CancelFn cancel, void *ctx);

    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return anim_; }
    const char *title() const override { return title_; }

private:
    void flip(int d);
    char title_[32];
    uint8_t mask_;
    int focus_ = 0;
    float on_[7];
    Tween focus_t_;
    bool anim_ = false;
    DoneFn done_;
    CancelFn cancel_;
    void *ctx_;
};

class NumberPickerScreen : public Screen {
public:
    using DoneFn = void (*)(void *ctx, int value);
    using CancelFn = void (*)(void *ctx);
    NumberPickerScreen(const char *title, int value, int min, int max, int step, const char *suffix,
                       DoneFn done, CancelFn cancel, void *ctx);

    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return anim_; }
    const char *title() const override { return title_; }

private:
    void change(int delta);
    char title_[32], suffix_[8], old_[14];
    int val_, min_, max_, step_, roll_dir_ = 0;
    Tween roll_, bar_;
    bool anim_ = false;
    DoneFn done_;
    CancelFn cancel_;
    void *ctx_;
};


// ------------------------------------------------------------------------------------------
// ColourPickerScreen: a colour as 0xRRGGBB, from named presets or three 0-255 channel sliders
// ------------------------------------------------------------------------------------------
// Up/Down move between the R, G, B sliders and the preset chips. On a slider Left/Right change the channel
// (hold to repeat, faster the longer it is held) and digits type the value (0-255); on the chips Left/Right pick
// a preset. Every change calls `preview` at once (show it live, e.g. on the LED). ENTER calls `done`; ESC (or
// the screen going away any other way, e.g. G0 home) calls `preview` with the starting colour, then `cancel`.
class ColourPickerScreen : public Screen {
public:
    struct Preset { const char *name; uint32_t rgb; };  // static strings
    using PreviewFn = void (*)(void *ctx, uint32_t rgb);
    using DoneFn = void (*)(void *ctx, uint32_t rgb);
    using CancelFn = void (*)(void *ctx);
    // `presets` must stay valid while the screen exists (a static table); at most 12 are shown.
    ColourPickerScreen(const char *title, uint32_t rgb, const Preset *presets, int n_presets, PreviewFn preview,
                       DoneFn done, CancelFn cancel, void *ctx);
    ~ColourPickerScreen() override;

    void enter() override;
    bool key(const KeyEvent &e) override;
    void update(uint32_t dt_ms) override;
    void draw(Canvas &c, Rect area) override;
    bool animating() const override { return anim_; }
    const char *title() const override { return title_; }
    uint32_t colour() const { return rgb_; }
    int focus() const { return focus_; }  // 0..2 = R, G, B; 3 = presets

private:
    void set(uint32_t rgb, bool animate = true);
    void set_channel(int ch, int v);
    void move_focus(int to);
    int preset_of(uint32_t rgb) const;
    void finish(bool ok);
    char title_[32];
    uint32_t rgb_, orig_;
    const Preset *pre_;
    int npre_, focus_ = 3, chip_ = 0;
    int rep_ = 0;             // auto-repeat count of the held arrow (acceleration)
    int typed_ = 0, ntyped_ = 0;  // digits typed into the focused channel
    bool finished_ = false, anim_ = false;
    Tween knob_[3], focus_t_, chip_t_;
    PreviewFn preview_;
    DoneFn done_;
    CancelFn cancel_;
    void *ctx_;
};

}  // namespace jx::ui
