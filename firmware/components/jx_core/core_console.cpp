// Console commands for the system services. Every reply line that ends a command starts with "ok" or "err".
#include "jx_core.h"
#include "jx_console.h"
#include <string.h>
#include "jx_util.h"
#include <stdlib.h>
#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "jx_hal.h"

namespace jx {

using jx::console::reply;

static void cmd_time(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "set")) {
        if (argc < 3) { reply("err usage: time set <epoch>"); return; }
        long long e = atoll(argv[2]);
        if (e < 1735689600LL) { reply("err epoch too small (before 2025-01-01)"); return; }
        clock::set((time_t)e, "pc");
        reply("ok time set, valid=%d", (int)clock::valid());
        return;
    }
    struct tm t = clock::local();
    char d[24], hm[12];
    clock::fmt_date(d, sizeof d, t);
    clock::fmt_time(hm, sizeof hm, t, true);
    reply("ok %04d-%02d-%02d %02d:%02d:%02d (%s %s) epoch=%lld valid=%d tz=%s last_sync=%lld src=%s",
          t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, d, hm,
          (long long)clock::now(), (int)clock::valid(), clock::tz(), (long long)clock::last_sync(),
          clock::last_sync_source()[0] ? clock::last_sync_source() : "-");
}

static void cmd_tz(int argc, char **argv)
{
    if (argc < 2) { reply("ok tz=%s", clock::tz()); return; }
    clock::set_tz(argv[1]);
    reply("ok tz=%s", clock::tz());
}

static void fmt_days(uint8_t days, char *out)
{
    for (int i = 0; i < 7; i++) out[i] = (days & (1 << i)) ? '1' : '0';
    out[7] = 0;
}

