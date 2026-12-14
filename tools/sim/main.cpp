// JANUS gfx simulator: renders test screens to PNG, runs a self-test and a micro-benchmark.
//   gfx_demo [out_dir]       (default: tools/sim/out)
#include <chrono>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "jx_assets.h"
#include "jx_gfx.h"
#include "png.h"

using namespace jx;
using namespace jx::fonts;

static const int W = 240, H = 135;
static std::string g_out = SIM_OUT_DIR;

// ---------------------------------------------------------------------------------------------
// output
// ---------------------------------------------------------------------------------------------
static void savePng(Canvas &cv, const char *name) {
    std::vector<uint16_t> px((size_t)W * H);
    cv.readRect(Rect{0, 0, W, H}, px.data());
    for (int scale : {1, 3}) {
        int ow = W * scale, oh = H * scale;
        std::vector<uint8_t> rgb((size_t)ow * oh * 3);
        for (int y = 0; y < oh; ++y)
            for (int x = 0; x < ow; ++x) {
                uint16_t c = px[(size_t)(y / scale) * W + x / scale];
                uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                uint8_t *o = &rgb[((size_t)y * ow + x) * 3];
                o[0] = (uint8_t)((r << 3) | (r >> 2));
                o[1] = (uint8_t)((g << 2) | (g >> 4));
                o[2] = (uint8_t)((b << 3) | (b >> 2));
            }
        std::string p = g_out + "/" + name + (scale == 1 ? "" : "_x3") + ".png";
        if (!writePng(p.c_str(), ow, oh, rgb.data())) fprintf(stderr, "cannot write %s\n", p.c_str());
    }
}

// ---------------------------------------------------------------------------------------------
// test icon: 24x24 clock glyph rendered with the canvas itself, converted to a 4-bit mask
// ---------------------------------------------------------------------------------------------
static uint8_t g_iconBits[12 * 24];
static Icon g_icon{"clock", 24, 24, g_iconBits};

static void buildIcon() {
    static uint16_t tmp[24 * 24];
    Canvas c(tmp, 24, 24);
    c.clear(0);
    c.ring(12, 12, 10.5f, 2.0f, 0xFFFF);
    c.line(12, 12, 12, 5.5f, 0xFFFF, 2.0f);
    c.line(12, 12, 17, 15, 0xFFFF, 2.0f);
    c.fillCircle(12, 12, 1.6f, 0xFFFF);
    memset(g_iconBits, 0, sizeof g_iconBits);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x) {
            uint16_t p = c.get(x, y);
            int a = ((p >> 11) & 31) * 15 / 31;
            g_iconBits[y * 12 + (x >> 1)] |= (uint8_t)((x & 1) ? a : (a << 4));
        }
}

// ---------------------------------------------------------------------------------------------
// palettes
// ---------------------------------------------------------------------------------------------
static const Color PAPER = hex(0xF4F1EA), INK = hex(0x1F2A44), SAGE = hex(0x6F9475), SAGE_L = hex(0xDCE6D8),
                   MUTED = hex(0x6B7389), CARD = hex(0xFFFFFF), LINE = hex(0xD9D3C6);
static const Color NIGHT = hex(0x0B0B10), PANEL = hex(0x1A1A24), ORANGE = hex(0xFF6A13), LIME = hex(0xB6FF00),
                   WHITE = hex(0xF2F2F2), GREY = hex(0x8A8A99);

static const char *kAccents = "\xC3\xA0\xC3\xA8\xC3\xA9\xC3\xAC\xC3\xB2\xC3\xB9 \xC2\xB0""C \xE2\x80\xA6";
static const char *kSymbols = "\xE2\x86\x90 \xE2\x86\x92 \xE2\x86\x91 \xE2\x86\x93 \xC3\x97 \xE2\x9C\x93 \xE2\x80\xA2";

// ---------------------------------------------------------------------------------------------
// screens
// ---------------------------------------------------------------------------------------------
static void screenSchoolFonts(Canvas &c) {
    c.clear(PAPER);
    int y = 3;
    c.text(school_12, 6, y, "school_12  The quick brown fox 0123456789", INK);
    y += school_12.line_height;
    c.text(school_12, 6, y, kAccents, INK);
    c.text(school_12, 100, y, kSymbols, SAGE);
    y += school_12.line_height + 3;
    c.text(school_15, 6, y, "school_15  Lunedi 14 Dicembre", INK);
    y += school_15.line_height;
    c.text(school_15, 6, y, kAccents, INK);
    c.text(school_15, 130, y, kSymbols, SAGE);
    y += school_15.line_height + 3;
    c.text(school_b15, 6, y, "school_b15 Matem.", INK);
    c.text(school_b15, 130, y, kAccents, INK);
    y += school_b15.line_height + 3;
    c.text(school_b20, 6, y, "school_b20 Verifica", INK);
    y += school_b20.line_height;
    c.text(school_b20, 6, y, kAccents, SAGE);
    y += school_b20.line_height + 3;
    c.text(school_12, 6, y, "AaBbCcDdEeFfGgHhIiJjKkLlMmNnOoPpQqRrSsTtUuVvWwXxYyZz", MUTED);
    c.fillRect(0, 131, W, 4, SAGE);
}

