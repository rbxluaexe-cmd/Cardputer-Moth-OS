// STUDIO Lab: Wi-Fi scan. The scan blocks for seconds, so it runs on its own task; wifi::stop() when leaving.
#include <atomic>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kMaxAp = 24, kPitch = 20, kRescanMs = 10000;

// Shared with the scan task. The task may outlive the screen (leaving mid-scan): the one who finishes last frees it.
struct Job {
    std::atomic<int> st{0};  // 0 idle, 1 running, 2 done (UI reads), 3 screen gone (task cleans up)
    esp_err_t err = 0;
    int n = 0;
    wifi::Ap ap[kMaxAp];
};

void job_fn(void *p)
{
    Job *j = (Job *)p;
    j->err = wifi::start();
    j->n = j->err == ESP_OK ? wifi::scan(j->ap, kMaxAp, 6000) : 0;
    int exp = 1;
    if (!j->st.compare_exchange_strong(exp, 2)) {  // the screen is gone
        wifi::stop();
        delete j;
    }
}

const char *auth_name(uint8_t a)
{
    static const char *const n[] = {"Open", "WEP", "WPA", "WPA2", "WPA/WPA2", "WPA2 Ent.", "WPA3", "WPA2/WPA3",
                                    "WAPI", "OWE", "WPA3 Ent."};
    return a < sizeof n / sizeof n[0] ? n[a] : "Other";
}

enum class View : uint8_t { List, Details, Channels };

class WifiScreen : public Exp {
public:
    WifiScreen() : Exp("Wi-Fi")
    {
        jx::lab::ble_stop();  // Bluetooth and Wi-Fi never run together
    }
    ~WifiScreen() override
    {
        int exp = 1;
        if (!job_->st.compare_exchange_strong(exp, 3)) {  // not running: stop the radio and free now
            wifi::stop();
            delete job_;
        }
    }

    void enter() override { once(0, "Wi-Fi and BLE never run together"); }
    bool animating() const override { return scanning_; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const Nav n = nav_rep(e);
        if (view_ == View::Details) {
            if (n == Nav::Back || n == Nav::Ok || n == Nav::Left) { view_ = View::List; invalidate(); }
            return n != Nav::None || (e.flags & KF_REPEAT);
        }
        switch (n) {
            case Nav::Up: step(-1); return true;
            case Nav::Down: step(1); return true;
            case Nav::Ok:
                if (view_ == View::List && n_) { view_ = View::Details; invalidate(); }
                return true;
            case Nav::Tab:
                view_ = view_ == View::List ? View::Channels : View::List;
                invalidate();
                return true;
            case Nav::Back:
                if (view_ == View::Channels) { view_ = View::List; invalidate(); }
                else pop();
                return true;
            default: break;
        }
        if ((e.flags & KF_DOWN) && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN)) && (e.ch == 'r' || e.ch == 'R')) {
            begin();
            return true;
        }
        return (e.flags & KF_REPEAT) != 0;
    }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        t_ += dt;
        const int st = job_->st.load();
        if (st == 2) ingest();
        else if (st == 0 && !failed_ && view_ != View::Details) {
            if (first_) { first_ = false; begin(); }
            else if ((wait_ -= (int)dt) <= 0) begin();
        }
        if (scanning_ && t_ / 60 != (t_ - dt) / 60) invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        if (failed_) {
            card(c, a, IconId::Wifi, "Wi-Fi did not start",
                 err_ == ESP_ERR_NO_MEM ? "Not enough memory: stop the music and try again" : "The Wi-Fi radio could not be started",
                 th.danger);
            static const KeyHint h[] = {{"r", "retry"}, {"ESC", "back"}};
            foot(c, a, h, 2);
            return;
        }
        if (!n_ && scanning_) {
            draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, (float)t_ / 1000.0f);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Scanning...", th.text_dim, Align::Center);
        } else if (!n_) {
            c.text(*th.f_small, a.x + a.w / 2, a.y + 40, "No networks found", th.text, Align::Center);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 58, "Hidden networks are not listed", th.text_dim, Align::Center);
        } else if (view_ == View::Details) {
            details(c, a);
        } else if (view_ == View::Channels) {
            channels(c, a);
        } else {
            list(c, a);
        }
        if (view_ == View::Details) {
            static const KeyHint h[] = {{"ESC", "back"}};
            foot(c, a, h, 1);
        } else {
            static const KeyHint h[] = {{"r", "scan"}, {"ENTER", "info"}, {"TAB", view_ == View::List ? "chan" : "list"}};
            foot(c, a, h, 3);
        }
    }

