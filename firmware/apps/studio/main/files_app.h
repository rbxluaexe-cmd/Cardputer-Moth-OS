// STUDIO Files app (phase 4b): browse the microSD card and the internal storage, play MP3 / WAV through the Media
// player, read text files, and delete / rename / create folders (always after a confirmation or a text prompt).
//   #include "files_app.h"      then      case Files: ui::push(studio::make_files()); break;
#pragma once
#include "jx_ui.h"

namespace studio {

jx::ui::Screen *make_files();

}  // namespace studio
