// JANUS system services shared by MENU, SCHOOL and STUDIO.
// Threading: everything here is safe to call from the UI task. Functions marked [any] are safe from any task.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <time.h>
#include "esp_err.h"

#if defined(_MSC_VER)
#define JX_NORETURN __declspec(noreturn)
#define JX_NORETURN_SUFFIX
#else
#define JX_NORETURN
#define JX_NORETURN_SUFFIX __attribute__((noreturn))
#endif

namespace jx {

// ============================ settings (NVS, namespace "janus") ============================
namespace settings {
esp_err_t init();                                    // nvs_flash_init (erases NVS only if it is corrupt/old format)
int32_t get_i(const char *key, int32_t def);         // keys <= 15 chars
void set_i(const char *key, int32_t v);
size_t get_s(const char *key, char *out, size_t cap, const char *def);
void set_s(const char *key, const char *v);
bool get_blob(const char *key, void *out, size_t len);  // exact length match
void set_blob(const char *key, const void *data, size_t len);
// Well-known keys (all apps): "tz" (POSIX TZ string), "bl" (backlight 1..255), "vol" (0..100),
// "dim_s" (dim after s, 0=never), "sleep_s" (deep sleep after s, 0=never), "def_sys" (1 school / 2 studio),
// "boot_to" (menu countdown s, 0 = wait forever), "h24" (1 = 24 h clock), "snd_ui_<sys>" (UI sounds 0/1).
}  // namespace settings

// ============================ clock ============================
namespace clock {
void init();                         // applies TZ from settings; time survives resets/deep sleep (RTC timer)
bool valid();                        // false after a full power loss until set (no RTC chip on this board)
time_t now();                        // UTC epoch seconds [any]
int64_t now_ms();                    // UTC epoch milliseconds (smooth countdowns, stopwatch) [any]
struct tm local(time_t t = 0);       // t = 0 -> now [any]
void set(time_t utc_epoch, const char *source);  // "pc", "wifi", "manual"; marks valid, records last sync
void carry_save();  // just before a reset that clears the RTC timer: init() puts the time back after it
void set_tz(const char *posix_tz);   // e.g. "CET-1CEST,M3.5.0,M10.5.0/3" (Italy default)
const char *tz();
time_t last_sync();                  // 0 = never
const char *last_sync_source();
// Formatting helpers (respect "h24"): "07:05" / "7:05", "Sat 12 Dec", "PM" (empty in 24 h mode)
void fmt_time(char *out, size_t cap, const struct tm &t, bool seconds = false);
void fmt_date(char *out, size_t cap, const struct tm &t);  // "Sat 12 Dec"
const char *ampm(const struct tm &t);
}  // namespace clock

// ============================ Wi-Fi + SNTP ============================
namespace wifi {
struct Ap { char ssid[33]; int8_t rssi; uint8_t auth; uint8_t channel; bool saved; };
enum class State : uint8_t { Off, Scanning, Connecting, Connected, Failed };
void preinit();                      // at boot: creates the never-freed parts (avoids heap fragmentation)
esp_err_t start();                   // lazy: allocates the Wi-Fi driver (~50 KB RAM); call stop() when done
void stop();                         // frees the driver
State state();
const char *state_text();            // "Not connected", "Wrong password", "Network not found", ...
int scan(Ap *out, int max, uint32_t timeout_ms = 6000);  // blocking, returns count (sorted by rssi)
esp_err_t connect(const char *ssid, const char *pass, uint32_t timeout_ms = 12000);  // saves on success
esp_err_t connect_saved(uint32_t timeout_ms = 12000);     // tries saved networks, strongest first
int saved(char (*ssids)[33], int max);
void forget(const char *ssid);
// Sync the clock over SNTP (connects with saved networks if needed, disconnects + stops after).
esp_err_t sync_time(uint32_t timeout_ms = 20000);
bool active();                      // driver currently allocated (start() was called, stop() was not)
int last_reason();                   // last WIFI_REASON_* seen (0 = none)
}  // namespace wifi

// ============================ sound ============================
namespace sound {
// One playback voice + UI blips, mixed in a dedicated task. The codec is powered while playing and ~4 s after.
void init();
enum class Blip : uint8_t { Move, Select, Back, Error, Toggle, Boot };
void blip(Blip b);                   // short UI sound; ignored if UI sounds are off for this system [any]
void set_ui_sounds(bool on);
void tone(uint16_t hz, uint16_t ms, uint8_t vol = 100);  // [any]
// Ringtones: a built-in name ("built-in:dawn") or a file ("/sd/janus/ringtones/x.jrt|.wav|.mp3").
bool play(const char *ringtone, bool loop = false, uint8_t vol_0_100 = 0 /*0 = system volume*/);
void stop();                         // [any]
bool playing();                      // [any]
// The codec stays powered a few seconds after a sound (powering it down clicks). The microphone shares it: this
// powers it down now unless something is sounding, waiting up to wait_ms. true = the codec is off. [any]
bool release_codec(uint32_t wait_ms);
int builtins(const char **names, int max);  // list of built-in ringtone names
const char *display_name(const char *ringtone, char *buf, size_t cap);  // "Dawn", "my_song"
// Extras: play with a volume fade-in (ramp_ms > 0: gain 8% -> 100% over ramp_ms, for alarms).
bool play_ramp(const char *ringtone, bool loop, uint8_t vol_0_100, uint32_t ramp_ms);
// Software gain of the current voice 0..100 (default 100, reset at each play). Call repeatedly to ramp by hand.
void set_voice_volume(uint8_t v_0_100);  // [any]

// ---- Music (phase 4): one MP3 or WAV track with pause, seek, position and length [any task].
// Shares the single voice with ringtones: play()/an alarm replaces the music (state goes to Idle, the app may
// start it again). stop() stops it. Paths up to kMaxPath-1 chars.
constexpr size_t kMaxPath = 160;
enum class Music : uint8_t { Idle, Loading, Playing, Paused, Ended, Error };
bool music_play(const char *path, uint32_t start_ms = 0, uint8_t vol_0_100 = 0 /*0 = system volume*/);
void music_pause(bool pause);
void music_seek(uint32_t ms);               // MP3: exact for CBR, ~1 % for VBR with a Xing table, else by bitrate
void music_set_volume(uint8_t vol_0_100);   // live, does not change the system volume
struct MusicInfo {
    Music state;
    uint32_t pos_ms, len_ms;  // len_ms 0 = unknown yet
    uint32_t rate;            // Hz
    uint16_t kbps;            // MP3 bitrate (first frame / average for VBR), WAV: data rate
    uint8_t channels;
    char path[kMaxPath];
};
MusicInfo music_info();
uint32_t music_underruns();  // MP3 chunks the decoder could not fill in time since boot (diagnostics)
}  // namespace sound

// ============================ media tags ============================
namespace media {
// Title / artist / album from ID3v2.2-2.4 (Latin-1, UTF-16, UTF-8 text) or ID3v1 (MP3), LIST/INFO (WAV).
// Text comes back as UTF-8. Missing fields are "". Returns false if the file cannot be read (fields "").
struct Tags {
    char title[80], artist[64], album[64];
    uint16_t track;  // 0 = unknown
};
bool read_tags(const char *path, Tags *out);
bool is_audio(const char *name);  // .mp3 / .wav (any case)
}  // namespace media

// ============================ alarms ============================
namespace alarms {
constexpr int kMax = 8;
struct Alarm {
    uint8_t used;        // slot in use
    uint8_t enabled;
    uint8_t hour, minute;
    uint8_t days;        // bit0 = Monday ... bit6 = Sunday; 0 = one-shot (next occurrence, then disables)
    uint8_t snooze_min;  // 0 = no snooze
    uint8_t volume;      // 0..100, 0 = system volume
    uint8_t ramp;        // 1 = fade in over 30 s
    char label[24];
    char ringtone[64];
};
void init();                         // loads from NVS
int count();                         // used slots
Alarm get(int slot);
int add(const Alarm &a);             // returns slot or -1 when full
void update(int slot, const Alarm &a);
void remove(int slot);
// Next ring time across all enabled alarms (and an active snooze). 0 = none. *slot_out may be -1 for snooze.
time_t next(int *slot_out = nullptr);
// Called by the UI loop once per second (and right after boot): returns slot that is due now, or -1.
int due(time_t now);
void ring_started(int slot);         // marks fired (one-shot alarms disable themselves)
void snooze(int slot);               // re-ring after snooze_min
void dismiss(int slot);
}  // namespace alarms

// ============================ storage ============================
namespace storage {
// Internal storage: the "sys" flash partition (896 KB, FAT + wear levelling) mounted at /data. Always present,
// so app data never depends on the microSD card. Formatted automatically only the first time (it is ours).
// microSD: /sd (jx::hal::sd_mount, never formatted). Layout: /data/notes, /data/school, /sd/janus/...
esp_err_t init();                    // mounts /data (call once at boot)
bool data_ok();                      // /data mounted
bool sd_ok();                        // /sd mounted (card present)
bool ensure_dir(const char *path);   // mkdir -p
// Write a whole file safely: writes "<path>.tmp" then renames over the old file, so a crash or a flat battery
// mid-write never leaves a half file. Returns false on error (disk full, no card...).
bool write_atomic(const char *path, const void *data, size_t len);
// Why the last write_atomic() failed: 0 = it did not; ENOSPC = the volume is full; else an errno (EIO: card
// gone or unreadable, ENOMEM, EMFILE/ENFILE: too many open files...). Same task only (not thread-safe).
int last_write_error();
long read_all(const char *path, void *buf, size_t cap);  // bytes read, -1 if missing; never writes past cap
long file_size(const char *path);    // -1 if missing
bool exists(const char *path);
bool remove(const char *path);       // a file
bool remove_dir(const char *path);   // an empty folder
bool rename(const char *from, const char *to);
// Type, size and modification time of a file or folder (any out pointer may be null). false if missing.
bool info(const char *path, bool *is_dir, long *size, time_t *mtime);
// fopen() for streaming (the PC link's get/put). Close with fclose(). errno is set on failure.
FILE *open(const char *path, const char *mode);
// Lists a directory (no "." / ".."): fn(ctx, name, is_dir, size, mtime) per entry, in no particular order.
// Return false from fn to stop early. Returns the number of entries visited, -1 if the folder is missing.
using ListFn = bool (*)(void *ctx, const char *name, bool is_dir, long size, time_t mtime);
int list_dir(const char *path, ListFn fn, void *ctx);
// Free / total bytes of the volume holding `path` ("/data/..." or "/sd/..."). false if unknown.
bool space(const char *path, uint64_t *free_b, uint64_t *total_b);
// Internal storage health: bytes the volume reports used that no file or folder holds (clusters lost when the
// power or a flash cut a write short). A few KB is normal; hundreds of KB means the disk "fills up" for nothing.
long data_lost_bytes();
// Repair /data: copies every file to /sd/janus/backup/data-<time>/ (kept), formats the internal partition and
// copies the files back. Needs the microSD card. `msg` gets a short result for the screen. Takes seconds.
bool repair_data(char *msg, size_t cap);
}  // namespace storage

// ============================ countdown timer (one, shared by SCHOOL and STUDIO) ============================
// Kept as an absolute end time in NVS: it keeps running across app switches, restarts and deep sleep, and the
// device wakes from sleep to ring it. The shell rings it (power::sleep_now programs the wake-up).
namespace timer {
enum class State : uint8_t { Idle, Running, Paused };
struct Pomodoro { uint8_t work_min, short_min, long_min, every; };  // defaults 25 / 5 / 15 / 4
void init();
void start(uint32_t seconds, const char *label);  // replaces any running timer (label <= 23 chars)
void start_pomodoro();               // phase 1 = work; the ring screen moves it to the next phase
void pause();
void resume();
void cancel();
void add_seconds(int32_t s);         // +1 min etc. while running or paused (never below 1 s)
State state();
uint32_t remaining_ms();             // 0 when idle
uint32_t total_s();                  // length of the current run
const char *label();
time_t end();                        // UTC end time while running, else 0
// Pomodoro: phase 0 = off; odd phases work, even phases break (every Nth break is long). Rings say what's next.
int pomodoro_phase();
bool pomodoro_is_break();
Pomodoro pomodoro_cfg();
void set_pomodoro_cfg(const Pomodoro &p);
void next_pomodoro_phase();          // starts the following phase (called when its ring is dismissed)
int pomodoro_today();                // focus sessions finished today (counted when their ring starts)
// For the shell:
bool due(time_t now);                // running and finished
void clock_jumped(int64_t delta_ms);  // called by clock::set so the remaining time stays the same
void ring_started();                 // -> Idle (keeps the pomodoro phase so next_pomodoro_phase() can follow)
}  // namespace timer

// ============================ reminders (stored in /data/school/reminders.bin, rung by both systems) ============================
namespace reminders {
constexpr int kMax = 48;
enum class Repeat : uint8_t { None, Daily, Weekdays, Weekly, Monthly };
struct Reminder {
    time_t when;         // UTC; 0 = no time (a plain to-do item that never rings)
    uint32_t id;         // unique, never reused (stable across edits)
    uint8_t repeat;      // Repeat
    uint8_t done;        // ticked off
    uint8_t rung;        // a one-off reminder rang and was not ticked off yet (shown as overdue)
    uint8_t day;         // Monthly: the day of the month to keep (set by the core; 31 -> last day of short months)
    char text[72];
};
void init();                         // loads the file (call after storage::init)
int count();
Reminder get(int i);                 // sorted: undone timed (soonest first), undone untimed, done (newest first)
int find(uint32_t id);               // index of an id, -1 if gone
uint32_t add(const Reminder &r);     // returns the new id (0 when full or the save failed)
bool update(uint32_t id, const Reminder &r);
bool remove(uint32_t id);
bool set_done(uint32_t id, bool done);  // done on a repeating reminder moves it to its next occurrence instead
void snooze(uint32_t id, int minutes);  // rings again in N minutes (does not change the stored time)
int remove_done();                   // deletes ticked-off items, returns how many
int due_today();                     // undone reminders due before midnight today (or overdue)
// For the shell:
time_t next(uint32_t *id_out = nullptr);   // next ring time (incl. snooze), 0 = none
uint32_t due(time_t now);            // id due now, 0 = none
void ring_started(uint32_t id);      // one-off -> rung; repeating -> advances to the next occurrence
bool load_failed();                  // the file exists but could not be read (shown instead of an empty list)
}  // namespace reminders

// Earliest of alarms / timer / reminders (0 = nothing). Used to program the deep-sleep wake-up.
time_t next_wake();

// ============================ power ============================
namespace power {
// Idle policy, run from the UI loop. Dims after "dim_s", then deep-sleeps after "sleep_s"
// (never while USB data is connected, a sound plays, or something holds a wake lock).
void init();
void tick();                         // call every frame
void activity();                     // user did something (keys call this automatically)
void hold(const char *who);          // wake lock (e.g. "timer", "usb", "music")
void release(const char *who);
bool dimmed();
// CPU speed for normal use: 240 MHz when busy, 80 MHz when idle (set by init(); the night clock pins 80 MHz and
// calls this when it closes).
void cpu_normal();
// Enter deep sleep now, programming the RTC timer for the next alarm. Never returns.
JX_NORETURN void sleep_now() JX_NORETURN_SUFFIX;
}  // namespace power

// Registers the console commands (time, tz, alarm, play, stop, wifi, vol). Call after jx::console::start().
void core_console_register();

}  // namespace jx