private:
    void begin()
    {
        if (job_->st.load() != 0) return;
        job_->st.store(1);
        scanning_ = true;
        failed_ = false;
        spawn(job_fn, job_, "labwifi", 5120);
        invalidate();
    }

    void ingest()
    {
        char keep[33] = "";
        uint8_t kch = 0;
        if (n_ && sel_ < n_) { snprintf(keep, sizeof keep, "%s", aps_[sel_].ssid); kch = aps_[sel_].channel; }
        err_ = job_->err;
        failed_ = err_ != ESP_OK;
        n_ = failed_ ? 0 : job_->n;
        memcpy(aps_, job_->ap, sizeof(wifi::Ap) * (size_t)n_);
        job_->st.store(0);
        scanning_ = false;
        wait_ = kRescanMs;
        sel_ = 0;
        for (int i = 0; i < n_; i++)
            if (!strcmp(aps_[i].ssid, keep) && aps_[i].channel == kch) sel_ = i;
        char b[28];
        snprintf(b, sizeof b, failed_ ? "Wi-Fi" : "Wi-Fi (%d)", n_);
        set_title(b);
        scroll_to(sel_, kPitch, kFootY - 2, n_ * kPitch + 4, &scr_);
        invalidate();
    }

    void step(int d)
    {
        if (view_ != View::List || !n_) return;
        int t = sel_ + d;
        if (t < 0 || t >= n_) return;
        sel_ = t;
        scroll_to(sel_, kPitch, kFootY - 2, n_ * kPitch + 4, &scr_);
        invalidate();
    }

    static const char *name_of(const wifi::Ap &p) { return p.ssid[0] ? p.ssid : "(hidden)"; }

    void list(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const int vh = kFootY - 2;
        c.pushClip({a.x, a.y, a.w, (int16_t)vh});
        const int x0 = a.x + 4, w = a.w - 12;
        for (int i = 0; i < n_; i++) {
            const int y = a.y + 2 + i * kPitch - scr_;
            if (y + 18 < a.y || y > a.y + vh) continue;
            const wifi::Ap &p = aps_[i];
            const bool s = i == sel_;
            const Color fill = s ? th.accent : th.surface, ink = s ? th.on_accent : th.text, dim = s ? th.on_accent : th.text_dim;
            c.fillRoundRect(x0, y, w, 18, th.radius, fill);
            const int xr = x0 + w - 4;
            char b[12];
            snprintf(b, sizeof b, "%d", p.rssi);
            c.text(*th.f_small, xr, y + 2, b, dim, Align::Right);
            sig_bars(c, xr - 30 - 14, y + 15, p.rssi, ink, s ? mix(th.accent, th.on_accent, 90) : th.surface2);
            snprintf(b, sizeof b, "%u", p.channel);
            c.text(*th.f_small, xr - 30 - 14 - 5, y + 2, b, dim, Align::Right);
            int lx = xr - 30 - 14 - 5 - 16 - 10;
            if (p.auth) lock_icon(c, lx, y + 5, dim);
            // a long SSID: the selected row scrolls it, the others fade its end (never "...")
            if (s) draw_marquee(c, *th.f_small, x0 + 6, y + 2, lx - 6 - (x0 + 6), name_of(p), ink);
            else c.textClip(*th.f_small, x0 + 6, y + 2, lx - 6 - (x0 + 6), name_of(p), ink);
        }
        c.popClip();
        scrollbar(c, a, vh, n_ * kPitch + 4, scr_);
    }

    void details(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const wifi::Ap &p = aps_[sel_];
        c.fillRect(a.x + 4, a.y + 3, a.w - 8, 98, th.surface);
        draw_marquee(c, *th.f_bold, a.x + 12, a.y + 8, a.w - 24, name_of(p), th.text);
        char b[48];
        const int pct = p.rssi >= -50 ? 100 : p.rssi <= -100 ? 0 : 2 * (p.rssi + 100);
        draw_progress_bar(c, Rect{(int16_t)(a.x + 12), (int16_t)(a.y + 32), 120, 8}, (float)pct / 100.0f);
        snprintf(b, sizeof b, "%d dBm", p.rssi);
        c.text(*th.f_small, a.x + 140, a.y + 28, b, th.text);
        snprintf(b, sizeof b, "Channel %u (%u MHz)", p.channel, 2407 + 5u * p.channel);
        c.text(*th.f_small, a.x + 12, a.y + 48, b, th.text);
        if (p.auth) lock_icon(c, a.x + 12, a.y + 69, th.warn);
        c.text(*th.f_small, a.x + (p.auth ? 24 : 12), a.y + 66, auth_name(p.auth), p.auth ? th.text : th.warn);
        snprintf(b, sizeof b, p.saved ? "Saved network" : "Not saved");
        c.text(*th.f_small, a.x + 12, a.y + 82, b, th.text_dim);
    }

    void channels(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        int cnt[14] = {}, best[14];
        for (int &v : best) v = -127;
        for (int i = 0; i < n_; i++) {
            const int ch = aps_[i].channel;
            if (ch < 1 || ch > 13) continue;
            cnt[ch]++;
            if (aps_[i].rssi > best[ch]) best[ch] = aps_[i].rssi;
        }
        const int base = a.y + 90, maxh = 60, bw = 14, pitch = 17, x0 = a.x + 8;
        c.hline(a.x + 4, base, a.w - 8, th.line);
        for (int ch = 1; ch <= 13; ch++) {
            const int x = x0 + (ch - 1) * pitch;
            char b[8];
            snprintf(b, sizeof b, "%d", ch);
            c.text(*th.f_status, x + bw / 2, base + 1, b, ch == 1 || ch == 6 || ch == 11 ? th.text : th.text_dim, Align::Center);
            if (!cnt[ch]) continue;
            int pct = best[ch] >= -40 ? 100 : best[ch] <= -95 ? 8 : (best[ch] + 95) * 92 / 55 + 8;
            const int h = maxh * pct / 100;
            c.fillRect(x, base - h, bw, h, ch == 1 || ch == 6 || ch == 11 ? th.accent : th.accent2);
            snprintf(b, sizeof b, "%d", cnt[ch]);
            c.text(*th.f_status, x + bw / 2, base - h - 11, b, th.text, Align::Center);
        }
    }

    Job *job_ = new Job();
    wifi::Ap aps_[kMaxAp];
    int n_ = 0, sel_ = 0, scr_ = 0, wait_ = 0;
    uint32_t t_ = 0;
    esp_err_t err_ = 0;
    bool scanning_ = false, failed_ = false, first_ = true;
    View view_ = View::List;
};

}  // namespace

Screen *make_wifi() { return new WifiScreen(); }

}  // namespace studio::lab
