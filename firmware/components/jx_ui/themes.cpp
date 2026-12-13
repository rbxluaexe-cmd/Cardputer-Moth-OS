// The three faces of JANUS.
#include "jx_ui.h"
#include "jx_themes.h"
#include "jx_assets.h"

namespace jx::ui {
using namespace jx::fonts;

// SCHOOL: a calm notebook page. Faint ruled lines and a soft margin line.
static void paint_school(Canvas &c, Rect r, uint32_t)
{
    const Theme &t = theme_school;
    c.fillRect(r.x, r.y, r.w, r.h, t.bg);
    for (int y = r.y + 30; y < r.y + r.h; y += 17) c.hline(r.x, y, r.w, t.bg2);
    c.vline(r.x + 14, r.y, r.h, hex(0xEAD9CF));
}

// STUDIO: near-black with a dot grid, like a workbench cutting mat at night.
static void paint_studio(Canvas &c, Rect r, uint32_t)
{
    const Theme &t = theme_studio;
    c.fillRect(r.x, r.y, r.w, r.h, t.bg);
    int x0 = r.x + ((12 - r.x % 12) % 12), y0 = r.y + ((12 - r.y % 12) % 12);
    for (int y = y0; y < r.y + r.h; y += 12)
        for (int x = x0; x < r.x + r.w; x += 12) c.pixel(x, y, t.bg2);
}

static void paint_menu(Canvas &c, Rect r, uint32_t)
{
    c.fillRect(r.x, r.y, r.w, r.h, theme_menu.bg);
}

// MOTH: charcoal like the logo's wings, faint diagonal veins.
static void paint_moth(Canvas &c, Rect r, uint32_t)
{
    const Theme &t = theme_moth;
    c.fillRect(r.x, r.y, r.w, r.h, t.bg);
    for (int y = r.y + ((16 - r.y % 16) % 16); y < r.y + r.h; y += 16)
        for (int x = r.x + ((16 - r.x % 16) % 16); x < r.x + r.w; x += 16) {
            c.pixel(x, y, t.bg2);
            c.pixel(x + 1, y, t.bg2);
        }
}

const Theme theme_school = {
    "school",
    hex(0xF5F1E8), hex(0xE6DFCF),          // paper, ruled line
    hex(0xFFFDF8), hex(0xE9E2D2),          // card, pressed card
    hex(0x1E2A44), hex(0x7A7F8C), hex(0xD9D1BF),
    hex(0x4E8A76), hex(0xD98E5F), hex(0xFFFFFF),  // sage, terracotta, white
    hex(0x4F9D69), hex(0xD9A441), hex(0xC8553D),
    &school_12, &school_15, &school_b15, &school_b20, &school_clock, &mono_11, &status_10,
    8, 16, 200, Ease::OutCubic, Ease::OutCubic,
    IconStyle::Line, false,
    paint_school,
};

const Theme theme_studio = {
    "studio",
    hex(0x0B0C10), hex(0x2A2E3B),          // night, grid dots
    hex(0x171A23), hex(0x242837),
    hex(0xF4F4F6), hex(0x8A8FA3), hex(0x2A2F3E),
    hex(0xFF5A1F), hex(0xC6FF3D), hex(0x0B0C10),  // hot orange, acid lime
    hex(0x3DDC84), hex(0xFFC53D), hex(0xFF3D5A),
    &studio_12, &studio_b16, &studio_b16, &studio_b22, &studio_clock, &mono_11, &status_10,
    4, 16, 240, Ease::OutQuint, Ease::OutBack,
    IconStyle::Solid, true,
    paint_studio,
};

const Theme theme_menu = {
    "menu",
    hex(0x111216), hex(0x1C1E25),
    hex(0x1A1C22), hex(0x262932),
    hex(0xF2F2F2), hex(0x8D919C), hex(0x2C2F38),
    hex(0x4E8A76), hex(0xFF5A1F), hex(0xFFFFFF),
    hex(0x3DDC84), hex(0xFFC53D), hex(0xFF3D5A),
    &school_12, &school_15, &school_b15, &school_b20, &school_clock, &mono_11, &status_10,
    6, 16, 220, Ease::OutCubic, Ease::OutBack,
    IconStyle::Line, false,
    paint_menu,
};

const Theme theme_moth = {
    "moth",
    hex(0x141515), hex(0x272A2A),          // charcoal, vein dots
    hex(0x1F2121), hex(0x2D3030),
    hex(0xF2F1EE), hex(0x8E9391), hex(0x2E3131),
    hex(0xFF6A2B), hex(0xFFB15C), hex(0x141515),  // ember orange, warm amber
    hex(0x3DDC84), hex(0xFFC53D), hex(0xFF3D5A),
    &studio_12, &studio_b16, &studio_b16, &studio_b22, &studio_clock, &mono_11, &status_10,
    6, 16, 230, Ease::OutQuint, Ease::OutBack,
    IconStyle::Solid, true,
    paint_moth,
};

}  // namespace jx::ui
