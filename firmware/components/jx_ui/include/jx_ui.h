// JANUS UI framework: screens, a navigation stack with animated transitions, themes, status bar.
// Platform-free (builds in the PC simulator). The device main loop lives in ui_device.cpp.
//
// Drawing contract: every Screen draws ONLY inside the `area` rect it is given and relative to
// area.x / area.y (during transitions the area is offset off-screen and clipped). The framework
// redraws the whole screen when anything is invalidated; the display driver only pushes dirty rows.
#pragma once
#include <stdint.h>
#include "jx_gfx.h"
#include "jx_keys.h"

namespace jx::ui {

// ---------------- easing ----------------
enum class Ease : uint8_t { Linear, OutCubic, InOutCubic, OutBack, OutQuint, Spring };
float ease(Ease e, float t);            // t in [0,1]
float lerp(float a, float b, float t);

// A tween on one float, advanced by Screen::update (or anything with a dt).
struct Tween {
    float from = 0, to = 0, value = 0;
    uint16_t dur_ms = 200, t_ms = 0;
    Ease e = Ease::OutCubic;
    void start(float target, uint16_t ms, Ease ease_fn);  // from = current value
    void snap(float v) { from = to = value = v; t_ms = dur_ms; }
    bool step(uint32_t dt_ms);          // returns true while still moving
    bool done() const { return t_ms >= dur_ms; }
};

// ---------------- theme ----------------
enum class IconStyle : uint8_t { Line, Solid };
struct Theme {
    const char *id;                     // "menu", "school", "studio"
    Color bg, bg2;                      // background (bg2 = subtle pattern/second tone)
    Color surface, surface2;            // cards / pressed cards
    Color text, text_dim, line;
    Color accent, accent2, on_accent;   // highlight colors and text on them
    Color ok, warn, danger;
    const Font *f_small, *f_body, *f_bold, *f_title, *f_clock, *f_mono, *f_status;
    uint8_t radius;                     // card corner radius
    uint8_t status_h;                   // status bar height (px)
    uint16_t anim_ms;                   // standard transition time
    Ease ease, ease_pop;                // standard / playful easing
    IconStyle icons;
    bool ui_sounds_default;
    // Optional background painter (grid, paper texture...). nullptr = flat bg.
    void (*paint_bg)(Canvas &c, Rect r, uint32_t t_ms);
};
void set_theme(const Theme *t);
const Theme &theme();

// ---------------- status bar data (filled by the platform each second) ----------------
struct Status {
    char time[8];          // "07:05"
    char ampm[3];          // "" in 24 h mode
    uint8_t battery;       // 0..100
    bool charging, usb;
    bool wifi;             // connected
    bool alarm;            // an alarm is armed
    bool timer;            // the countdown timer is running
    bool sd;               // card mounted
    bool time_valid;
    bool muted;
};
void set_status(const Status &s);
const Status &status();

// ---------------- screens ----------------
class Screen {
public:
    virtual ~Screen() = default;
    virtual void enter() {}                         // became the top screen
    virtual void leave() {}                         // another screen covers it or it is popped
    virtual bool key(const KeyEvent &e) { (void)e; return false; }  // true = consumed
    virtual void update(uint32_t dt_ms) { (void)dt_ms; }
    virtual void draw(Canvas &c, Rect area) = 0;
    virtual bool fullscreen() const { return false; }    // true: no status bar
    virtual bool animating() const { return false; }     // true: keep redrawing every frame
    // A slow animation (not animating()): call update() again within this many ms; 0 = no need (the loop
    // otherwise sleeps until a key or the next second). update() calls invalidate() when it wants a frame.
    virtual uint32_t wake_in_ms() const { return 0; }
    virtual const char *title() const { return nullptr; } // optional title in the status bar
    virtual bool modal() const { return false; }          // drawn over the screen below (dialogs)
    void invalidate();
};

enum class Transition : uint8_t { None, Slide, SlideUp, Fade, Zoom };
void push(Screen *s, Transition t = Transition::Slide);  // takes ownership
void pop(Transition t = Transition::Slide);               // deletes the popped screen
void replace(Screen *s, Transition t = Transition::Fade); // pop + push
void pop_to_root();
Screen *top();
int depth();
void toast(const char *msg, uint16_t ms = 1800);
void request_redraw();
bool needs_frame();                     // something is animating or invalid
uint32_t wake_in_ms();                  // the top screen's wake_in_ms() (0 = none)

// Handle one key without drawing (the device loop feeds every queued key, then draws one frame).
void feed(const KeyEvent &k);

// One UI step: feed a key (or nullptr), advance animations by dt, draw if needed.
// Returns true if the canvas was redrawn. Used by the device loop and the simulator.
bool step(Canvas &c, const KeyEvent *key, uint32_t dt_ms, uint32_t now_ms);

// Global key hook (G0 long-press power menu, etc.). Return true to consume.
using KeyHook = bool (*)(const KeyEvent &e);
void set_key_hook(KeyHook h);

// ---------------- marquee ----------------
// One line that is the main content and may be too long for its box (x = left edge, w = width): drawn with
// Canvas::textClip, and when it does not fit it scrolls: a pause at the start, a glide left at ~30 px/s until
// its end is fully visible, a pause, then back to the start. A key press or a screen change restarts it, and it
// rests at the start after `loops` rounds (0 = it keeps going). Frames are only requested while it moves.
int draw_marquee(Canvas &c, const Font &f, int x, int y, int w, const char *s, Color col, Align a = Align::Left,
                 uint8_t alpha = 255, int loops = 3);
// The clock passed to the last step() (ms).
uint32_t now_ms();
// Time (same clock) at which a marquee needs its next frame, or 0 when none: the device loop must not sleep past it.
uint32_t next_frame_due();

// ---------------- shared drawing helpers (theme-aware) ----------------
void draw_status_bar(Canvas &c, Rect r);
void draw_battery(Canvas &c, int x, int y, uint8_t pct, bool charging, Color fg);
void draw_bg(Canvas &c, Rect r, uint32_t t_ms);  // theme background

}  // namespace jx::ui
