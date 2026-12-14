// JANUS app simulator: runs one SCHOOL app on the PC, driven by a key script, and saves screenshots.
//   app_sim <app> <script.txt>            (build + run with tools/sim/app.ps1)
// Files the app writes go to tools/sim/simfs_<app>/ (/data and /sd), wiped at the start of each run.
//
// Script: one command per line, '#' starts a comment.
//   time 2026-12-14 08:30     set the fake local clock (default Mon 14 Dec 2026 10:05)
//   novalid                   clock not set (as after a flat battery)
//   carousel                  push a home carousel (ENTER launches the app with a slide); after "open"
//   fullscreen fade|slide     push a full-screen test screen (no status bar); ESC leaves it the same way
//   dialog Title | message | OK [| Cancel]   push a message box (\n in the message = a line break)
//   trace name / trace off    save every drawn frame (the panel, see panel_push) to out/trace_name_NNN.png
//   frames [max]              print the frames drawn since the last "frames" (fails if more than max)
//   nosd                      no microSD card
//   face school|studio        theme (default school)
//   open                      push the app (required; everything before it is setup)
//   key ENTER                 named keys: ENTER ESC BACK(backspace) DEL TAB UP DOWN LEFT RIGHT G0 G0LONG F1..F12
//                             UP/DOWN/LEFT/RIGHT arrive like Fn+arrow on the device.
//   key ;   key shift+a   key fn+.   key ctrl+s       single physical keys with modifiers (shift fn ctrl alt opt)
//   key DOWN x5               repeat
//   type sin(30)+2^3          types text exactly as written (Shift added where the keyboard needs it)
//   wait 500                  advance time (UI frames + fake clock) by ms
//   shot name                 settle 350 ms, then save out/app_<app>_<name>.png (+ _x3)
//   shotnow name              save without settling
//   ls /data/notes            print a directory of the simulated filesystem
//   cat /data/school/calc.txt print a simulated file
// STUDIO Lab (fake hardware, lab_stub.cpp):
//   wifi add Name | rssi | channel | auth [| saved]   wifi clear   wifi fail start|mem|none   wifi delay 3000 (scan ms)
//   ble add Name|- | rssi | company hex | random 0/1 | connectable 0/1 | appearance hex   ble rssi 0 -40   ble clear
//   ble err   ble fail mem|wifi|state|none      imu tilt ax ay az   imu gyro gx gy gz   imu temp 31   imu none|fail|ok
//   mic level -50   mic tone 1000 -20   mic notones   mic busy 1   mic takeover      ir fail 1   grove in 1 1   grove mv 2 1500
//   grove fail 1 1   i2c set 3C 76   i2c clear   i2c fail 1      holdenter 5 (ENTER held, 5 repeats)
//   labstate   expect lab idle | ir NEC 4 8 | irsends N | irrep N | grove 1 Output 1 | pwm 1 500 1000 | gain 21 | ble on
//   subtitle                  print the app's home-carousel subtitle
//   echo text                 print text
//   home                      G0 short press: back to the home screen (the shell's key hook; screens are deleted)
// STUDIO Media extras (fake card, fake music player):
//   mkdir /sd/music/Rock      create a folder           mkfile /sd/x/a.mp3 4096   dummy file of N bytes
//   mkmp3 /sd/music/a.mp3 | Title | Artist | Album | 3 [| v24 | v22 | utf16 | v1]   dummy MP3 with an ID3 tag
//   mkmany /sd/many 350 [prefix]   N dummy tracks "prefix 001.mp3"...      rm /sd/x.mp3   delete a file
//   bg 8000                   time passes with the app closed, media_service() keeps the queue going
//   music                     print the fake player state    holds   print the power holds
//   ring                      an alarm ringtone replaces the music      stopsound   sound::stop()
//   set i m_vol 40 / set s m_dir /sd/x      write a setting    get m_vol   print a setting
//   expect music playing|paused|idle|ended|loading|error      expect path <substring>   expect pos >=5000
//   expect vol 60   expect hold music 1   expect plays 3   expect seti m_vol 40   expect sets m_dir /sd/x
//   expect file /sd/x 1   (exists 1/0)
// STUDIO Games / Code / 3D (app "game", build + run with tools/sim/games.ps1): open [game|code|3d], plus the commands
//   in tools/sim/game_sim.cpp (copygame, copycode, heap, fakemusic, hold, gamestat, expect game/gamemsg/...)
#include <filesystem>
#include <fstream>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "jx_core.h"
#include "jx_themes.h"
#include "jx_rowhash.h"
#include "jx_ui.h"
#include "jx_widgets.h"
#include "png.h"
#include "school_apps.h"
#include "sim_core.h"
#ifdef SIM_HAS_MEDIA
#include "media_app.h"
#endif
#ifdef SIM_HAS_FILES
#include "files_app.h"
#endif
#ifdef SIM_HAS_LAB
#include "lab_app.h"
#endif
#ifdef SIM_HAS_SETTINGS
#include "jx_sysapps.h"
#endif
#ifdef SIM_HAS_GAME
#include "game_app.h"
#endif

