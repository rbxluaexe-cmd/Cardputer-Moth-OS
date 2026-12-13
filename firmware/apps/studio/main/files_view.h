// STUDIO Files: the read-only text viewer and the file info card (screens pushed by the browser).
#pragma once
#include "jx_ui.h"

namespace studio::files {

constexpr size_t kViewMax = 32 * 1024;   // the viewer reads the first 32 KB

// nullptr when the file cannot be read (missing, no memory).
jx::ui::Screen *make_text_view(const char *path);
// Name, size, date, type and path of any file or folder.
jx::ui::Screen *make_info_card(const char *path);

// In-place clean-up of text bytes: invalid UTF-8 -> '?', control characters -> '?', CR/CRLF -> LF, tab -> space,
// a leading BOM dropped. Returns the new length. `cut` = the buffer ends in the middle of a file: an unfinished
// character at the very end is dropped instead of shown as '?'.
size_t sanitize_text(char *b, size_t n, bool cut);

}  // namespace studio::files