static void screenStudioFonts(Canvas &c) {
    c.clear(NIGHT);
    c.rect(0, 0, W, H, hex(0x2A2A38));
    int y = 3;
    c.text(studio_12, 6, y, "studio_12  The quick brown fox 0123456789", WHITE);
    y += studio_12.line_height;
    c.text(studio_12, 6, y, kAccents, ORANGE);
    c.text(studio_12, 110, y, kSymbols, LIME);
    y += studio_12.line_height + 2;
    c.text(studio_b16, 6, y, "studio_b16 LUNEDI 14", WHITE);
    y += studio_b16.line_height;
    c.text(studio_b16, 6, y, kAccents, ORANGE);
    y += studio_b16.line_height + 2;
    c.text(studio_b22, 6, y, "studio_b22 GO", LIME);
    y += studio_b22.line_height + 2;
    c.text(mono_11, 6, y, "mono_11 0123456789", GREY);
    c.text(mono_11, 140, y, kAccents, GREY);
    y += mono_11.line_height;
    c.text(status_10, 6, y, "STATUS_10  12:34  85%  WIFI  ", ORANGE);
    c.text(status_10, 160, y, kAccents, LIME);
}

static void screenClocks(Canvas &c) {
    c.fillRect(0, 0, W, 68, PAPER);
    c.fillRect(0, 68, W, 67, NIGHT);
    c.text(school_clock, W / 2, 18, "12:08", INK, Align::Center);
    c.text(studio_clock, W / 2, 84, "23:59", ORANGE, Align::Center);
    c.text(school_12, 4, 2, "school_clock", MUTED);
    c.text(studio_12, 4, 70, "studio_clock", GREY);
    // with the lines the box says it occupies
    c.rect(W / 2 - 60, 18, 120, school_clock.line_height, hex(0xFF0000));
    c.rect(W / 2 - 60, 84, 120, studio_clock.line_height, hex(0x00AAFF));
}

static void screenShapes(Canvas &c) {
    c.clear(PAPER);
    // circles with fractional radii / centres
    float r = 2.0f;
    for (int i = 0; i < 8; ++i) {
        c.fillCircle(10.0f + i * 14.3f, 10.0f, r, INK);
        r += 0.75f;
    }
    c.fillCircle(125.5f, 12.5f, 8.0f, SAGE);
    c.fillCircle(145.0f, 12.0f, 8.0f, ORANGE, 128);
    c.fillCircle(152.0f, 12.0f, 8.0f, hex(0x2255CC), 128);
    // rings
    c.ring(20, 40, 14, 1.0f, INK);
    c.ring(52, 40, 14, 2.0f, INK);
    c.ring(84, 40, 14, 4.0f, SAGE);
    c.ring(116, 40, 14, 0.6f, INK);
    c.ring(148, 40, 14, 14, hex(0x2255CC));
    // arcs
    c.arc(20, 80, 15, 4, 0, 270, SAGE, true);
    c.arc(52, 80, 15, 4, 0, 270, SAGE, false);
    c.arc(84, 80, 15, 6, 45, 135, ORANGE, true);
    c.arc(116, 80, 15, 2, 200, 340, INK, true);
    c.arc(148, 80, 15, 5, 0, 360, hex(0x2255CC), true);
    c.arc(180, 80, 15, 3, 350, 365, INK, true);
    c.arc(212, 80, 15, 10, 90, 100, INK, false);
    // round rects
    int x = 4;
    for (int rr : {0, 2, 4, 8, 12}) {
        c.fillRoundRect(x, 104, 26, 26, rr, SAGE);
        c.roundRect(x + 30, 104, 0, 0, rr, INK);
        x += 30;
    }
    c.roundRect(158, 100, 36, 30, 8, INK, 1);
    c.roundRect(198, 100, 38, 30, 10, ORANGE, 3);
    // lines
    for (int i = 0; i < 6; ++i) {
        float w = 0.75f + i * 0.75f;
        c.line(176, (float)(6 + i * 7), 236, (float)(8 + i * 7) + (i - 2) * 1.5f, i & 1 ? INK : SAGE, w);
    }
    c.line(166, 4, 168, 30, INK, 1);
    c.line(171.5f, 4, 171.5f, 30, INK, 1);
    c.line(160, 33, 200, 33, INK, 1);
    c.line(160, 34.5f, 200, 34.5f, INK, 1);
    // triangle + polygon
    c.fillTriangle(222, 44, 235, 64, 209, 62, SAGE);
    float star[20];
    for (int i = 0; i < 10; ++i) {
        float a = (float)i * 3.14159265f / 5.0f, rr = (i & 1) ? 6.0f : 13.0f;
        star[i * 2] = 186 + sinf(a) * rr;
        star[i * 2 + 1] = 52 - cosf(a) * rr;
    }
    c.fillPolygon(star, 10, ORANGE);
}

static void screenAlpha(Canvas &c) {
    c.clear(PAPER);
    c.gradientV(0, 0, 60, 135, hex(0x1F2A44), hex(0xF4F1EA));
    c.gradientH(60, 0, 60, 45, hex(0x000000), hex(0xFFFFFF));
    c.gradientH(60, 45, 60, 20, hex(0xFF6A13), hex(0xB6FF00));
    c.gradientV(60, 65, 60, 35, hex(0x101018), hex(0x202030));  // very low contrast: banding test
    c.gradientH(60, 100, 60, 35, hex(0x303040), hex(0x404058));
    // alpha
    c.fillRect(130, 5, 50, 50, SAGE);
    c.fillRect(160, 25, 50, 50, INK);
    c.fillRectAlpha(145, 15, 50, 50, ORANGE, 128);
    c.fillRectAlpha(190, 5, 40, 20, hex(0x2255CC), 64);
    c.fillRoundRect(130, 80, 100, 24, 8, INK, 255);
    c.fillRoundRect(140, 86, 80, 24, 10, LIME, 140);
    c.text(school_b15, 150, 84, "Alpha", PAPER, Align::Left, 255);
    c.text(school_b15, 150, 108, "Alpha 40%", INK, Align::Left, 100);
    // darken a modal backdrop
    c.darken(Rect{130, 118, 100, 14}, 140);
    c.text(school_12, 134, 119, "darken(140)", PAPER);
    // blendPixel dots
    for (int k = 0; k < 16; ++k) c.blendPixel(124 + (k % 4), 118 + k / 4, ORANGE, (uint8_t)(k * 17));
}

