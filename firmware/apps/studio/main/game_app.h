// STUDIO phase 6: Games, Code and the 3D demo (docs/GAME_API.md, docs/dev/PHASE6_BRIEF.md task C).
//   #include "game_app.h"
//   case Games:   ui::push(studio::make_games()); break;
//   case Code:    ui::push(studio::make_code()); break;
//   case World3d: ui::push(studio::make_3d()); break;
//   on_ready:     studio::game_register_console();     // `game stat | game shot | game hold <key> <ms>`
#pragma once
#include "jx_ui.h"

namespace studio {

jx::ui::Screen *make_games();   // games on the card: /sd/janus/games/<folder>/game.json
jx::ui::Screen *make_code();    // Luau scripts on the card: /sd/janus/code/*.luac, output on screen
jx::ui::Screen *make_3d();      // built-in 3D demo (same runtime as the games, nothing needed on the card)
void game_register_console();

}  // namespace studio
