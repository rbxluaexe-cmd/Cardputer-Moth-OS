// STUDIO Lab: Bluetooth LE scanner (observer only). ble_start() on enter, ble_stop() on leave.
#include <string.h>
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kMaxDev = 24, kPitch = 20, kPollMs = 250, kWifiWaitMs = 12000;

const char *appearance_name(uint16_t ap)
{
    switch (ap >> 6) {
        case 1: return "phone";
        case 2: return "computer";
        case 3: return "watch";
        case 4: return "clock";
        case 5: return "display";
        case 6: return "remote";
        case 7: return "glasses";
        case 8: return "tag";
        case 10: return "media player";
        case 15: return "input device";
        case 17: return "running sensor";
        default: return "";
    }
}

class BleScreen : public Exp {
public:
    BleScreen() : Exp("Bluetooth") {}
    ~BleScreen() override { jx::lab::ble_stop(); }

    void enter() override { once(1, "BLE only: old headsets won't show"); }
    bool animating() const override { return ph_ == Ph::Starting; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const Nav n = nav_rep(e);
        if (details_) {
            if (n == Nav::Back || n == Nav::Ok || n == Nav::Left) { details_ = false; invalidate(); }
            return n != Nav::None;
        }
        switch (n) {
            case Nav::Back: pop(); return true;
            case Nav::Up: step(-1); return true;
            case Nav::Down: step(1); return true;
            case Nav::Ok:
                if (ph_ == Ph::Error) { ph_ = Ph::Starting; t_ = 0; wait_ = 0; settle_ = 1; invalidate(); }
                else if (ph_ == Ph::Run && n_) { cur_ = dev_[sel_]; details_ = true; invalidate(); }
                return true;
            default: break;
        }
        if ((e.flags & KF_DOWN) && ph_ == Ph::Run && (e.ch == 'c' || e.ch == 'C')) {
            jx::lab::ble_clear();
            n_ = 0;
            poll_ = kPollMs;
            invalidate();
            return true;
        }
        return (e.flags & KF_REPEAT) != 0;
    }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        t_ += dt;
        if (ph_ == Ph::Starting) {
            if (settle_ > 0) { settle_--; invalidate(); return; }  // draw "Starting" before blocking
            if ((wait_ -= (int)dt) > 0) return;
            esp_err_t e = jx::lab::ble_start();
            if (e == ESP_ERR_INVALID_STATE && t_ < kWifiWaitMs) { wait_ = 300; return; }  // Wi-Fi is shutting down
            if (e != ESP_OK) fail(e);
            else if (jx::lab::ble_state() == jx::lab::BleState::Scanning) { ph_ = Ph::Run; poll_ = 0; }
            else if (jx::lab::ble_state() == jx::lab::BleState::Error) fail(ESP_FAIL);
            else wait_ = 100;  // controller is coming up
            invalidate();
            return;
        }
        if (ph_ != Ph::Run) return;
        if (jx::lab::ble_state() == jx::lab::BleState::Error) { fail(ESP_FAIL); invalidate(); return; }
        if ((poll_ -= (int)dt) > 0) return;
        poll_ = kPollMs;
        jx::lab::BleDev nd[kMaxDev];
        int n = jx::lab::ble_results(nd, kMaxDev);
        int s = 0;
        if (n_ && sel_ < n_)
            for (int i = 0; i < n; i++)
                if (!memcmp(nd[i].mac, dev_[sel_].mac, 6)) s = i;
        memcpy(dev_, nd, sizeof(jx::lab::BleDev) * (size_t)n);
        n_ = n;
        sel_ = s;
        if (details_) {
            gone_ = true;
            for (int i = 0; i < n_; i++)
                if (!memcmp(dev_[i].mac, cur_.mac, 6)) { cur_ = dev_[i]; gone_ = false; break; }
        }
        char b[28];
        snprintf(b, sizeof b, "Bluetooth (%d)", n_);
        set_title(b);
        scroll_to(sel_, kPitch, kFootY - 2, n_ * kPitch + 4, &scr_);
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        if (ph_ == Ph::Error) {
            card(c, a, IconId::Bluetooth, "Bluetooth did not start", msg_, th.danger);
            static const KeyHint h[] = {{"ENTER", "retry"}, {"ESC", "back"}};
            foot(c, a, h, 2);
            return;
        }
        if (ph_ == Ph::Starting) {
            draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, (float)t_ / 1000.0f);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Starting Bluetooth...", th.text_dim, Align::Center);
            return;
        }
        if (details_) {
            details(c, a);
            static const KeyHint h[] = {{"ESC", "back"}};
            foot(c, a, h, 1);
            return;
        }
        if (!n_) {
            c.text(*th.f_small, a.x + a.w / 2, a.y + 40, "Listening...", th.text, Align::Center);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 58, "No devices heard yet", th.text_dim, Align::Center);
        }
        const int vh = kFootY - 2;
        c.pushClip({a.x, a.y, a.w, (int16_t)vh});
        const int x0 = a.x + 4, w = a.w - 12;
        for (int i = 0; i < n_; i++) {
            const int y = a.y + 2 + i * kPitch - scr_;
            if (y + 18 < a.y || y > a.y + vh) continue;
            const jx::lab::BleDev &d = dev_[i];
            const bool s = i == sel_;
            const Color fill = s ? th.accent : th.surface, ink = s ? th.on_accent : th.text, dim = s ? th.on_accent : th.text_dim;
            c.fillRoundRect(x0, y, w, 18, th.radius, fill);
            const int xr = x0 + w - 4;
            char b[40];
            snprintf(b, sizeof b, "%d", d.rssi);
            c.text(*th.f_small, xr, y + 2, b, dim, Align::Right);
            sig_bars(c, xr - 30 - 14, y + 15, d.rssi, ink, s ? mix(th.accent, th.on_accent, 90) : th.surface2);
            label(d, b, sizeof b);
            if (s) draw_marquee(c, *th.f_small, x0 + 6, y + 2, xr - 30 - 14 - 8 - (x0 + 6), b, d.name[0] ? ink : dim);
            else c.textClip(*th.f_small, x0 + 6, y + 2, xr - 30 - 14 - 8 - (x0 + 6), b, d.name[0] ? ink : dim);
        }
        c.popClip();
        scrollbar(c, a, vh, n_ * kPitch + 4, scr_);
        static const KeyHint h[] = {{"ENTER", "info"}, {"c", "clear"}, {"ESC", "back"}};
        foot(c, a, h, 3);
    }