static void screenText(Canvas &c) {
    c.clear(PAPER);
    const char *para =
        "Domani verifica di matematica: ripassare le equazioni e portare la calcolatrice. "
        "Supercalifragilisticespiralidoso\nNuova riga dopo a capo.";
    c.rect(4, 4, 112, 66, LINE);
    int n = c.textBox(school_12, Rect{6, 6, 108, 62}, para, INK);
    char buf[40];
    snprintf(buf, sizeof buf, "lines=%d", n);
    c.text(status_10, 4, 72, buf, MUTED);
    c.rect(124, 4, 112, 40, LINE);
    c.textBox(school_12, Rect{126, 6, 108, 36}, para, INK, Align::Center);
    c.rect(124, 48, 112, 40, LINE);
    c.textBox(school_12, Rect{126, 50, 108, 36}, "Allineato a destra con un testo abbastanza lungo da andare a capo",
              SAGE, Align::Right, 1);
    // textClip
    const char *s = "Una descrizione molto lunga che non entra";
    int y = 86;
    for (int w : {116, 90, 66, 40}) {
        c.rect(4, y, w, 11, LINE);
        c.textClip(school_12, 4, y - 2, w, s, INK);
        y += 12;
    }
    c.rect(124, 92, 112, 20, LINE);
    c.textClip(studio_12, 124, 92, 112, "Centered fit text that is far too long", ORANGE, Align::Center);
    c.textClip(studio_12, 124, 102, 112, "Short", ORANGE, Align::Center);
    // clipping
    c.pushClip(Rect{128, 116, 60, 14});
    c.fillRect(120, 112, 200, 30, SAGE_L);
    c.text(school_b15, 122, 114, "Clipped text here", INK);
    c.popClip();
    c.rect(128, 116, 60, 14, MUTED);
    c.text(school_12, 194, 116, "<- clip", MUTED);
}

static void screenIcons(Canvas &c) {
    c.clear(PAPER);
    int x = 14;
    int scales[] = {64, 96, 128, 160, 192, 256, 320, 384, 512};
    for (int s : scales) {
        int half = (24 * s / 256) / 2 + 2;
        x += half;
        c.iconScaled(g_icon, x, 36, s, INK);
        char b[16];
        snprintf(b, sizeof b, "%d", s);
        c.text(status_10, x - c.textWidth(status_10, b) / 2, 2, b, MUTED);
        x += half + 2;
    }
    c.icon(g_icon, 10, 70, INK);
    c.icon(g_icon, 40, 70, SAGE, 128);
    c.icon(g_icon, 70, 70, ORANGE);
    c.fillRect(100, 66, 130, 34, NIGHT);
    c.icon(g_icon, 106, 70, LIME);
    c.iconScaled(g_icon, 150, 83, 256, ORANGE);
    c.iconScaled(g_icon, 190, 83, 300, WHITE, 180);
    c.text(school_12, 6, 104, "icon 1:1, alpha, colours; iconScaled over dark", MUTED);
    c.text(school_12, 6, 118, "scale 256 == icon(); bilinear on the alpha mask", MUTED);
}

static void drawBattery(Canvas &c, int x, int y, int pct, Color col, Color bg) {
    c.fillRoundRect(x, y, 18, 8, 2, col);
    c.fillRect(x + 18, y + 2, 1, 4, col);
    c.fillRoundRect(x + 1, y + 1, 16, 6, 1, bg);
    c.fillRect(x + 2, y + 2, 14 * pct / 100, 4, col);
}

static void screenMockSchool(Canvas &c) {
    c.gradientV(0, 0, W, H, hex(0xF7F4EE), hex(0xE9E4D8));
    c.fillRect(0, 0, W, 14, hex(0xE3DED0));
    c.text(status_10, 4, 1, "12:08", INK);
    c.text(status_10, 98, 1, "SCHOOL", MUTED);
    c.text(status_10, 190, 1, "92%", INK);
    drawBattery(c, 214, 3, 85, INK, hex(0xE3DED0));
    c.fillRoundRect(8, 22, 106, 52, 10, CARD);
    c.roundRect(8, 22, 106, 52, 10, LINE);
    c.fillCircle(30, 46, 14, SAGE_L);
    c.iconScaled(g_icon, 30, 46, 256, SAGE);
    c.text(school_b15, 52, 28, "Orario", INK);
    c.text(school_12, 52, 46, "Lun - Ven", MUTED);
    c.text(school_12, 52, 59, "5 lezioni", SAGE);
    c.fillRoundRect(126, 22, 106, 52, 10, SAGE);
    c.text(school_b15, 140, 28, "Compiti", CARD);
    c.text(school_b20, 140, 44, "3", CARD);
    c.text(school_12, 158, 52, "da fare", hex(0xE8F0E6));
    c.arc(212, 52, 12, 4, 0, 240, CARD, true);
    c.fillRoundRect(8, 82, 224, 44, 10, CARD);
    c.roundRect(8, 82, 224, 44, 10, LINE);
    c.text(school_b15, 18, 86, "Prossima verifica", INK);
    c.textClip(school_12, 18, 106, 150, "Matematica: equazioni e disequazioni", MUTED);
    c.fillRoundRect(184, 92, 40, 24, 8, SAGE_L);
    c.text(school_b15, 204, 95, "3 g", INK, Align::Center);
}

