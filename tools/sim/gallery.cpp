// JANUS UI gallery: renders every jx_ui widget in SCHOOL and STUDIO to PNG (tools/sim/out/gallery_*.png).
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "jx_icons.h"
#include "jx_widgets.h"
#include <chrono>
#include "jx_themes.h"
#include "jx_ui.h"
#include "png.h"

using namespace jx;
using namespace jx::ui;

static std::string g_out = SIM_OUT_DIR;

// ------------------------------------------------------------------------------------------
// image helpers
// ------------------------------------------------------------------------------------------
struct Img {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    Img() {}
    Img(int w_, int h_) : w(w_), h(h_), rgb((size_t)w_ * h_ * 3, 0) {}
};

static Img capture(Canvas &cv)
{
    Img im(cv.width(), cv.height());
    std::vector<uint16_t> px((size_t)im.w * im.h);
    cv.readRect(Rect{0, 0, (int16_t)im.w, (int16_t)im.h}, px.data());
    for (int i = 0; i < im.w * im.h; i++) {
        uint16_t c = px[i];
        uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        im.rgb[i * 3 + 0] = (uint8_t)((r << 3) | (r >> 2));
        im.rgb[i * 3 + 1] = (uint8_t)((g << 2) | (g >> 4));
        im.rgb[i * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
    }
    return im;
}

static void writeScaled(const Img &im, const std::string &path, int scale)
{
    if (scale == 1) {
        writePng(path.c_str(), im.w, im.h, im.rgb.data());
        return;
    }
    int ow = im.w * scale, oh = im.h * scale;
    std::vector<uint8_t> out((size_t)ow * oh * 3);
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++)
            memcpy(&out[((size_t)y * ow + x) * 3], &im.rgb[((size_t)(y / scale) * im.w + x / scale) * 3], 3);
    writePng(path.c_str(), ow, oh, out.data());
}

static void save(const Img &im, const char *name, int big = 3)
{
    writeScaled(im, g_out + "/" + name + ".png", 1);
    writeScaled(im, g_out + "/" + name + "_x" + std::to_string(big) + ".png", big);
}

// side by side (gap px of mid-grey between frames)
static Img hstack(const std::vector<Img> &v, int gap = 4)
{
    int w = 0, h = 0;
    for (auto &i : v) { w += i.w; if (i.h > h) h = i.h; }
    w += gap * ((int)v.size() - 1);
    Img o(w, h);
    for (size_t i = 0; i < o.rgb.size(); i++) o.rgb[i] = 90;
    int x0 = 0;
    for (auto &i : v) {
        for (int y = 0; y < i.h; y++) memcpy(&o.rgb[((size_t)y * w + x0) * 3], &i.rgb[(size_t)y * i.w * 3], (size_t)i.w * 3);
        x0 += i.w + gap;
    }
    return o;
}
static Img vstack(const std::vector<Img> &v, int gap = 4)
{
    int w = 0, h = 0;
    for (auto &i : v) { h += i.h; if (i.w > w) w = i.w; }
    h += gap * ((int)v.size() - 1);
    Img o(w, h);
    for (size_t i = 0; i < o.rgb.size(); i++) o.rgb[i] = 90;
    int y0 = 0;
    for (auto &i : v) {
        for (int y = 0; y < i.h; y++) memcpy(&o.rgb[((size_t)(y0 + y) * w) * 3], &i.rgb[(size_t)y * i.w * 3], (size_t)i.w * 3);
        y0 += i.h + gap;
    }
    return o;
}

// ------------------------------------------------------------------------------------------
// icon sheets
// ------------------------------------------------------------------------------------------
static Img iconSheet(float size)
{
    const Theme *th[2] = {&theme_school, &theme_moth};
    const IconStyle st[2] = {IconStyle::Line, IconStyle::Solid};
    int cell = (int)size + 8, cols = 8, rows = ((int)IconId::Count - 1 + cols - 1) / cols;
    int pw = cols * cell, ph = rows * cell;
    std::vector<Img> halves;
    for (int s = 0; s < 2; s++) {
        std::vector<uint16_t> fb((size_t)pw * ph);
        Canvas cv(fb.data(), pw, ph);
        set_theme(th[s]);
        const Theme &t = *th[s];
        cv.fillRect(0, 0, pw, ph, t.bg);
        for (int i = 1; i < (int)IconId::Count; i++) {
            int k = i - 1, cx = (k % cols) * cell + cell / 2, cy = (k / cols) * cell + cell / 2;
            icon(cv, (IconId)i, (float)cx, (float)cy, size, t.text, st[s], 0, t.bg);
        }
        halves.push_back(capture(cv));
    }
    return hstack(halves, 2);
}


