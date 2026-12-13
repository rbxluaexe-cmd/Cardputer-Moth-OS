// STUDIO Media app (phase 4): browse the microSD card, play MP3 / WAV with pause, seek, volume, shuffle, repeat.
// The music itself runs in jx_core (jx::sound::music_*); this is the UI and the queue logic.
//   #include "media_app.h"      then      case Media: ui::push(studio::make_media()); break;
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "jx_ui.h"

namespace studio {

jx::ui::Screen *make_media();

// Optional: keeps the queue going (next track when one ends) while the Media screens are closed. Cheap when no
// music is loaded. Call it every frame (or at least every 250 ms) with the elapsed ms, e.g. from Home::update().
// Without it the music still plays to the end of the current track; the next one starts when Media is opened again.
void media_service(uint32_t dt_ms);

// One-line subtitle for the home carousel (cheap, no file access): "Playing: <title>", "Paused: <title>" or
// "MP3 + WAV player".
void media_subtitle(char *out, size_t cap);

}  // namespace studio