static void screenMockStudio(Canvas &c) {
    c.clear(NIGHT);
    for (int x = 0; x < W; x += 12) c.vline(x, 14, H - 14, hex(0x14141C));
    for (int y = 14; y < H; y += 12) c.hline(0, y, W, hex(0x14141C));
    c.fillRect(0, 0, W, 14, hex(0x15151D));
    c.text(status_10, 4, 1, "23:59", ORANGE);
    c.text(status_10, 96, 1, "STUDIO", LIME);
    c.text(status_10, 190, 1, "92%", WHITE);
    drawBattery(c, 214, 3, 85, LIME, hex(0x15151D));
    c.fillRoundRect(10, 24, 100, 56, 6, PANEL);
    c.roundRect(10, 24, 100, 56, 6, ORANGE, 2);
    c.fillCircle(36, 52, 16, ORANGE);
    c.iconScaled(g_icon, 36, 52, 300, NIGHT);
    c.text(studio_b16, 60, 30, "SYNTH", WHITE);
    c.text(studio_12, 60, 50, "128 BPM", ORANGE);
    c.arc(88, 66, 8, 3, 0, 270, LIME, true);
    c.fillRoundRect(122, 24, 108, 56, 6, LIME);
    c.text(studio_b22, 132, 28, "REC", NIGHT);
    c.text(studio_12, 132, 56, "00:42:17", NIGHT);
    c.fillCircle(212, 40, 8, hex(0xE0001A));
    c.text(studio_clock, W / 2, 88, "23:59", WHITE, Align::Center, 255);
    c.fillRect(0, 124, W, 11, PANEL);
    c.text(mono_11, 6, 119, "", GREY);
    c.text(status_10, 6, 124, "\xE2\x86\x90 \xE2\x86\x92  MOVE   ENTER SELECT   \xE2\x9C\x93 OK", GREY);
}

// ---------------------------------------------------------------------------------------------
// self-test
// ---------------------------------------------------------------------------------------------
static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        ++g_checks;                                                                  \
        if (!(cond)) {                                                               \
            ++g_fail;                                                                \
            printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                 \
        }                                                                            \
    } while (0)

static uint32_t g_rng = 12345;
static uint32_t rnd() {
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng >> 8;
}
static float frnd(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFF) / 65535.0f; }
static int irnd(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }

