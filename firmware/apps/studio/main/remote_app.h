// Remote: a universal IR remote for TVs, projectors, soundbars, streaming boxes and AV receivers.
// Codes come from Flipper-IRDB (CC0, baked into the firmware) or from Flipper ".ir" files on the microSD card
// (/sd/janus/remotes). Send only: the Cardputer ADV has an IR LED (GPIO 44) but no IR receiver, so it cannot learn
// a remote or know whether the TV reacted; the user confirms every step of "Find my TV".
//   #include "remote_app.h"      then      case Remote: ui::push(studio::make_remote()); break;
#pragma once
#include "jx_ui.h"

namespace studio {

jx::ui::Screen *make_remote();

}  // namespace studio
