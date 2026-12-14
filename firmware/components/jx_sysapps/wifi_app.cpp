// Wi-Fi: scan, join (password typed on the keyboard), saved networks, time sync.
// Wi-Fi is only switched on while doing something and switched off after, to give its ~50 KB back.
#include "jx_sysapps.h"
#include <stdio.h>
#include <string.h>
#include "jx_widgets.h"
#include "jx_core.h"
#include "esp_err.h"

namespace jx::sysapps {
using namespace jx::ui;

namespace {

constexpr int kMaxAps = 16;
wifi::Ap s_aps[kMaxAps];
int s_naps;
char s_ssid[33], s_pass[65];
bool s_use_saved;

int work_scan(void *)
{
    s_naps = wifi::scan(s_aps, kMaxAps);
    wifi::stop();
    return s_naps;
}
int work_connect(void *)
{
    // A saved network keeps its stored password: connect_saved() tries the saved ones in range.
    esp_err_t e = s_use_saved ? wifi::connect_saved() : wifi::connect(s_ssid, s_pass);
    if (e != ESP_OK) { wifi::stop(); return -1; }
    // Joined: use the moment to set the clock, then free the radio.
    esp_err_t t = wifi::sync_time();
    wifi::stop();
    return t == ESP_OK ? 1 : 0;
}
int work_sync(void *)
{
    esp_err_t e = wifi::sync_time();
    wifi::stop();
    return e == ESP_OK ? 1 : -1;
}

char s_fail[48];
void after_connect(void *, int r)
{
    if (r < 0) {
        snprintf(s_fail, sizeof s_fail, "%s", wifi::state_text());
        ui::toast(s_fail[0] ? s_fail : "Could not connect", 2600);
    } else if (r == 1) {
        ui::toast("Connected. Clock set from the internet", 2600);
    } else {
        ui::toast("Connected, but the time server did not answer", 2600);
    }
    if (ui::top()) ui::top()->invalidate();
}

void start_connect(const char *ssid, const char *pass, bool use_saved = false)
{
    s_use_saved = use_saved;
    strncpy(s_ssid, ssid, sizeof s_ssid - 1);
    s_ssid[sizeof s_ssid - 1] = 0;
    strncpy(s_pass, pass ? pass : "", sizeof s_pass - 1);
    s_pass[sizeof s_pass - 1] = 0;
    char m[48];
    snprintf(m, sizeof m, "Joining %s...", s_ssid);
    run_busy(m, work_connect, nullptr, after_connect, nullptr);
}

// ------------------------------------------------ scan results
class ScanList : public ListScreen {
public:
    ScanList() : ListScreen("Networks", kMaxAps)
    {
        for (int i = 0; i < s_naps; i++) {
            const wifi::Ap &a = s_aps[i];
            int q = a.rssi <= -95 ? 0 : a.rssi >= -45 ? 100 : (a.rssi + 95) * 2;
            snprintf(val_[i], sizeof val_[i], "%s%d%%", a.saved ? "saved " : (a.auth ? "" : "open "), q);
            snprintf(lbl_[i], sizeof lbl_[i], "%.32s", a.ssid[0] ? a.ssid : "(hidden)");
            add_value(lbl_[i], val_[i], IconId::Wifi);
        }
        set_callbacks(this, [](void *, int i) {
            const wifi::Ap &a = s_aps[i];
            if (!a.ssid[0]) { ui::toast("Hidden networks are not supported yet"); return; }
            if (a.saved || !a.auth) {
                start_connect(a.ssid, "", a.saved);  // saved password, or an open network
                return;
            }
            strncpy(s_ssid, a.ssid, sizeof s_ssid - 1);
            char prompt[48];
            snprintf(prompt, sizeof prompt, "Password for %.32s", a.ssid);  // the whole SSID: the prompt scrolls if long
            ui::push(new TextInputScreen(prompt, nullptr, 63,
                                         [](void *, const char *pw) { start_connect(s_ssid, pw); },
                                         nullptr, nullptr, true, "Wi-Fi password"));
        });
    }

private:
    char lbl_[kMaxAps][33];
    char val_[kMaxAps][16];
};

// ------------------------------------------------ saved networks
class SavedList : public ListScreen {
public:
    SavedList() : ListScreen("Saved networks", 6) {}
    void enter() override
    {
        clear();
        n_ = wifi::saved(ssids_, 5);
        for (int i = 0; i < n_; i++) add(ssids_[i], ItemKind::Action, IconId::Wifi);
        if (!n_) add("No saved networks", ItemKind::Action, IconId::Info);
        set_callbacks(this, [](void *c, int i) {
            auto *s = (SavedList *)c;
            if (i >= s->n_) return;
            strncpy(s_ssid, s->ssids_[i], sizeof s_ssid - 1);
            static const char *const b[] = {"Keep", "Forget"};
            ui::push(new DialogScreen("Forget network?", s_ssid, b, 2, [](void *c, int ch) {
                if (ch != 1) return;
                wifi::forget(s_ssid);
                ui::toast("Network forgotten");
                ((SavedList *)c)->enter();
            }, c, 0));
        });
    }

private:
    char ssids_[5][33];
    int n_ = 0;
};

// ------------------------------------------------ Wi-Fi home
class WifiScreen : public ListScreen {
public:
    WifiScreen() : ListScreen("Wi-Fi", 6)
    {
        i_status_ = add_value("Status", "", IconId::Info);
        i_scan_ = add("Scan networks", ItemKind::Submenu, IconId::Wifi);
        i_sync_ = add("Set clock from internet", ItemKind::Action, IconId::Clock);
        i_saved_ = add_submenu("Saved networks", IconId::Check);
        set_callbacks(this, [](void *c, int i) {
            auto *s = (WifiScreen *)c;
            if (i == s->i_scan_) {
                run_busy("Scanning...", work_scan, nullptr, [](void *, int n) {
                    if (n <= 0) ui::toast("No networks found", 2200);
                    else ui::push(new ScanList());
                }, nullptr);
            } else if (i == s->i_sync_) {
                char saved[1][33];
                if (!wifi::saved(saved, 1)) { ui::toast("Join a network first", 2200); return; }
                run_busy("Setting clock...", work_sync, nullptr, [](void *, int r) {
                    ui::toast(r > 0 ? "Clock set from the internet" : wifi::state_text(), 2400);
                }, nullptr);
            } else if (i == s->i_saved_) {
                ui::push(new SavedList());
            }
        });
    }
    void enter() override { refresh(); }
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        if ((t_ += dt) > 1000) { t_ = 0; refresh(); }
    }

private:
    void refresh()
    {
        char saved[5][33];
        int n = wifi::saved(saved, 5);
        char v[24];
        if (wifi::state() == wifi::State::Connected) snprintf(v, sizeof v, "Connected");
        else if (n) snprintf(v, sizeof v, "Off (%d saved)", n);
        else snprintf(v, sizeof v, "Off");
        set_value(i_status_, v);
        snprintf(v, sizeof v, "%d", n);
        set_value(i_saved_, v);
    }
    int i_status_, i_scan_, i_sync_, i_saved_;
    uint32_t t_ = 0;
};

}  // namespace

Screen *make_wifi() { return new WifiScreen(); }

}  // namespace jx::sysapps