using namespace jx;
using namespace jx::ui;
namespace fs = std::filesystem;

alignas(4) static uint16_t g_fb[240 * 135];
static Canvas g_cv(g_fb, 240, 135);
static uint32_t g_now = 1000;
static std::string g_app, g_root;
static int g_errors = 0;

// physical layout {base, shifted}, same as the device keyboard
static const struct { char base, shifted; } kMap[] = {
    {'`', '~'}, {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '^'}, {'7', '&'}, {'8', '*'},
    {'9', '('}, {'0', ')'}, {'-', '_'}, {'=', '+'}, {'[', '{'}, {']', '}'}, {'\\', '|'}, {';', ':'}, {'\'', '"'},
    {',', '<'}, {'.', '>'}, {'/', '?'}, {' ', ' '},
};

static void status_tick()
{
    Status st{};
    struct tm t = clock::local();
    clock::fmt_time(st.time, sizeof st.time, t);
    st.battery = 76;
    st.sd = storage::sd_ok();
    st.time_valid = clock::valid();
    st.timer = timer::state() == timer::State::Running;
    if (!st.time_valid) strcpy(st.time, "--:--");
    set_status(st);
}

static void save_png(const std::string &base, const uint16_t *fb, bool x3);

// What the panel shows: the device pushes only the rows inside the canvas's dirty rect whose hash changed
// (hal::display_push_changed). The simulator copies the same rows, so a frame that would leave stale rows on the
// device shows up here as a difference between the panel and the framebuffer.
static uint16_t g_panel[240 * 135];
static uint32_t g_row_hash[135];
static bool g_hash_ok;
static std::string g_trace;  // "trace name": every drawn frame goes to out/trace_<name>_NNN.png
static int g_trace_n, g_stale_frames;

static void panel_push()
{
    Rect d = g_cv.takeDirty();
    if (d.empty()) return;
    int y0 = g_hash_ok ? d.y : 0, y1 = g_hash_ok ? d.y + d.h : 135;
    for (int y = y0; y < y1; ++y) {
        const uint16_t *row = g_fb + y * 240;
        uint32_t h = hal::row_hash(row, 240);
        if (!g_hash_ok || h != g_row_hash[y]) memcpy(g_panel + y * 240, row, 240 * 2);
        g_row_hash[y] = h;
    }
    g_hash_ok = true;
    if (memcmp(g_panel, g_fb, sizeof g_panel) != 0) {
        g_stale_frames++;
        int r0 = -1, r1 = -1;
        for (int y = 0; y < 135; ++y)
            if (memcmp(g_panel + y * 240, g_fb + y * 240, 480)) { if (r0 < 0) r0 = y; r1 = y; }
        fprintf(stderr, "stale: rows %d-%d of the panel differ from the framebuffer after a push (t=%u, pushed %d-%d)\n",
                r0, r1, (unsigned)g_now, y0, y1 - 1);
    }
    if (!g_trace.empty()) {
        char n[16];
        snprintf(n, sizeof n, "_%03d", g_trace_n++);
        save_png(std::string(SIM_OUT_DIR) + "/trace_" + g_trace + n, g_panel, false);
    }
}

static unsigned g_frames;  // frames actually drawn (the 'frames' command prints and resets it)

static void frame(uint32_t dt, const KeyEvent *k = nullptr)
{
    uint32_t before = g_now / 1000;
    g_now += dt;
    sim_clock_advance(dt);
    sim_lab_pump(dt);
#ifdef SIM_HAS_FILES
    studio::media_service(dt);  // the shell calls it every frame on the device
#endif
    if (g_now / 1000 != before) status_tick();
    if (step(g_cv, k, dt, g_now)) {
        g_frames++;
        panel_push();
    }
}

static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 16) frame(16);
}

