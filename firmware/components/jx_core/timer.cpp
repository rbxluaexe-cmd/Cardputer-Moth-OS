// Countdown timer + Pomodoro, shared by both systems. State lives in NVS as an absolute end time (ms since the
// epoch, system clock), so it survives app switches, restarts and deep sleep. Platform-free (also runs in the sim).
#include "jx_core.h"
#include <stdio.h>
#include <string.h>
#include "jx_util.h"

namespace jx::timer {

namespace {
constexpr uint8_t kVersion = 1;
struct Saved {
    uint8_t version;
    uint8_t state;      // State
    uint8_t phase;      // pomodoro phase, 0 = off
    uint8_t pad;
    int64_t end_ms;     // Running: system-clock ms at which it ends
    uint32_t left_ms;   // Paused: what was left
    uint32_t total_s;
    char label[24];
    Pomodoro pomo;
};
Saved s;
bool s_loaded;

int64_t now_ms() { return clock::now_ms(); }

void save() { settings::set_blob("timer", &s, sizeof s); }

Pomodoro defaults() { return Pomodoro{25, 5, 15, 4}; }

void load()
{
    if (s_loaded) return;
    s_loaded = true;
    if (!settings::get_blob("timer", &s, sizeof s) || s.version != kVersion) {
        memset(&s, 0, sizeof s);
        s.version = kVersion;
        s.pomo = defaults();
    }
    if (!s.pomo.work_min) s.pomo = defaults();
    s.label[sizeof s.label - 1] = 0;
}

void phase_label(int phase, char *out, size_t cap)
{
    if (phase % 2 == 1) snprintf(out, cap, "Focus %d/%d", (phase / 2) % s.pomo.every + 1, s.pomo.every);
    else if ((phase / 2) % s.pomo.every == 0) jx_cpy(out, cap, "Long break");
    else jx_cpy(out, cap, "Short break");
}

uint32_t phase_seconds(int phase)
{
    if (phase % 2 == 1) return s.pomo.work_min * 60u;
    return ((phase / 2) % s.pomo.every == 0 ? s.pomo.long_min : s.pomo.short_min) * 60u;
}

void run(uint32_t seconds, const char *label)
{
    if (seconds < 1) seconds = 1;
    s.state = (uint8_t)State::Running;
    s.total_s = seconds;
    s.end_ms = now_ms() + (int64_t)seconds * 1000;
    s.left_ms = 0;
    jx_cpy(s.label, sizeof s.label, label ? label : "");
    save();
}
}  // namespace

void init() { load(); }

void start(uint32_t seconds, const char *label)
{
    load();
    s.phase = 0;
    run(seconds, label && label[0] ? label : "Timer");
}

void start_pomodoro()
{
    load();
    s.phase = 1;
    char l[24];
    phase_label(1, l, sizeof l);
    run(phase_seconds(1), l);
}

void next_pomodoro_phase()
{
    load();
    if (!s.phase) return;
    int p = s.phase + 1;
    if (p > 2 * s.pomo.every) p = 1;  // after the long break a new round starts
    s.phase = (uint8_t)p;
    char l[24];
    phase_label(p, l, sizeof l);
    run(phase_seconds(p), l);
}

void pause()
{
    load();
    if (s.state != (uint8_t)State::Running) return;
    int64_t left = s.end_ms - now_ms();
    s.left_ms = left > 1000 ? (uint32_t)left : 1000;
    s.state = (uint8_t)State::Paused;
    save();
}

void resume()
{
    load();
    if (s.state != (uint8_t)State::Paused) return;
    s.end_ms = now_ms() + s.left_ms;
    s.state = (uint8_t)State::Running;
    save();
}

void cancel()
{
    load();
    s.state = (uint8_t)State::Idle;
    s.phase = 0;
    save();
}

void add_seconds(int32_t sec)
{
    load();
    if (s.state == (uint8_t)State::Running) {
        int64_t e = s.end_ms + (int64_t)sec * 1000, min = now_ms() + 1000;
        s.end_ms = e < min ? min : e;
    } else if (s.state == (uint8_t)State::Paused) {
        int64_t l = (int64_t)s.left_ms + (int64_t)sec * 1000;
        s.left_ms = l < 1000 ? 1000 : (uint32_t)l;
    } else return;
    if (sec > 0) s.total_s += (uint32_t)sec;
    save();
}

State state() { load(); return (State)s.state; }

uint32_t remaining_ms()
{
    load();
    if (s.state == (uint8_t)State::Paused) return s.left_ms;
    if (s.state != (uint8_t)State::Running) return 0;
    int64_t l = s.end_ms - now_ms();
    return l > 0 ? (uint32_t)l : 0;
}

uint32_t total_s() { load(); return s.total_s; }
const char *label() { load(); return s.label; }
time_t end() { load(); return s.state == (uint8_t)State::Running ? (time_t)((s.end_ms + 999) / 1000) : 0; }
int pomodoro_phase() { load(); return s.phase; }
bool pomodoro_is_break() { load(); return s.phase && s.phase % 2 == 0; }
Pomodoro pomodoro_cfg() { load(); return s.pomo; }

void set_pomodoro_cfg(const Pomodoro &p)
{
    load();
    s.pomo = p;
    if (s.pomo.work_min < 1) s.pomo.work_min = 1;
    if (s.pomo.short_min < 1) s.pomo.short_min = 1;
    if (s.pomo.long_min < 1) s.pomo.long_min = 1;
    if (s.pomo.every < 1) s.pomo.every = 1;
    save();
}

bool due(time_t)
{
    load();
    return s.state == (uint8_t)State::Running && s.end_ms <= now_ms();
}

void clock_jumped(int64_t delta_ms)
{
    load();
    if (s.state != (uint8_t)State::Running) return;
    s.end_ms += delta_ms;
    save();
}

static int today_key()
{
    if (!clock::valid()) return 0;
    struct tm t = clock::local();
    return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

int pomodoro_today()
{
    int k = today_key();
    return k && settings::get_i("pomo_day", 0) == k ? settings::get_i("pomo_n", 0) : 0;
}

void ring_started()
{
    load();
    if (s.phase % 2 == 1) {  // a focus session just finished
        int n = pomodoro_today() + 1;
        settings::set_i("pomo_day", today_key());
        settings::set_i("pomo_n", n);
    }
    s.state = (uint8_t)State::Idle;
    save();
}

}  // namespace jx::timer