// ------------------------------------------------------------------------------------------
// simulated device loop
// ------------------------------------------------------------------------------------------
static uint16_t g_fb[240 * 135];
static Canvas g_cv(g_fb, 240, 135);
static uint32_t g_now = 1000;

static KeyEvent K(uint16_t key, char ch = 0, uint8_t mods = 0)
{
    KeyEvent e{};
    e.key = key;
    e.base = key;
    e.ch = ch;
    e.mods = mods;
    e.flags = KF_DOWN;
    e.t_ms = g_now;
    return e;
}
static void press(const KeyEvent &e) { step(g_cv, &e, 0, g_now); }
static void typeText(const char *s)
{
    for (; *s; s++) press(K((uint16_t)*s, *s));
}
static void run(uint32_t ms, uint32_t dt = 16)
{
    for (uint32_t t = 0; t < ms; t += dt) {
        g_now += dt;
        step(g_cv, nullptr, dt, g_now);
    }
}
static Img shot() { return capture(g_cv); }

static void set_fake_status()
{
    Status st{};
    strcpy(st.time, "07:42");
    st.battery = 76;
    st.alarm = true;
    st.timer = true;
    st.wifi = true;
    st.sd = true;
    st.time_valid = true;
    set_status(st);
}

static const char *g_log = nullptr;
static void onSel(void *, int i) { (void)i; }
static void onTog(void *, int, bool) {}

struct Scene {
    const Theme *th;
    const char *tag;
};

static void buildHome(CarouselScreen *cs, bool studio)
{
    if (!studio) {
        cs->add("Notes", "12 notes", IconId::Notes);
        cs->add("Timetable", "Today: 5 lessons", IconId::Timetable);
        cs->add("Timer", "Ready", IconId::Timer);
        cs->add("Reminders", "3 due", IconId::Reminder);
        cs->add("Alarms", "07:30 Mon-Fri", IconId::Alarm);
        cs->add("Calculator", "Scientific", IconId::Calculator);
        cs->add("Clock", "Night mode", IconId::Clock);
        cs->add("Settings", "Wi-Fi, display", IconId::Settings);
    } else {
        cs->add("Games", "6 titles", IconId::Games);
        cs->add("Media", "SD card", IconId::Media);
        cs->add("Code", "Editor", IconId::Code);
        cs->add("3D Lab", "Cube demo", IconId::Cube3d);
        cs->add("Scratch", "Block coding", IconId::Scratch);
        cs->add("micro:bit", "5x5 LEDs", IconId::Microbit);
        cs->add("GPIO", "8 pins", IconId::Gpio);
        cs->add("Radio", "Wi-Fi, BLE, IR", IconId::Wifi);
    }
}

static ListScreen *buildList(bool studio)
{
    ListScreen *l = new ListScreen(studio ? "Settings" : "Settings");
    l->add_submenu("Wi-Fi", IconId::Wifi, "Home-5G");
    l->add_toggle("Bluetooth", true, IconId::Bluetooth);
    l->add_value("Volume", "70%", IconId::Music);
    l->add_toggle("Night mode", false, IconId::Moon);
    l->add_value("Brightness", "80%", IconId::Sun);
    l->add_submenu("Alarms", IconId::Alarm);
    l->add_submenu("SD card", IconId::Sdcard, "14.2 GB");
    l->add_toggle("Silent boot", true, IconId::Sleep);
    l->add_submenu("Switch system", IconId::Swap);
    l->add_submenu("About JANUS", IconId::Info, "v0.3");
    l->set_callbacks(nullptr, onSel, onTog);
    return l;
}