static void press(uint16_t key, uint16_t base, char ch, uint8_t mods, uint8_t extra = 0)
{
    KeyEvent e{};
    e.key = key;
    e.base = base;
    e.ch = ch;
    e.mods = mods;
    e.flags = (uint8_t)(KF_DOWN | extra);
    e.t_ms = g_now;
    frame(16, &e);
    KeyEvent u = e;
    u.flags = KF_UP;
    frame(16, &u);
}

// a printable character as the keyboard would send it
static bool press_char(char c, uint8_t mods_extra = 0)
{
    uint16_t base = 0;
    bool shift = false;
    if (c >= 'a' && c <= 'z') base = (uint16_t)c;
    else if (c >= 'A' && c <= 'Z') { base = (uint16_t)(c + 32); shift = true; }
    else if (c >= '0' && c <= '9') base = (uint16_t)c;
    else {
        for (auto &m : kMap) {
            if (m.base == c) { base = (uint16_t)c; break; }
            if (m.shifted == c) { base = (uint16_t)(uint8_t)m.base; shift = true; break; }
        }
    }
    if (!base) return false;
    uint8_t mods = (uint8_t)(mods_extra | (shift ? MOD_SHIFT : 0));
    char ch = 0;
    if (!(mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) ch = c;
    uint16_t key = base;
    if ((mods & MOD_FN) || ((mods & MOD_CTRL) && (base == ';' || base == '.' || base == ',' || base == '/'))) {
        switch (base) {
            case ';': key = K_UP; break;
            case '.': key = K_DOWN; break;
            case ',': key = K_LEFT; break;
            case '/': key = K_RIGHT; break;
            case '`': key = K_ESC; break;
            default:
                if (base >= '1' && base <= '9') key = (uint16_t)(K_F1 + (base - '1'));
                else if (base == '0') key = K_F10;
        }
    }
    press(key, base, ch, mods);
    return true;
}

static bool press_named(const std::string &n0)
{
    std::string n = n0;
    uint8_t mods = 0;
    for (;;) {  // modifier prefixes
        size_t p = n.find('+');
        if (p == std::string::npos || p == 0 || p == n.size() - 1) break;
        std::string m = n.substr(0, p);
        for (auto &ch : m) ch = (char)tolower(ch);
        if (m == "shift") mods |= MOD_SHIFT;
        else if (m == "fn") mods |= MOD_FN;
        else if (m == "ctrl") mods |= MOD_CTRL;
        else if (m == "alt") mods |= MOD_ALT;
        else if (m == "opt") mods |= MOD_OPT;
        else break;
        n = n.substr(p + 1);
    }
    static const std::map<std::string, std::pair<uint16_t, uint16_t>> named = {
        {"ENTER", {K_ENTER, K_ENTER}}, {"ESC", {K_ESC, '`'}}, {"BACK", {K_BACKSPACE, K_BACKSPACE}},
        {"DEL", {K_DEL, K_BACKSPACE}}, {"TAB", {K_TAB, K_TAB}}, {"UP", {K_UP, ';'}}, {"DOWN", {K_DOWN, '.'}},
        {"LEFT", {K_LEFT, ','}}, {"RIGHT", {K_RIGHT, '/'}}, {"G0", {K_G0, K_G0}}, {"SPACE", {' ', ' '}},
    };
    auto it = named.find(n);
    if (it != named.end()) {
        uint8_t m = mods;
        if (n == "UP" || n == "DOWN" || n == "LEFT" || n == "RIGHT" || n == "ESC" || n == "DEL") m |= MOD_FN;
        char ch = (n == "SPACE" && !(m & ~MOD_SHIFT)) ? ' ' : 0;
        press(it->second.first, it->second.second, ch, m);
        return true;
    }
    if (n == "G0LONG") { press(K_G0, K_G0, 0, 0, KF_LONG); return true; }
    if (n.size() >= 2 && n[0] == 'F' && isdigit((unsigned char)n[1])) {
        int f = atoi(n.c_str() + 1);
        if (f >= 1 && f <= 12) {
            static const char fk[] = "1234567890-=";
            press((uint16_t)(K_F1 + f - 1), (uint16_t)fk[f - 1], 0, (uint8_t)(mods | MOD_FN));
            return true;
        }
    }
    if (n.size() == 1) return press_char(n[0], mods);
    return false;
}

static void save_png(const std::string &base, const uint16_t *fb, bool x3)
{
    for (int scale : {1, 3}) {
        if (scale == 3 && !x3) break;
        int ow = 240 * scale, oh = 135 * scale;
        std::vector<uint8_t> rgb((size_t)ow * oh * 3);
        for (int y = 0; y < oh; ++y)
            for (int x = 0; x < ow; ++x) {
                uint16_t c = fb[(size_t)(y / scale) * 240 + x / scale];
                c = (uint16_t)((c >> 8) | (c << 8));  // the framebuffer is byte-swapped
                uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                uint8_t *o = &rgb[((size_t)y * ow + x) * 3];
                o[0] = (uint8_t)((r << 3) | (r >> 2));
                o[1] = (uint8_t)((g << 2) | (g >> 4));
                o[2] = (uint8_t)((b << 3) | (b >> 2));
            }
        std::string p = base + (scale == 1 ? "" : "_x3") + ".png";
        if (!writePng(p.c_str(), ow, oh, rgb.data())) fprintf(stderr, "cannot write %s\n", p.c_str());
    }
}

static void save_shot(const std::string &name)
{
    std::string base = std::string(SIM_OUT_DIR) + "/app_" + g_app + "_" + name;
    save_png(base, g_panel, true);  // what the device's panel would show
    printf("shot %s.png\n", base.c_str());
}

// ---------------------------------------------------------------- fake card helpers (STUDIO Media)
static std::vector<std::string> split_bar(const std::string &s)
{
    std::vector<std::string> v;
    size_t p = 0;
    for (;;) {
        size_t q = s.find('|', p);
        std::string t = s.substr(p, q == std::string::npos ? std::string::npos : q - p);
        size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
        v.push_back(a == std::string::npos ? "" : t.substr(a, b - a + 1));
        if (q == std::string::npos) break;
        p = q + 1;
    }
    return v;
}

static void syncsafe(std::string &o, uint32_t v)
{
    o.push_back((char)((v >> 21) & 0x7F)); o.push_back((char)((v >> 14) & 0x7F));
    o.push_back((char)((v >> 7) & 0x7F)); o.push_back((char)(v & 0x7F));
}
static void be32s(std::string &o, uint32_t v)
{
    o.push_back((char)(v >> 24)); o.push_back((char)(v >> 16)); o.push_back((char)(v >> 8)); o.push_back((char)v);
}
static std::string utf16le(const std::string &utf8)  // BMP only is enough for the tests
{
    std::string o = "\xFF\xFE";
    for (size_t i = 0; i < utf8.size();) {
        unsigned char c = (unsigned char)utf8[i];
        uint32_t cp; int k;
        if (c < 0x80) { cp = c; k = 1; } else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; k = 2; } else { cp = c & 0x0F; k = 3; }
        for (int j = 1; j < k && i + (size_t)j < utf8.size(); j++) cp = (cp << 6) | ((unsigned char)utf8[i + (size_t)j] & 0x3F);
        i += (size_t)k;
        o.push_back((char)(cp & 0xFF)); o.push_back((char)(cp >> 8));
    }
    o.push_back(0); o.push_back(0);
    return o;
}