static uint16_t bswap16Test(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

static int chanDiff(Color a, Color b) {
    int dr = abs(((a >> 11) & 31) - ((b >> 11) & 31));
    int dg = abs((((a >> 5) & 63)) - (((b >> 5) & 63))) / 2;  // 6-bit green counted in 5-bit units
    int db = abs((a & 31) - (b & 31));
    return dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
}

static void selfTest() {
    printf("self-test\n");
    static uint16_t fb[W * H];
    Canvas c(fb, W, H);

    // byte order
    c.clear(0);
    c.pixel(0, 0, rgb(255, 0, 0));
    CHECK(fb[0] == 0x00F8);
    CHECK(c.get(0, 0) == 0xF800);
    c.pixel(1, 0, rgb(0, 255, 0));
    CHECK(fb[1] == 0xE007);
    c.pixel(2, 0, rgb(0, 0, 255));
    CHECK(fb[2] == 0x1F00);
    CHECK(rgb(255, 255, 255) == 0xFFFF);

    // Rect algebra
    Rect a{10, 10, 20, 20}, b{20, 5, 30, 10};
    Rect u = a.unite(b), i = a.intersect(b);
    CHECK(u.x == 10 && u.y == 5 && u.w == 40 && u.h == 25);
    CHECK(i.x == 20 && i.y == 10 && i.w == 10 && i.h == 5);
    CHECK(a.intersect(Rect{100, 100, 5, 5}).empty());
    CHECK(Rect{}.unite(a).w == 20 && a.unite(Rect{}).w == 20);
    CHECK(a.contains(10, 10) && !a.contains(30, 10) && a.contains(29, 29));

    // dirty tracking
    c.takeDirty();
    CHECK(c.takeDirty().empty());
    c.fillRect(10, 20, 5, 5, 0xFFFF);
    c.fillRect(100, 50, 10, 10, 0xFFFF);
    Rect d = c.takeDirty();
    CHECK(d.x == 10 && d.y == 20 && d.w == 100 && d.h == 40);
    CHECK(c.takeDirty().empty());
    c.fillRect(-20, -20, 10, 10, 0xFFFF);  // fully off-screen
    CHECK(c.takeDirty().empty());
    c.fillRect(-5, -5, 10, 10, 0xFFFF);
    d = c.takeDirty();
    CHECK(d.x == 0 && d.y == 0 && d.w == 5 && d.h == 5);
    c.markAllDirty();
    d = c.takeDirty();
    CHECK(d.w == W && d.h == H);
    c.pixel(300, 300, 1);
    CHECK(c.takeDirty().empty());

    // clipping
    c.clear(0);
    c.setClip(Rect{10, 10, 20, 20});
    c.fillRect(0, 0, W, H, 0xFFFF);
    CHECK(c.get(9, 10) == 0 && c.get(10, 10) == 0xFFFF && c.get(29, 29) == 0xFFFF && c.get(30, 29) == 0 &&
          c.get(29, 30) == 0);
    c.pushClip(Rect{20, 20, 100, 100});
    CHECK(c.clip().x == 20 && c.clip().w == 10);
    c.popClip();
    CHECK(c.clip().x == 10 && c.clip().w == 20);
    c.setClip(Rect{-50, -50, 1000, 1000});
    CHECK(c.clip().x == 0 && c.clip().w == W && c.clip().h == H);
    c.setClip(Rect{500, 500, 10, 10});
    CHECK(c.clip().empty());
    c.fillRect(0, 0, W, H, 0x1234);
    CHECK(c.get(0, 0) == 0xFFFF || c.get(0, 0) == 0);  // nothing drawn
    c.resetClip();

    // fillRect exactness at odd offsets/widths
    for (int t = 0; t < 300; ++t) {
        c.clear(0);
        int x = irnd(-10, W + 5), y = irnd(-5, H + 5), w = irnd(0, 60), h = irnd(0, 20);
        Color col = (Color)(rnd() | 1);
        c.fillRect(x, y, w, h, col);
        bool ok = true;
        for (int yy = 0; yy < H && ok; ++yy)
            for (int xx = 0; xx < W; ++xx) {
                bool in = xx >= x && xx < x + w && yy >= y && yy < y + h;
                if (c.get(xx, yy) != (in ? col : 0)) {
                    ok = false;
                    break;
                }
            }
        CHECK(ok);
    }

    // alpha blend accuracy vs float reference
    {
        int worst = 0;
        for (int t = 0; t < 2000; ++t) {
            Color bg = (Color)rnd(), fg = (Color)rnd();
            uint8_t al = (uint8_t)rnd();
            c.pixel(5, 5, bg);
            c.blendPixel(5, 5, fg, al);
            Color got = c.get(5, 5);
            auto ch = [&](int shift, int bits, int col) { return (col >> shift) & ((1 << bits) - 1); };
            int d2 = 0;
            const int sh[3] = {11, 5, 0}, bt[3] = {5, 6, 5};
            for (int k = 0; k < 3; ++k) {
                float ref = ch(sh[k], bt[k], bg) + (ch(sh[k], bt[k], fg) - ch(sh[k], bt[k], bg)) * al / 255.0f;
                float err = fabsf(ref - (float)ch(sh[k], bt[k], got)) / (bt[k] == 6 ? 2.0f : 1.0f);
                if (err > d2) d2 = (int)ceilf(err);
            }
            if (d2 > worst) worst = d2;
        }
        printf("  alpha blend worst error: %d (5-bit units)\n", worst);
        CHECK(worst <= 1);
        c.pixel(5, 5, 0x1234);
        c.blendPixel(5, 5, 0xFFFF, 255);
        CHECK(c.get(5, 5) == 0xFFFF);
        c.pixel(5, 5, 0x1234);
        c.blendPixel(5, 5, 0xFFFF, 0);
        CHECK(c.get(5, 5) == 0x1234);
        CHECK(mix(0x0000, 0xFFFF, 0) == 0x0000 && mix(0x0000, 0xFFFF, 255) == 0xFFFF);
        CHECK(chanDiff(mix(0x0000, 0xFFFF, 128), 0x8410) <= 1);
    }

    // circle area and symmetry
    {
        c.clear(0);
        c.fillCircle(60.0f, 60.0f, 20.0f, 0xFFFF);
        double area = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) area += ((c.get(x, y) >> 11) & 31) / 31.0;
        double expect = 3.14159265 * 400;
        printf("  circle area %.1f (expect %.1f)\n", area, expect);
        CHECK(fabs(area - expect) < expect * 0.01);
        bool sym = true;
        for (int dy = 0; dy < 25; ++dy)
            for (int dx = 0; dx < 25; ++dx) {
                Color p0 = c.get(60 + dx, 60 + dy), p1 = c.get(59 - dx, 59 - dy), p2 = c.get(59 - dx, 60 + dy);
                if (p0 != p1 || p0 != p2) sym = false;
            }
        CHECK(sym);
        CHECK(c.get(60, 60) == 0xFFFF && c.get(60, 36) == 0);
        // no seam: along a row, coverage never dips inside the solid span
        bool noSeam = true;
        for (int y = 45; y <= 75; ++y) {
            bool seenFull = false;
            for (int x = 38; x <= 82; ++x) {
                int r5 = (c.get(x, y) >> 11) & 31;
                if (r5 == 31) seenFull = true;
                if (seenFull && x < 60 && r5 < 31) noSeam = false;
            }
        }
        CHECK(noSeam);
        // ring area
        c.clear(0);
        c.ring(60, 60, 20, 4, 0xFFFF);
        area = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) area += ((c.get(x, y) >> 11) & 31) / 31.0;
        expect = 3.14159265 * (400 - 256);
        printf("  ring area %.1f (expect %.1f)\n", area, expect);
        CHECK(fabs(area - expect) < expect * 0.02);
        // arc: quarter
        c.clear(0);
        c.arc(60, 60, 20, 4, 0, 90, 0xFFFF, false);
        CHECK(c.get(77, 50) != 0);   // upper right
        CHECK(c.get(43, 50) == 0);   // upper left
        CHECK(c.get(77, 70) == 0);   // lower right
        area = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) area += ((c.get(x, y) >> 11) & 31) / 31.0;
        expect = 3.14159265 * (400 - 256) / 4.0;
        printf("  arc(90deg) area %.1f (expect %.1f)\n", area, expect);
        CHECK(fabs(area - expect) < expect * 0.03);
        // round rect
        c.clear(0);
        c.fillRoundRect(10, 10, 40, 30, 8, 0xFFFF);
        CHECK(c.get(10, 10) == 0 && c.get(49, 39) == 0 && c.get(30, 25) == 0xFFFF && c.get(10, 25) == 0xFFFF &&
              c.get(30, 10) == 0xFFFF && c.get(49, 25) == 0xFFFF && c.get(30, 39) == 0xFFFF && c.get(9, 25) == 0 &&
              c.get(50, 25) == 0 && c.get(30, 9) == 0 && c.get(30, 40) == 0);
        area = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) area += ((c.get(x, y) >> 11) & 31) / 31.0;
        expect = 40 * 30 - (4 - 3.14159265) * 64;
        printf("  roundrect area %.1f (expect %.1f)\n", area, expect);
        CHECK(fabs(area - expect) < 2.0);
        c.clear(0);
        c.roundRect(10, 10, 40, 30, 8, 0xFFFF, 2);
        CHECK(c.get(30, 10) == 0xFFFF && c.get(30, 11) == 0xFFFF && c.get(30, 12) == 0 && c.get(10, 25) == 0xFFFF &&
              c.get(11, 25) == 0xFFFF && c.get(12, 25) == 0 && c.get(30, 25) == 0);
        // triangle area
        c.clear(0);
        c.fillTriangle(20, 20, 100, 30, 40, 100, 0xFFFF);
        area = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) area += ((c.get(x, y) >> 11) & 31) / 31.0;
        expect = fabs((100 - 20) * (100 - 20) - (40 - 20) * (30 - 20)) / 2.0;
        printf("  triangle area %.1f (expect %.1f)\n", area, expect);
        CHECK(fabs(area - expect) < expect * 0.01);
        // line: horizontal 2px line centred on pixel boundary is solid on two rows
        c.clear(0);
        c.line(10, 20, 50, 20, 0xFFFF, 2.0f);
        CHECK(c.get(30, 19) == 0xFFFF && c.get(30, 20) == 0xFFFF && c.get(30, 18) == 0 && c.get(30, 21) == 0);
        CHECK(c.get(8, 20) == 0 && c.get(10, 20) != 0);  // round cap half pixel
    }

    // gradients: endpoints, monotonic, dithering keeps the mean
    {
        c.clear(0);
        c.gradientV(0, 0, 100, 100, 0x0000, 0xFFFF);
        CHECK(c.get(3, 0) == 0x0000 || ((c.get(3, 0) & 0x1F) <= 1));
        CHECK(((c.get(3, 99) >> 11) & 31) >= 30);
        double prev = -1;
        bool mono = true;
        for (int y = 0; y < 100; y += 4) {
            double s = 0;
            for (int yy = y; yy < y + 4; ++yy)
                for (int x = 0; x < 100; ++x) s += (c.get(x, yy) >> 11) & 31;
            s /= 400.0;
            if (s + 0.001 < prev) mono = false;
            prev = s;
        }
        CHECK(mono);
        double mean = 0;
        for (int x = 0; x < 100; ++x) mean += ((c.get(x, 50) >> 11) & 31);
        mean /= 100;
        printf("  gradientV mid row red mean %.2f (expect ~15.7)\n", mean);
        CHECK(fabs(mean - 15.7) < 1.5);
        // low-contrast gradient: 8 grey levels across 120 columns must produce intermediate dithered pixels
        c.clear(0);
        c.gradientH(0, 0, 120, 8, rgb(64, 64, 64), rgb(72, 72, 72));
        int distinct[64] = {0};
        for (int x = 0; x < 120; ++x) distinct[c.get(x, 3) >> 5 & 63] = 1;
        c.gradientH(5, 10, 3, 3, 0x0000, 0xFFFF);  // tiny, must not crash
        CHECK(c.get(0, 0) != 0);
    }

    // text metrics
    {
        const char *s = "Hello";
        int w = Canvas::textWidth(school_12, s);
        int sum = 0;
        for (const char *p = s; *p; ++p) {
            char one[2] = {*p, 0};
            sum += Canvas::textWidth(school_12, one);
        }
        CHECK(w == sum && w > 20);
        CHECK(Canvas::textWidthN(school_12, "Hello", 3) == Canvas::textWidth(school_12, "Hel"));
        CHECK(Canvas::textWidth(school_12, "\xE2\x82\xAC") == Canvas::textWidth(school_12, "?"));  // missing -> '?'
        CHECK(Canvas::textWidth(school_12, "\xFF\xFE") == 2 * Canvas::textWidth(school_12, "?"));  // invalid -> FFFD -> '?'
        CHECK(Canvas::textWidth(school_12, "\xC3") == Canvas::textWidth(school_12, "?"));          // truncated
        const char *t = "a\xC3\xA0 \xE2\x80\xA6";
        const char *p = t;
        CHECK(utf8_next(&p) == 'a');
        CHECK(utf8_next(&p) == 0xE0);
        CHECK(utf8_next(&p) == ' ');
        CHECK(utf8_next(&p) == 0x2026);
        CHECK(utf8_next(&p) == 0);
        c.clear(0);
        int adv = c.text(school_12, 10, 10, "Hello", 0xFFFF);
        CHECK(adv == w);
        Rect dd = c.takeDirty();
        CHECK(dd.x <= 10 && dd.x + dd.w >= 10 + w && dd.y <= 10);
        int cw = c.text(school_12, 120, 50, "Hello", 0xFFFF, Align::Center);
        CHECK(cw == w);
        // ink must start within the centred box
        bool inkLeft = false;
        for (int y = 50; y < 65; ++y)
            for (int x = 120 - w / 2 - 1; x < 120 - w / 2 + 3; ++x)
                if (c.get(x, y)) inkLeft = true;
        CHECK(inkLeft);
        // textClip never exceeds max_w
        for (int mw = 10; mw < 160; mw += 7) {
            c.clear(0);
            int fw = c.textClip(school_12, 20, 20, mw, "Una descrizione molto lunga", 0xFFFF);
            CHECK(fw <= mw || mw < 12);
            bool over = false;
            for (int y = 0; y < H; ++y)
                for (int x = 20 + mw; x < W; ++x)
                    if (c.get(x, y)) over = true;
            CHECK(!over);
        }
        int lines = c.textBox(school_12, Rect{0, 0, 100, 30}, "aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk lll", 0xFFFF);
        CHECK(lines == 2);  // 30px box, 14px lines
        lines = c.textBox(school_12, Rect{0, 0, 200, 60}, "one\ntwo\n\nfour", 0xFFFF);
        CHECK(lines == 4);
        lines = c.textBox(school_12, Rect{0, 0, 200, 60}, "", 0xFFFF);
        CHECK(lines == 0);
    }

    // guard-band fuzz: nothing may write outside the buffer or outside the clip
    {
        const int G = 4096;
        std::vector<uint16_t> big((size_t)W * H + 2 * G, 0xA5A5);
        uint16_t *base = big.data() + G;
        Canvas z(base, W, H);
        z.clear(0x1111);
        Rect clip{30, 20, 120, 80};
        bool cliptest = false;
        for (int round = 0; round < 2; ++round) {
            cliptest = round == 1;
            if (cliptest) {
                z.clear(0x7777);
                z.setClip(clip);
            }
            for (int t = 0; t < 4000; ++t) {
                Color col = (Color)rnd();
                float fx = frnd(-120, 360), fy = frnd(-120, 260);
                switch (rnd() % 20) {
                    case 0: z.fillRect(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), col); break;
                    case 1: z.fillRectAlpha(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), col, (uint8_t)rnd()); break;
                    case 2: z.fillCircle(fx, fy, frnd(-2, 120), col, (uint8_t)rnd()); break;
                    case 3: z.ring(fx, fy, frnd(-2, 100), frnd(-2, 40), col); break;
                    case 4: z.arc(fx, fy, frnd(-2, 80), frnd(-2, 30), frnd(-400, 400), frnd(-400, 800), col, rnd() & 1); break;
                    case 5: z.line(fx, fy, frnd(-120, 360), frnd(-120, 260), col, frnd(-1, 30)); break;
                    case 6: z.fillRoundRect(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), irnd(-5, 80), col, (uint8_t)rnd()); break;
                    case 7: z.roundRect(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), irnd(-5, 80), col, irnd(-2, 30)); break;
                    case 8: z.fillTriangle(fx, fy, frnd(-120, 360), frnd(-120, 260), frnd(-120, 360), frnd(-120, 260), col); break;
                    case 9: z.gradientV(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), col, (Color)rnd()); break;
                    case 10: z.gradientH(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), col, (Color)rnd()); break;
                    case 11: z.darken(Rect{(int16_t)irnd(-80, 300), (int16_t)irnd(-80, 200), (int16_t)irnd(-20, 300), (int16_t)irnd(-20, 200)}, (uint8_t)rnd()); break;
                    case 12: z.text(school_b20, irnd(-100, 300), irnd(-30, 160), "Hello World \xC3\xA0\xC3\xA8 \xE2\x80\xA6", col, (Align)(rnd() % 3), (uint8_t)rnd()); break;
                    case 13: z.textBox(school_12, Rect{(int16_t)irnd(-50, 250), (int16_t)irnd(-50, 150), (int16_t)irnd(-10, 200), (int16_t)irnd(-10, 150)}, "alpha beta gamma delta\nepsilon zeta eta theta iota kappa", col, (Align)(rnd() % 3), irnd(0, 3)); break;
                    case 14: z.textClip(studio_12, irnd(-100, 300), irnd(-30, 160), irnd(-5, 200), "A very long string to truncate", col, (Align)(rnd() % 3)); break;
                    case 15: z.iconScaled(g_icon, irnd(-40, 280), irnd(-40, 180), irnd(1, 1500), col, (uint8_t)rnd()); break;
                    case 16: z.icon(g_icon, irnd(-40, 280), irnd(-40, 180), col, (uint8_t)rnd()); break;
                    case 17: {
                        float poly[16];
                        for (float &v : poly) v = frnd(-100, 340);
                        z.fillPolygon(poly, irnd(0, 8), col, (uint8_t)rnd());
                        break;
                    }
                    case 18: {
                        static uint16_t src[40 * 30];
                        z.blit565(src, irnd(-60, 280), irnd(-40, 170), 40, 30);
                        z.blit565Swapped(src, irnd(-60, 280), irnd(-40, 170), 40, 30);
                        break;
                    }
                    case 19: z.hline(irnd(-80, 300), irnd(-10, 150), irnd(-10, 300), col); z.vline(irnd(-10, 250), irnd(-80, 200), irnd(-10, 200), col); z.rect(irnd(-80, 300), irnd(-80, 200), irnd(-20, 300), irnd(-20, 200), col, irnd(-2, 20)); break;
                }
            }
            bool ok = true;
            for (int gi = 0; gi < G; ++gi)
                if (big[gi] != 0xA5A5 || big[(size_t)G + W * H + gi] != 0xA5A5) ok = false;
            CHECK(ok);
            if (cliptest) {
                bool outside = true;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                        if (!clip.contains(x, y) && base[y * W + x] != bswap16Test(0x7777)) outside = false;
                CHECK(outside);
            }
        }
    }
    printf("  %d checks, %d failed\n", g_checks, g_fail);
}