static void scenes(const Theme &th, const char *tag)
{
    const bool studio = th.icons == IconStyle::Solid;
    set_theme(&th);
    set_fake_status();
    auto name = [&](const char *what) { return std::string("gallery_") + tag + "_" + what; };

    CarouselScreen *home = new CarouselScreen(12);
    buildHome(home, studio);
    if (depth() == 0) push(home, Transition::None);
    else replace(home, Transition::None);
    run(700);
    save(shot(), name("carousel").c_str());

    // carousel mid-animation: three frames of a move to the right, plus the settled frame
    std::vector<Img> fr;
    press(K(K_RIGHT));
    for (int i = 0; i < 3; i++) {
        run(i == 0 ? 48 : 48);
        fr.push_back(shot());
    }
    run(600);
    fr.push_back(shot());
    save(hstack(fr, 3), name("carousel_motion").c_str(), 2);
    // press Enter on an item (pop pulse) and a far jump with a digit key
    press(K('6', '6'));
    run(48);
    Img j1 = shot();
    run(700);
    Img j2 = shot();
    save(hstack({j1, j2}, 3), name("carousel_jump").c_str(), 2);

    // list
    ListScreen *l = buildList(studio);
    push(l, Transition::None);
    run(400);
    save(shot(), name("list").c_str());
    for (int i = 0; i < 6; i++) press(K(K_DOWN));
    run(500);
    Img scrolled = shot();
    save(scrolled, name("list_scrolled").c_str());
    // toggle + live value
    l->set_selected(1, false);
    run(100);
    press(K(K_ENTER));
    l->set_value(2, "85%");
    run(48);
    Img tg = shot();
    run(300);
    Img tg2 = shot();
    save(hstack({tg, tg2}, 3), name("list_toggle").c_str(), 2);

    // dialog over the list
    static const char *btns[] = {"Cancel", "Delete"};
    DialogScreen *dlg = new DialogScreen("Delete alarm?", "The 07:30 weekday alarm will be removed for good.", btns, 2, nullptr, nullptr, 1);
    push(dlg, Transition::None);
    run(48);
    Img d0 = shot();
    run(500);
    Img d1 = shot();
    save(hstack({d0, d1}, 3), name("dialog").c_str(), 2);
    save(d1, name("dialog_final").c_str());
    press(K(K_ESC));  // cancel -> pops
    run(100);
    pop(Transition::None);  // pop the list
    run(100);

    // text input
    TextInputScreen *ti = new TextInputScreen("Network name", "", 32, nullptr, nullptr, nullptr, false, "SSID");
    push(ti, Transition::None);
    run(100);
    Img e0 = shot();
    typeText("Janus-Lab_5G");
    press(K(K_LEFT));
    press(K(K_LEFT));
    run(10);
    Img e1 = shot();
    save(hstack({e0, e1}, 3), name("textinput").c_str(), 2);
    press(K(K_ESC));
    run(100);
    TextInputScreen *pw = new TextInputScreen("Wi-Fi password", "", 32, nullptr, nullptr, nullptr, true, "min. 8 characters");
    push(pw, Transition::None);
    typeText("hunter22x");
    run(100);
    Img p0 = shot();
    run(1200);
    Img p1 = shot();
    save(hstack({p0, p1}, 3), name("textinput_password").c_str(), 2);
    press(K(K_ESC));
    run(100);

    // pickers
    TimePickerScreen *tp = new TimePickerScreen("Set time", 7, 42, nullptr, nullptr, nullptr, 1);
    push(tp, Transition::None);
    run(300);
    Img t0 = shot();
    press(K(K_RIGHT));
    press(K(K_UP));
    run(60);
    Img t1 = shot();
    run(300);
    Img t2 = shot();
    save(hstack({t0, t1, t2}, 3), name("timepicker").c_str(), 2);
    save(t2, name("timepicker_single").c_str());
    press(K(K_ESC));
    run(100);

    DaysPickerScreen *dp = new DaysPickerScreen("Repeat", 0x15, nullptr, nullptr, nullptr);
    push(dp, Transition::None);
    run(300);
    Img a0 = shot();
    press(K(K_RIGHT));
    press(K(K_RIGHT));
    press(K(' ', ' '));
    run(40);
    Img a1 = shot();
    run(300);
    Img a2 = shot();
    save(hstack({a0, a1, a2}, 3), name("dayspicker").c_str(), 2);
    save(a2, name("dayspicker_single").c_str());
    press(K(K_ESC));
    run(100);

    NumberPickerScreen *np = new NumberPickerScreen("Volume", 70, 0, 100, 5, "%", nullptr, nullptr, nullptr);
    push(np, Transition::None);
    run(300);
    Img n0 = shot();
    press(K(K_UP));
    run(50);
    Img n1 = shot();
    run(300);
    Img n2 = shot();
    save(hstack({n0, n1, n2}, 3), name("numberpicker").c_str(), 2);
    press(K(K_ESC));
    run(100);

    // real slide transition: push a list from the home screen, 4 frames, then pop back
    std::vector<Img> sl;
    ListScreen *l2 = buildList(studio);
    push(l2, Transition::Slide);
    for (int i = 0; i < 4; i++) {
        run(i == 0 ? 16 : 40);
        sl.push_back(shot());
    }
    run(500);
    save(hstack(sl, 3), name("transition_push").c_str(), 2);
    std::vector<Img> sb;
    press(K(K_ESC));
    for (int i = 0; i < 4; i++) {
        run(i == 0 ? 16 : 40);
        sb.push_back(shot());
    }
    run(500);
    save(hstack(sb, 3), name("transition_pop").c_str(), 2);

    // helpers sheet: switch, progress, spinner, key hints
    {
        std::vector<uint16_t> fb(240 * 135);
        Canvas cv(fb.data(), 240, 135);
        draw_bg(cv, {0, 0, 240, 135}, 0);
        draw_switch(cv, 12, 10, false);
        draw_switch(cv, 46, 10, true);
        draw_switch(cv, 80, 10, true, 0.5f);
        draw_progress_bar(cv, {120, 14, 100, 6}, 0.0f);
        draw_progress_bar(cv, {120, 26, 100, 6}, 0.35f);
        draw_progress_bar(cv, {120, 38, 100, 6}, 1.0f);
        for (int i = 0; i < 3; i++) draw_spinner(cv, 24 + i * 40, 56, 10, 0.1f + i * 0.13f);
        draw_key_hint(cv, 12, 80, "ENTER", "open");
        draw_key_hint(cv, 96, 80, "^v", "move");
        draw_key_hint(cv, 160, 80, "ESC", "back");
        draw_key_hint(cv, 12, 100, "<>", "field");
        draw_key_hint(cv, 80, 100, "SPACE", "toggle");
        draw_key_hint(cv, 160, 100, "G0", "menu");
        save(capture(cv), name("helpers").c_str());
    }

    pop_to_root();
    run(300);
}

