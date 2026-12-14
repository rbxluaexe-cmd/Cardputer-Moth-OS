// User themes: the built-in theme of this system with the colours of a theme file from /sd/janus/themes
// (kept in NVS by jx::userconf, so it shows from the very first frame). Fonts, sizes and motion stay built in.
#include <string.h>
#include "jx_ui.h"
#include "jx_userconf.h"

namespace jx::shell {

namespace {
ui::Theme s_user;
Color s_bg, s_bg2;

// Vein dots on the background, like the Moth theme, in the user's colours.
void paint_dots(Canvas &c, Rect r, uint32_t)
{
    c.fillRect(r.x, r.y, r.w, r.h, s_bg);
    if (s_bg2 == s_bg) return;
    for (int y = r.y + ((16 - r.y % 16) % 16); y < r.y + r.h; y += 16)
        for (int x = r.x + ((16 - r.x % 16) % 16); x < r.x + r.w; x += 16) {
            c.pixel(x, y, s_bg2);
            c.pixel(x + 1, y, s_bg2);
        }
}
}  // namespace

// The theme to use: `base`, or a copy of it with the user's colours.
const ui::Theme *user_theme_resolve(const ui::Theme *base)
{
    userconf::ThemeData d;
    if (!userconf::current_theme(&d) || !d.set) return base;
    s_user = *base;
    Color *slots[userconf::T_COUNT] = {&s_user.bg,   &s_user.bg2,  &s_user.surface,   &s_user.surface2, &s_user.text,
                                       &s_user.text_dim, &s_user.line, &s_user.accent, &s_user.accent2,
                                       &s_user.on_accent, &s_user.ok, &s_user.warn, &s_user.danger};
    for (int i = 0; i < userconf::T_COUNT; i++)
        if (d.set & (1u << i)) *slots[i] = hex(d.rgb[i]);
    if (d.radius != 0xFF) s_user.radius = d.radius;
    s_bg = s_user.bg;
    s_bg2 = s_user.bg2;
    bool bg_changed = d.set & ((1u << userconf::T_BG) | (1u << userconf::T_BG2));
    if (d.pattern == 2) s_user.paint_bg = nullptr;
    else if (d.pattern == 1 || bg_changed) s_user.paint_bg = paint_dots;  // built-in painters use built-in colours
    return &s_user;
}

}  // namespace jx::shell
