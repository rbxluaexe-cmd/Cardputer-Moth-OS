// User configuration on the microSD card: /sd/janus/moth.conf and theme files in /sd/janus/themes/.
//
// moth.conf is plain text, one "key = value" per line, '#' starts a comment. It is applied at boot when the file
// changed since it was last applied (its CRC is kept in NVS), and on demand (Settings > Customize, the console or
// Moth Link: "conf apply"). Settings changed on the device stay until the file changes again, so the file and the
// Settings app never fight. Nothing here ever deletes or rewrites moth.conf: export_file writes a separate file.
//
// Theme files (NAME.theme, same syntax) give the colours: bg bg2 surface surface2 text text_dim line accent accent2
// on_accent ok warn danger, plus radius (0..12) and pattern (dots | none). A missing key keeps the built-in value.
// The chosen theme is copied into NVS, so it shows from the first frame even before the card is mounted.
//
// parse / parse_colour / parse_bool / parse_theme are platform free (host tests in tools/sim/core_test.cpp).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace jx::userconf {

constexpr const char *kConfPath = "/sd/janus/moth.conf";
constexpr const char *kExportPath = "/sd/janus/moth-export.conf";
constexpr const char *kThemeDir = "/sd/janus/themes";

// ---- parsing (platform free) ----
// Calls fn(ctx, line_no, key, value) for every "key = value" line. Keys are lowercased; both sides are trimmed;
// '#' starts a comment unless it is the first character of a value that is a colour ("#ff8000"). Lines without '='
// are reported with key = nullptr. Modifies `text`. Returns the number of lines.
using PairFn = void (*)(void *ctx, int line, const char *key, const char *value);
int parse(char *text, PairFn fn, void *ctx);
bool parse_colour(const char *s, uint32_t *rgb);  // #rrggbb, rrggbb, 0xrrggbb, #rgb, or a name (red, orange, off...)
bool parse_bool(const char *s, bool *out);        // on/off, yes/no, true/false, 1/0
bool parse_int(const char *s, int *out);

enum ThemeSlot : uint8_t {
    T_BG, T_BG2, T_SURFACE, T_SURFACE2, T_TEXT, T_TEXT_DIM, T_LINE, T_ACCENT, T_ACCENT2, T_ON_ACCENT, T_OK, T_WARN,
    T_DANGER, T_COUNT
};
const char *theme_slot_name(int slot);

// What a theme file sets (kept as an NVS blob "theme_usr"). A colour with its bit clear in `set` is not set.
struct ThemeData {
    uint8_t version;      // 1
    uint8_t radius;       // 0xFF = not set
    uint8_t pattern;      // 0 = not set, 1 = dots, 2 = none
    uint8_t reserved;
    uint16_t set;         // bit per ThemeSlot
    uint16_t reserved2;
    uint32_t rgb[T_COUNT];
    char name[24];
};
// Parses theme text into *out (starts from "nothing set"). Returns the number of keys it did not understand.
int parse_theme(char *text, ThemeData *out);

// ---- device ----
struct Report {
    int applied, unknown, bad;
    bool found, skipped;     // skipped: unchanged since the last apply (and not forced)
    char first_problem[64];  // "line 4: unknown key foo"
};
// Applies moth.conf. force = even when unchanged. Safe from any task (only NVS writes and quick hardware calls).
bool apply_file(bool force, Report *r);
// Writes the current settings as a moth.conf-style file (to kExportPath unless `path` is given).
bool export_file(const char *path = nullptr);

// Themes: load NAME (without .theme) from kThemeDir and make it the active theme; "default" (or empty) goes back
// to the built-in theme. The theme hook (set by the shell) rebuilds the UI theme from current_theme().
bool use_theme(const char *name);
bool current_theme(ThemeData *out);   // false: the built-in theme is active
void set_theme_hook(void (*fn)());
// Lists theme names (without .theme) in kThemeDir. Returns how many were written to names (each up to 23 chars).
int list_themes(char (*names)[24], int max);

void register_console();  // "conf apply | conf check | conf export | conf theme <name>"

}  // namespace jx::userconf