// ------------------------------------------------------------------------------------------
static void bench()
{
    // PC cost per frame of the two home screens and a list (for scale only; device is ~50-100x slower)
    const Theme *ths[2] = {&theme_school, &theme_studio};
    for (int s = 0; s < 2; s++) {
        set_theme(ths[s]);
        const bool studio = s == 1;
        CarouselScreen *home = new CarouselScreen(12);
        buildHome(home, studio);
        replace(home, Transition::None);
        run(300);
        ListScreen *l = buildList(studio);
        auto timeIt = [&](Screen *scr) {
            Rect a = {0, 16, 240, 119};
            auto t0 = std::chrono::steady_clock::now();
            const int N = 400;
            for (int i = 0; i < N; i++) {
                g_cv.resetClip();
                draw_bg(g_cv, {0, 0, 240, 135}, 0);
                scr->update(16);
                scr->draw(g_cv, a);
                draw_status_bar(g_cv, {0, 0, 240, 16});
            }
            auto t1 = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::micro>(t1 - t0).count() / N;
        };
        double tc = timeIt(home), tl = timeIt(l);
        printf("PC frame cost %-6s carousel %.0f us, list %.0f us\n", studio ? "STUDIO" : "SCHOOL", tc, tl);
        delete l;
    }
}

int main(int argc, char **argv)
{
    if (argc > 1) g_out = argv[1];
    save(iconSheet(24), "gallery_icons_24", 3);
    save(iconSheet(40), "gallery_icons_40", 2);
    scenes(theme_school, "school");
    scenes(theme_studio, "studio");
    scenes(theme_moth, "moth");  // Moth OS Lite: the STUDIO widgets in the moth colours
    // menu theme: list + dialog must look fine too
    {
        set_theme(&theme_menu);
        ListScreen *l = buildList(false);
        push(l, Transition::None);
        run(300);
        Img a = shot();
        static const char *btns[] = {"No", "Yes"};
        push(new DialogScreen("Switch system?", "Reboot into STUDIO now?", btns, 2, nullptr, nullptr, 1), Transition::None);
        run(500);
        Img b = shot();
        save(hstack({a, b}, 3), "gallery_menu_widgets", 2);
        pop_to_root();
    }
    bench();
    printf("gallery written to %s\n", g_out.c_str());
    (void)g_log;
    return 0;
}