// Dummy MP3: an ID3 tag then some bytes that are not real audio (the fake player does not decode).
static bool make_mp3(const std::string &path, const std::string &title, const std::string &artist,
                     const std::string &album, const std::string &track, const std::string &mode)
{
    std::string body;
    auto frame = [&](const char *id, const std::string &text) {
        if (text.empty()) return;
        std::string data;
        if (mode == "utf16") data = std::string(1, '\x01') + utf16le(text);
        else if (mode == "v24") data = std::string(1, '\x03') + text;
        else data = std::string(1, '\x00') + text;  // Latin-1 (our test texts are ASCII)
        body += id;
        if (mode == "v24") syncsafe(body, (uint32_t)data.size()); else be32s(body, (uint32_t)data.size());
        body += std::string("\0\0", 2);
        body += data;
    };
    frame("TIT2", title); frame("TPE1", artist); frame("TALB", album); frame("TRCK", track);
    std::string f = "ID3";
    f.push_back(mode == "v24" ? 4 : 3); f.push_back(0); f.push_back(0);
    syncsafe(f, (uint32_t)body.size());
    f += body;
    f += std::string(2048, '\0');
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    o.write(f.data(), (std::streamsize)f.size());
    return true;
}


// Root screen under the app: shows that the app closed itself.
class Root : public Screen {
public:
    void draw(Canvas &c, Rect a) override
    {
        draw_bg(c, a, 0);
        const Theme &t = theme();
        c.text(*t.f_body, a.x + a.w / 2, a.y + a.h / 2 - 8, "[home: app closed]", t.text_dim, Align::Center);
    }
};

