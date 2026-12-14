// Host tests for the moth.conf / theme file parser (firmware/components/jx_core/userconf.cpp, platform-free part).
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "jx_userconf.h"

using namespace jx::userconf;

static int g_fail;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } \
    } while (0)

struct Pair {
    int line;
    std::string k, v;
    bool has_key;
};

static std::vector<Pair> run(const char *text)
{
    std::vector<Pair> out;
    std::string buf = text;
    parse(&buf[0], [](void *ctx, int line, const char *k, const char *v) {
        ((std::vector<Pair> *)ctx)->push_back({line, k ? k : "", v, k != nullptr});
    }, &out);
    return out;
}

int main()
{
    // keys, values, comments, colours that start with '#', blank lines, CRLF, BOM
    auto p = run("\xEF\xBB\xBF# comment\r\n\r\nBoot.Screen = log   # verbose\r\nled.sd=#ff0000 # red\n  led.ir =  #0f0\nnot a pair\n"
                 "clock.timezone = CET-1CEST,M3.5.0,M10.5.0/3\nkey = a#b\n");
    CHECK(p.size() == 6);
    if (p.size() == 6) {
        CHECK(p[0].k == "boot.screen" && p[0].v == "log" && p[0].line == 3);
        CHECK(p[1].k == "led.sd" && p[1].v == "#ff0000");
        CHECK(p[2].k == "led.ir" && p[2].v == "#0f0");
        CHECK(!p[3].has_key && p[3].v == "not a pair");
        CHECK(p[4].k == "clock.timezone" && p[4].v == "CET-1CEST,M3.5.0,M10.5.0/3");
        CHECK(p[5].v == "a#b");  // a '#' inside a word is not a comment
    }

    uint32_t c = 0;
    CHECK(parse_colour("#FF8000", &c) && c == 0xFF8000);
    CHECK(parse_colour("ff8000", &c) && c == 0xFF8000);
    CHECK(parse_colour("0x123456", &c) && c == 0x123456);
    CHECK(parse_colour("#0f0", &c) && c == 0x00FF00);
    CHECK(parse_colour("Purple", &c) && c == 0xA020F0);
    CHECK(parse_colour("off", &c) && c == 0);
    CHECK(!parse_colour("#12345", &c));
    CHECK(!parse_colour("#gg0000", &c));
    CHECK(!parse_colour("", &c));
    CHECK(!parse_colour("redd", &c));

    bool b = false;
    CHECK(parse_bool("ON", &b) && b);
    CHECK(parse_bool("no", &b) && !b);
    CHECK(!parse_bool("maybe", &b));
    int i = 0;
    CHECK(parse_int("70%", &i) && i == 70);
    CHECK(parse_int("30 s", &i) && i == 30);
    CHECK(parse_int("-5", &i) && i == -5);
    CHECK(!parse_int("7x", &i));
    CHECK(!parse_int("", &i));

    std::string th = "name = Ocean Night\nbg = #0B1320\nbg2=#16233A\naccent = cyan\nradius = 10\npattern = none\nbogus = 1\ntext = notacolour\n";
    ThemeData d;
    int bad = parse_theme(&th[0], &d);
    CHECK(bad == 2);
    CHECK(!strcmp(d.name, "Ocean Night"));
    CHECK(d.set == ((1u << T_BG) | (1u << T_BG2) | (1u << T_ACCENT)));
    CHECK(d.rgb[T_BG] == 0x0B1320 && d.rgb[T_ACCENT] == 0x00FFFF);
    CHECK(d.radius == 10 && d.pattern == 2 && d.version == 1);
    std::string empty = "";
    CHECK(parse_theme(&empty[0], &d) == 0 && d.set == 0 && d.radius == 0xFF);
    CHECK(!strcmp(theme_slot_name(T_ON_ACCENT), "on_accent"));

    printf(g_fail ? "%d FAILED\n" : "userconf_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
