// Status light colour editor and charging screen: renders them to PNG and checks the editor's key handling.
//   led_preview [out_dir]     (default tools/sim/out) -> led_*.png, 3x scaled; exit code 1 if a check fails.
// The same drawing code as the device: jx_ui ColourPickerScreen and ListScreen swatches,
// jx_shell/charge_art.cpp for the charging screen.
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "jx_charge.h"
#include "jx_themes.h"
#include "jx_widgets.h"
#include "png.h"

using namespace jx;
using namespace jx::ui;

static uint16_t g_fb[240 * 135];
static Canvas g_cv(g_fb, 240, 135);
static uint32_t g_now = 1000;
static std::string g_out = SIM_OUT_DIR;
static int g_fail = 0;

static void save(const char *name, int scale = 3)
{
    int w = 240, h = 135;
    std::vector<uint16_t> px((size_t)w * h);
    g_cv.readRect(Rect{0, 0, (int16_t)w, (int16_t)h}, px.data());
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
    std::string p = g_out + "/" + name;
    if (!writePng(p.c_str(), w * scale, h * scale, rgb.data())) { printf("FAILED %s\n", p.c_str()); g_fail++; }
    else printf("wrote %s\n", p.c_str());
}

static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 16) { g_now += 16; step(g_cv, nullptr, 16, g_now); }
}
static void key(uint16_t k, uint16_t base, char ch, uint8_t mods = 0, uint8_t flags = KF_DOWN)
{
    KeyEvent e{};
    e.key = k; e.base = base; e.ch = ch; e.mods = mods; e.flags = flags; e.t_ms = g_now;
    g_now += 16;
    step(g_cv, &e, 16, g_now);
    if (!(flags & KF_REPEAT)) {
        KeyEvent u = e;
        u.flags = KF_UP;
        g_now += 16;
        step(g_cv, &u, 16, g_now);
    }
}
static void up() { key(';', ';', 0); }
static void down() { key('.', '.', 0); }
static void left() { key(',', ',', 0); }
static void right() { key('/', '/', 0); }
static void digit(char d) { key((uint16_t)d, (uint16_t)d, d); }

#define CHECK(cond, ...)                                     \
    do {                                                     \
        if (!(cond)) { printf("FAIL: " __VA_ARGS__); printf("\n"); g_fail++; } \
    } while (0)

static const ColourPickerScreen::Preset kPresets[] = {
    {"Blue", 0x2050FF},  {"Cyan", 0x00D0FF},   {"Green", 0x30FF40}, {"Purple", 0xB030FF}, {"Pink", 0xFF60A0},
    {"Red", 0xFF1010},   {"Orange", 0xFF7000}, {"Yellow", 0xFFD000}, {"White", 0xFFFFFF}, {"Off", 0x000000},
};

// What the device's LED would be told
static uint32_t g_led = 0xDEAD;
static int g_previews = 0, g_done = 0, g_cancel = 0;
static uint32_t g_saved = 0xDEAD;

static ColourPickerScreen *open_picker(uint32_t rgb)
{
    auto *p = new ColourPickerScreen(
        "Charging", rgb, kPresets, 10, [](void *, uint32_t c) { g_led = c; g_previews++; },
        [](void *, uint32_t c) { g_saved = c; g_done++; }, [](void *) { g_cancel++; }, nullptr);
    push(p, Transition::None);
    run(400);
    return p;
}

static void fake_status()
{
    Status st{};
    strcpy(st.time, "10:05");
    st.battery = 76;
    st.usb = st.charging = true;
    st.sd = st.time_valid = true;
    set_status(st);
}