// "fullscreen fade|slide|slideup": a full-screen screen with no status bar (like the night clock or a game), so the
// changes between screens with and without a status bar can be traced. ESC leaves it the same way it came.
class FullTest : public Screen {
public:
    explicit FullTest(Transition t) : t_(t) {}
    bool fullscreen() const override { return true; }
    bool key(const KeyEvent &e) override
    {
        if (e.down() && e.key == K_ESC) pop(t_);
        return true;
    }
    void draw(Canvas &c, Rect a) override
    {
        c.fillRect(a.x, a.y, a.w, a.h, hex(0x000000));
        c.text(*theme().f_clock, a.x + a.w / 2, a.y + 40, "10:05", hex(0x803020), Align::Center);
    }

private:
    Transition t_;
};

static Screen *make(const std::string &app);

// "carousel": a home carousel like the systems' own, ENTER launches the app with the normal slide
class Home : public CarouselScreen {
public:
    Home() : CarouselScreen(3)
    {
        add(g_app.c_str(), "the app under test", IconId::Notes);
        add("Settings", "Wi-Fi, time, display", IconId::Settings);
        add("Alarms", "None set", IconId::Alarm);
        set_on_open(nullptr, [](void *, int) { push(make(g_app)); });
    }
};

static Screen *make(const std::string &app)
{
#ifdef SIM_HAS_NOTES
    if (app == "notes") return school::make_notes();
#endif
#ifdef SIM_HAS_SETTINGS
    if (app == "settings") return sysapps::make_settings();
#endif
#ifdef SIM_HAS_CALC
    if (app == "calc") return school::make_calculator();
#endif
#ifdef SIM_HAS_TIMER
    if (app == "timer") return school::make_timer();
#endif
#ifdef SIM_HAS_TIMETABLE
    if (app == "timetable") return school::make_timetable();
#endif
#ifdef SIM_HAS_REMINDERS
    if (app == "reminders") return school::make_reminders();
#endif
#ifdef SIM_HAS_MEDIA
    if (app == "media") return studio::make_media();
#endif
#ifdef SIM_HAS_FILES
    if (app == "files") return studio::make_files();
#endif
#ifdef SIM_HAS_LAB
    if (app == "lab") return studio::make_lab();
#endif
#ifdef SIM_HAS_GAME
    if (app == "game") return studio::make_games();
    if (app == "code") return studio::make_code();
    if (app == "3d") return studio::make_3d();
#endif
    return nullptr;
}

