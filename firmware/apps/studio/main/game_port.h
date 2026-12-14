// STUDIO game runtime: what differs between the device and the PC simulator.
//   device:    game_port_dev.cpp (ESP_PLATFORM): heap numbers, print to the console, the game session task.
//   simulator: tools/sim/game_sim.cpp: a simulated heap figure, print to stdout; the UI steps the runtime itself.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "game_rt.h"

namespace studio::game {

size_t port_heap_free();                     // free system heap (internal RAM) now
size_t port_heap_largest();                  // largest free block
void port_print(const char *s, size_t n);    // print() of a script
bool port_imu_start();                       // motion sensor for sensor.* (games that ask for it in game.json)
void port_imu_stop();
bool port_imu_read(float a[3], float *temp_c);   // acceleration in g (x right, y up the screen, z out of it)
int port_battery_percent();                  // 0..100 (the pause menu shows the clock and battery: the spec wants them
                                             // on every screen, and the status bar is hidden during a game)

struct SessionResult {
    Status status = Status::Quit;
    char message[200] = "";
};

#if defined(ESP_PLATFORM)
// Runs one game on its own task until it ends (Quit / Restart / Error / LoadError / Interrupted). Called from the UI
// task (a Screen's update(), under the frame lock), which it blocks: the framebuffer is borrowed as the game's arena,
// so nothing else may draw until this returns. Meanwhile the caller's task keeps the music queue going and ends the
// game when an alarm, the timer or a reminder is due. Afterwards the framebuffer is cleared: redraw everything.
SessionResult run_session(const Launch &l);
#else
// Simulator (tools/sim/game_sim.cpp): the same session, stepped from the UI loop instead of its own task.
bool sim_session_start(const Launch &l);          // false: it ended at once (see sim_session_end)
Status sim_session_frame(uint32_t dt_ms);          // input already fed; one update(dt)
void sim_session_key(const jx::KeyEvent &e);
void sim_session_draw(jx::Canvas &c);              // renders the bands into the simulated screen
SessionResult sim_session_end();                   // frees everything, checks the heap went back
#endif

// Console (device): `game stat`, `game shot`, `game hold <key> <ms>`. The lead calls it from STUDIO's on_ready.
void register_console();

}  // namespace studio::game
