// Host tests for the platform-free parts of jx_core: timer, reminders (repeat maths, missed reminders,
// snooze, file persistence and damage), next_wake and media tags (ID3v2.2-2.4, ID3v1, WAV INFO). Runs with the simulator's fake clock.
//   powershell tools/sim/core_test.ps1
#include <filesystem>
#include <stdio.h>
#include <string.h>
#include <string>
#include "jx_core.h"
#include "sim_core.h"

using namespace jx;
static int g_fail = 0, g_n = 0;
#define CHECK(c)                                                                     \
    do {                                                                             \
        g_n++;                                                                       \
        if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

static time_t local_t(int y, int mo, int d, int h, int mi)
{
    struct tm t = {};
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
    return mktime(&t);
}
static struct tm L(time_t t) { return clock::local(t); }
static void at(int y, int mo, int d, int h, int mi) { sim_clock_set_local(y, mo, d, h, mi); }

static uint32_t add(const char *text, time_t when, reminders::Repeat rep = reminders::Repeat::None)
{
    reminders::Reminder r = {};
    r.when = when;
    r.repeat = (uint8_t)rep;
    snprintf(r.text, sizeof r.text, "%s", text);
    return reminders::add(r);
}

static void test_timer()
{
    at(2026, 12, 14, 10, 0);
    timer::init();
    timer::cancel();
    CHECK(timer::state() == timer::State::Idle);
    timer::start(90, "Tea");
    CHECK(timer::state() == timer::State::Running);
    CHECK(timer::remaining_ms() == 90000);
    sim_clock_advance(30000);
    CHECK(timer::remaining_ms() == 60000);
    timer::pause();
    sim_clock_advance(100000);
    CHECK(timer::remaining_ms() == 60000);
    CHECK(timer::end() == 0);
    timer::resume();
    CHECK(timer::end() == clock::now() + 60);
    CHECK(next_wake() == timer::end());
    timer::add_seconds(60);
    CHECK(timer::remaining_ms() == 120000);
    timer::add_seconds(-1000);
    CHECK(timer::remaining_ms() == 1000);  // never below 1 s
    timer::clock_jumped(3600 * 1000);      // the wall clock was set an hour ahead
    sim_clock_advance(3600 * 1000);
    CHECK(timer::remaining_ms() == 1000);
    CHECK(!timer::due(clock::now()));
    sim_clock_advance(1000);
    CHECK(timer::due(clock::now()));
    timer::ring_started();
    CHECK(timer::state() == timer::State::Idle);
    CHECK(!timer::due(clock::now()));
    // pomodoro: 25 work, 5 short, 15 long every 4
    timer::start_pomodoro();
    CHECK(timer::pomodoro_phase() == 1);
    CHECK(!strcmp(timer::label(), "Focus 1/4"));
    CHECK(timer::total_s() == 25 * 60);
    int phases[8];
    for (int i = 0; i < 8; i++) {
        phases[i] = (int)timer::total_s() / 60;
        timer::ring_started();
        timer::next_pomodoro_phase();
    }
    // 1 work 2 short 3 work 4 short 5 work 6 short 7 work 8 long
    CHECK(phases[0] == 25 && phases[1] == 5 && phases[6] == 25 && phases[7] == 15);
    CHECK(timer::pomodoro_phase() == 1);  // after the long break a new round starts
    timer::cancel();
    CHECK(timer::pomodoro_phase() == 0);
}

static void test_reminders()
{
    at(2026, 12, 14, 10, 5);  // Monday
    reminders::init();
    CHECK(reminders::count() == 0);
    CHECK(!reminders::load_failed());
    uint32_t todo = add("Buy pens", 0);
    uint32_t r1 = add("Maths homework", local_t(2026, 12, 14, 15, 30));
    uint32_t r2 = add("Earlier", local_t(2026, 12, 14, 11, 0));
    CHECK(todo && r1 && r2 && r1 != r2);
    CHECK(reminders::get(0).id == r2);  // soonest timed first
    CHECK(reminders::get(2).id == todo);  // untimed after timed
    uint32_t nid = 0;
    CHECK(reminders::next(&nid) == local_t(2026, 12, 14, 11, 0) && nid == r2);
    CHECK(reminders::due_today() == 2);
    CHECK(reminders::due(clock::now()) == 0);
    at(2026, 12, 14, 11, 0);
    CHECK(reminders::due(clock::now()) == r2);
    reminders::ring_started(r2);
    CHECK(reminders::due(clock::now()) == 0);
    CHECK(reminders::get(reminders::find(r2)).rung == 1);  // overdue until ticked
    // snooze
    reminders::snooze(r2, 10);
    CHECK(reminders::next(&nid) == clock::now() + 600 && nid == r2);
    sim_clock_advance(600 * 1000);
    CHECK(reminders::due(clock::now()) == r2);
    reminders::ring_started(r2);
    CHECK(reminders::due(clock::now()) == 0);
    CHECK(reminders::set_done(r2, true));
    CHECK(reminders::get(reminders::count() - 1).id == r2);  // done goes last
    // weekdays repeat: Friday 7:30 -> Monday 7:30
    uint32_t wd = add("Bus", local_t(2026, 12, 18, 7, 30), reminders::Repeat::Weekdays);
    at(2026, 12, 18, 7, 30);
    CHECK(reminders::due(clock::now()) == wd);
    reminders::ring_started(wd);
    struct tm t = L(reminders::get(reminders::find(wd)).when);
    CHECK(t.tm_wday == 1 && t.tm_mday == 21 && t.tm_hour == 7 && t.tm_min == 30);
    // ticking off a repeating reminder moves it on instead of finishing it
    CHECK(reminders::set_done(wd, true));
    t = L(reminders::get(reminders::find(wd)).when);
    CHECK(t.tm_mday == 22 && !reminders::get(reminders::find(wd)).done);
    // monthly on the 31st: Jan 31 -> Feb 28 -> Mar 31 (keeps the original day)
    uint32_t mo = add("Rent", local_t(2027, 1, 31, 9, 0), reminders::Repeat::Monthly);
    at(2027, 1, 31, 9, 0);
    reminders::ring_started(mo);
    t = L(reminders::get(reminders::find(mo)).when);
    CHECK(t.tm_mon == 1 && t.tm_mday == 28 && t.tm_hour == 9);
    at(2027, 2, 28, 9, 0);
    reminders::ring_started(mo);
    t = L(reminders::get(reminders::find(mo)).when);
    CHECK(t.tm_mon == 2 && t.tm_mday == 31);
    // daily across the DST change (Europe: 28 Mar 2027): stays at 8:00 local
    uint32_t dl = add("Pill", local_t(2027, 3, 27, 8, 0), reminders::Repeat::Daily);
    at(2027, 3, 27, 8, 0);
    reminders::ring_started(dl);
    t = L(reminders::get(reminders::find(dl)).when);
    CHECK(t.tm_mday == 28 && t.tm_hour == 8 && t.tm_min == 0);
    // missed by days (device off): one-off -> overdue without ringing, repeating -> next future occurrence
    uint32_t miss1 = add("Old one-off", local_t(2027, 4, 1, 9, 0));
    uint32_t miss2 = add("Old daily", local_t(2027, 4, 1, 9, 0), reminders::Repeat::Daily);
    at(2027, 4, 20, 12, 0);
    uint32_t d = reminders::due(clock::now());
    CHECK(d != miss1 && d != miss2);
    CHECK(reminders::get(reminders::find(miss1)).rung == 1);
    t = L(reminders::get(reminders::find(miss2)).when);
    CHECK(t.tm_mday == 21 && t.tm_hour == 9);
    // a reminder that is a few minutes late (woke from sleep) still rings
    uint32_t late = add("Late but fine", clock::now() + 60);
    at(2027, 4, 20, 12, 6);
    CHECK(reminders::due(clock::now()) == late);
    reminders::ring_started(late);
    // a time set in the past does not ring at once: one-off -> overdue, repeating -> its next turn
    uint32_t past1 = add("Set in the past", clock::now() - 3 * 3600);
    CHECK(reminders::get(reminders::find(past1)).rung == 1);
    CHECK(reminders::due(clock::now()) != past1);
    uint32_t past2 = add("Past daily", local_t(2027, 4, 20, 8, 0), reminders::Repeat::Daily);
    t = L(reminders::get(reminders::find(past2)).when);
    CHECK(t.tm_mday == 21 && t.tm_hour == 8 && reminders::get(reminders::find(past2)).rung == 0);
    reminders::Reminder ed = reminders::get(reminders::find(late));
    ed.when = clock::now() - 60;  // editing a time into the past
    CHECK(reminders::update(late, ed));
    CHECK(reminders::get(reminders::find(late)).rung == 1 && reminders::due(clock::now()) == 0);
    // persistence: reload from the file
    int n = reminders::count();
    reminders::init();
    CHECK(reminders::count() == n);
    CHECK(reminders::find(todo) >= 0 && reminders::find(mo) >= 0);
    CHECK(!strcmp(reminders::get(reminders::find(r1)).text, "Maths homework"));
    // new ids never reuse removed ones
    CHECK(reminders::remove(todo));
    uint32_t again = add("New", 0);
    CHECK(again > todo && again > late);
    CHECK(reminders::remove_done() >= 1);
    // damaged file -> load_failed, no crash, empty list
    FILE *f = fopen((std::string(getenv("JX_SIM_ROOT")) + "/data/school/reminders.bin").c_str(), "wb");
    fwrite("garbage!garbage!garbage!", 1, 24, f);
    fclose(f);
    reminders::init();
    CHECK(reminders::load_failed() && reminders::count() == 0);
    CHECK(add("replaces the damaged file", 0) != 0);
    CHECK(!reminders::load_failed());
    reminders::remove(reminders::get(0).id);
    // fill up: kMax then refuse
    for (int i = 0; i < reminders::kMax; i++) add("x", 0);
    CHECK(reminders::count() == reminders::kMax);
    CHECK(add("one too many", 0) == 0);
    // invalid clock: nothing rings, next() is 0
    sim_clock_valid(false);
    CHECK(reminders::next() == 0 && reminders::due(clock::now()) == 0);
    sim_clock_valid(true);
}

static void test_storage()
{
    CHECK(storage::ensure_dir("/data/a/b/c"));
    CHECK(storage::write_atomic("/data/a/b/c/x.txt", "hello", 5));
    char buf[16] = {};
    CHECK(storage::read_all("/data/a/b/c/x.txt", buf, sizeof buf) == 5 && !strcmp(buf, "hello"));
    CHECK(storage::write_atomic("/data/a/b/c/x.txt", "bye", 3));  // overwrite
    memset(buf, 0, sizeof buf);
    CHECK(storage::read_all("/data/a/b/c/x.txt", buf, sizeof buf) == 3 && !strcmp(buf, "bye"));
    CHECK(storage::read_all("/data/nope.txt", buf, sizeof buf) == -1);
    // crash between remove and rename: only the .tmp exists -> recovered
    CHECK(storage::write_atomic("/data/r.txt", "fresh", 5));
    CHECK(storage::rename("/data/r.txt", "/data/r.txt.tmp"));
    memset(buf, 0, sizeof buf);
    CHECK(storage::read_all("/data/r.txt", buf, sizeof buf) == 5 && !strcmp(buf, "fresh"));
    int count = 0;
    CHECK(storage::list_dir("/data/a/b/c", [](void *c, const char *, bool, long, time_t) { ++*(int *)c; return true; }, &count) == 1);
    CHECK(count == 1);
    CHECK(storage::list_dir("/data/missing", [](void *, const char *, bool, long, time_t) { return true; }, nullptr) == -1);
}


// ============================================================================================== media tags
static std::string B32(uint32_t v) { std::string o; o += (char)(v >> 24); o += (char)(v >> 16); o += (char)(v >> 8); o += (char)v; return o; }
static std::string SS(uint32_t v) { std::string o; o += (char)((v >> 21) & 127); o += (char)((v >> 14) & 127); o += (char)((v >> 7) & 127); o += (char)(v & 127); return o; }
static std::string Z(size_t n) { return std::string(n, '\0'); }
// ID3v2.3 / 2.4 frame
static std::string F34(const char *id, const std::string &data, bool v24, uint16_t flags = 0)
{
    std::string f = id;
    f += v24 ? SS((uint32_t)data.size()) : B32((uint32_t)data.size());
    f += (char)(flags >> 8);
    f += (char)(flags & 0xFF);
    return f + data;
}
// ID3v2.2 frame: 3 char id + 24-bit size
static std::string F2(const char *id, const std::string &data)
{
    std::string f = id;
    f += (char)(data.size() >> 16); f += (char)(data.size() >> 8); f += (char)data.size();
    return f + data;
}
static std::string TAG(int ver, uint8_t flags, const std::string &body)
{
    std::string t = "ID3";
    t += (char)ver; t += (char)0; t += (char)flags;
    return t + SS((uint32_t)body.size()) + body;
}
static std::string L1(const std::string &s) { return std::string(1, '\0') + s; }       // enc 0 text
static std::string U8(const std::string &s) { return std::string(1, '\3') + s; }       // enc 3 text
// enc 1 (UTF-16 with BOM, little or big endian) or enc 2 (UTF-16BE, no BOM)
static std::string U16(const std::u16string &s, bool le = true, bool no_bom_be = false)
{
    std::string o(1, no_bom_be ? '\2' : '\1');
    if (!no_bom_be) o += le ? "\xFF\xFE" : "\xFE\xFF";
    const bool little = !no_bom_be && le;
    for (char16_t c : s) {
        if (little) { o += (char)(c & 0xFF); o += (char)(c >> 8); }
        else { o += (char)(c >> 8); o += (char)(c & 0xFF); }
    }
    return o;
}
static std::string V1(const char *t, const char *a, const char *al, int track = 0)
{
    std::string v(128, '\0');
    memcpy(&v[0], "TAG", 3);
    memcpy(&v[3], t, strlen(t));
    memcpy(&v[33], a, strlen(a));
    memcpy(&v[63], al, strlen(al));
    if (track) { v[125] = 0; v[126] = (char)track; }
    return v;
}
static void put(const char *vpath, const std::string &bytes)
{
    std::string p = std::string(getenv("JX_SIM_ROOT")) + vpath;
    std::filesystem::create_directories(std::filesystem::path(p).parent_path());
    FILE *f = fopen(p.c_str(), "wb");
    if (f) { fwrite(bytes.data(), 1, bytes.size(), f); fclose(f); }
}
static const std::string kAudio = std::string(600, '\x55');  // stand-in for MPEG data

static media::Tags tags_of(const char *path, bool *ok = nullptr)
{
    media::Tags t;
    memset(&t, 0xCC, sizeof t);  // read_tags must clear every field itself
    bool r = media::read_tags(path, &t);
    if (ok) *ok = r;
    return t;
}

static void test_media()
{
    bool ok;
    // --- ID3v2.3, Latin-1 (0xE9 = e acute), track "3/12"
    put("/sd/m/v23_latin1.mp3", TAG(3, 0, F34("TIT2", L1("Caf\xE9 del Mar"), false) + F34("TPE1", L1("Jos\xE9 Padilla"), false) +
                                           F34("TALB", L1("Sunset"), false) + F34("TRCK", L1("3/12"), false) + Z(64)) + kAudio);
    media::Tags t = tags_of("/sd/m/v23_latin1.mp3", &ok);
    CHECK(ok);
    CHECK(!strcmp(t.title, "Caf\xC3\xA9 del Mar"));
    CHECK(!strcmp(t.artist, "Jos\xC3\xA9 Padilla"));
    CHECK(!strcmp(t.album, "Sunset"));
    CHECK(t.track == 3);

    // --- ID3v2.3, UTF-16 with BOM (LE and BE), non-ASCII (Czech, Greek)
    put("/sd/m/v23_utf16.mp3", TAG(3, 0, F34("TIT2", U16(u"Žluťoučký kůň"), false) +
                                          F34("TPE1", U16(u"Αθήνα", false), false) + F34("TALB", U16(u"Album"), false) +
                                          F34("TRCK", U16(u"7"), false)) + kAudio);
    t = tags_of("/sd/m/v23_utf16.mp3");
    CHECK(!strcmp(t.title, "\xC5\xBD" "lu\xC5\xA5ou\xC4\x8Dk\xC3\xBD k\xC5\xAF\xC5\x88"));
    CHECK(!strcmp(t.artist, "\xCE\x91\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1"));  // BE BOM
    CHECK(!strcmp(t.album, "Album") && t.track == 7);
    // UTF-16 surrogate pair (U+1D11E musical symbol) and UTF-16BE without BOM (enc 2)
    put("/sd/m/v24_utf16be.mp3", TAG(4, 0, F34("TIT2", U16(u"G \xD834\xDD1E clef", true, true), true) + F34("TPE1", U16(u"Be", true, true), true)) + kAudio);
    t = tags_of("/sd/m/v24_utf16be.mp3");
    CHECK(!strcmp(t.title, "G \xF0\x9D\x84\x9E clef"));
    CHECK(!strcmp(t.artist, "Be"));

    // --- ID3v2.4, UTF-8, syncsafe frame sizes, multi-value
    std::string long_title(200, 'x');
    put("/sd/m/v24_utf8.mp3", TAG(4, 0, F34("TIT2", U8("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"), true) +
                                         F34("TPE1", U8(std::string("First Artist") + '\0' + "Second Artist"), true) +
                                         F34("TALB", U8("\xC3\x89" "cole"), true) + F34("TRCK", U8("12"), true) + Z(20)) + kAudio);
    t = tags_of("/sd/m/v24_utf8.mp3");
    CHECK(!strcmp(t.title, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"));
    CHECK(!strcmp(t.artist, "First Artist"));  // first value of a NUL separated list
    CHECK(!strcmp(t.album, "\xC3\x89" "cole") && t.track == 12);
    put("/sd/m/v24_long.mp3", TAG(4, 0, F34("TIT2", U8(long_title), true)) + kAudio);
    t = tags_of("/sd/m/v24_long.mp3");
    CHECK(strlen(t.title) == sizeof t.title - 1);  // cut to the buffer, no overflow
    // a long title of 2-byte characters is cut on a character boundary (valid UTF-8, even byte count)
    std::string e2;
    for (int i = 0; i < 120; i++) e2 += "\xC3\xA9";
    put("/sd/m/v24_long2.mp3", TAG(4, 0, F34("TIT2", U8(e2), true)) + kAudio);
    t = tags_of("/sd/m/v24_long2.mp3");
    CHECK(strlen(t.title) > 70 && strlen(t.title) % 2 == 0 && strlen(t.title) < sizeof t.title);
    {
        bool valid = true;
        for (size_t i = 0; i < strlen(t.title); i += 2) if ((unsigned char)t.title[i] != 0xC3 || (unsigned char)t.title[i + 1] != 0xA9) valid = false;
        CHECK(valid);
    }
    // v2.4 data-length-indicator flag (0x0001) on a frame: 4 extra bytes before the text
    put("/sd/m/v24_dli.mp3", TAG(4, 0, F34("TIT2", SS(6) + U8("Hello"), true, 0x0001)) + kAudio);
    t = tags_of("/sd/m/v24_dli.mp3");
    CHECK(!strcmp(t.title, "Hello"));
    // v2.4 extended header is skipped
    {
        std::string ext = SS(6) + std::string("\x01\x00", 2);
        put("/sd/m/v24_ext.mp3", TAG(4, 0x40, ext + F34("TIT2", U8("After ext"), true)) + kAudio);
        t = tags_of("/sd/m/v24_ext.mp3");
        CHECK(!strcmp(t.title, "After ext"));
    }
    // v2.3 extended header (size not including itself) is skipped
    {
        std::string ext = B32(6) + std::string("\x00\x00\x00\x00\x00\x00", 6);
        put("/sd/m/v23_ext.mp3", TAG(3, 0x40, ext + F34("TIT2", L1("After ext 3"), false)) + kAudio);
        t = tags_of("/sd/m/v23_ext.mp3");
        CHECK(!strcmp(t.title, "After ext 3"));
    }
    // compressed v2.3 frame (flag 0x0080) is ignored, the next one is read
    put("/sd/m/v23_compressed.mp3", TAG(3, 0, F34("TIT2", L1("zzz"), false, 0x0080) + F34("TPE1", L1("Visible"), false)) + kAudio);
    t = tags_of("/sd/m/v23_compressed.mp3");
    CHECK(t.title[0] == 0 && !strcmp(t.artist, "Visible"));

    // --- ID3v2.2 (3 char ids)
    put("/sd/m/v22.mp3", TAG(2, 0, F2("TT2", L1("Old Title")) + F2("TP1", L1("Old Artist")) + F2("TAL", L1("Old Album")) +
                                  F2("TRK", L1("5/9")) + Z(30)) + kAudio);
    t = tags_of("/sd/m/v22.mp3");
    CHECK(!strcmp(t.title, "Old Title") && !strcmp(t.artist, "Old Artist") && !strcmp(t.album, "Old Album") && t.track == 5);
    put("/sd/m/v22_utf16.mp3", TAG(2, 0, F2("TT2", U16(u"Été"))) + kAudio);
    t = tags_of("/sd/m/v22_utf16.mp3");
    CHECK(!strcmp(t.title, "\xC3\x89t\xC3\xA9"));

    // --- ID3v1 only, and v1.1 track number; padding spaces trimmed
    put("/sd/m/v1.mp3", kAudio + V1("Plain Title  ", "Plain Artist", "Plain Album", 9));
    t = tags_of("/sd/m/v1.mp3");
    CHECK(!strcmp(t.title, "Plain Title") && !strcmp(t.artist, "Plain Artist") && !strcmp(t.album, "Plain Album") && t.track == 9);
    put("/sd/m/v1_latin1.mp3", kAudio + V1("Fa\xE7" "ade", "", ""));
    t = tags_of("/sd/m/v1_latin1.mp3");
    CHECK(!strcmp(t.title, "Fa\xC3\xA7" "ade") && t.artist[0] == 0 && t.track == 0);
    // v2 wins, v1 only fills the gaps
    put("/sd/m/both.mp3", TAG(3, 0, F34("TIT2", L1("V2 Title"), false)) + kAudio + V1("V1 Title", "V1 Artist", "V1 Album", 2));
    t = tags_of("/sd/m/both.mp3");
    CHECK(!strcmp(t.title, "V2 Title") && !strcmp(t.artist, "V1 Artist") && !strcmp(t.album, "V1 Album") && t.track == 2);

    // --- unsynchronised tag (flag 0x80): FF 00 -> FF. UTF-16 BOM "FF FE" is stored as "FF 00 FE".
    {
        std::string frame_data = U16(u"Sync Test");
        std::string stored;  // apply unsynchronisation to the frame data
        for (size_t i = 0; i < frame_data.size(); i++) {
            stored += frame_data[i];
            if ((unsigned char)frame_data[i] == 0xFF && i + 1 < frame_data.size() && ((unsigned char)frame_data[i + 1] & 0xE0) == 0xE0) stored += '\0';
        }
        CHECK(stored.size() == frame_data.size() + 1);
        put("/sd/m/unsync.mp3", TAG(3, 0x80, F34("TIT2", stored, false) + F34("TPE1", L1("Artist"), false)) + kAudio);
        t = tags_of("/sd/m/unsync.mp3");
        CHECK(!strcmp(t.title, "Sync Test"));
        CHECK(!strcmp(t.artist, "Artist"));
        // v2.4 per-frame unsync flag (0x0002)
        put("/sd/m/unsync24.mp3", TAG(4, 0, F34("TIT2", stored, true, 0x0002)) + kAudio);
        t = tags_of("/sd/m/unsync24.mp3");
        CHECK(!strcmp(t.title, "Sync Test"));
    }

    // --- WAV LIST/INFO (an odd-sized chunk before it has a pad byte)
    {
        auto le32 = [](uint32_t v) { std::string o; for (int i = 0; i < 4; i++) o += (char)(v >> (8 * i)); return o; };
        auto sub = [&](const char *id, const std::string &txt) {
            std::string d = txt + '\0';
            std::string s = id + le32((uint32_t)d.size()) + d;
            if (d.size() & 1) s += '\0';
            return s;
        };
        std::string info = "INFO" + sub("INAM", "Wave Title") + sub("IART", "Wave Artist") + sub("IPRD", "Wave Album") + sub("ITRK", "4");
        std::string fmt = std::string("fmt ") + le32(16) + std::string("\x01\x00\x01\x00\x44\xAC\x00\x00\x88\x58\x01\x00\x02\x00\x10\x00", 16);
        std::string odd = "junk" + le32(3) + std::string("abc") + '\0';  // 3 bytes + pad
        std::string list = "LIST" + le32((uint32_t)info.size()) + info;
        std::string data = std::string("data") + le32(200) + std::string(200, '\x00');
        std::string body = "WAVE" + fmt + odd + list + data;
        put("/sd/m/info.wav", "RIFF" + le32((uint32_t)body.size()) + body);
        t = tags_of("/sd/m/info.wav", &ok);
        CHECK(ok && !strcmp(t.title, "Wave Title") && !strcmp(t.artist, "Wave Artist") && !strcmp(t.album, "Wave Album") && t.track == 4);
        // INFO text in Latin-1 (not valid UTF-8) is converted
        std::string info2 = "INFO" + sub("INAM", "Na\xEFve");
        std::string body2 = "WAVE" + fmt + "LIST" + le32((uint32_t)info2.size()) + info2 + data;
        put("/sd/m/info_l1.wav", "RIFF" + le32((uint32_t)body2.size()) + body2);
        t = tags_of("/sd/m/info_l1.wav");
        CHECK(!strcmp(t.title, "Na\xC3\xAFve"));
        // a WAV without LIST: readable, no tags
        std::string body3 = "WAVE" + fmt + data;
        put("/sd/m/plain.wav", "RIFF" + le32((uint32_t)body3.size()) + body3);
        t = tags_of("/sd/m/plain.wav", &ok);
        CHECK(ok && !t.title[0] && !t.artist[0] && !t.album[0] && t.track == 0);
        // truncated LIST chunk: no crash
        std::string cut = ("RIFF" + le32(1000) + "WAVE" + fmt + "LIST" + le32(500) + "INFO" + sub("INAM", "Cut Short")).substr(0, 80);
        put("/sd/m/cut.wav", cut);
        t = tags_of("/sd/m/cut.wav", &ok);
        CHECK(ok);
    }

    // --- missing file, empty file, no tag, garbage
    t = tags_of("/sd/m/does_not_exist.mp3", &ok);
    CHECK(!ok && !t.title[0] && !t.artist[0] && !t.album[0] && t.track == 0);
    put("/sd/m/empty.mp3", "");
    t = tags_of("/sd/m/empty.mp3", &ok);
    CHECK(ok && !t.title[0] && !t.artist[0] && t.track == 0);
    put("/sd/m/notag.mp3", kAudio);
    t = tags_of("/sd/m/notag.mp3", &ok);
    CHECK(ok && !t.title[0] && !t.artist[0] && !t.album[0]);
    put("/sd/m/tiny.mp3", "ID3");  // shorter than a header
    t = tags_of("/sd/m/tiny.mp3", &ok);
    CHECK(ok && !t.title[0]);
    put("/sd/m/badver.mp3", TAG(9, 0, F34("TIT2", L1("nope"), false)) + kAudio);  // unknown major version
    t = tags_of("/sd/m/badver.mp3");
    CHECK(!t.title[0]);
    put("/sd/m/garbage_id.mp3", TAG(3, 0, F34("tit2", L1("lower case id"), false)) + kAudio);  // not a frame id
    t = tags_of("/sd/m/garbage_id.mp3");
    CHECK(!t.title[0]);

    // --- truncated tags: the header promises more than the file holds
    {
        std::string full = TAG(3, 0, F34("TIT2", L1("Complete Title"), false) + F34("TPE1", L1("Cut Off Artist Name Here"), false));
        put("/sd/m/trunc_mid_frame.mp3", full.substr(0, full.size() - 10));  // second frame is cut
        t = tags_of("/sd/m/trunc_mid_frame.mp3", &ok);
        CHECK(ok && !strcmp(t.title, "Complete Title"));
        CHECK(strlen(t.artist) < 24);  // never past the real bytes (partial or empty, no garbage)
        put("/sd/m/trunc_header.mp3", full.substr(0, 14));  // ends inside the first frame header
        t = tags_of("/sd/m/trunc_header.mp3", &ok);
        CHECK(ok && !t.title[0]);
        // size field larger than the file
        std::string lie = "ID3" + std::string("\x03\x00\x00", 3) + SS(100000) + F34("TIT2", L1("Liar"), false);
        put("/sd/m/lie.mp3", lie);
        t = tags_of("/sd/m/lie.mp3", &ok);
        CHECK(ok && !strcmp(t.title, "Liar"));
        // a frame size larger than the tag
        std::string frame_lie = TAG(3, 0, std::string("TIT2") + B32(5000) + std::string("\x00\x00", 2) + L1("short"));
        put("/sd/m/frame_lie.mp3", frame_lie + kAudio);
        t = tags_of("/sd/m/frame_lie.mp3", &ok);
        CHECK(ok && !t.title[0]);
        // an ID3v1 block cut short is not read
        put("/sd/m/v1_cut.mp3", kAudio + V1("Cut", "", "").substr(0, 100));
        t = tags_of("/sd/m/v1_cut.mp3", &ok);
        CHECK(ok && !t.title[0]);
    }

    // --- whitespace is trimmed, empty text frames leave the field empty
    put("/sd/m/trim.mp3", TAG(3, 0, F34("TIT2", L1("   Padded   "), false) + F34("TPE1", L1(""), false)) + kAudio);
    t = tags_of("/sd/m/trim.mp3");
    CHECK(!strcmp(t.title, "Padded") && !t.artist[0]);
    // frames before the title (cover art, comments) are skipped over
    put("/sd/m/apic.mp3", TAG(3, 0, F34("APIC", std::string(300, 'A'), false) + F34("COMM", std::string(40, 'C'), false) +
                                    F34("TIT2", L1("After the picture"), false)) + kAudio);
    t = tags_of("/sd/m/apic.mp3");
    CHECK(!strcmp(t.title, "After the picture"));

    // --- is_audio
    CHECK(media::is_audio("a.mp3") && media::is_audio("A.MP3") && media::is_audio("x y.Wav") && media::is_audio("b.wav"));
    CHECK(!media::is_audio("a.mp3x") && !media::is_audio("mp3") && !media::is_audio("a.flac") && !media::is_audio("a.mp") &&
          !media::is_audio("") && !media::is_audio(nullptr) && !media::is_audio("notes.txt") && !media::is_audio("a.m4a"));
}

int main()
{
    std::string root = std::string(SIM_FS_DIR) + "/simfs_coretest";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    _putenv_s("JX_SIM_ROOT", root.c_str());
    storage::init();
    test_storage();
    test_timer();
    test_reminders();
    test_media();
    printf("core_test: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
