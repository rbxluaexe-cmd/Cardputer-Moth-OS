// STUDIO Lab: shared pieces (platform port, base screen, small drawing helpers).
#pragma once
#include <stdint.h>
#include <stdio.h>
#include "jx_gfx.h"
#include "jx_ui.h"
#include "jx_widgets.h"

namespace studio::lab {

// ---- platform port (lab_port.cpp on the device, tools/sim/lab_stub.cpp in the simulator) ----
using TaskFn = void (*)(void *);
void spawn(TaskFn fn, void *arg, const char *name, uint32_t stack);   // run fn once on its own task, fire and forget
struct Loop;
Loop *loop_start(TaskFn step, void *arg, const char *name, uint32_t stack);  // call step() over and over on a task
void loop_stop(Loop *l);                                              // returns when step() no longer runs
void sleep_ms(uint32_t ms);                                           // for worker steps with nothing to do
uint32_t ms();                                                        // same clock as BleDev first_ms / last_ms

// ---- experiments ----
jx::ui::Screen *make_wifi();
jx::ui::Screen *make_ble();
jx::ui::Screen *make_ir();
jx::ui::Screen *make_motion();
jx::ui::Screen *make_sound();
jx::ui::Screen *make_grove();
jx::ui::Screen *make_i2c();

// Base of every experiment: status-bar title, and a power hold while it is open (so the device stays awake).
class Exp : public jx::ui::Screen {
public:
    explicit Exp(const char *title);
    ~Exp() override;
    const char *title() const override { return title_; }
    void update(uint32_t dt) override;      // derived screens call Exp::update(dt) first
protected:
    void foot(jx::Canvas &c, jx::Rect a, const jx::ui::KeyHint *h, int n);  // key hints, or the one-time note

    void set_title(const char *t);
    void once(int id, const char *msg);   // a hardware truth, shown once per power-up
    char title_[28];
    const char *note_ = nullptr;
    uint32_t note_ms_ = 0;
};

constexpr int kFootY = 104;               // top of the key hints inside the content area (area height 119)
void hints(jx::Canvas &c, jx::Rect a, const jx::ui::KeyHint *h, int n);
// A message card with a lead line (head) and a wrapped explanation (sub).
void card(jx::Canvas &c, jx::Rect a, jx::ui::IconId ic, const char *head, const char *sub, jx::Color headcol);
void sig_bars(jx::Canvas &c, int x, int y_bottom, int rssi, jx::Color on, jx::Color off);  // 4 bars, 14 px wide
void lock_icon(jx::Canvas &c, int x, int y, jx::Color col);                                 // 7 x 9
void scroll_to(int sel, int pitch, int view_h, int total_h, int *scr);                      // keep sel visible
void scrollbar(jx::Canvas &c, jx::Rect a, int view_h, int total_h, int scr);

}  // namespace studio::lab
