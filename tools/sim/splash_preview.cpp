// Boot screen preview: renders the Moth logo splash (wings opening) and the boot log mode to PNG, 3x scaled, in
// tools/sim/out/splash_*.png. The same drawing code as the device (firmware/components/jx_shell/moth_logo.cpp).
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "jx_splash.h"
#include "jx_themes.h"
#include "png.h"

using namespace jx;

static void save(Canvas &cv, const char *name, int scale = 3)
{
    int w = cv.width(), h = cv.height();
    std::vector<uint16_t> px((size_t)w * h);
    cv.readRect(Rect{0, 0, (int16_t)w, (int16_t)h}, px.data());
    std::vector<uint8_t> rgb((size_t)w * h * 3 * scale * scale);
    for (int y = 0; y < h * scale; y++)
        for (int x = 0; x < w * scale; x++) {
            uint16_t c = px[(size_t)(y / scale) * w + x / scale];
            uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
            uint8_t *o = &rgb[((size_t)y * w * scale + x) * 3];
            o[0] = (uint8_t)((r << 3) | (r >> 2));
            o[1] = (uint8_t)((g << 2) | (g >> 4));
            o[2] = (uint8_t)((b << 3) | (b >> 2));
        }
    std::string p = std::string(SIM_OUT_DIR) + "/" + name;
    printf("%s %s\n", writePng(p.c_str(), w * scale, h * scale, rgb.data()) ? "wrote" : "FAILED", p.c_str());
}

int main()
{
    static uint16_t fb[240 * 135];
    Canvas cv(fb, 240, 135);
    const ui::Theme &th = ui::theme_moth;
    shell::draw_logo_screen(cv, th, 0.3f, "Audio codec", "v0.3.0", 7, 12);
    save(cv, "splash_opening.png");
    shell::draw_logo_screen(cv, th, 1.0f, "Ready", "v0.3.0", 12, 12);
    save(cv, "splash_logo.png");
    shell::draw_logo_screen(cv, ui::theme_school, 1.0f, "Ready", "v0.3.0", 12, 12);
    save(cv, "splash_logo_school.png");

    const char *steps[] = {"Keyboard", "Battery monitor", "Clock", "Alarms", "Internal storage", "Timer and reminders",
                           "Audio codec"};
    std::vector<shell::BootLine> lines;
    auto add = [&](const char *t, shell::BootLine::Kind k, bool ok) {
        shell::BootLine l = {};
        snprintf(l.text, sizeof l.text, "%s", t);
        l.kind = k;
        l.ok = ok;
        lines.push_back(l);
    };
    add("Moth OS 0.3.0", shell::BootLine::Info, false);
    for (int i = 0; i < 7; i++) {
        add(steps[i], shell::BootLine::Step, i < 6);
        if (i == 4) add("jx.storage: /data mounted, 812 KB free", shell::BootLine::Info, false);
        if (i == 5) add("es8311: write 0d failed", shell::BootLine::Warn, false);
    }
    shell::draw_log_screen(cv, th, lines.data(), (int)lines.size());
    save(cv, "splash_log.png");
    return 0;
}
