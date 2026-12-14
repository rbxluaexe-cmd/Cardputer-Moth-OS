// The Notes editor screen (header, autosave, text area on ruled paper).
#pragma once
#include "jx_ui.h"

namespace school {

// path == nullptr: a new note in /data/notes (the file is only created once there is text).
// Otherwise edits that file (internal or microSD). Leaving (Esc, G0 -> home) always saves.
jx::ui::Screen *make_note_editor(const char *path);

// A note whose save failed as its editor closed (G0 home with the storage full) is kept in RAM; the Notes list
// reopens it with make_rescued_note_editor() so the text is never lost.
bool note_rescue_pending();
jx::ui::Screen *make_rescued_note_editor();

}  // namespace school