int main(int argc, char **argv)
{
    if (argc > 1) g_out = argv[1];
    set_theme(&theme_moth);
    fake_status();

    // ---- the Status light list, with colour chips ----
    auto *l = new ListScreen("Status light", 12);
    l->add_toggle("Status light", true, IconId::Sun);
    l->add_value("Brightness", "20%", IconId::Sun);
    l->add_toggle("Charging light", true, IconId::Battery);
    const char *names[] = {"microSD", "USB link", "IR send", "Error", "Charging", "Charged", "Low battery"};
    const uint32_t cols[] = {0x2050FF, 0x00D0FF, 0xB030FF, 0xFF1010, 0xFF7000, 0x30FF40, 0x12AB34};
    const char *vals[] = {"Blue", "Cyan", "Purple", "Red", "Orange", "Green", "#12AB34"};
    for (int i = 0; i < 7; i++) {
        int k = l->add_submenu(names[i], IconId::Edit, vals[i]);
        l->set_swatch(k, (int32_t)cols[i]);
    }
    push(l, Transition::None);
    run(400);
    for (int i = 0; i < 4; i++) down();
    run(400);
    save("led-list.png");

    // ---- editor: starts on the presets (Orange) ----
    g_previews = 0;
    auto *p = open_picker(0xFF7000);
    CHECK(p->focus() == 3, "a preset colour starts on the chips (focus %d)", p->focus());
    CHECK(g_led == 0xFF7000 && g_previews == 1, "opening shows the colour on the LED");
    save("led-editor-preset.png");
    right();
    run(300);
    CHECK(p->colour() == 0xFFD000 && g_led == 0xFFD000, "Right on the chips picks Yellow live (%06X)", (unsigned)g_led);
    save("led-editor-hover-yellow.png");
    // repeat on chips must not race through them
    key('/', '/', 0, 0, KF_DOWN | KF_REPEAT);
    CHECK(p->colour() == 0xFFD000, "holding Right on the chips does not skip presets");

    // ---- sliders: Up goes to B, type 128 ----
    up();
    CHECK(p->focus() == 2, "Up from the chips goes to B (focus %d)", p->focus());
    digit('1'); digit('2');
    run(200);
    save("led-editor-typing.png");
    digit('8');
    CHECK(p->colour() == 0xFFD080 && g_led == 0xFFD080, "typing 128 into B (%06X)", (unsigned)p->colour());
    digit('3');  // a fresh number
    CHECK((p->colour() & 0xFF) == 3, "after three digits the next digit starts again (%06X)", (unsigned)p->colour());
    digit('0'); digit('0');
    // values > 255 restart: 3,0 = 30, then 0 -> 300 > 255 -> 0
    CHECK((p->colour() & 0xFF) == 0, "300 restarts as 0 (%06X)", (unsigned)p->colour());

    // ---- hold Left/Right on G: accelerates ----
    up();
    CHECK(p->focus() == 1, "Up to G");
    int g0 = (int)((p->colour() >> 8) & 0xFF);
    left();
    CHECK((int)((p->colour() >> 8) & 0xFF) == g0 - 1, "one press = 1 step");
    for (int i = 0; i < 40; i++) key(',', ',', 0, 0, KF_DOWN | KF_REPEAT);
    int g1 = (int)((p->colour() >> 8) & 0xFF);
    printf("hold Left 40 repeats: G %d -> %d\n", g0 - 1, g1);
    CHECK(g0 - 1 - g1 > 100, "holding accelerates (moved %d in 40 repeats)", g0 - 1 - g1);
    for (int i = 0; i < 60; i++) key(',', ',', 0, 0, KF_DOWN | KF_REPEAT);
    CHECK(((p->colour() >> 8) & 0xFF) == 0, "clamps at 0");
    up();
    for (int i = 0; i < 3; i++) left();
    run(400);
    save("led-editor-custom.png");

    // ---- cancel restores ----
    uint32_t before = 0xFF7000;
    key(K_ESC, '`', 0, MOD_FN);
    run(400);
    CHECK(g_cancel == 1 && g_done == 0, "ESC cancels");
    CHECK(g_led == before, "cancel puts the old colour back on the LED (%06X)", (unsigned)g_led);
    CHECK(top() == l, "back on the list");

    // ---- ENTER saves ----
    p = open_picker(0x12AB34);
    CHECK(p->focus() == 0, "a custom colour starts on the sliders");
    save("led-editor-start-custom.png");
    down(); down(); down();  // to the chips
    left();
    run(300);
    save("led-editor-chips.png");
    key(K_ENTER, K_ENTER, 0);
    run(400);
    CHECK(g_done == 1 && g_saved == p->colour(), "ENTER saves");

    // ---- leaving another way (G0 home) counts as cancel ----
    g_cancel = 0;
    p = open_picker(0x2050FF);
    right();
    pop_to_root();
    run(600);
    CHECK(g_cancel == 1 && g_led == 0x2050FF, "G0 home restores the colour (%06X, %d)", (unsigned)g_led, g_cancel);

    // ---- charging screen frames ----
    const ui::Theme &th = theme_moth;
    for (int i = 0; i < 5; i++) {
        shell::draw_charge_screen(g_cv, Rect{0, 0, 240, 135}, th, 42, true, true, 300u * i, true);
        char n[40];
        snprintf(n, sizeof n, "led-charge-%d.png", i);
        save(n);
    }
    shell::draw_charge_screen(g_cv, Rect{0, 0, 240, 135}, th, 100, false, true, 0, true);
    save("led-charge-full.png");
    shell::draw_charge_screen(g_cv, Rect{0, 0, 240, 135}, th, 12, true, true, 700, true);
    save("led-charge-low.png");
    shell::draw_charge_screen(g_cv, Rect{0, 0, 240, 135}, th, 76, true, true, 0, false);
    save("led-charge-dimmed.png");

    printf(g_fail ? "%d check(s) FAILED\n" : "all checks passed\n", g_fail);
    return g_fail ? 1 : 0;
}
