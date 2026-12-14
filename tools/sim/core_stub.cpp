// PC simulator stand-ins for the device-only parts of jx_core (settings, clock, sound, alarms, power, Wi-Fi).
// storage / timer / reminders / next_wake are the REAL implementations (they are platform-free).
// The clock is fake and driven by the simulator (sim_clock_*), so screenshots are deterministic.
#include "jx_core.h"
#include <map>
#include <set>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "sim_core.h"

namespace {
std::map<std::string, std::string> g_kv;   // settings
int64_t g_epoch_ms = 0;                    // fake UTC clock
bool g_valid = true;
std::string g_last_sound;

// ---- fake music player (the real one is sound.cpp / mp3_decoder.cpp on the device)
struct FakeMusic {
    jx::sound::Music state = jx::sound::Music::Idle;
    uint32_t pos = 0, len = 0, known_after = 0, played_ms = 0, started_at = 0;
    bool broken = false;
    uint8_t vol = 0;
    char path[jx::sound::kMaxPath] = {};
} g_mu;
std::set<std::string> g_holds;
std::vector<jx::wifi::Ap> g_aps;      // Lab: injected Wi-Fi networks
bool g_wifi_on = false, g_wifi_conn = false, g_net_ok = false;
int g_wifi_fail = 0;
int g_music_plays = 0;

uint32_t fake_len(const char *path, uint32_t *known_after)
{
    *known_after = 0;
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    std::string n = b;
    for (auto &ch : n) ch = (char)tolower((unsigned char)ch);
    if (n.find("nolen") != std::string::npos) { *known_after = 1500; return 200000; }
    if (n.find("short") != std::string::npos) return 6000;
    if (n.find("long") != std::string::npos) return 3725000;  // 1:02:05
    return 180000;
}
}

void sim_clock_set_local(int y, int mo, int d, int h, int mi)
{
    struct tm t = {};
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
    g_epoch_ms = (int64_t)mktime(&t) * 1000;
}
void sim_clock_advance(uint32_t ms)
{
    g_epoch_ms += ms;
    if (g_mu.state == jx::sound::Music::Loading) {
        g_mu.state = g_mu.broken ? jx::sound::Music::Error : jx::sound::Music::Playing;  // one frame later
    } else if (g_mu.state == jx::sound::Music::Playing) {
        g_mu.pos += ms;
        g_mu.played_ms += ms;
        if (g_mu.pos >= g_mu.len) { g_mu.pos = g_mu.len; g_mu.state = jx::sound::Music::Ended; }
    }
}
const char *sim_music_state()
{
    switch (g_mu.state) {
        case jx::sound::Music::Idle: return "idle";
        case jx::sound::Music::Loading: return "loading";
        case jx::sound::Music::Playing: return "playing";
        case jx::sound::Music::Paused: return "paused";
        case jx::sound::Music::Ended: return "ended";
        default: return "error";
    }
}
uint32_t sim_music_pos() { return g_mu.pos; }
const char *sim_music_path() { return g_mu.path; }
int sim_music_volume() { return g_mu.vol; }
int sim_music_plays() { return g_music_plays; }
bool sim_holds(const char *who) { return g_holds.count(who) != 0; }
void sim_wifi_clear() { g_aps.clear(); }
void sim_wifi_add(const char *ssid, int rssi, int ch, int auth, bool saved)
{
    jx::wifi::Ap a = {};
    snprintf(a.ssid, sizeof a.ssid, "%s", ssid);
    a.rssi = (int8_t)rssi; a.channel = (uint8_t)ch; a.auth = (uint8_t)auth; a.saved = saved;
    g_aps.push_back(a);
}
void sim_wifi_fail(int m) { g_wifi_fail = m; }
bool sim_wifi_active() { return g_wifi_on; }
void sim_wifi_net(bool ok) { g_net_ok = ok; }
void sim_clock_valid(bool v) { g_valid = v; }
const char *sim_last_sound() { return g_last_sound.c_str(); }