private:
    enum class Ph : uint8_t { Starting, Run, Error };

    static void mac_str(const jx::lab::BleDev &d, char *o, size_t cap)
    {
        snprintf(o, cap, "%02X:%02X:%02X:%02X:%02X:%02X", d.mac[0], d.mac[1], d.mac[2], d.mac[3], d.mac[4], d.mac[5]);
    }
    static void label(const jx::lab::BleDev &d, char *o, size_t cap)
    {
        const char *co = d.company != 0xFFFF ? jx::lab::ble_company_name(d.company) : nullptr;
        if (d.name[0]) snprintf(o, cap, "%s", d.name);
        else if (co) snprintf(o, cap, "%s device", co);
        else mac_str(d, o, cap);
    }

    void fail(esp_err_t e)
    {
        ph_ = Ph::Error;
        jx::lab::ble_stop();
        if (e == ESP_ERR_NO_MEM) snprintf(msg_, sizeof msg_, "Not enough memory: stop the music and try again");
        else if (e == ESP_ERR_INVALID_STATE) snprintf(msg_, sizeof msg_, "Wi-Fi is still shutting down. Try again in a moment");
        else snprintf(msg_, sizeof msg_, "The Bluetooth radio stopped or could not start. Try again");
    }

    void step(int d)
    {
        int t = sel_ + d;
        if (t < 0 || t >= n_) return;
        sel_ = t;
        scroll_to(sel_, kPitch, kFootY - 2, n_ * kPitch + 4, &scr_);
        invalidate();
    }

    void ago(uint32_t t, char *o, size_t cap) const
    {
        uint32_t s = (lab::ms() - t) / 1000;
        if (s < 60) snprintf(o, cap, "%us ago", (unsigned)s);
        else snprintf(o, cap, "%um %us ago", (unsigned)(s / 60), (unsigned)(s % 60));
    }

    void details(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const jx::lab::BleDev &d = cur_;
        c.fillRect(a.x + 4, a.y + 2, a.w - 8, 100, th.surface);
        char v[64], t[24];
        const char *co = d.company != 0xFFFF ? jx::lab::ble_company_name(d.company) : nullptr;
        int y = a.y + 4;
        auto row = [&](const char *k, const char *val, Color col) {
            c.text(*th.f_small, a.x + 10, y, k, th.text_dim);
            draw_marquee(c, *th.f_small, a.x + 66, y, a.w - 66 - 12, val, col);
            y += 12;
        };
        row("Name", d.name[0] ? d.name : "(none)", d.name[0] ? th.text : th.text_dim);
        mac_str(d, v, sizeof v);
        char m[80];
        snprintf(m, sizeof m, "%s %s", v, d.addr_random ? "random" : "public");
        row("MAC", m, th.text);
        row("Connect", d.connectable ? "yes" : "no", th.text);
        if (d.company == 0xFFFF) snprintf(v, sizeof v, "none");
        else snprintf(v, sizeof v, "0x%04X %s", d.company, co ? co : "");
        row("Company", v, th.text);
        if (!d.appearance) snprintf(v, sizeof v, "none");
        else snprintf(v, sizeof v, "0x%04X %s", d.appearance, appearance_name(d.appearance));
        row("Looks", v, th.text);
        ago(d.first_ms, t, sizeof t);
        char t2[24];
        ago(d.last_ms, t2, sizeof t2);
        snprintf(v, sizeof v, "%s / last %s", t, t2);
        row("Seen", v, th.text);
        snprintf(v, sizeof v, "%u adverts%s", d.seen, gone_ ? " (out of range)" : "");
        row("Count", v, gone_ ? th.warn : th.text);
        snprintf(v, sizeof v, "%d dBm (max %d)", d.rssi, d.rssi_max);
        row("Signal", v, th.text);
    }

    Ph ph_ = Ph::Starting;
    jx::lab::BleDev dev_[kMaxDev], cur_ = {};
    int n_ = 0, sel_ = 0, scr_ = 0, poll_ = 0, wait_ = 0, settle_ = 1;
    uint32_t t_ = 0;
    bool details_ = false, gone_ = false;
    char msg_[80] = "";
};

}  // namespace

Screen *make_ble() { return new BleScreen(); }

}  // namespace studio::lab