static void print_subtitle(const std::string &app)
{
    char s[64] = "";
#ifdef SIM_HAS_NOTES
    if (app == "notes") school::notes_subtitle(s, sizeof s);
#endif
#ifdef SIM_HAS_TIMER
    if (app == "timer") school::timer_subtitle(s, sizeof s);
#endif
#ifdef SIM_HAS_TIMETABLE
    if (app == "timetable") school::timetable_subtitle(s, sizeof s);
#endif
#ifdef SIM_HAS_REMINDERS
    if (app == "reminders") school::reminders_subtitle(s, sizeof s);
#endif
    printf("subtitle: \"%s\"\n", s);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: app_sim <app> <script.txt>\n"); return 2; }
    g_app = argv[1];
    g_root = std::string(SIM_FS_DIR) + "/simfs_" + g_app;
    std::error_code ec;
    fs::remove_all(g_root, ec);  // only the simulator's own folder
    fs::create_directories(g_root, ec);
    _putenv_s("JX_SIM_ROOT", g_root.c_str());
    sim_clock_set_local(2026, 12, 14, 10, 5);
    set_theme(g_app == "media" || g_app == "files" || g_app == "lab" || g_app == "game" ? &theme_studio : &theme_school);  // STUDIO apps start in their own face
    storage::init();

    std::ifstream in(argv[2]);
    if (!in) { fprintf(stderr, "cannot open script %s\n", argv[2]); return 2; }
    bool opened = false;
    std::string line;
    int ln = 0;
    while (std::getline(in, line)) {
        ln++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t s = line.find_first_not_of(" \t");
        if (s == std::string::npos || line[s] == '#') continue;
        line = line.substr(s);
        size_t sp = line.find(' ');
        std::string cmd = line.substr(0, sp), arg = sp == std::string::npos ? "" : line.substr(sp + 1);
        if (cmd == "time") {
            int y, mo, d, h, mi;
            if (sscanf(arg.c_str(), "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) == 5) sim_clock_set_local(y, mo, d, h, mi);
            else { fprintf(stderr, "line %d: bad time\n", ln); g_errors++; }
        } else if (cmd == "novalid") sim_clock_valid(false);
        else if (cmd == "nosd") _putenv_s("JX_SIM_NOSD", "1");
        else if (cmd == "face") set_theme(arg == "studio" ? &theme_studio : &theme_school);
        else if (cmd == "open") {
            if (!opened) {
                reminders::init();
                timer::init();
                status_tick();
                push(new Root(), Transition::None);
            }
            Screen *sc = make(arg.empty() ? g_app : arg);  // "open code": another app of the same build
            if (!sc) { fprintf(stderr, "app '%s' is not built into this simulator\n", g_app.c_str()); return 2; }
            push(sc, Transition::None);
            opened = true;
            run(50);
        } else if (cmd == "key") {
            std::string k = arg;
            int rep = 1;
            size_t x = arg.rfind(" x");
            if (x != std::string::npos && x + 2 < arg.size() && isdigit((unsigned char)arg[x + 2])) {
                rep = atoi(arg.c_str() + x + 2);
                k = arg.substr(0, x);
            }
            for (int i = 0; i < rep; i++)
                if (!press_named(k)) { fprintf(stderr, "line %d: unknown key '%s'\n", ln, k.c_str()); g_errors++; break; }
        } else if (cmd == "type") {
            for (char c : arg)
                if (!press_char(c)) { fprintf(stderr, "line %d: cannot type '%c'\n", ln, c); g_errors++; }
        } else if (cmd == "wait") run((uint32_t)atoi(arg.c_str()));
        else if (cmd == "bg") {  // time passes with the app closed: only media_service() runs (as the lead's shell hook would)
#ifdef SIM_HAS_MEDIA
            for (uint32_t t = 0; t < (uint32_t)atoi(arg.c_str()); t += 16) { sim_clock_advance(16); studio::media_service(16); }
#endif
        }
        else if (cmd == "shot") { run(350); save_shot(arg); }
        else if (cmd == "shotnow") save_shot(arg);
        else if (cmd == "carousel") push(new Home(), Transition::None);
        else if (cmd == "dialog") {  // dialog Title | message | Button [| Button ...]: any message box, as an app shows it
            auto v = split_bar(arg);
            for (auto &f : v) {  // \n in the message = a line break
                size_t q;
                while ((q = f.find("\\n")) != std::string::npos) f.replace(q, 2, "\n");
            }
            const char *b[3] = {"OK", nullptr, nullptr};
            int nb = 0;
            for (size_t i = 2; i < v.size() && nb < 3; i++) b[nb++] = v[i].c_str();
            push(new DialogScreen(v.size() > 0 ? v[0].c_str() : "", v.size() > 1 ? v[1].c_str() : "", b, nb ? nb : 1,
                                  nullptr, nullptr, 0), Transition::None);
        }
        else if (cmd == "fullscreen") {
            Transition t = arg == "slide" ? Transition::Slide : arg == "slideup" ? Transition::SlideUp : Transition::Fade;
            push(new FullTest(t), t);
        } else if (cmd == "trace") { g_trace = arg == "off" ? "" : arg; g_trace_n = 0; }
        else if (cmd == "subtitle") print_subtitle(g_app);
        else if (cmd == "echo") printf("%s\n", arg.c_str());
        else if (cmd == "frames") {  // frames [max]: how many frames were drawn since the last 'frames'; fails above max
            printf("frames drawn: %u\n", g_frames);
            if (!arg.empty() && g_frames > (unsigned)atoi(arg.c_str())) {
                fprintf(stderr, "line %d: EXPECT FAILED: %u frames drawn, at most %s expected\n", ln, g_frames, arg.c_str());
                g_errors++;
            }
            g_frames = 0;
        }
        else if (cmd == "home") { if (!top()->modal()) pop_to_root(); run(50); }  // G0 as the shell handles it
        else if (cmd == "ls") {
            std::string p = g_root + arg;
            if (!fs::exists(p)) printf("ls %s: (missing)\n", arg.c_str());
            else for (auto &e : fs::directory_iterator(p))
                printf("  %s  %lld\n", e.path().filename().string().c_str(),
                       e.is_regular_file() ? (long long)e.file_size() : -1LL);
        } else if (cmd == "mkdir") {
            std::error_code ec2;
            fs::create_directories(g_root + arg, ec2);
        } else if (cmd == "mkfile") {
            size_t sp2 = arg.rfind(' ');
            std::string p = arg.substr(0, sp2);
            long n = sp2 == std::string::npos ? 100 : atol(arg.c_str() + sp2 + 1);
            std::error_code ec2;
            fs::create_directories(fs::path(g_root + p).parent_path(), ec2);
            std::ofstream o(g_root + p, std::ios::binary);
            std::string z((size_t)n, 'x');
            o.write(z.data(), (std::streamsize)z.size());
        } else if (cmd == "mkmp3") {
            auto v = split_bar(arg);
            for (auto &f : v) {  // \xHH in a field = that raw byte (e.g. Latin-1 text for the default tag mode)
                std::string o;
                for (size_t i = 0; i < f.size(); i++) {
                    if (f[i] == '\\' && i + 3 < f.size() + 0 && f[i + 1] == 'x' && isxdigit((unsigned char)f[i + 2]) &&
                        isxdigit((unsigned char)f[i + 3])) {
                        o += (char)strtol(f.substr(i + 2, 2).c_str(), nullptr, 16);
                        i += 3;
                    } else o += f[i];
                }
                f = o;
            }
            std::string mode = v.size() > 5 ? v[5] : "";
            if (!make_mp3(g_root + v[0], v.size() > 1 ? v[1] : "", v.size() > 2 ? v[2] : "", v.size() > 3 ? v[3] : "",
                          v.size() > 4 ? v[4] : "", mode)) { fprintf(stderr, "line %d: cannot write %s\n", ln, v[0].c_str()); g_errors++; }
        } else if (cmd == "mkmany") {
            char dir[256], pre[64] = "Track";
            int n = 0;
            if (sscanf(arg.c_str(), "%255s %d %63s", dir, &n, pre) < 2) { fprintf(stderr, "line %d: bad mkmany\n", ln); g_errors++; }
            for (int i = 1; i <= n; i++) {
                char nm[400];
                snprintf(nm, sizeof nm, "%s%s/%s %03d.mp3", g_root.c_str(), dir, pre, i);
                make_mp3(nm, "", "", "", "", "");
            }
        } else if (cmd == "mktext") {  // mktext /sd/a.txt | text with \n \t \r \xHH escapes (raw bytes)
            size_t bar = arg.find(" | ");
            if (bar == std::string::npos) { fprintf(stderr, "line %d: bad mktext\n", ln); g_errors++; continue; }
            std::string p = arg.substr(0, bar), t = arg.substr(bar + 3), o;
            for (size_t i = 0; i < t.size(); i++) {
                if (t[i] == '\\' && i + 1 < t.size()) {
                    char n = t[i + 1];
                    if (n == 'n') { o += '\n'; i++; continue; }
                    if (n == 't') { o += '\t'; i++; continue; }
                    if (n == 'r') { o += '\r'; i++; continue; }
                    if (n == 'x' && i + 3 < t.size() + 0 && isxdigit((unsigned char)t[i + 2]) && isxdigit((unsigned char)t[i + 3])) {
                        o += (char)strtol(t.substr(i + 2, 2).c_str(), nullptr, 16);
                        i += 3;
                        continue;
                    }
                }
                o += t[i];
            }
            std::error_code ec2;
            fs::create_directories(fs::path(g_root + p).parent_path(), ec2);
            std::ofstream of(g_root + p, std::ios::binary);
            of.write(o.data(), (std::streamsize)o.size());
        } else if (cmd == "mklines") {  // mklines /sd/big.txt 3000 : numbered lines of ordinary words
            char p[256];
            int n = 0;
            if (sscanf(arg.c_str(), "%255s %d", p, &n) != 2) { fprintf(stderr, "line %d: bad mklines\n", ln); g_errors++; continue; }
            std::error_code ec2;
            fs::create_directories(fs::path(g_root + p).parent_path(), ec2);
            std::ofstream of(g_root + p, std::ios::binary);
            for (int i = 1; i <= n; i++) of << "Line " << i << ": the quick brown fox jumps over the lazy dog again and again\n";
        } else if (cmd == "rm") {
            std::error_code ec2;
            fs::remove(g_root + arg, ec2);
        } else if (cmd == "music") {
            printf("music: %s pos=%u vol=%d path=%s plays=%d\n", sim_music_state(), sim_music_pos(), sim_music_volume(),
                   sim_music_path(), sim_music_plays());
        } else if (cmd == "holds") {
            printf("holds: music=%d\n", sim_holds("music") ? 1 : 0);
        } else if (cmd == "ring") {
            sound::play("built-in:dawn");
        } else if (cmd == "stopsound") {
            sound::stop();
        } else if (cmd == "set") {
            char kind[4], key[32], val[256];
            if (sscanf(arg.c_str(), "%3s %31s %255[^\n]", kind, key, val) == 3) {
                if (kind[0] == 'i') settings::set_i(key, atoi(val)); else settings::set_s(key, val);
            } else { fprintf(stderr, "line %d: bad set\n", ln); g_errors++; }
        } else if (cmd == "get") {
            char b[256];
            settings::get_s(arg.c_str(), b, sizeof b, "");
            printf("%s = i:%d s:\"%s\"\n", arg.c_str(), settings::get_i(arg.c_str(), -1), b);
        } else if (cmd == "expect") {
            char what[16] = "", a1[256] = "", a2[64] = "";
            sscanf(arg.c_str(), "%15s %255s %63s", what, a1, a2);
            bool ok = false;
            std::string w = what;
            if (w == "music") ok = !strcmp(sim_music_state(), a1);
            else if (w == "path") ok = strstr(sim_music_path(), arg.c_str() + 5) != nullptr;
            else if (w == "pos") {
                int v = atoi(a1[0] == '>' || a1[0] == '<' ? a1 + 2 : a1);
                int cur = (int)sim_music_pos();
                ok = a1[0] == '>' ? cur >= v : a1[0] == '<' ? cur <= v : cur == v;
            } else if (w == "vol") ok = sim_music_volume() == atoi(a1);
            else if (w == "hold") ok = sim_holds(a1) == (atoi(a2) != 0);
            else if (w == "plays") ok = sim_music_plays() == atoi(a1);
            else if (w == "seti") ok = settings::get_i(a1, -12345) == atoi(a2);
            else if (w == "sets") { char b[256]; settings::get_s(a1, b, sizeof b, ""); ok = !strcmp(b, arg.c_str() + 5 + strlen(a1) + 1); }
            else if (w == "file") ok = fs::exists(g_root + a1) == (atoi(a2) != 0);
            else if (int gr = sim_game_expect(arg.c_str()); gr >= 0) ok = gr == 1;
            else if (w == "lab") { int r = sim_lab_expect(arg.c_str() + 4); if (r < 0) { fprintf(stderr, "line %d: bad expect lab\n", ln); g_errors++; continue; } ok = r == 1; }
            else { fprintf(stderr, "line %d: bad expect '%s'\n", ln, what); g_errors++; continue; }
            if (!ok) { fprintf(stderr, "line %d: EXPECT FAILED: %s   (music %s pos %u vol %d path %s)\n", ln, arg.c_str(),
                               sim_music_state(), sim_music_pos(), sim_music_volume(), sim_music_path()); g_errors++; }
            else printf("ok: expect %s\n", arg.c_str());
        } else if (cmd == "cat") {
            std::ifstream f(g_root + arg, std::ios::binary);
            if (!f) printf("cat %s: (missing)\n", arg.c_str());
            else { printf("---- %s\n", arg.c_str()); std::string all((std::istreambuf_iterator<char>(f)), {}); printf("%s\n----\n", all.c_str()); }
        } else if (cmd == "holdenter") {  // ENTER held for N auto-repeat events (120 ms apart)
            KeyEvent e{};
            e.key = K_ENTER; e.base = K_ENTER; e.flags = KF_DOWN; e.t_ms = g_now;
            frame(16, &e);
            for (int i = 0; i < atoi(arg.c_str()); i++) { run(112); KeyEvent r = e; r.flags = KF_REPEAT; frame(16, &r); }
            KeyEvent u = e; u.flags = KF_UP; frame(16, &u);
        } else if (int gr = sim_game_cmd(cmd.c_str(), arg.c_str())) {
            if (gr < 0) { fprintf(stderr, "line %d: bad game command '%s %s'\n", ln, cmd.c_str(), arg.c_str()); g_errors++; }
        } else if (int lr = sim_lab_cmd(cmd.c_str(), arg.c_str())) {
            if (lr < 0) { fprintf(stderr, "line %d: bad lab command '%s %s'\n", ln, cmd.c_str(), arg.c_str()); g_errors++; }
                } else { fprintf(stderr, "line %d: unknown command '%s'\n", ln, cmd.c_str()); g_errors++; }
    }
    if (g_stale_frames) { fprintf(stderr, "%d frame(s) left stale rows on the panel\n", g_stale_frames); g_errors++; }
    printf("app_sim %s: %d script error(s)\n", g_app.c_str(), g_errors);
    return g_errors ? 1 : 0;
}
