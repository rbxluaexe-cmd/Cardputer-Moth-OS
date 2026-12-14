#pragma once
#include <stdint.h>
// Simulator controls for the fake clock (core_stub.cpp)
void sim_clock_set_local(int y, int mo, int d, int h, int mi);
void sim_clock_advance(uint32_t ms);
void sim_clock_valid(bool v);
const char *sim_last_sound();
const char *sim_music_state();        // idle loading playing paused ended error
uint32_t sim_music_pos();
const char *sim_music_path();
int sim_music_volume();
int sim_music_plays();               // how many music_play() calls so far
bool sim_holds(const char *who);     // power::hold(who) is active

// ---- STUDIO Lab simulator (lab_stub.cpp + the Wi-Fi part of core_stub.cpp) ----
void sim_wifi_clear();
void sim_wifi_add(const char *ssid, int rssi, int channel, int auth, bool saved);
void sim_wifi_fail(int mode);            // 0 ok, 1 start() fails, 2 start() = no memory
void sim_wifi_net(bool ok);                // "wifi net ok": connect_saved() works (Roku tests)
bool sim_wifi_active();                  // wifi::start() without wifi::stop()
#ifdef SIM_HAS_LAB
void sim_lab_pump(uint32_t dt_ms);       // advances the lab clock, runs lab tasks and finished scan jobs
int sim_lab_cmd(const char *cmd, const char *arg);   // script command: 1 handled, 0 not a lab command, -1 error
int sim_lab_expect(const char *arg);                 // "expect lab <arg>": 1 true, 0 false, -1 unknown
void sim_lab_state(char *out, int cap);              // which lab resources are still active
#else
inline void sim_lab_pump(uint32_t) {}
inline int sim_lab_cmd(const char *, const char *) { return 0; }
inline int sim_lab_expect(const char *) { return -1; }
#endif

// ---- STUDIO game runtime (game_sim.cpp) ----
#ifdef SIM_HAS_GAME
int sim_game_cmd(const char *cmd, const char *arg);  // script command: 1 handled, 0 not a game command, -1 error
int sim_game_expect(const char *arg);                // "expect <what> ...": 1 true, 0 false, -1 not a game expect
#else
inline int sim_game_cmd(const char *, const char *) { return 0; }
inline int sim_game_expect(const char *) { return -1; }
#endif
