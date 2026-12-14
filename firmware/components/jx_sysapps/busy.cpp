#include "jx_sysapps.h"
#include <string.h>
#include <atomic>
#include "jx_widgets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

namespace jx::sysapps {
using namespace jx::ui;

namespace {
class BusyScreen : public Screen {
public:
    BusyScreen(const char *msg, Work w, void *warg, Done d, void *dctx) : w_(w), warg_(warg), d_(d), dctx_(dctx)
    {
        strncpy(msg_, msg, sizeof msg_ - 1);
    }
    bool animating() const override { return true; }
    bool modal() const override { return true; }
    void enter() override
    {
        if (started_) return;
        started_ = true;
        // The task only touches the atomics below; the screen outlives it (it pops only after finished_).
        if (xTaskCreatePinnedToCore(task, "busy", 6144, this, 4, nullptr, 0) != pdPASS) {
            result_ = -1;
            finished_ = true;
        }
    }
    bool key(const KeyEvent &) override { return true; }  // swallow keys while working
    void update(uint32_t dt) override
    {
        t_ += dt / 1000.0f;
        if (!finished_) return;
        Done d = d_;
        void *ctx = dctx_;
        int r = result_;
        ui::pop(Transition::None);  // deferred delete: safe
        if (d) d(ctx, r);
    }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const Font &f = *th.f_body;
        // a long message wraps to two lines (never cut with "...")
        int tw = 0;
        int lines = Canvas::textBoxMeasure(f, a.w - 20 - 44, msg_, &tw);
        if (lines < 1) lines = 1;
        if (lines > 2) { lines = 2; tw = a.w - 20 - 44; }
        int w = tw + 52;
        if (w > a.w - 20) w = a.w - 20;
        int h = lines * f.line_height + 16;
        if (h < 40) h = 40;
        int x = a.x + (a.w - w) / 2, y = a.y + (a.h - h) / 2;
        c.fillRoundRect(x, y, w, h, th.radius + 2, th.surface);
        c.roundRect(x, y, w, h, th.radius + 2, th.line);
        draw_spinner(c, x + 20, y + h / 2.0f, 8, t_);
        c.textBox(f, {(int16_t)(x + 36), (int16_t)(y + (h - lines * f.line_height) / 2), (int16_t)(w - 44),
                      (int16_t)(lines * f.line_height)}, msg_, th.text);
    }

private:
    static void task(void *p)
    {
        auto *s = (BusyScreen *)p;
        s->result_ = s->w_(s->warg_);
        s->finished_ = true;
        vTaskDelete(nullptr);
    }
    char msg_[40] = {};
    Work w_;
    void *warg_;
    Done d_;
    void *dctx_;
    std::atomic<int> result_{0};
    std::atomic<bool> finished_{false};
    bool started_ = false;
    float t_ = 0;
};

class ComingSoon : public Screen {
public:
    ComingSoon(const char *name, const char *when)
    {
        strncpy(name_, name, sizeof name_ - 1);
        strncpy(when_, when, sizeof when_ - 1);
    }
    const char *title() const override { return name_; }
    bool key(const KeyEvent &e) override
    {
        Nav n = nav_of(e);
        if (n == Nav::Back || n == Nav::Ok) { ui::pop(); return true; }
        return false;
    }
    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        c.text(*th.f_title, a.x + a.w / 2, a.y + 22, name_, th.text, Align::Center);
        c.text(*th.f_body, a.x + a.w / 2, a.y + 52, "Not built yet", th.text_dim, Align::Center);
        c.text(*th.f_small, a.x + a.w / 2, a.y + 72, when_, th.accent, Align::Center);
    }

private:
    char name_[24] = {}, when_[40] = {};
};
}  // namespace

void run_busy(const char *message, Work work, void *arg, Done done, void *ctx)
{
    ui::push(new BusyScreen(message, work, arg, done, ctx), Transition::None);
}

Screen *make_coming_soon(const char *name, const char *when) { return new ComingSoon(name, when); }

}  // namespace jx::sysapps