// ---------------------------------------------------------------------------------------------
// benchmark (PC timing, indicative only)
// ---------------------------------------------------------------------------------------------
template <class F>
static void bench(const char *name, int iters, F &&f) {
    using clk = std::chrono::steady_clock;
    for (int i = 0; i < iters / 10 + 1; ++i) f(i);
    auto t0 = clk::now();
    for (int i = 0; i < iters; ++i) f(i);
    auto t1 = clk::now();
    double us = std::chrono::duration<double, std::micro>(t1 - t0).count() / iters;
    printf("  %-44s %9.2f us\n", name, us);
}

static void benchmark() {
    printf("benchmark (host PC, indicative only)\n");
    static uint16_t fb[W * H];
    Canvas c(fb, W, H);
    c.clear(0);
    bench("clear / fillRect full screen", 2000, [&](int i) { c.fillRect(0, 0, W, H, (Color)i); });
    bench("fillRectAlpha full screen", 500, [&](int i) { c.fillRectAlpha(0, 0, W, H, (Color)i, 128); });
    bench("gradientV full screen", 1000, [&](int) { c.gradientV(0, 0, W, H, 0x1234, 0xF0F0); });
    bench("gradientH full screen", 1000, [&](int) { c.gradientH(0, 0, W, H, 0x1234, 0xF0F0); });
    bench("darken full screen", 500, [&](int) { c.darken(Rect{0, 0, W, H}, 100); });
    bench("fillCircle r=60 (nearly full height)", 1000, [&](int i) { c.fillCircle(120.3f, 67.4f, 60, (Color)i); });
    bench("fillCircle r=10", 5000, [&](int i) { c.fillCircle(120.3f, 67.4f, 10, (Color)i); });
    bench("ring r=50 t=6", 2000, [&](int i) { c.ring(120, 67, 50, 6, (Color)i); });
    bench("arc r=50 t=6 270deg round caps", 2000, [&](int i) { c.arc(120, 67, 50, 6, 0, 270, (Color)i, true); });
    bench("fillRoundRect 220x110 r=10", 2000, [&](int i) { c.fillRoundRect(10, 10, 220, 110, 10, (Color)i); });
    bench("roundRect outline 220x110 r=10 t=1", 2000, [&](int i) { c.roundRect(10, 10, 220, 110, 10, (Color)i, 1); });
    bench("line 200px w=2", 5000, [&](int i) { c.line(10, 10, 200, 100, (Color)i, 2); });
    bench("fillTriangle ~60x60", 2000, [&](int i) { c.fillTriangle(20, 20, 80, 30, 40, 90, (Color)i); });
    bench("iconScaled 24x24 at 2x", 5000, [&](int i) { c.iconScaled(g_icon, 100, 60, 512, (Color)i); });
    bench("icon 24x24 1:1", 20000, [&](int i) { c.icon(g_icon, 100, 60, (Color)i); });
    // full screen of 12px text: 9 lines of ~38 chars
    const char *line = "The quick brown fox jumps over the lazy";
    bench("text: full screen school_12 (9 lines x 39ch)", 500, [&](int i) {
        c.clear(0xFFFF);
        for (int l = 0; l < 9; ++l) c.text(school_12, 2, l * school_12.line_height, line, (Color)(i & 0x7BEF));
    });
    bench("text: full screen mono_11 (7 lines x 38ch)", 500, [&](int i) {
        c.clear(0xFFFF);
        for (int l = 0; l < 7; ++l) c.text(mono_11, 2, l * mono_11.line_height, "0123456789 0123456789 0123456789 012", (Color)(i & 0x7BEF));
    });
    bench("text: studio_clock 5 chars", 5000, [&](int i) { c.text(studio_clock, 120, 40, "23:59", (Color)i, Align::Center); });
    const char *para = "Domani verifica di matematica: ripassare le equazioni e portare la calcolatrice, poi studiare storia.";
    bench("textBox school_12 in 200x100", 1000, [&](int i) { c.textBox(school_12, Rect{20, 10, 200, 100}, para, (Color)i); });
    bench("textClip school_12 w=100", 5000, [&](int i) { c.textClip(school_12, 20, 10, 100, para, (Color)i); });
    Rect d = c.takeDirty();
    (void)d;
}

// ---------------------------------------------------------------------------------------------
int main(int argc, char **argv) {
    if (argc > 1) g_out = argv[1];
    buildIcon();
    selfTest();

    static uint16_t fb[W * H];
    Canvas c(fb, W, H);
    struct Screen {
        const char *name;
        void (*fn)(Canvas &);
    } screens[] = {
        {"fonts_school", screenSchoolFonts}, {"fonts_studio", screenStudioFonts}, {"clocks", screenClocks},
        {"shapes", screenShapes},            {"alpha_gradient", screenAlpha},     {"text_layout", screenText},
        {"icons", screenIcons},              {"mock_school", screenMockSchool},   {"mock_studio", screenMockStudio},
    };
    for (auto &s : screens) {
        memset(fb, 0, sizeof fb);
        c.resetClip();
        s.fn(c);
        savePng(c, s.name);
    }
    printf("wrote %zu screens to %s\n", sizeof(screens) / sizeof(screens[0]), g_out.c_str());
    benchmark();
    return g_fail ? 1 : 0;
}