static void cmd_alarm(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "list";
    if (!strcmp(sub, "list")) {
        for (int i = 0; i < alarms::kMax; i++) {
            alarms::Alarm a = alarms::get(i);
            if (!a.used) continue;
            char days[8];
            fmt_days(a.days, days);
            reply("  %d %02d:%02d days=%s en=%d snooze=%d ring=%s \"%s\"", i, a.hour, a.minute, days, a.enabled,
                  a.snooze_min, a.ringtone, a.label);
        }
        int slot = -1;
        time_t n = alarms::next(&slot);
        reply("ok %d alarm(s), next=%lld slot=%d", alarms::count(), (long long)n, slot);
    } else if (!strcmp(sub, "add")) {
        int h, m;
        if (argc < 3 || sscanf(argv[2], "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) {
            reply("err usage: alarm add HH:MM [1111100] [label]");
            return;
        }
        alarms::Alarm a = {};
        a.used = 1;
        a.enabled = 1;
        a.hour = (uint8_t)h;
        a.minute = (uint8_t)m;
        a.snooze_min = 9;
        a.ramp = 1;
        strcpy(a.ringtone, "built-in:dawn");
        int li = 3;
        if (argc > 3 && strlen(argv[3]) == 7 && strspn(argv[3], "01") == 7) {
            for (int i = 0; i < 7; i++)
                if (argv[3][i] == '1') a.days |= 1 << i;
            li = 4;
        }
        if (argc > li) jx_cpy(a.label, sizeof a.label, argv[li]);
        int s = alarms::add(a);
        if (s < 0) reply("err all %d alarm slots are used", alarms::kMax);
        else reply("ok slot=%d", s);
    } else if (!strcmp(sub, "rm")) {
        if (argc < 3) { reply("err usage: alarm rm <slot>"); return; }
        int s = atoi(argv[2]);
        if (s < 0 || s >= alarms::kMax || !alarms::get(s).used) { reply("err no alarm in slot %d", s); return; }
        alarms::remove(s);
        reply("ok");
    } else {
        reply("err usage: alarm list | add HH:MM [mask] [label] | rm <slot>");
    }
}

static void cmd_play(int argc, char **argv)
{
    if (argc < 2) { reply("err usage: play <name|built-in:name|/sd/janus/ringtones/x.jrt>"); return; }
    char path[96];
    if (argv[1][0] != '/' && strncmp(argv[1], "built-in:", 9)) snprintf(path, sizeof path, "built-in:%s", argv[1]);
    else snprintf(path, sizeof path, "%s", argv[1]);
    bool loop = argc > 2 && !strcmp(argv[2], "loop");
    if (sound::play(path, loop)) reply("ok playing %s", path);
    else reply("err cannot play %s (see log)", path);
}

// music play <path> [start_ms] [vol] | pause | resume | seek <ms> | vol <v> | stop | stat | tags <path>
static void cmd_music(int argc, char **argv)
{
    static const char *const kState[] = {"idle", "loading", "playing", "paused", "ended", "error"};
    const char *sub = argc > 1 ? argv[1] : "stat";
    if (!strcmp(sub, "play") && argc > 2) {
        uint32_t ms = argc > 3 ? (uint32_t)strtoul(argv[3], nullptr, 10) : 0;
        uint8_t v = argc > 4 ? (uint8_t)atoi(argv[4]) : 0;
        reply(sound::music_play(argv[2], ms, v) ? "ok" : "err cannot play");
    } else if (!strcmp(sub, "pause")) { sound::music_pause(true); reply("ok"); }
    else if (!strcmp(sub, "resume")) { sound::music_pause(false); reply("ok"); }
    else if (!strcmp(sub, "seek") && argc > 2) { sound::music_seek((uint32_t)strtoul(argv[2], nullptr, 10)); reply("ok"); }
    else if (!strcmp(sub, "vol") && argc > 2) { sound::music_set_volume((uint8_t)atoi(argv[2])); reply("ok"); }
    else if (!strcmp(sub, "stop")) { sound::stop(); reply("ok"); }
    else if (!strcmp(sub, "tags") && argc > 2) {
        media::Tags t;
        bool ok = media::read_tags(argv[2], &t);
        reply("%s title=\"%s\" artist=\"%s\" album=\"%s\" track=%u", ok ? "ok" : "err", t.title, t.artist,
                       t.album, t.track);
    } else {
        sound::MusicInfo m = sound::music_info();
        reply("ok state=%s pos=%lu len=%lu rate=%lu kbps=%u ch=%u under=%lu heap=%lu path=%s", kState[(int)m.state],
                       (unsigned long)m.pos_ms, (unsigned long)m.len_ms, (unsigned long)m.rate, m.kbps, m.channels,
                       (unsigned long)sound::music_underruns(), (unsigned long)esp_get_free_heap_size(), m.path);
    }
}

static void cmd_stop(int, char **)
{
    sound::stop();
    reply("ok");
}

// set <key> [int]: read or write an integer setting (used by tests and the PC app)
static void cmd_set(int argc, char **argv)
{
    if (argc < 2 || strlen(argv[1]) > 15) { reply("err usage: set <key> [int]"); return; }
    if (argc >= 3) settings::set_i(argv[1], (int32_t)strtol(argv[2], nullptr, 10));
    reply("ok %s=%ld", argv[1], (long)settings::get_i(argv[1], -1));
}

static void cmd_vol(int argc, char **argv)
{
    if (argc >= 2) {
        int v = atoi(argv[1]);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        settings::set_i("vol", v);
        jx::hal::audio_set_volume((uint8_t)v);
    }
    reply("ok vol=%d", (int)settings::get_i("vol", 60));
}

static const char *auth_name(uint8_t a)
{
    switch (a) {
        case 0: return "open";
        case 1: return "wep";
        case 2: return "wpa";
        case 3: return "wpa2";
        case 4: return "wpa/wpa2";
        case 6: return "wpa3?";
        case 7: return "wpa2/wpa3";
        case 8: return "wpa3";
        default: return "other";
    }
}

static void cmd_wifi(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "status";
    if (!strcmp(sub, "up")) {  // connect to a saved network and stay connected (tests: games with Wi-Fi on)
        esp_err_t e = wifi::connect_saved(15000);
        if (e == ESP_OK) reply("ok connected, free heap %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        else reply("err %s", wifi::state_text());
        return;
    }
    if (!strcmp(sub, "down")) { wifi::stop(); reply("ok stopped"); return; }
    if (!strcmp(sub, "scan")) {
        bool was = wifi::active();
        wifi::Ap *aps = (wifi::Ap *)malloc(sizeof(wifi::Ap) * 20);
        if (!aps) { reply("err out of memory"); return; }
        int n = wifi::scan(aps, 20, 8000);
        for (int i = 0; i < n; i++)
            reply("  %-32s %4d dBm ch%-2d %-9s%s", aps[i].ssid, aps[i].rssi, aps[i].channel, auth_name(aps[i].auth),
                  aps[i].saved ? " saved" : "");
        free(aps);
        if (!was) wifi::stop();
        if (n == 0 && !wifi::active() && !was) reply("ok 0 networks (or Wi-Fi unavailable: %s)", wifi::state_text());
        else reply("ok %d network(s)", n);
    } else if (!strcmp(sub, "join")) {
        if (argc < 3) { reply("err usage: wifi join \"<ssid>\" \"<pass>\""); return; }
        bool was = wifi::active();
        esp_err_t e = wifi::connect(argv[2], argc > 3 ? argv[3] : "", 15000);
        if (e == ESP_OK) reply("ok %s", wifi::state_text());
        else reply("err %s", wifi::state_text());
        if (!was) wifi::stop();
    } else if (!strcmp(sub, "sync")) {
        esp_err_t e = wifi::sync_time(25000);
        if (e == ESP_OK) reply("ok synced, epoch=%lld", (long long)clock::now());
        else reply("err %s", wifi::state_text());
    } else if (!strcmp(sub, "forget")) {
        if (argc < 3) { reply("err usage: wifi forget \"<ssid>\""); return; }
        wifi::forget(argv[2]);
        reply("ok");
    } else if (!strcmp(sub, "status")) {
        char (*s)[33] = (char (*)[33])malloc(33 * 5);
        int n = s ? wifi::saved(s, 5) : 0;
        reply("ok state=%d \"%s\" active=%d saved=%d free_heap=%u", (int)wifi::state(), wifi::state_text(),
              (int)wifi::active(), n, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        free(s);
    } else {
        reply("err usage: wifi scan | join \"<ssid>\" \"<pass>\" | sync | forget \"<ssid>\" | status");
    }
}

// timer start <seconds> [label] | pause | resume | cancel | pomo | status
static void cmd_timer(int argc, char **argv)
{
    console::frame_lock();  // the UI task reads the same state
    const char *op = argc >= 2 ? argv[1] : "status";
    if (!strcmp(op, "start") && argc >= 3) timer::start((uint32_t)strtoul(argv[2], nullptr, 10), argc >= 4 ? argv[3] : "Timer");
    else if (!strcmp(op, "pause")) timer::pause();
    else if (!strcmp(op, "resume")) timer::resume();
    else if (!strcmp(op, "cancel")) timer::cancel();
    else if (!strcmp(op, "pomo")) timer::start_pomodoro();
    static const char *kSt[] = {"idle", "running", "paused"};
    reply("ok timer=%s left_ms=%lu total_s=%lu label=\"%s\" phase=%d end=%lld", kSt[(int)timer::state()],
                   (unsigned long)timer::remaining_ms(), (unsigned long)timer::total_s(), timer::label(),
                   timer::pomodoro_phase(), (long long)timer::end());
    console::frame_unlock();
}

// rem list | add <minutes-from-now|0> <repeat 0-4> <text...> | done <id> | rm <id>
static void cmd_rem(int argc, char **argv)
{
    console::frame_lock();
    const char *op = argc >= 2 ? argv[1] : "list";
    if (!strcmp(op, "add") && argc >= 5) {
        reminders::Reminder r = {};
        long m = strtol(argv[2], nullptr, 10);
        r.when = m ? clock::now() + m * 60 : 0;
        r.repeat = (uint8_t)atoi(argv[3]);
        size_t n = 0;
        for (int i = 4; i < argc && n < sizeof r.text - 1; i++) {
            if (n) r.text[n++] = ' ';
            size_t l = strlen(argv[i]);
            if (l > sizeof r.text - 1 - n) l = sizeof r.text - 1 - n;
            memcpy(r.text + n, argv[i], l);
            n += l;
        }
        r.text[n] = 0;
        reply("added id=%lu", (unsigned long)reminders::add(r));
    } else if (!strcmp(op, "done") && argc >= 3) reminders::set_done((uint32_t)strtoul(argv[2], nullptr, 10), true);
    else if (!strcmp(op, "rm") && argc >= 3) reminders::remove((uint32_t)strtoul(argv[2], nullptr, 10));
    for (int i = 0; i < reminders::count(); i++) {
        reminders::Reminder r = reminders::get(i);
        reply("  id=%lu when=%lld rep=%u done=%u rung=%u \"%s\"", (unsigned long)r.id, (long long)r.when,
                       r.repeat, r.done, r.rung, r.text);
    }
    uint32_t nid = 0;
    time_t nx = reminders::next(&nid);
    reply("ok %d reminder(s), next=%lld id=%lu failed=%d", reminders::count(), (long long)nx,
                   (unsigned long)nid, (int)reminders::load_failed());
    console::frame_unlock();
}

// fs: storage status
namespace storage { extern int g_storage_mount_cost; }
// fs rm only works inside JANUS's own storage: internal /data and the card's /sd/janus folder. The user's own
// files on the card are never reachable from the console (their rule: never delete my files without asking).
static bool fs_path_ok(const char *p)
{
    if (!p || strstr(p, "..")) return false;
    return !strncmp(p, "/data/", 6) || !strncmp(p, "/sd/janus/", 10);
}

static bool fs_ls_cb(void *, const char *name, bool is_dir, long size, time_t mtime)
{
    reply("  %s%s %ld %lld", name, is_dir ? "/" : "", size, (long long)mtime);
    return true;
}

// heap: free/largest per region; heap walk [min]: the used blocks of at least `min` bytes (address, size), to find
// what stays allocated (diagnostics). Blocks are collected first, then printed: nothing may print inside the walk.
static void cmd_heap(int argc, char **argv)
{
    struct Blk { uint32_t a, n; bool used; };
    static Blk *b;
    static int nb, cap;
    cap = argc >= 4 ? 400 : 160;
    b = (Blk *)malloc(sizeof(Blk) * cap);
    if (!b) { reply("err no memory"); return; }
    uint32_t min = argc >= 3 ? (uint32_t)atoi(argv[2]) : 512;
    uint32_t from = argc >= 4 ? (uint32_t)strtoul(argv[3], nullptr, 16) : 0;
    bool walk = argc >= 2 && !strcmp(argv[1], "walk");
    nb = 0;
    struct Ctx { uint32_t min, from; bool walk; } c = {min, from, walk};
    heap_caps_walk(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, [](walker_heap_into_t h, walker_block_info_t bl, void *u) {
        auto *c = (Ctx *)u;
        if (nb >= cap) return false;
        if (!c->walk) {  // one entry per region: a = start, n = size
            if (nb == 0 || b[nb - 1].a != (uint32_t)h.start) b[nb++] = {(uint32_t)h.start, (uint32_t)(h.end - h.start), false};
            return true;
        }
        if (bl.size >= c->min && (uint32_t)(intptr_t)bl.ptr >= c->from) b[nb++] = {(uint32_t)(intptr_t)bl.ptr, (uint32_t)bl.size, bl.used};
        return true;
    }, &c);
    if (!walk) {
        for (int i = 0; i < nb; i++) reply("  region %08lx size %lu", (unsigned long)b[i].a, (unsigned long)b[i].n);
        reply("ok free=%u largest=%u min=%u total=%u dma_free=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
              (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
              (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
              (unsigned)heap_caps_get_total_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
        free(b);
        return;
    }
    for (int i = 0; i < nb; i++) reply("  %s %08lx %6lu", b[i].used ? "used" : "FREE", (unsigned long)b[i].a, (unsigned long)b[i].n);
    reply("ok %d blocks >= %lu", nb, (unsigned long)min);
    free(b);
}

static void cmd_fs(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "ls")) {
        int n = storage::list_dir(argv[2], fs_ls_cb, nullptr);
        if (n < 0) reply("err cannot list %s", argv[2]);
        else reply("ok %d entries", n);
        return;
    }
    if (argc >= 3 && !strcmp(argv[1], "rm")) {
        if (!fs_path_ok(argv[2])) { reply("err rm only inside /data/ or /sd/janus/"); return; }
        console::frame_lock();  // apps may be reading the same file
        bool ok = storage::remove(argv[2]);
        console::frame_unlock();
        reply(ok ? "ok removed %s" : "err cannot remove %s", argv[2]);
        return;
    }
    if (argc >= 2 && !strcmp(argv[1], "check")) { reply("ok lost=%ld", storage::data_lost_bytes()); return; }
    if (argc >= 2 && !strcmp(argv[1], "repair")) {
        char m[120];
        console::frame_lock();
        bool ok = storage::repair_data(m, sizeof m);
        console::frame_unlock();
        reply("%s %s", ok ? "ok" : "err", m);
        return;
    }
    reply("mount_heap_cost=%d", storage::g_storage_mount_cost);
    uint64_t fr = 0, tot = 0;
    bool d = storage::space("/data", &fr, &tot);
    reply("ok data=%d free=%llu total=%llu sd=%d next_wake=%lld", (int)(storage::data_ok() && d),
                   (unsigned long long)fr, (unsigned long long)tot, (int)storage::sd_ok(), (long long)next_wake());
}

void core_console_register()
{
    console::add("time", "time | time set <epoch>", cmd_time);
    console::add("tz", "tz [posix-tz]", cmd_tz);
    console::add("alarm", "alarm list | add HH:MM [mask] [label] | rm <slot>", cmd_alarm);
    console::add("play", "play <ringtone> [loop]", cmd_play);
    console::add("stop", "stop sound", cmd_stop);
    console::add("music", "music play <path> [ms] [vol] | pause | resume | seek <ms> | vol <v> | stop | stat | tags <path>", cmd_music);
    console::add("vol", "vol [0-100]", cmd_vol);
    console::add("volcap", "volcap <0-100>: no sound louder than this until reboot (tests)", [](int argc, char **argv) {
        if (argc < 2) { reply("err usage: volcap <0-100>"); return; }
        jx::hal::audio_set_cap((uint8_t)atoi(argv[1]));
        reply("ok cap=%d", atoi(argv[1]));
    });
    console::add("led", "led <r> <g> <b> | led bl <level>  (RGB LED / backlight tests)", [](int argc, char **argv) {
        if (argc == 3 && !strcmp(argv[1], "bl")) { jx::hal::backlight_set((uint8_t)atoi(argv[2]), 0); reply("ok bl=%d", atoi(argv[2])); return; }
        if (argc < 4) { reply("err usage: led <r> <g> <b> | led bl <level>"); return; }
        jx::hal::led_set((uint8_t)atoi(argv[1]), (uint8_t)atoi(argv[2]), (uint8_t)atoi(argv[3]));
        reply("ok");
    });
    console::add("timer", "timer start <s> [label] | pause | resume | cancel | pomo | status", cmd_timer);
    console::add("rem", "rem list | add <min|0> <repeat> <text> | done <id> | rm <id>", cmd_rem);
    console::add("heap", "heap | heap walk [min_bytes] [from_hex_addr]  (internal RAM regions and blocks)", cmd_heap);
    console::add("fs", "fs (status) | fs ls <dir> | fs rm <path> (only /data/, /sd/janus/) | fs check | fs repair", cmd_fs);
    console::add("set", "set <key> [int]  (read/write an integer setting)", cmd_set);
    console::add("wifi", "wifi scan | join \"ssid\" \"pass\" | up | down | sync | forget | status", cmd_wifi);
}

}  // namespace jx
