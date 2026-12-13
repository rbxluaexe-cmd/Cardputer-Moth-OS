// STUDIO Media: drawing helpers and screen factories shared by the library and the now-playing screen.
#pragma once
#include <stdint.h>
#include "jx_gfx.h"
#include "jx_ui.h"

namespace studio::mplayer {

jx::ui::Screen *make_now_playing();
jx::ui::Screen *make_library();

// Four moving bars (fake spectrum, not synced to the audio). live = false: resting low bars.
void draw_eq(jx::Canvas &c, int x, int y, int w, int h, uint32_t t_ms, bool live, jx::Color col);
void draw_shuffle_icon(jx::Canvas &c, float cx, float cy, jx::Color col);
void draw_repeat_icon(jx::Canvas &c, float cx, float cy, jx::Color col, bool one);
void draw_play_glyph(jx::Canvas &c, float cx, float cy, float s, jx::Color col);
void draw_pause_glyph(jx::Canvas &c, float cx, float cy, float s, jx::Color col);

}  // namespace studio::mplayer
