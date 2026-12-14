// Remote app: "Find my TV" (step through every code of one button, the user says when the TV reacted, then picks
// the matching remote) and "Universal" (sends every code of one button back to back, like a TV-B-Gone).
// IR is one way: the device cannot see the TV, so the user always confirms. Codes are most used first.
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "lab_common.h"
#include "remote_common.h"

namespace studio::remote {
using namespace jx;
using namespace jx::ui;
namespace irdb = jx::lab::irdb;

namespace {

const uint16_t kTestKeys[] = {irdb::Power, irdb::Mute, irdb::VolUp, irdb::ChUp};
constexpr int kTestN = 4;
constexpr uint32_t kAutoMs = 1500;

// ---------------- the remotes that use the confirmed code ----------------
class Results : public ListScreen {
public:
    Results(int cat, int key, int sig) : ListScreen("Pick your remote", kMax + 1)
    {
        int all[256];
        n_ = irdb::sets_with(cat, key, sig, all, 256);
        if (n_ > 256) n_ = 256;
        // most buttons first: the fullest remote is the most useful guess
        for (int i = 1; i < n_; i++)
            for (int j = i; j > 0 && irdb::set_buttons(all[j]) > irdb::set_buttons(all[j - 1]); j--) {
                int t = all[j]; all[j] = all[j - 1]; all[j - 1] = t;
            }
        if (n_ > kMax) n_ = kMax;
        for (int i = 0; i < n_; i++) {
            set_[i] = all[i];
            snprintf(lab_[i], sizeof lab_[i], "%s %s", irdb::brand_name(irdb::set_brand(all[i])), irdb::set_model(all[i]));
            char v[12];
            snprintf(v, sizeof v, "%d keys", irdb::set_buttons(all[i]));
            add(lab_[i], ItemKind::Submenu, IconId::Infrared, v);
        }
        set_callbacks(this, [](void *ctx, int i) {
            Results *r = (Results *)ctx;
            if (i < r->n_) push(make_pad(source_db(r->set_[i])));
        });
    }

private:
    static constexpr int kMax = 40;
    int n_ = 0, set_[kMax];
    char lab_[kMax][48];
};

// ---------------- Find my TV ----------------
class Scan : public Screen {
public:
    Scan() { power::hold("remote"); load(); msg_[0] = 0; }
    ~Scan() override { power::release("remote"); release(); }
    const char *title() const override { return "Find my TV"; }
    bool animating() const override { return auto_ || flash_ > 0; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        if (!(e.flags & KF_DOWN)) return (e.flags & KF_REPEAT) != 0;
        const char ch = (char)tolower((unsigned char)e.ch);
        if (auto_ && ch != 'y') {  // any key (ESC too) stops the automatic run and stays on the last code
            auto_ = false;
            snprintf(msg_, sizeof msg_, "Stopped at code %d. Y if the TV reacted", sent_ + 1);
            invalidate();
            return true;
        }
        if (ch == 'y') { found(); return true; }
        if (ch == 'a') { auto_ = n_ > 0; t_ = kAutoMs; msg_[0] = 0; invalidate(); return true; }
        if (ch == 'k') { key_ = (key_ + 1) % kTestN; load(); return true; }
        if (ch == 'r') { if (sent_ >= 0) fire(sent_); return true; }
        if (ch == 'n') { fire(sent_ + 1); return true; }
        switch (nav_of(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Tab: cat_ = (cat_ + 1) % irdb::cat_count(); load(); return true;
            case Nav::Ok: case Nav::Right: fire(sent_ + 1); return true;
            case Nav::Left: if (sent_ > 0) fire(sent_ - 1); return true;
            default: return false;
        }
    }

    void update(uint32_t dt) override
    {
        if (flash_ > 0) { flash_ -= (int)dt; invalidate(); }
        if (!auto_) return;
        t_ += dt;
        if (t_ < kAutoMs) return;
        t_ = 0;
        if (sent_ + 1 >= n_) {
            auto_ = false;
            snprintf(msg_, sizeof msg_, "Tried all %d codes", n_);
            invalidate();
            return;
        }
        fire(sent_ + 1);
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        char b[64];
        snprintf(b, sizeof b, "< %s >", irdb::cat_name(cat_));
        c.text(*th.f_small, a.x + 6, a.y + 1, "Device", th.text_dim);
        c.text(*th.f_bold, a.x + 50, a.y - 1, b, th.text);
        snprintf(b, sizeof b, "K: %s", irdb::key_name(kTestKeys[key_]));
        c.text(*th.f_small, a.x + a.w - 6, a.y + 1, b, th.text_dim, Align::Right);
        if (!n_) {
            c.textBox(*th.f_small, Rect{(int16_t)(a.x + 8), (int16_t)(a.y + 26), (int16_t)(a.w - 16), 50},
                      "No codes for this button here. Press K for another button or TAB for another device.", th.text_dim);
        } else {
            snprintf(b, sizeof b, sent_ < 0 ? "%d codes to try" : "Code %d of %d", sent_ < 0 ? n_ : sent_ + 1, n_);
            c.fillRoundRect(a.x + 6, a.y + 18, a.w - 12, 30, th.radius, flash_ > 0 ? th.accent2 : th.surface);
            c.text(*th.f_bold, a.x + a.w / 2, a.y + 22, b, flash_ > 0 ? th.on_accent : th.text, Align::Center);
            draw_progress_bar(c, Rect{(int16_t)(a.x + 6), (int16_t)(a.y + 52), (int16_t)(a.w - 12), 6},
                              n_ ? (float)(sent_ + 1) / (float)n_ : 0.0f);
            const char *tip = auto_ ? "Sending one code every 1.5 s. Press Y the moment the TV reacts"
                            : sent_ < 0 ? "Point at the TV and press ENTER to send the first code"
                                        : "Did the TV react? Y = yes. ENTER = next code, LEFT = back";
            c.textBox(*th.f_small, Rect{(int16_t)(a.x + 8), (int16_t)(a.y + 60), (int16_t)(a.w - 16), 30}, tip, th.text_dim,
                      Align::Center);
        }
        if (msg_[0]) c.textClip(*th.f_small, a.x + 4, a.y + 90, a.w - 8, msg_, err_ ? th.danger : th.ok, Align::Center);
        static const KeyHint h[] = {{"Y", "it worked"}, {"A", "auto"}, {"TAB", "device"}};
        draw_key_hints(c, a, a.y + kFootY, h, 3);
    }

private:
    void load()
    {
        n_ = irdb::universal(cat_, kTestKeys[key_], &list_);
        sent_ = -1;
        auto_ = false;
        msg_[0] = 0;
        invalidate();
    }

    void fire(int i)
    {
        if (i < 0 || i >= n_) {
            if (i >= n_ && n_) { snprintf(msg_, sizeof msg_, "That was the last code (%d)", n_); err_ = false; invalidate(); }
            return;
        }
        sent_ = i;
        jx::lab::IrSignal s = irdb::signal(list_[i]);
        char what[24];
        snprintf(what, sizeof what, "code %d", i + 1);
        err_ = !send(s, what, false, msg_, sizeof msg_);
        if (err_) auto_ = false;
        flash_ = 200;
        invalidate();
    }

    void found()
    {
        if (sent_ < 0) { snprintf(msg_, sizeof msg_, "Send a code first (ENTER)"); err_ = true; invalidate(); return; }
        auto_ = false;
        push(new Results(cat_, kTestKeys[key_], list_[sent_]));
    }

    const uint16_t *list_ = nullptr;
    int cat_ = 0, key_ = 0, n_ = 0, sent_ = -1, flash_ = 0;
    uint32_t t_ = 0;
    bool auto_ = false, err_ = false;
    char msg_[64];
};

// ---------------- Universal: every code of one button ----------------
const uint16_t kUniKeys[] = {irdb::Power, irdb::Mute, irdb::VolUp, irdb::VolDn, irdb::ChUp, irdb::ChDn};
constexpr int kUniN = 6;

class Universal : public Screen {
public:
    Universal() { msg_[0] = 0; }
    ~Universal() override { power::release("remote_u"); release(); }
    const char *title() const override { return "Universal"; }
    bool animating() const override { return run_; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        if (!(e.flags & KF_DOWN)) return (e.flags & KF_REPEAT) != 0;
        if (run_) {  // any key (ESC too) stops; a second ESC leaves
            stop("Stopped");
            return true;
        }
        switch (nav_of(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Tab: cat_ = (cat_ + 1) % irdb::cat_count(); msg_[0] = 0; invalidate(); return true;
            case Nav::Left: if (sel_ > 0) sel_--; invalidate(); return true;
            case Nav::Right: if (sel_ < kUniN - 1) sel_++; invalidate(); return true;
            case Nav::Up: if (sel_ >= 3) sel_ -= 3; invalidate(); return true;
            case Nav::Down: if (sel_ < 3) sel_ += 3; invalidate(); return true;
            case Nav::Ok: start(); return true;
            default: return false;
        }
    }

    void update(uint32_t) override
    {
        if (!run_) return;
        if (i_ >= n_) { snprintf(msg_, sizeof msg_, "Sent all %d codes", n_); stop(nullptr); return; }
        jx::lab::IrSignal s = irdb::signal(list_[i_]);
        // one code per frame: the UI stays responsive, any key stops between two codes
        if (jx::lab::ir_send_signal(s, 0, false) != ESP_OK) { stop("IR transmitter failed"); err_ = true; return; }
        i_++;
        studio::lab::sleep_ms(40);  // a short pause so two codes never run together
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        char b[64];
        snprintf(b, sizeof b, "< %s >", irdb::cat_name(cat_));
        c.text(*th.f_small, a.x + 6, a.y + 1, "Device", th.text_dim);
        c.text(*th.f_bold, a.x + 50, a.y - 1, b, th.text);
        const int cw = 72, ch = 20;
        for (int i = 0; i < kUniN; i++) {
            const uint16_t *l;
            const int n = irdb::universal(cat_, kUniKeys[i], &l);
            snprintf(b, sizeof b, "%s (%d)", irdb::key_name(kUniKeys[i]), n);
            const int x = a.x + 6 + (i % 3) * (cw + 3), y = a.y + 18 + (i / 3) * (ch + 3);
            cell(c, x, y, cw, ch, b, i == sel_, run_ && i == sel_, n == 0);
        }
        if (run_) {
            snprintf(b, sizeof b, "Sending %d of %d: any key stops", i_, n_);
            c.textClip(*th.f_small, a.x + 6, a.y + 66, a.w - 12, b, th.text, Align::Center);
            draw_progress_bar(c, Rect{(int16_t)(a.x + 6), (int16_t)(a.y + 80), (int16_t)(a.w - 12), 6},
                              n_ ? (float)i_ / (float)n_ : 0.0f);
        } else if (msg_[0]) {
            c.textClip(*th.f_small, a.x + 6, a.y + 70, a.w - 12, msg_, err_ ? th.danger : th.ok, Align::Center);
        } else {
            c.textBox(*th.f_small, Rect{(int16_t)(a.x + 8), (int16_t)(a.y + 66), (int16_t)(a.w - 16), 30},
                      "Sends every known code of the button, one after another. Stop when the TV reacts.", th.text_dim,
                      Align::Center);
        }
        static const KeyHint h[] = {{"ENTER", "send all"}, {"TAB", "device"}, {"ESC", "back"}};
        draw_key_hints(c, a, a.y + kFootY, h, 3);
    }

private:
    void start()
    {
        n_ = irdb::universal(cat_, kUniKeys[sel_], &list_);
        if (!n_) { snprintf(msg_, sizeof msg_, "No codes for this button here"); err_ = true; invalidate(); return; }
        i_ = 0;
        run_ = true;
        err_ = false;
        msg_[0] = 0;
        power::hold("remote_u");
        invalidate();
    }
    void stop(const char *why)
    {
        run_ = false;
        power::release("remote_u");
        if (why) snprintf(msg_, sizeof msg_, "%s after %d of %d codes", why, i_, n_);
        invalidate();
    }

    const uint16_t *list_ = nullptr;
    int cat_ = 0, sel_ = 0, n_ = 0, i_ = 0;
    bool run_ = false, err_ = false;
    char msg_[64];
};

}  // namespace

Screen *make_scan() { return new Scan(); }
Screen *make_universal() { return new Universal(); }

}  // namespace studio::remote