namespace jx {
namespace settings {
esp_err_t init() { return ESP_OK; }
int32_t get_i(const char *k, int32_t def) { auto it = g_kv.find(std::string("i:") + k); return it == g_kv.end() ? def : atoi(it->second.c_str()); }
void set_i(const char *k, int32_t v) { g_kv[std::string("i:") + k] = std::to_string(v); }
size_t get_s(const char *k, char *out, size_t cap, const char *def)
{
    auto it = g_kv.find(std::string("s:") + k);
    const char *v = it == g_kv.end() ? (def ? def : "") : it->second.c_str();
    snprintf(out, cap, "%s", v);
    return strlen(out);
}
void set_s(const char *k, const char *v) { g_kv[std::string("s:") + k] = v ? v : ""; }
bool get_blob(const char *k, void *out, size_t len)
{
    auto it = g_kv.find(std::string("b:") + k);
    if (it == g_kv.end() || it->second.size() != len) return false;
    memcpy(out, it->second.data(), len);
    return true;
}
void set_blob(const char *k, const void *d, size_t len) { g_kv[std::string("b:") + k] = std::string((const char *)d, len); }
}  // namespace settings

namespace clock {
void init() {}
bool valid() { return g_valid; }
time_t now() { return (time_t)(g_epoch_ms / 1000); }
int64_t now_ms() { return g_epoch_ms; }
struct tm local(time_t t)
{
    if (!t) t = now();
    struct tm r;
    localtime_s(&r, &t);
    return r;
}
void set(time_t e, const char *) { g_epoch_ms = (int64_t)e * 1000; g_valid = true; }
void set_tz(const char *) {}
const char *tz() { return "CET-1CEST,M3.5.0,M10.5.0/3"; }
time_t last_sync() { return now(); }
const char *last_sync_source() { return "pc"; }
void fmt_time(char *out, size_t cap, const struct tm &t, bool sec)
{
    bool h24 = settings::get_i("h24", 1) != 0;
    int h = t.tm_hour;
    if (!h24) { h %= 12; if (!h) h = 12; }
    if (sec) snprintf(out, cap, h24 ? "%02d:%02d:%02d" : "%d:%02d:%02d", h, t.tm_min, t.tm_sec);
    else snprintf(out, cap, h24 ? "%02d:%02d" : "%d:%02d", h, t.tm_min);
}
void fmt_date(char *out, size_t cap, const struct tm &t)
{
    static const char *wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    snprintf(out, cap, "%s %d %s", wd[t.tm_wday % 7], t.tm_mday, mo[t.tm_mon % 12]);
}
const char *ampm(const struct tm &t) { return settings::get_i("h24", 1) ? "" : (t.tm_hour < 12 ? "AM" : "PM"); }
}  // namespace clock

namespace wifi {
void preinit() {}
esp_err_t start()
{
    if (g_wifi_fail == 1) return ESP_FAIL;
    if (g_wifi_fail == 2) return ESP_ERR_NO_MEM;
    g_wifi_on = true;
    return ESP_OK;
}
void stop() { g_wifi_on = false; g_wifi_conn = false; }
State state() { return g_wifi_on && g_wifi_conn ? State::Connected : State::Off; }
const char *state_text() { return g_wifi_on && g_wifi_conn ? "Connected" : "Not connected"; }
int scan(Ap *out, int max, uint32_t)
{
    if (!g_wifi_on) return 0;
    int n = 0;
    for (auto &a : g_aps) if (n < max) out[n++] = a;
    for (int i = 1; i < n; i++)  // strongest first, as the device does
        for (int k = i; k > 0 && out[k].rssi > out[k - 1].rssi; k--) std::swap(out[k], out[k - 1]);
    return n;
}
esp_err_t connect(const char *, const char *, uint32_t) { return ESP_FAIL; }
esp_err_t connect_saved(uint32_t) { return g_wifi_on && g_net_ok ? (g_wifi_conn = true, ESP_OK) : ESP_FAIL; }
int saved(char (*)[33], int) { return 0; }
void forget(const char *) {}
esp_err_t sync_time(uint32_t) { return ESP_FAIL; }
bool active() { return g_wifi_on; }
int last_reason() { return 0; }
}  // namespace wifi

namespace sound {
void init() {}
void blip(Blip) {}
void set_ui_sounds(bool) {}
void tone(uint16_t hz, uint16_t ms, uint8_t) { g_last_sound = "tone " + std::to_string(hz) + " " + std::to_string(ms); }
static void music_clear() { g_mu.state = Music::Idle; g_mu.path[0] = 0; g_mu.pos = 0; }
bool play(const char *r, bool, uint8_t) { g_last_sound = r ? r : ""; music_clear(); return true; }  // replaces the music
void stop() { music_clear(); }
bool playing() { return g_mu.state == Music::Playing || g_mu.state == Music::Loading; }
bool release_codec(uint32_t) { return true; }
int builtins(const char **names, int max)
{
    static const char *k[] = {"dawn", "soft", "ocean", "rise", "chime", "birds", "pulse", "retro", "siren", "neon"};
    int n = 0;
    for (; n < max && n < 10; n++) names[n] = k[n];
    return n;
}
const char *display_name(const char *r, char *buf, size_t cap)
{
    const char *p = strrchr(r, ':');
    p = p ? p + 1 : r;
    const char *sl = strrchr(p, '/');
    if (sl) p = sl + 1;
    snprintf(buf, cap, "%s", p);
    if (buf[0] >= 'a' && buf[0] <= 'z') buf[0] -= 32;
    return buf;
}
bool play_ramp(const char *r, bool l, uint8_t v, uint32_t) { return play(r, l, v); }
void set_voice_volume(uint8_t) {}

bool music_play(const char *path, uint32_t start_ms, uint8_t vol)
{
    g_music_plays++;
    snprintf(g_mu.path, sizeof g_mu.path, "%s", path);
    g_mu.vol = vol;
    g_mu.pos = start_ms;
    g_mu.played_ms = 0;
    g_mu.broken = strstr(path, "broken") != nullptr;
    g_mu.len = fake_len(path, &g_mu.known_after);
    if (!storage::exists(path)) g_mu.broken = true;  // a missing file cannot be opened
    g_mu.state = Music::Loading;
    return true;
}
void music_pause(bool p)
{
    if (p && g_mu.state == Music::Playing) g_mu.state = Music::Paused;
    else if (!p && g_mu.state == Music::Paused) g_mu.state = Music::Playing;
}
void music_seek(uint32_t ms)
{
    if (g_mu.state == Music::Idle) return;
    g_mu.pos = ms > g_mu.len ? g_mu.len : ms;
}
void music_set_volume(uint8_t v) { g_mu.vol = v; }
uint32_t music_underruns() { return 0; }
MusicInfo music_info()
{
    MusicInfo i = {};
    i.state = g_mu.state;
    i.pos_ms = g_mu.pos;
    i.len_ms = (g_mu.known_after && g_mu.played_ms < g_mu.known_after) ? 0 : g_mu.len;
    i.rate = 44100;
    i.kbps = 128;
    i.channels = 2;
    snprintf(i.path, sizeof i.path, "%s", g_mu.path);
    return i;
}
}  // namespace sound

namespace alarms {
void init() {}
int count() { return 0; }
Alarm get(int) { return Alarm{}; }
int add(const Alarm &) { return -1; }
void update(int, const Alarm &) {}
void remove(int) {}
time_t next(int *s) { if (s) *s = -1; return 0; }
int due(time_t) { return -1; }
void ring_started(int) {}
void snooze(int) {}
void dismiss(int) {}
}  // namespace alarms

namespace power {
void init() {}
void tick() {}
void activity() {}
void hold(const char *who) { g_holds.insert(who); }
void release(const char *who) { g_holds.erase(who); }
bool dimmed() { return false; }
void sleep_now() { fprintf(stderr, "sleep_now() called\n"); exit(0); }
}  // namespace power

void core_console_register() {}
}  // namespace jx

// media.cpp is compiled with /FIsim_fopen.h: its fopen() of "/sd/..." goes to the simulated card folder
FILE *sim_fopen(const char *path, const char *mode) { return jx::storage::open(path, mode); }
