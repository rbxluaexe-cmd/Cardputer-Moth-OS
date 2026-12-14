// The native micro:bit runtime (game.json "microbit": true). A micro:bit program is converted to Luau on the PC
// (pc/src/convert/python.ts + microbit.ts); everything it calls lives here in C, because Luau functions cost about
// three times their bytecode in script memory and a Luau runtime did not fit next to the program (measured: 6.9 KB
// of runtime bytecode took 20 KB). The Luau side (microbit.luau) is only the game loop that resumes the program.
//
// What the program can use: display, Image, button_a, button_b, accelerometer, compass, music, random, sleep,
// running_time, temperature, panic, reset, the Python built-ins (str int float bool abs round min max sum len range
// __print) and the helpers the converter emits (__list __get __set __add __mul __div __floordiv __mod __in __truthy
// __iter_of __enumerate __loop __sleep_s __time_s __ticks_diff __str). Each name costs script memory, so the program's
// first line asks for the ones it uses: mb.open("display.show Image __get ..."). `mb` also holds what microbit.luau needs:
// tick, wake, due, draw.
// Python lists are tables with the items at 0 .. n-1 and the field n, with a metatable of list methods.
// Images are tables {w, h, s} (s = digits 0-9 row after row) with a metatable of image methods.
// display.show / scroll and music.play run in the background (advanced by mb.tick); with wait=True the program
// yields -1 (display) or -2 (music) and the game loop resumes it when that has finished.
// The font and the images are Moth OS's own 5 x 5 drawings (not copied from MicroPython).
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_port.h"
#include "game_rt.h"
#include "jx_core.h"
#include "jx_gfx.h"
#include "lua.h"
#include "lualib.h"

namespace studio::game {
namespace {

struct Glyph {
    char c;
    uint8_t w;          // columns
    uint8_t rows[5];    // bit (w - 1 - x) = column x lit
};
const Glyph kFont[] = {
    {'A', 4, {0x06, 0x09, 0x0F, 0x09, 0x09}},
    {'B', 4, {0x0E, 0x09, 0x0E, 0x09, 0x0E}},
    {'C', 4, {0x07, 0x08, 0x08, 0x08, 0x07}},
    {'D', 4, {0x0E, 0x09, 0x09, 0x09, 0x0E}},
    {'E', 4, {0x0F, 0x08, 0x0E, 0x08, 0x0F}},
    {'F', 4, {0x0F, 0x08, 0x0E, 0x08, 0x08}},
    {'G', 4, {0x07, 0x08, 0x0B, 0x09, 0x07}},
    {'H', 4, {0x09, 0x09, 0x0F, 0x09, 0x09}},
    {'I', 4, {0x0E, 0x04, 0x04, 0x04, 0x0E}},
    {'J', 4, {0x03, 0x01, 0x01, 0x09, 0x06}},
    {'K', 4, {0x09, 0x0A, 0x0C, 0x0A, 0x09}},
    {'L', 4, {0x08, 0x08, 0x08, 0x08, 0x0F}},
    {'M', 5, {0x11, 0x1B, 0x15, 0x11, 0x11}},
    {'N', 5, {0x11, 0x19, 0x15, 0x13, 0x11}},
    {'O', 4, {0x06, 0x09, 0x09, 0x09, 0x06}},
    {'P', 4, {0x0E, 0x09, 0x0E, 0x08, 0x08}},
    {'Q', 4, {0x06, 0x09, 0x09, 0x0B, 0x07}},
    {'R', 4, {0x0E, 0x09, 0x0E, 0x0A, 0x09}},
    {'S', 4, {0x07, 0x08, 0x06, 0x01, 0x0E}},
    {'T', 5, {0x1F, 0x04, 0x04, 0x04, 0x04}},
    {'U', 4, {0x09, 0x09, 0x09, 0x09, 0x06}},
    {'V', 5, {0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', 5, {0x11, 0x11, 0x15, 0x1B, 0x11}},
    {'X', 4, {0x09, 0x09, 0x06, 0x09, 0x09}},
    {'Y', 5, {0x11, 0x0A, 0x04, 0x04, 0x04}},
    {'Z', 4, {0x0F, 0x02, 0x04, 0x08, 0x0F}},
    {'0', 4, {0x06, 0x09, 0x09, 0x09, 0x06}},
    {'1', 4, {0x04, 0x0C, 0x04, 0x04, 0x0E}},
    {'2', 4, {0x0E, 0x01, 0x06, 0x08, 0x0F}},
    {'3', 4, {0x0E, 0x01, 0x06, 0x01, 0x0E}},
    {'4', 4, {0x03, 0x05, 0x09, 0x0F, 0x01}},
    {'5', 4, {0x0F, 0x08, 0x0E, 0x01, 0x0E}},
    {'6', 4, {0x06, 0x08, 0x0E, 0x09, 0x06}},
    {'7', 4, {0x0F, 0x01, 0x02, 0x04, 0x04}},
    {'8', 4, {0x06, 0x09, 0x06, 0x09, 0x06}},
    {'9', 4, {0x06, 0x09, 0x07, 0x01, 0x06}},
    {' ', 3, {0x00, 0x00, 0x00, 0x00, 0x00}},
    {'!', 1, {0x01, 0x01, 0x01, 0x00, 0x01}},
    {'?', 4, {0x0E, 0x01, 0x06, 0x00, 0x04}},
    {'.', 1, {0x00, 0x00, 0x00, 0x00, 0x01}},
    {',', 2, {0x00, 0x00, 0x00, 0x01, 0x02}},
    {':', 1, {0x00, 0x01, 0x00, 0x01, 0x00}},
    {'-', 3, {0x00, 0x00, 0x07, 0x00, 0x00}},
    {'+', 3, {0x00, 0x02, 0x07, 0x02, 0x00}},
    {'=', 3, {0x00, 0x07, 0x00, 0x07, 0x00}},
    {'\'', 1, {0x01, 0x01, 0x00, 0x00, 0x00}},
    {'(', 2, {0x01, 0x02, 0x02, 0x02, 0x01}},
    {')', 2, {0x02, 0x01, 0x01, 0x01, 0x02}},
    {'/', 5, {0x01, 0x02, 0x04, 0x08, 0x10}},
    {'*', 3, {0x00, 0x05, 0x02, 0x05, 0x00}},
    {'<', 3, {0x01, 0x02, 0x04, 0x02, 0x01}},
    {'>', 3, {0x04, 0x02, 0x01, 0x02, 0x04}},
    {'%', 5, {0x11, 0x02, 0x04, 0x08, 0x11}},
    {'#', 5, {0x0A, 0x1F, 0x0A, 0x1F, 0x0A}},
};
struct Named {
    const char *name, *rows;
};
const Named kImages[] = {
    {"HEART", "09090:99999:99999:09990:00900"},
    {"HEART_SMALL", "00000:09090:09990:00900:00000"},
    {"HAPPY", "00000:09090:00000:90009:09990"},
    {"SMILE", "00000:00000:00000:90009:09990"},
    {"SAD", "00000:09090:00000:09990:90009"},
    {"CONFUSED", "00000:09090:00000:09090:90909"},
    {"ANGRY", "90009:09090:00000:99999:90909"},
    {"ASLEEP", "00000:99099:00000:09990:00000"},
    {"SURPRISED", "09090:00000:00900:09090:00900"},
    {"SILLY", "90009:00000:99999:00909:00999"},
    {"MEH", "09090:00000:00090:00900:09000"},
    {"YES", "00000:00009:00090:90900:09000"},
    {"NO", "90009:09090:00900:09090:90009"},
    {"SQUARE", "99999:90009:90009:90009:99999"},
    {"SQUARE_SMALL", "00000:09990:09090:09990:00000"},
    {"DIAMOND", "00900:09090:90009:09090:00900"},
    {"DIAMOND_SMALL", "00000:00900:09090:00900:00000"},
    {"TRIANGLE", "00000:00900:09090:99999:00000"},
    {"CHESSBOARD", "09090:90909:09090:90909:09090"},
    {"TARGET", "00900:09990:99099:09990:00900"},
    {"SKULL", "09990:90909:99999:09990:09990"},
    {"GHOST", "99999:90909:99999:99999:90909"},
    {"DUCK", "09900:99900:09999:09990:00000"},
    {"HOUSE", "00900:09990:99999:09990:09090"},
    {"PACMAN", "09999:99090:99900:99990:09999"},
    {"SWORD", "00900:00900:00900:09990:00900"},
    {"UMBRELLA", "09990:99999:00900:90900:09900"},
    {"TSHIRT", "99099:99999:09990:09990:09990"},
    {"ARROW_N", "00900:09990:90909:00900:00900"},
    {"ARROW_E", "00900:00090:99999:00090:00900"},
    {"ARROW_S", "00900:00900:90909:09990:00900"},
    {"ARROW_W", "00900:09000:99999:09000:00900"},
    {"ARROW_NE", "00999:00099:00909:09000:90000"},
    {"ARROW_SE", "90000:09000:00909:00099:00999"},
    {"ARROW_SW", "00009:00090:90900:99000:99900"},
    {"ARROW_NW", "99900:99000:90900:00090:00009"},
};

// built-in tunes: notes as music.play reads them, split by spaces (own short tunes, not copies)
const Named kTunes[] = {
    {"BA_DING", "b5:1 e6:3"},
    {"POWER_UP", "g4:1 c5 e5 g5:2 e5:1 g5:3"},
    {"POWER_DOWN", "g5:1 d#5 c5 g4:2 b4:1 c5:3"},
    {"JUMP_UP", "c5:1 d e f g"},
    {"JUMP_DOWN", "g5:1 f e d c"},
    {"WAWAWAWAA", "e3:3 r:1 d#:3 r:1 d:4 r:1 c#:8"},
    {"PRELUDE", "c4:1 e g c5 e g4 c5 e c4 e g c5 e g4 c5 e"},
    {"BIRTHDAY", "c4:3 c:1 d:4 c:4 f e:8 c:3 c:1 d:4 c:4 g f:8"},
};

// ---------------------------------------------------------------------------------------------------------------
// state (one game runs at a time; mb_open resets it)
uint8_t g_led[25];
bool g_on = true;
double g_now = 0;          // ms since the game started
int g_iter = 0;            // __loop passes since the last yield
int g_presses[2];
bool g_prev[2];
int g_gest = 2;            // index in kGestures
uint16_t g_gest_seen;      // a bit per gesture, cleared by was_gesture
const char *const kGestures[] = {"shake", "freefall", "face up", "face down", "left", "right", "up", "down"};
int g_list_mt = 0, g_img_mt = 0;   // registry refs of the metatables
uint32_t g_rng = 0x9E3779B9u;

enum AnimKind { kNone, kChars, kScroll, kFrames };
struct Anim {
    int kind;
    char text[128];
    int len, pos, total, delay;
    double next;
    bool loop, clear;
    int ref;   // kFrames: the list (registry ref)
} g_anim;

struct Note {
    uint16_t hz, ms;
};
Note g_notes[64];
int g_nnotes, g_note;
double g_note_next;
bool g_mloop;
int g_oct = 4, g_ticks = 4, g_dur = 4, g_bpm = 120;

// ---------------------------------------------------------------------------------------------------------------
// LEDs and font
const Glyph &glyph(char c)
{
    c = (char)toupper((unsigned char)c);
    const Glyph *q = &kFont[0];
    for (const Glyph &g : kFont) {
        if (g.c == c) return g;
        if (g.c == '?') q = &g;
    }
    return *q;
}
int lit(const Glyph &g, int x, int y) { return (g.rows[y] >> (g.w - 1 - x)) & 1 ? 9 : 0; }

void show_char(char ch)
{
    const Glyph &g = glyph(ch);
    int x0 = (5 - g.w) / 2;
    memset(g_led, 0, sizeof g_led);
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < g.w; ++x) g_led[y * 5 + x0 + x] = (uint8_t)lit(g, x, y);
}
// the scroll strip: 5 blank columns, each glyph + 1 blank column, 4 blank columns
int strip_cols(const char *s, int n)
{
    int t = 5 + 4;
    for (int k = 0; k < n; ++k) t += glyph(s[k]).w + 1;
    return t;
}
void show_strip(const char *s, int n, int i)
{
    memset(g_led, 0, sizeof g_led);
    int col = 5;
    for (int k = 0; k < n && col < i + 5; ++k) {
        const Glyph &g = glyph(s[k]);
        for (int x = 0; x < g.w; ++x) {
            int lx = col + x - i;
            if (lx < 0 || lx > 4) continue;
            for (int y = 0; y < 5; ++y) g_led[y * 5 + lx] = (uint8_t)lit(g, x, y);
        }
        col += g.w + 1;
    }
}
void blit(const char *s, size_t n, int w)
{
    int h = w > 0 ? (int)(n / (size_t)w) : 0;
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 5; ++x) {
            int v = 0;
            if (x < w && y < h) {
                char c = s[y * w + x];
                v = c >= '0' && c <= '9' ? c - '0' : 0;
            }
            g_led[y * 5 + x] = (uint8_t)v;
        }
}

// ---------------------------------------------------------------------------------------------------------------
// Python values
void push_list_mt(lua_State *L);   // the metatables are made when the first list / image is
void push_img_mt(lua_State *L);
int abs_idx(lua_State *L, int idx) { return idx > 0 || idx <= LUA_REGISTRYINDEX ? idx : lua_gettop(L) + idx + 1; }
bool has_mt(lua_State *L, int idx, int ref)
{
    if (!ref || !lua_istable(L, idx) || !lua_getmetatable(L, idx)) return false;
    lua_getref(L, ref);
    bool eq = lua_rawequal(L, -1, -2);
    lua_pop(L, 2);
    return eq;
}
bool is_list(lua_State *L, int idx) { return has_mt(L, idx, g_list_mt); }
bool is_img(lua_State *L, int idx) { return has_mt(L, idx, g_img_mt); }
bool is_dict(lua_State *L, int idx) { return lua_istable(L, idx) && !is_list(L, idx) && !is_img(L, idx); }
int list_n(lua_State *L, int idx)
{
    lua_rawgetfield(L, idx, "n");
    int n = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    return n;
}
void set_n(lua_State *L, int idx, int n)
{
    idx = abs_idx(L, idx);
    lua_pushinteger(L, n);
    lua_rawsetfield(L, idx, "n");
}
void new_list(lua_State *L, int cap)   // pushes an empty list
{
    lua_createtable(L, cap, 1);
    set_n(L, -1, 0);
    push_list_mt(L);
    lua_setmetatable(L, -2);
}
const char *type_name(lua_State *L, int idx)
{
    if (is_list(L, idx)) return "list";
    if (is_img(L, idx)) return "Image";
    switch (lua_type(L, idx)) {
        case LUA_TNIL: return "NoneType";
        case LUA_TBOOLEAN: return "bool";
        case LUA_TNUMBER: return "number";
        case LUA_TSTRING: return "str";
        case LUA_TTABLE: return "dict";
        default: return luaL_typename(L, idx);
    }
}
double check_num(lua_State *L, int i, const char *what)
{
    if (lua_type(L, i) != LUA_TNUMBER) luaL_error(L, "%s needs a number, not %s", what, type_name(L, i));
    return lua_tonumber(L, i);
}

void add_num(luaL_Strbuf *b, double v)
{
    char t[32];
    if (v == floor(v) && fabs(v) < 1e15) snprintf(t, sizeof t, "%.0f", v);
    else if (isinf(v)) snprintf(t, sizeof t, v > 0 ? "inf" : "-inf");
    else if (v != v) snprintf(t, sizeof t, "nan");
    else {
        snprintf(t, sizeof t, "%.15g", v);
        if (strtod(t, nullptr) != v) snprintf(t, sizeof t, "%.17g", v);
    }
    luaL_addstring(b, t);
}
// Luau keeps a growing luaL_Strbuf in a stack slot that must stay at the top while text is added (or just below
// the value luaL_addvalue adds). So nothing may be left pushed over it during an add: a list item is turned into
// its own string first (push_repr), then added with luaL_addvalue.
void push_repr(lua_State *L, int idx, bool quote, int depth);
void add_str(lua_State *L, luaL_Strbuf *b, int idx, bool quote, int depth)
{
    switch (lua_type(L, idx)) {
        case LUA_TNIL: luaL_addstring(b, "None"); return;
        case LUA_TBOOLEAN: luaL_addstring(b, lua_toboolean(L, idx) ? "True" : "False"); return;
        case LUA_TNUMBER: add_num(b, lua_tonumber(L, idx)); return;
        case LUA_TSTRING: {
            size_t n = 0;
            const char *s = lua_tolstring(L, idx, &n);
            if (quote) luaL_addchar(b, '\'');
            luaL_addlstring(b, s, n);
            if (quote) luaL_addchar(b, '\'');
            return;
        }
        default: break;
    }
    if (is_list(L, idx)) {
        if (depth > 8) return luaL_addstring(b, "[...]");
        int n = list_n(L, idx);
        luaL_addchar(b, '[');
        for (int k = 0; k < n; ++k) {
            if (k) luaL_addstring(b, ", ");
            lua_rawgeti(L, idx, k);
            push_repr(L, lua_gettop(L), true, depth + 1);
            lua_remove(L, -2);
            luaL_addvalue(b);
        }
        luaL_addchar(b, ']');
        return;
    }
    if (is_img(L, idx)) {
        luaL_addstring(b, "Image('");
        lua_rawgetfield(L, idx, "w");
        int w = (int)lua_tointeger(L, -1);
        lua_rawgetfield(L, idx, "s");
        size_t n = 0;
        const char *s = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &n) : nullptr;
        lua_pop(L, 2);   // s stays alive: the image (at idx) holds it
        for (size_t i = 0; s && w > 0 && i < n; ++i) {
            luaL_addchar(b, s[i]);
            if ((int)(i % (size_t)w) == w - 1) luaL_addchar(b, ':');
        }
        luaL_addstring(b, "')");
        return;
    }
    luaL_tolstring(L, idx, nullptr);
    luaL_addvalue(b);
}
void push_repr(lua_State *L, int idx, bool quote, int depth)
{
    idx = abs_idx(L, idx);
    luaL_Strbuf b;
    luaL_buffinit(L, &b);
    add_str(L, &b, idx, quote, depth);
    luaL_pushresult(&b);
}
void push_str(lua_State *L, int idx, bool quote = false)   // Python str(x) (repr for strings when quote)
{
    push_repr(L, idx, quote, 0);
}

int f_str(lua_State *L)
{
    luaL_checkany(L, 1);
    push_str(L, 1);
    return 1;
}
int f_print(lua_State *L)
{
    int n = lua_gettop(L);
    luaL_Strbuf b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) luaL_addchar(&b, ' ');
        add_str(L, &b, i, false, 0);
    }
    luaL_pushresult(&b);
    lua_pushvalue(L, lua_upvalueindex(1));   // the VM's own print
    lua_insert(L, -2);
    lua_call(L, 1, 0);
    return 0;
}
double parse_num(lua_State *L, const char *s, const char *what)
{
    char *end = nullptr;
    double v = strtod(s, &end);
    while (end && isspace((unsigned char)*end)) end++;
    if (!*s || !end || *end) luaL_error(L, "%s: '%s' is not a number", what, s);
    return v;
}
int f_int(lua_State *L)
{
    double v;
    if (lua_type(L, 1) == LUA_TSTRING) {
        const char *s = lua_tostring(L, 1);
        if (strchr(s, '.')) luaL_error(L, "invalid literal for int(): '%s'", s);
        v = parse_num(L, s, "int()");
    } else if (lua_type(L, 1) == LUA_TBOOLEAN) {
        v = lua_toboolean(L, 1);
    } else {
        v = check_num(L, 1, "int()");
    }
    lua_pushnumber(L, v >= 0 ? floor(v) : -floor(-v));
    return 1;
}
int f_float(lua_State *L)
{
    lua_pushnumber(L, lua_type(L, 1) == LUA_TSTRING ? parse_num(L, lua_tostring(L, 1), "float()") : check_num(L, 1, "float()"));
    return 1;
}
bool truthy(lua_State *L, int i)
{
    switch (lua_type(L, i)) {
        case LUA_TNIL: return false;
        case LUA_TBOOLEAN: return lua_toboolean(L, i);
        case LUA_TNUMBER: return lua_tonumber(L, i) != 0;
        case LUA_TSTRING: return lua_objlen(L, i) > 0;
        default: break;
    }
    if (is_list(L, i)) return list_n(L, i) > 0;
    return true;
}
int f_truthy(lua_State *L)
{
    lua_pushboolean(L, truthy(L, 1));
    return 1;
}
int f_abs(lua_State *L)
{
    lua_pushnumber(L, fabs(check_num(L, 1, "abs()")));
    return 1;
}
int f_round(lua_State *L)
{
    double x = check_num(L, 1, "round()");
    bool digits = !lua_isnoneornil(L, 2);
    double m = digits ? pow(10.0, (double)luaL_checkinteger(L, 2)) : 1;
    double v = x * m, f = floor(v), r = v - f;
    if (r > 0.5 || (r == 0.5 && fmod(f, 2.0) != 0)) f += 1;   // halves go to the even number, like Python
    lua_pushnumber(L, digits ? f / m : f);
    return 1;
}
int minmax(lua_State *L, bool want_max)   // of the arguments, or of one list
{
    const char *what = want_max ? "max()" : "min()";
    int n = lua_gettop(L);
    if (n == 1 && is_list(L, 1)) {
        int c = list_n(L, 1);
        if (!c) luaL_error(L, "%s of an empty list", what);
        lua_rawgeti(L, 1, 0);
        for (int k = 1; k < c; ++k) {
            lua_rawgeti(L, 1, k);
            if (want_max ? lua_lessthan(L, -2, -1) : lua_lessthan(L, -1, -2)) lua_replace(L, -2);
            else lua_pop(L, 1);
        }
        return 1;
    }
    if (n == 0) luaL_error(L, "%s needs values", what);
    int best = 1;
    for (int i = 2; i <= n; ++i)
        if (want_max ? lua_lessthan(L, best, i) : lua_lessthan(L, i, best)) best = i;
    lua_pushvalue(L, best);
    return 1;
}
int f_min(lua_State *L) { return minmax(L, false); }
int f_max(lua_State *L) { return minmax(L, true); }
int f_sum(lua_State *L)
{
    if (!is_list(L, 1)) luaL_error(L, "sum() needs a list");
    double s = 0;
    int c = list_n(L, 1);
    for (int k = 0; k < c; ++k) {
        lua_rawgeti(L, 1, k);
        s += check_num(L, -1, "sum()");
        lua_pop(L, 1);
    }
    lua_pushnumber(L, s);
    return 1;
}
int f_len(lua_State *L)
{
    if (is_list(L, 1)) lua_pushinteger(L, list_n(L, 1));
    else if (lua_type(L, 1) == LUA_TSTRING) lua_pushinteger(L, (int)lua_objlen(L, 1));
    else if (is_dict(L, 1)) {
        int c = 0;
        lua_pushnil(L);
        while (lua_next(L, 1)) {
            c++;
            lua_pop(L, 1);
        }
        lua_pushinteger(L, c);
    } else luaL_error(L, "object of type '%s' has no len()", type_name(L, 1));
    return 1;
}
// __list(t, n): t = {[0] = a, b, c} from a list literal
int f_list(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    set_n(L, 1, (int)luaL_optinteger(L, 2, 0));
    push_list_mt(L);
    lua_setmetatable(L, 1);
    lua_settop(L, 1);
    return 1;
}
int seq_index(lua_State *L, int i, int n, const char *what)
{
    if (i < 0) i += n;
    if (i < 0 || i >= n) luaL_error(L, "%s index out of range", what);
    return i;
}
int f_get(lua_State *L)
{
    if (is_list(L, 1)) {
        lua_rawgeti(L, 1, seq_index(L, (int)check_num(L, 2, "a list index"), list_n(L, 1), "list"));
        return 1;
    }
    if (lua_type(L, 1) == LUA_TSTRING) {
        size_t n = 0;
        const char *s = lua_tolstring(L, 1, &n);
        lua_pushlstring(L, s + seq_index(L, (int)check_num(L, 2, "a string index"), (int)n, "string"), 1);
        return 1;
    }
    if (is_dict(L, 1)) {
        lua_pushvalue(L, 2);
        lua_rawget(L, 1);
        if (lua_isnil(L, -1)) {
            push_str(L, 2, true);
            luaL_error(L, "KeyError: %s", lua_tostring(L, -1));
        }
        return 1;
    }
    luaL_error(L, "'%s' object cannot be indexed", type_name(L, 1));
}
int f_set(lua_State *L)
{
    if (is_list(L, 1)) {
        int i = seq_index(L, (int)check_num(L, 2, "a list index"), list_n(L, 1), "list assignment");
        lua_settop(L, 3);
        lua_rawseti(L, 1, i);
        return 0;
    }
    if (is_dict(L, 1)) {
        if (lua_isnil(L, 2)) luaL_error(L, "None cannot be a key");
        lua_settop(L, 3);
        lua_rawset(L, 1);
        return 0;
    }
    luaL_error(L, "'%s' object does not support item assignment", type_name(L, 1));
}
int f_add(lua_State *L)
{
    lua_settop(L, 2);
    int ta = lua_type(L, 1), tb = lua_type(L, 2);
    if (ta == LUA_TNUMBER && tb == LUA_TNUMBER) {
        lua_pushnumber(L, lua_tonumber(L, 1) + lua_tonumber(L, 2));
        return 1;
    }
    if (ta == LUA_TSTRING && tb == LUA_TSTRING) {
        lua_concat(L, 2);
        return 1;
    }
    if (is_list(L, 1) && is_list(L, 2)) {
        int na = list_n(L, 1), nb = list_n(L, 2);
        new_list(L, na + nb);
        for (int k = 0; k < na + nb; ++k) {
            lua_rawgeti(L, k < na ? 1 : 2, k < na ? k : k - na);
            lua_rawseti(L, 3, k);
        }
        set_n(L, 3, na + nb);
        return 1;
    }
    if (ta == LUA_TSTRING || tb == LUA_TSTRING)
        luaL_error(L, "can only add str to str, not %s (use str())", type_name(L, ta == LUA_TSTRING ? 2 : 1));
    luaL_error(L, "cannot add %s and %s", type_name(L, 1), type_name(L, 2));
}
int f_mul(lua_State *L)
{
    lua_settop(L, 2);
    int ta = lua_type(L, 1), tb = lua_type(L, 2);
    if (ta == LUA_TNUMBER && tb == LUA_TNUMBER) {
        lua_pushnumber(L, lua_tonumber(L, 1) * lua_tonumber(L, 2));
        return 1;
    }
    int seq = ta == LUA_TNUMBER ? 2 : 1;
    // the count stays a double until it is checked: (int) of 1e10 or nan is undefined, n * times could wrap past
    // the limit, and "" * 1e9 would spin a billion times inside C, where the script time limit cannot stop it
    double t = check_num(L, seq == 1 ? 2 : 1, "*");
    t = t >= 1 ? floor(t) : 0;
    if (lua_type(L, seq) == LUA_TSTRING) {
        size_t n = 0;
        const char *s = lua_tolstring(L, seq, &n);
        if ((double)n * t > 4096) luaL_error(L, "string too long");
        int times = n ? (int)t : 0;
        luaL_Strbuf b;
        luaL_buffinit(L, &b);
        for (int i = 0; i < times; ++i) luaL_addlstring(&b, s, n);
        luaL_pushresult(&b);
        return 1;
    }
    if (is_list(L, seq)) {
        int n = list_n(L, seq);
        if ((double)n * t > 2000) luaL_error(L, "list too long");
        int total = n > 0 ? n * (int)t : 0;
        new_list(L, total);
        for (int k = 0; k < total; ++k) {
            lua_rawgeti(L, seq, k % n);
            lua_rawseti(L, 3, k);
        }
        set_n(L, 3, total);
        return 1;
    }
    luaL_error(L, "cannot multiply %s and %s", type_name(L, 1), type_name(L, 2));
}
int f_div(lua_State *L)
{
    double a = check_num(L, 1, "/"), b = check_num(L, 2, "/");
    if (b == 0) luaL_error(L, "division by zero");
    lua_pushnumber(L, a / b);
    return 1;
}
int f_floordiv(lua_State *L)
{
    double a = check_num(L, 1, "//"), b = check_num(L, 2, "//");
    if (b == 0) luaL_error(L, "division by zero");
    lua_pushnumber(L, floor(a / b));
    return 1;
}
int f_mod(lua_State *L)
{
    if (lua_type(L, 1) == LUA_TSTRING) luaL_error(L, "%% formatting is not supported: use str() and +");
    double a = check_num(L, 1, "%"), b = check_num(L, 2, "%");
    if (b == 0) luaL_error(L, "modulo by zero");
    lua_pushnumber(L, a - floor(a / b) * b);
    return 1;
}
int f_in(lua_State *L)
{
    bool r = false;
    if (is_list(L, 2)) {
        int n = list_n(L, 2);
        for (int k = 0; k < n && !r; ++k) {
            lua_rawgeti(L, 2, k);
            r = lua_equal(L, 1, -1);
            lua_pop(L, 1);
        }
    } else if (lua_type(L, 2) == LUA_TSTRING) {
        if (lua_type(L, 1) != LUA_TSTRING) luaL_error(L, "'in <string>' needs a string on the left");
        size_t nh = 0, nn = 0;
        const char *h = lua_tolstring(L, 2, &nh), *nd = lua_tolstring(L, 1, &nn);
        for (size_t i = 0; i + nn <= nh && !r; ++i) r = !memcmp(h + i, nd, nn);
    } else if (is_dict(L, 2)) {
        lua_pushvalue(L, 1);
        lua_rawget(L, 2);
        r = !lua_isnil(L, -1);
    } else luaL_error(L, "argument of type '%s' is not iterable", type_name(L, 2));
    lua_pushboolean(L, r);
    return 1;
}
// range(a [, b [, s]]) -> a list of numbers (a for loop over a plain range() is a numeric for loop already)
int f_range(lua_State *L)
{
    double a = check_num(L, 1, "range()"), b, s = 1;
    if (lua_isnoneornil(L, 2)) b = a, a = 0;
    else b = check_num(L, 2, "range()");
    if (!lua_isnoneornil(L, 3)) s = check_num(L, 3, "range()");
    if (s == 0) luaL_error(L, "range() step must not be zero");
    double cnt = ceil((b - a) / s);
    if (cnt != cnt) luaL_error(L, "range() needs whole numbers");   // nan: (int)cnt below would be undefined
    if (cnt < 0) cnt = 0;
    if (cnt > 2000) luaL_error(L, "range() too long for a list (2000 items at most)");
    new_list(L, (int)cnt);
    for (int k = 0; k < (int)cnt; ++k) {
        lua_pushnumber(L, a + s * k);
        lua_rawseti(L, -2, k);
    }
    set_n(L, -1, (int)cnt);
    return 1;
}
// iterators: upvalue 1 = the object, 2 = the position
int iter_list(lua_State *L)
{
    int i = (int)lua_tointeger(L, lua_upvalueindex(2));
    if (i >= list_n(L, lua_upvalueindex(1))) return 0;
    lua_pushinteger(L, i + 1);
    lua_replace(L, lua_upvalueindex(2));
    lua_rawgeti(L, lua_upvalueindex(1), i);
    return 1;
}
int iter_str(lua_State *L)
{
    size_t n = 0;
    const char *s = lua_tolstring(L, lua_upvalueindex(1), &n);
    int i = (int)lua_tointeger(L, lua_upvalueindex(2));
    if (i >= (int)n) return 0;
    lua_pushinteger(L, i + 1);
    lua_replace(L, lua_upvalueindex(2));
    lua_pushlstring(L, s + i, 1);
    return 1;
}
int iter_dict(lua_State *L)
{
    lua_pushvalue(L, lua_upvalueindex(2));
    if (!lua_next(L, lua_upvalueindex(1))) return 0;
    lua_pop(L, 1);
    lua_pushvalue(L, -1);
    lua_replace(L, lua_upvalueindex(2));
    return 1;
}
void push_iter(lua_State *L, int o)
{
    lua_pushvalue(L, o);
    if (is_list(L, o)) {
        lua_pushinteger(L, 0);
        lua_pushcclosure(L, iter_list, "list iterator", 2);
    } else if (lua_type(L, o) == LUA_TSTRING) {
        lua_pushinteger(L, 0);
        lua_pushcclosure(L, iter_str, "str iterator", 2);
    } else if (is_dict(L, o)) {
        lua_pushnil(L);
        lua_pushcclosure(L, iter_dict, "dict iterator", 2);
    } else luaL_error(L, "'%s' object is not iterable", type_name(L, o));
}
int f_iter_of(lua_State *L)
{
    luaL_checkany(L, 1);
    push_iter(L, 1);
    return 1;
}
int iter_enum(lua_State *L)   // upvalue 1 = the inner iterator, 2 = the counter
{
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_call(L, 0, 1);
    if (lua_isnil(L, -1)) return 0;
    int i = (int)lua_tointeger(L, lua_upvalueindex(2));
    lua_pushinteger(L, i + 1);
    lua_replace(L, lua_upvalueindex(2));
    lua_pushinteger(L, i);
    lua_insert(L, -2);
    return 2;
}
int f_enumerate(lua_State *L)
{
    luaL_checkany(L, 1);
    int start = (int)luaL_optinteger(L, 2, 0);
    push_iter(L, 1);
    lua_pushinteger(L, start);
    lua_pushcclosure(L, iter_enum, "enumerate", 2);
    return 1;
}

// list methods (self = 1)
int check_list(lua_State *L)
{
    if (!is_list(L, 1)) luaL_error(L, "list method on a %s", type_name(L, 1));
    return list_n(L, 1);
}
int l_append(lua_State *L)
{
    int n = check_list(L);
    lua_settop(L, 2);
    lua_rawseti(L, 1, n);
    set_n(L, 1, n + 1);
    return 0;
}
int l_extend(lua_State *L)
{
    int n = check_list(L);
    if (!is_list(L, 2)) luaL_error(L, "extend() needs a list");
    int m = list_n(L, 2);
    for (int k = 0; k < m; ++k) {
        lua_rawgeti(L, 2, k);
        lua_rawseti(L, 1, n + k);
    }
    set_n(L, 1, n + m);
    return 0;
}
int l_pop(lua_State *L)
{
    int n = check_list(L);
    if (!n) luaL_error(L, "pop from empty list");
    int i = lua_isnoneornil(L, 2) ? n - 1 : seq_index(L, (int)luaL_checkinteger(L, 2), n, "pop");
    lua_rawgeti(L, 1, i);
    for (int k = i; k < n - 1; ++k) {
        lua_rawgeti(L, 1, k + 1);
        lua_rawseti(L, 1, k);
    }
    lua_pushnil(L);
    lua_rawseti(L, 1, n - 1);
    set_n(L, 1, n - 1);
    return 1;
}
int l_insert(lua_State *L)
{
    int n = check_list(L);
    int i = (int)luaL_checkinteger(L, 2);
    if (i < 0) i += n;
    if (i < 0) i = 0;
    if (i > n) i = n;
    for (int k = n; k > i; --k) {
        lua_rawgeti(L, 1, k - 1);
        lua_rawseti(L, 1, k);
    }
    lua_settop(L, 3);
    lua_rawseti(L, 1, i);
    set_n(L, 1, n + 1);
    return 0;
}
int find(lua_State *L, int n)   // position of argument 2 in the list, or -1
{
    for (int k = 0; k < n; ++k) {
        lua_rawgeti(L, 1, k);
        bool eq = lua_equal(L, 2, -1);
        lua_pop(L, 1);
        if (eq) return k;
    }
    return -1;
}
int l_index(lua_State *L)
{
    int k = find(L, check_list(L));
    if (k < 0) luaL_error(L, "value is not in list");
    lua_pushinteger(L, k);
    return 1;
}
int l_remove(lua_State *L)
{
    int k = find(L, check_list(L));
    if (k < 0) luaL_error(L, "list.remove(x): x not in list");
    lua_settop(L, 1);
    lua_pushinteger(L, k);
    l_pop(L);
    return 0;
}
int l_count(lua_State *L)
{
    int n = check_list(L), c = 0;
    for (int k = 0; k < n; ++k) {
        lua_rawgeti(L, 1, k);
        c += lua_equal(L, 2, -1);
        lua_pop(L, 1);
    }
    lua_pushinteger(L, c);
    return 1;
}
int l_clear(lua_State *L)
{
    int n = check_list(L);
    for (int k = 0; k < n; ++k) {
        lua_pushnil(L);
        lua_rawseti(L, 1, k);
    }
    set_n(L, 1, 0);
    return 0;
}
int l_reverse(lua_State *L)
{
    int n = check_list(L);
    for (int a = 0, b = n - 1; a < b; ++a, --b) {
        lua_rawgeti(L, 1, a);
        lua_rawgeti(L, 1, b);
        lua_rawseti(L, 1, a);
        lua_rawseti(L, 1, b);
    }
    return 0;
}
int l_sort(lua_State *L)   // insertion sort: lists on this device are short. sort(True) = reverse order
{
    int n = check_list(L);
    if (n > 500) luaL_error(L, "sort(): 500 items at most");
    bool rev = lua_toboolean(L, 2);
    lua_settop(L, 1);
    for (int i = 1; i < n; ++i) {
        lua_rawgeti(L, 1, i);   // the item to place: index 2
        int j = i - 1;
        for (; j >= 0; --j) {
            lua_rawgeti(L, 1, j);   // index 3
            if (!(rev ? lua_lessthan(L, 3, 2) : lua_lessthan(L, 2, 3))) {
                lua_pop(L, 1);
                break;
            }
            lua_rawseti(L, 1, j + 1);
        }
        lua_rawseti(L, 1, j + 1);
    }
    return 0;
}
int l_copy(lua_State *L)
{
    int n = check_list(L);
    new_list(L, n);
    for (int k = 0; k < n; ++k) {
        lua_rawgeti(L, 1, k);
        lua_rawseti(L, -2, k);
    }
    set_n(L, -1, n);
    return 1;
}

// ---------------------------------------------------------------------------------------------------------------
// random (xorshift32)
uint32_t rnd()
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}
double rnd01() { return (rnd() >> 8) * (1.0 / 16777216.0); }
double rnd_int(lua_State *L, double a, double b)   // a .. b inclusive
{
    if (b < a) luaL_error(L, "empty range for a random number");
    return a + floor(rnd01() * (b - a + 1));
}
int r_randint(lua_State *L)
{
    lua_pushnumber(L, rnd_int(L, floor(check_num(L, 1, "randint()")), floor(check_num(L, 2, "randint()"))));
    return 1;
}
int r_randrange(lua_State *L)
{
    double a = check_num(L, 1, "randrange()"), b, s = 1;
    if (lua_isnoneornil(L, 2)) b = a, a = 0;
    else b = check_num(L, 2, "randrange()");
    if (!lua_isnoneornil(L, 3)) s = check_num(L, 3, "randrange()");
    if (s == 0) luaL_error(L, "randrange() step must not be zero");
    double cnt = ceil((b - a) / s);
    lua_pushnumber(L, a + s * rnd_int(L, 0, cnt - 1));
    return 1;
}
int r_random(lua_State *L)
{
    lua_pushnumber(L, rnd01());
    return 1;
}
int r_uniform(lua_State *L)
{
    double a = check_num(L, 1, "uniform()"), b = check_num(L, 2, "uniform()");
    lua_pushnumber(L, a + (b - a) * rnd01());
    return 1;
}
int r_choice(lua_State *L)
{
    if (is_list(L, 1)) {
        int n = list_n(L, 1);
        if (!n) luaL_error(L, "cannot choose from an empty list");
        lua_rawgeti(L, 1, (int)rnd_int(L, 0, n - 1));
        return 1;
    }
    size_t n = 0;
    const char *s = luaL_checklstring(L, 1, &n);
    if (!n) luaL_error(L, "cannot choose from an empty string");
    lua_pushlstring(L, s + (int)rnd_int(L, 0, (double)n - 1), 1);
    return 1;
}
int r_seed(lua_State *L)
{
    g_rng = (uint32_t)luaL_checkinteger(L, 1) * 2654435761u + 1;
    if (!g_rng) g_rng = 1;
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Image: {w, h, s}
constexpr int kImgMax = 25;   // pixels a side
void new_img(lua_State *L, int w, int h, const char *s)
{
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, w);
    lua_rawsetfield(L, -2, "w");
    lua_pushinteger(L, h);
    lua_rawsetfield(L, -2, "h");
    lua_pushlstring(L, s, (size_t)(w * h));
    lua_rawsetfield(L, -2, "s");
    push_img_mt(L);
    lua_setmetatable(L, -2);
}
// "09090:99999:..." -> an image (short rows are filled with 0; a ':' at the end is allowed)
void parse_img(lua_State *L, const char *t)
{
    int w = 0, h = 0, cur = 0;
    for (const char *p = t;; ++p) {
        if (*p == ':' || *p == '\n' || !*p) {
            if (cur || (*p && p[1])) h++;
            if (cur > w) w = cur;
            cur = 0;
            if (!*p) break;
        } else cur++;
    }
    if (w < 1 || h < 1 || w > kImgMax || h > kImgMax) luaL_error(L, "Image: 1 to %d pixels a side", kImgMax);
    char buf[kImgMax * kImgMax];
    memset(buf, '0', sizeof buf);
    int y = 0, x = 0;
    for (const char *p = t; *p; ++p) {
        if (*p == ':' || *p == '\n') {
            if (x || p[1]) y++;
            x = 0;
        } else {
            if (*p < '0' || *p > '9') luaL_error(L, "Image: use the digits 0-9 and ':'");
            buf[y * w + x++] = *p;
        }
    }
    new_img(L, w, h, buf);
}
struct ImgV {
    int w, h;
    const char *s;
};
ImgV check_img(lua_State *L, int i)
{
    if (!is_img(L, i)) luaL_error(L, "an Image is needed, not %s", type_name(L, i));
    ImgV v;
    lua_rawgetfield(L, i, "w");
    v.w = (int)lua_tointeger(L, -1);
    lua_rawgetfield(L, i, "h");
    v.h = (int)lua_tointeger(L, -1);
    lua_rawgetfield(L, i, "s");
    size_t n = 0;
    v.s = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &n) : nullptr;   // stays alive: the image holds it
    lua_pop(L, 3);
    // the fields are plain table fields a program can change (img.w = 30): every method copies w * h bytes of s
    // into a kImgMax * kImgMax buffer, so they must still agree
    if (!v.s || v.w < 1 || v.h < 1 || v.w > kImgMax || v.h > kImgMax || n != (size_t)(v.w * v.h))
        luaL_error(L, "this Image was damaged (its w, h or s were changed)");
    return v;
}
char digit(double v) { return (char)('0' + (v < 0 ? 0 : v > 9 ? 9 : (int)v)); }
int img_call(lua_State *L)   // Image("..."), Image(w, h [, buffer]); self (1) is the Image table
{
    if (lua_type(L, 2) == LUA_TSTRING) {
        parse_img(L, lua_tostring(L, 2));
        return 1;
    }
    int w = (int)luaL_optinteger(L, 2, 5), h = (int)luaL_optinteger(L, 3, 5);
    if (w < 1 || h < 1 || w > kImgMax || h > kImgMax) luaL_error(L, "Image: 1 to %d pixels a side", kImgMax);
    char buf[kImgMax * kImgMax];
    int n = is_list(L, 4) ? list_n(L, 4) : 0;
    for (int i = 0; i < w * h; ++i) {
        double v = 0;
        if (i < n) {
            lua_rawgeti(L, 4, i);
            v = lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        buf[i] = digit(v);
    }
    new_img(L, w, h, buf);
    return 1;
}
int img_builtin(lua_State *L)   // Image.HEART ...
{
    const char *k = luaL_checkstring(L, 2);
    for (const Named &m : kImages)
        if (!strcmp(m.name, k)) {
            parse_img(L, m.rows);
            return 1;
        }
    luaL_error(L, "Image.%s does not exist", k);
}
int i_width(lua_State *L)
{
    lua_pushinteger(L, check_img(L, 1).w);
    return 1;
}
int i_height(lua_State *L)
{
    lua_pushinteger(L, check_img(L, 1).h);
    return 1;
}
int pix_index(lua_State *L, const ImgV &v)
{
    int x = (int)luaL_checkinteger(L, 2), y = (int)luaL_checkinteger(L, 3);
    if (x < 0 || y < 0 || x >= v.w || y >= v.h) luaL_error(L, "index out of bounds");
    return y * v.w + x;
}
int i_get_pixel(lua_State *L)
{
    ImgV v = check_img(L, 1);
    lua_pushinteger(L, v.s[pix_index(L, v)] - '0');
    return 1;
}
void set_s(lua_State *L, const char *buf, const ImgV &v)
{
    lua_pushlstring(L, buf, (size_t)(v.w * v.h));
    lua_rawsetfield(L, 1, "s");
}
int i_set_pixel(lua_State *L)
{
    ImgV v = check_img(L, 1);
    int i = pix_index(L, v);
    char buf[kImgMax * kImgMax];
    memcpy(buf, v.s, (size_t)(v.w * v.h));
    buf[i] = digit(check_num(L, 4, "set_pixel()"));
    set_s(L, buf, v);
    return 0;
}
int i_fill(lua_State *L)
{
    ImgV v = check_img(L, 1);
    char buf[kImgMax * kImgMax];
    memset(buf, digit(check_num(L, 2, "fill()")), sizeof buf);
    set_s(L, buf, v);
    return 0;
}
int i_copy(lua_State *L)
{
    ImgV v = check_img(L, 1);
    new_img(L, v.w, v.h, v.s);
    return 1;
}
int i_invert(lua_State *L)
{
    ImgV v = check_img(L, 1);
    char buf[kImgMax * kImgMax];
    for (int i = 0; i < v.w * v.h; ++i) buf[i] = (char)('9' - (v.s[i] - '0'));
    new_img(L, v.w, v.h, buf);
    return 1;
}
int shifted(lua_State *L, int dx, int dy)   // positive dx / dy = the picture moves left / up
{
    ImgV v = check_img(L, 1);
    char buf[kImgMax * kImgMax];
    for (int y = 0; y < v.h; ++y)
        for (int x = 0; x < v.w; ++x) {
            int sx = x + dx, sy = y + dy;
            buf[y * v.w + x] = sx >= 0 && sx < v.w && sy >= 0 && sy < v.h ? v.s[sy * v.w + sx] : '0';
        }
    new_img(L, v.w, v.h, buf);
    return 1;
}
int i_shift_left(lua_State *L) { return shifted(L, (int)luaL_checkinteger(L, 2), 0); }
int i_shift_right(lua_State *L) { return shifted(L, -(int)luaL_checkinteger(L, 2), 0); }
int i_shift_up(lua_State *L) { return shifted(L, 0, (int)luaL_checkinteger(L, 2)); }
int i_shift_down(lua_State *L) { return shifted(L, 0, -(int)luaL_checkinteger(L, 2)); }
int i_tostring(lua_State *L)
{
    push_str(L, 1);
    return 1;
}

// ---------------------------------------------------------------------------------------------------------------
// display
int coord(lua_State *L, int i)
{
    int v = (int)luaL_checkinteger(L, i);
    if (v < 0 || v > 4) luaL_error(L, "index out of bounds");
    return v;
}
void anim_stop(lua_State *L)
{
    if (g_anim.ref) lua_unref(L, g_anim.ref);
    g_anim.kind = kNone;
    g_anim.ref = 0;
}
int d_set_pixel(lua_State *L)
{
    int x = coord(L, 1), y = coord(L, 2);
    g_led[y * 5 + x] = (uint8_t)(digit(check_num(L, 3, "set_pixel()")) - '0');
    return 0;
}
int d_get_pixel(lua_State *L)
{
    int x = coord(L, 1), y = coord(L, 2);
    lua_pushinteger(L, g_led[y * 5 + x]);
    return 1;
}
int d_clear(lua_State *L)
{
    anim_stop(L);
    memset(g_led, 0, sizeof g_led);
    return 0;
}
int d_on(lua_State *)
{
    g_on = true;
    return 0;
}
int d_off(lua_State *)
{
    g_on = false;
    return 0;
}
int d_is_on(lua_State *L)
{
    lua_pushboolean(L, g_on);
    return 1;
}
int d_light(lua_State *L)
{
    lua_pushinteger(L, 0);   // the Cardputer has no light sensor
    return 1;
}
void show_img(lua_State *L, int i)
{
    ImgV v = check_img(L, i);
    blit(v.s, (size_t)(v.w * v.h), v.w);
}
void show_item(lua_State *L, int i)   // a frame of display.show: an image, or the first character of str(x)
{
    if (is_img(L, i)) return show_img(L, i);
    push_str(L, i);
    const char *s = lua_tostring(L, -1);
    show_char(s[0] ? s[0] : ' ');
    lua_pop(L, 1);
}
int wait_display(lua_State *L, bool wait)
{
    if (!wait || g_anim.loop || g_anim.kind == kNone) return 0;
    lua_pushinteger(L, -1);
    return lua_yield(L, 1);
}
void anim_text(lua_State *L, int idx, int kind)
{
    push_str(L, idx);
    size_t n = 0;
    const char *s = lua_tolstring(L, -1, &n);
    if (n > sizeof g_anim.text - 1) n = sizeof g_anim.text - 1;
    memcpy(g_anim.text, s, n);
    g_anim.text[n] = 0;
    g_anim.len = (int)n;
    lua_pop(L, 1);
    g_anim.kind = kind;
}
void anim_start(int delay, bool loop, bool clear)
{
    g_anim.pos = 0;
    g_anim.delay = delay < 1 ? 1 : delay;
    g_anim.next = g_now;
    g_anim.loop = loop;
    g_anim.clear = clear;
}
// display.show(x, delay=400, wait=True, loop=False, clear=False)
int d_show(lua_State *L)
{
    luaL_checkany(L, 1);
    int delay = (int)luaL_optnumber(L, 2, 400);
    bool wait = lua_isnoneornil(L, 3) || lua_toboolean(L, 3), loop = lua_toboolean(L, 4), clear = lua_toboolean(L, 5);
    anim_stop(L);
    if (is_img(L, 1)) {
        show_img(L, 1);
        return 0;
    }
    if (is_list(L, 1)) {
        lua_pushvalue(L, 1);
        g_anim.ref = lua_ref(L, -1);
        lua_pop(L, 1);
        g_anim.kind = kFrames;
        g_anim.len = list_n(L, 1);
    } else {
        anim_text(L, 1, kChars);
        if (g_anim.len <= 1) {   // one character stays on, like an image
            show_char(g_anim.len ? g_anim.text[0] : ' ');
            g_anim.kind = kNone;
            return 0;
        }
    }
    anim_start(delay, loop, clear);
    return wait_display(L, wait);
}
// display.scroll(x, delay=150, wait=True, loop=False)
int d_scroll(lua_State *L)
{
    luaL_checkany(L, 1);
    int delay = (int)luaL_optnumber(L, 2, 150);
    bool wait = lua_isnoneornil(L, 3) || lua_toboolean(L, 3), loop = lua_toboolean(L, 4);
    anim_stop(L);
    anim_text(L, 1, kScroll);
    g_anim.total = strip_cols(g_anim.text, g_anim.len);
    anim_start(delay, loop, false);
    return wait_display(L, wait);
}
void anim_step(lua_State *L)
{
    if (g_anim.kind == kNone || g_now < g_anim.next) return;
    int steps = g_anim.kind == kScroll ? g_anim.total - 4 : g_anim.len;
    if (g_anim.pos >= steps) {
        if (g_anim.loop && steps > 0) {
            g_anim.pos = 0;
        } else {
            if (g_anim.clear) memset(g_led, 0, sizeof g_led);
            anim_stop(L);
            return;
        }
    }
    if (g_anim.kind == kChars) show_char(g_anim.text[g_anim.pos]);
    else if (g_anim.kind == kScroll) show_strip(g_anim.text, g_anim.len, g_anim.pos);
    else {
        lua_getref(L, g_anim.ref);
        lua_rawgeti(L, -1, g_anim.pos);
        show_item(L, lua_gettop(L));
        lua_pop(L, 2);
    }
    g_anim.pos++;
    g_anim.next = g_now + g_anim.delay;
}

// ---------------------------------------------------------------------------------------------------------------
// music: notes like "c4:2", "d#", "eb5:1", "r:4" (a rest); octave and length carry over to the next note
bool parse_note(const char *&p, Note &out)
{
    while (*p == ' ') p++;
    if (!*p) return false;
    static const int8_t kSemi[] = {0, 2, -9, -7, -5, -4, -2};   // a b c d e f g, from a
    char n = (char)tolower((unsigned char)*p++);
    int semi = 0;
    bool rest = n == 'r';
    out.hz = out.ms = 0;
    if (!rest && (n < 'a' || n > 'g')) {   // not a note: skipped
        while (*p && *p != ' ') p++;
        return true;
    }
    if (!rest) {
        semi = kSemi[n - 'a'];
        if (*p == '#') semi++, p++;
        else if (*p == 'b') semi--, p++;
    }
    if (isdigit((unsigned char)*p)) g_oct = *p++ - '0';
    if (*p == ':') {
        p++;
        int d = 0;
        while (isdigit((unsigned char)*p)) {   // capped: a long digit string must not overflow
            int c = *p++ - '0';
            if (d < 100000) d = d * 10 + c;
        }
        if (d > 0) g_dur = d;
    }
    while (*p && *p != ' ') p++;
    out.hz = rest ? 0 : (uint16_t)lrint(440.0 * pow(2.0, (semi + (g_oct - 4) * 12) / 12.0));
    // in doubles: an int tick (60000 / (bpm * ticks)) rounded fast tempos to 0 ms, and uint16_t wrapped long notes
    double ms = floor(60000.0 / (g_bpm * g_ticks) * g_dur + 0.5);
    out.ms = (uint16_t)(ms > 65535 ? 65535 : ms);
    return true;
}
void add_tune(const char *s)
{
    Note n;
    while (g_nnotes < (int)(sizeof g_notes / sizeof g_notes[0]) && parse_note(s, n))
        if (n.ms) g_notes[g_nnotes++] = n;
}
// music.play(tune, wait=True, loop=False): tune = a note, notes split by spaces, or a list of notes
int m_play(lua_State *L)
{
    luaL_checkany(L, 1);
    bool wait = lua_isnoneornil(L, 2) || lua_toboolean(L, 2), loop = lua_toboolean(L, 3);
    g_nnotes = g_note = 0;
    g_oct = 4;
    g_dur = 4;
    if (is_list(L, 1)) {
        int c = list_n(L, 1);
        for (int k = 0; k < c; ++k) {
            lua_rawgeti(L, 1, k);
            if (lua_type(L, -1) == LUA_TSTRING) add_tune(lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    } else {
        add_tune(luaL_checkstring(L, 1));
    }
    g_note_next = g_now;
    g_mloop = loop;
    if (!wait || loop || !g_nnotes) return 0;
    lua_pushinteger(L, -2);
    return lua_yield(L, 1);
}
// music.pitch(frequency, duration=-1, wait=True): -1 = 3 s here (the speaker's longest tone)
int m_pitch(lua_State *L)
{
    // clamped as doubles: (int) of 1e10 or nan is undefined
    double hzd = check_num(L, 1, "pitch()"), msd = luaL_optnumber(L, 2, -1);
    int hz = !(hzd >= 0) ? 0 : hzd > 20000 ? 20000 : (int)hzd, ms = !(msd >= 0) || msd > 3000 ? 3000 : (int)msd;
    bool wait = lua_isnoneornil(L, 3) || lua_toboolean(L, 3);
    g_nnotes = g_note = 0;
    if (ms < 0 || ms > 3000) ms = 3000;
    if (hz >= 20 && ms > 0) jx::sound::tone((uint16_t)(hz > 20000 ? 20000 : hz), (uint16_t)ms);
    if (!wait) return 0;
    lua_pushinteger(L, ms);
    return lua_yield(L, 1);
}
int m_stop(lua_State *)
{
    g_nnotes = g_note = 0;
    g_note_next = 0;
    return 0;
}
int m_set_tempo(lua_State *L)
{
    int t = (int)luaL_optinteger(L, 1, 4), b = (int)luaL_optinteger(L, 2, 120);
    g_ticks = t < 1 ? 1 : t > 64 ? 64 : t;
    g_bpm = b < 10 ? 10 : b > 1000 ? 1000 : b;
    return 0;
}
int m_reset(lua_State *)
{
    g_ticks = 4;
    g_bpm = 120;
    g_oct = 4;
    g_dur = 4;
    return 0;
}
void music_step()
{
    if (g_note >= g_nnotes || g_now < g_note_next) return;
    const Note &n = g_notes[g_note++];
    if (n.hz) jx::sound::tone(n.hz, (uint16_t)(n.ms > 20 ? n.ms - 10 : n.ms));
    g_note_next = g_now + n.ms;
    if (g_note >= g_nnotes && g_mloop) g_note = 0;
}
bool music_busy() { return g_note < g_nnotes || g_now < g_note_next; }

// ---------------------------------------------------------------------------------------------------------------
// buttons, accelerometer, compass, time
bool button_down(int b)
{
    Runtime &R = *g_rt;
    return R.key_down(Runtime::key_index(b ? 'b' : 'a')) || R.key_down(Runtime::key_index(b ? '/' : ','));
}
void accel(int v[3])
{
    v[0] = v[1] = 0;
    v[2] = -1024;
    if (!g_rt->imu_on_) return;
    float a[3] = {0, 0, 0}, t = 0;
    port_imu_read(a, &t);
    // micro:bit axes with the screen facing up: x right, y towards you, z down into the table
    v[0] = (int)floorf(a[0] * 1024);
    v[1] = (int)floorf(-a[1] * 1024);
    v[2] = (int)floorf(-a[2] * 1024);
}
int gesture_now()
{
    int a[3];
    accel(a);
    float g = sqrtf((float)a[0] * a[0] + (float)a[1] * a[1] + (float)a[2] * a[2]);
    if (g > 2500) return 0;
    if (g < 300) return 1;
    if (a[2] < -800) return 2;
    if (a[2] > 800) return 3;
    if (a[0] < -600) return 4;
    if (a[0] > 600) return 5;
    if (a[1] < -600) return 6;
    if (a[1] > 600) return 7;
    return 2;
}
int gesture_arg(lua_State *L)
{
    const char *n = luaL_checkstring(L, 1);
    for (int i = 0; i < 8; ++i)
        if (!strcmp(n, kGestures[i])) return i;
    luaL_error(L, "unknown gesture '%s'", n);
}
int axis(lua_State *L, int i)
{
    int a[3];
    accel(a);
    lua_pushinteger(L, a[i]);
    return 1;
}
int a_x(lua_State *L) { return axis(L, 0); }
int a_y(lua_State *L) { return axis(L, 1); }
int a_z(lua_State *L) { return axis(L, 2); }
int a_values(lua_State *L)
{
    int a[3];
    accel(a);
    new_list(L, 3);
    for (int i = 0; i < 3; ++i) {
        lua_pushinteger(L, a[i]);
        lua_rawseti(L, -2, i);
    }
    set_n(L, -1, 3);
    return 1;
}
int a_gesture(lua_State *L)
{
    lua_pushstring(L, kGestures[gesture_now()]);
    return 1;
}
int a_is_gesture(lua_State *L)
{
    lua_pushboolean(L, gesture_arg(L) == gesture_now());
    return 1;
}
int a_was_gesture(lua_State *L)
{
    int i = gesture_arg(L);
    lua_pushboolean(L, (g_gest_seen >> i) & 1);
    g_gest_seen &= (uint16_t)~(1u << i);
    return 1;
}
int btn(lua_State *L) { return (int)lua_tointeger(L, lua_upvalueindex(1)); }
int b_is_pressed(lua_State *L)
{
    lua_pushboolean(L, button_down(btn(L)));
    return 1;
}
int b_get_presses(lua_State *L)
{
    int b = btn(L);
    lua_pushinteger(L, g_presses[b]);
    g_presses[b] = 0;
    return 1;
}
int b_was_pressed(lua_State *L)
{
    int b = btn(L);
    lua_pushboolean(L, g_presses[b] > 0);
    g_presses[b] = 0;
    return 1;
}
int c_heading(lua_State *L) { luaL_error(L, "compass: the Cardputer has no compass"); }
int c_noop(lua_State *) { return 0; }
int c_false(lua_State *L)
{
    lua_pushboolean(L, 0);
    return 1;
}
int f_sleep(lua_State *L)
{
    double ms = lua_isnoneornil(L, 1) ? 0 : check_num(L, 1, "sleep()");
    lua_pushnumber(L, ms < 0 ? 0 : ms);
    return lua_yield(L, 1);
}
int f_sleep_s(lua_State *L)
{
    double s = check_num(L, 1, "sleep()");
    lua_pushnumber(L, s < 0 ? 0 : s * 1000);
    return lua_yield(L, 1);
}
// once per loop pass: every 64 passes the program gives the game loop a turn
int f_loop(lua_State *L)
{
    if (++g_iter < 64) return 0;
    g_iter = 0;
    lua_pushinteger(L, 0);
    return lua_yield(L, 1);
}
int f_running_time(lua_State *L)
{
    lua_pushnumber(L, floor(g_now));
    return 1;
}
int f_time_s(lua_State *L)
{
    lua_pushnumber(L, floor(g_now / 1000));
    return 1;
}
int f_ticks_diff(lua_State *L)
{
    lua_pushnumber(L, check_num(L, 1, "ticks_diff()") - check_num(L, 2, "ticks_diff()"));
    return 1;
}
int f_temperature(lua_State *L)
{
    float a[3], t = 24;
    if (g_rt->imu_on_) port_imu_read(a, &t);
    lua_pushinteger(L, (int)floorf(t - 3));   // the sensor sits a little above room temperature
    return 1;
}
int f_panic(lua_State *L)
{
    push_str(L, 1);
    luaL_error(L, "panic %s", lua_tostring(L, -1));
}
int f_reset(lua_State *L) { luaL_error(L, "reset() is not supported on Moth OS"); }

// ---------------------------------------------------------------------------------------------------------------
// mb: the game loop's side (microbit.luau)
// mb.tick(dt): time, buttons, gesture, the display animation and the music
int mb_tick(lua_State *L)
{
    g_now += luaL_checknumber(L, 1) * 1000;
    for (int b = 0; b < 2; ++b) {
        bool d = button_down(b);
        if (d && !g_prev[b]) g_presses[b]++;
        g_prev[b] = d;
    }
    int g = gesture_now();
    if (g != g_gest) {
        g_gest = g;
        g_gest_seen |= (uint16_t)(1u << g);
    }
    anim_step(L);
    music_step();
    g_iter = 0;
    return 0;
}
// mb.wake(yielded) -> what the program waits for: a time (ms), -1 (the display) or -2 (the music)
int mb_wake(lua_State *L)
{
    double v = lua_isnumber(L, 1) ? lua_tonumber(L, 1) : 0;
    lua_pushnumber(L, v < 0 ? v : g_now + v);
    return 1;
}
int mb_due(lua_State *L)
{
    double w = luaL_checknumber(L, 1);
    lua_pushboolean(L, w == -1 ? g_anim.kind == kNone : w == -2 ? !music_busy() : g_now >= w);
    return 1;
}
void rect(Runtime &R, int x, int y, int w, int h, uint32_t rgb)
{
    if (R.nhud_ >= Runtime::kHudItems) return;
    Runtime::HudItem &it = R.hud_[R.nhud_++];
    it.x = (int16_t)x;
    it.y = (int16_t)y;
    it.w = (int16_t)w;
    it.h = (int16_t)h;
    it.frac = 1;
    it.color = it.back = jx::hex(rgb);
    it.kind = 1;
    it.font = 0;
    it.str = 0;
}
// mb.draw(ended): 5 x 5 cells of 18 px, 4 px apart, centred at the top (brightness 1-9 = dim to bright red);
// "A" / "B" light up while held
int mb_draw(lua_State *L)
{
    Runtime &R = *g_rt;
    const int cell = 18, gap = 4, size = cell * 5 + gap * 4, x0 = (240 - size) / 2, y0 = 6;
    rect(R, x0 - 6, y0 - 6, size + 12, size + 12, 0x101010);
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 5; ++x) {
            int v = g_on ? g_led[y * 5 + x] : 0;
            uint32_t c = v ? ((uint32_t)(60 + v * 21.6f) << 16) | ((uint32_t)(v * 3) << 8) : 0x2A0A0A;
            rect(R, x0 + x * (cell + gap), y0 + y * (cell + gap), cell, cell, c);
        }
    hud_push_text(6, 4, "A", 1, jx::hex(button_down(0) ? 0xFFB15C : 0x8E9391), 2);
    hud_push_text(224, 4, "B", 1, jx::hex(button_down(1) ? 0xFFB15C : 0x8E9391), 2);
    if (lua_toboolean(L, 1)) hud_push_text(4, 120, "Program ended", 13, jx::hex(0x8E9391), 1);
    return 0;
}

void set_fns(lua_State *L, const luaL_Reg *r)
{
    for (; r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
}
void global_lib(lua_State *L, const char *name, const luaL_Reg *r)
{
    lua_newtable(L);
    set_fns(L, r);
    lua_setglobal(L, name);
}
// a metatable whose __index is a table of methods; left on the stack
void method_mt(lua_State *L, const luaL_Reg *methods)
{
    lua_newtable(L);
    lua_newtable(L);
    set_fns(L, methods);
    lua_setreadonly(L, -1, 1);
    lua_setfield(L, -2, "__index");
}
void push_list_mt(lua_State *L)
{
    if (!g_list_mt) {
        static const luaL_Reg m[] = {{"append", l_append},   {"extend", l_extend}, {"pop", l_pop},     {"insert", l_insert},
                                     {"index", l_index},     {"remove", l_remove}, {"count", l_count}, {"clear", l_clear},
                                     {"reverse", l_reverse}, {"sort", l_sort},     {"copy", l_copy},   {nullptr, nullptr}};
        method_mt(L, m);
        lua_setreadonly(L, -1, 1);
        g_list_mt = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    lua_getref(L, g_list_mt);
}
void push_img_mt(lua_State *L)
{
    if (!g_img_mt) {
        static const luaL_Reg m[] = {{"width", i_width},         {"height", i_height},         {"get_pixel", i_get_pixel},
                                     {"set_pixel", i_set_pixel}, {"fill", i_fill},             {"copy", i_copy},
                                     {"invert", i_invert},       {"shift_left", i_shift_left}, {"shift_right", i_shift_right},
                                     {"shift_up", i_shift_up},   {"shift_down", i_shift_down}, {nullptr, nullptr}};
        method_mt(L, m);
        lua_pushcfunction(L, i_tostring, "Image.__tostring");
        lua_setfield(L, -2, "__tostring");
        lua_setreadonly(L, -1, 1);
        g_img_mt = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    lua_getref(L, g_img_mt);
}

// What mb.open can make. Every name costs script memory (a function, its name, a table slot: ~110 bytes), so the
// converted program opens only the names it uses (microbit.ts lists them on its first line).
const luaL_Reg kFuncs[] = {
    {"str", f_str},           {"int", f_int},            {"float", f_float},          {"bool", f_truthy},
    {"abs", f_abs},           {"round", f_round},        {"min", f_min},              {"max", f_max},
    {"sum", f_sum},           {"len", f_len},            {"range", f_range},          {"sleep", f_sleep},
    {"running_time", f_running_time}, {"temperature", f_temperature}, {"panic", f_panic}, {"reset", f_reset},
    {"__str", f_str},         {"__list", f_list},       {"__get", f_get},          {"__set", f_set},            {"__add", f_add},
    {"__mul", f_mul},         {"__div", f_div},          {"__floordiv", f_floordiv},  {"__mod", f_mod},
    {"__in", f_in},           {"__truthy", f_truthy},    {"__iter_of", f_iter_of},    {"__enumerate", f_enumerate},
    {"__loop", f_loop},       {"__sleep_s", f_sleep_s},  {"__time_s", f_time_s},      {"__ticks_diff", f_ticks_diff},
    {nullptr, nullptr}};
const luaL_Reg kDisplay[] = {{"show", d_show},           {"scroll", d_scroll}, {"clear", d_clear},
                             {"set_pixel", d_set_pixel}, {"get_pixel", d_get_pixel}, {"on", d_on},
                             {"off", d_off},             {"is_on", d_is_on},   {"read_light_level", d_light},
                             {nullptr, nullptr}};
const luaL_Reg kAccel[] = {{"get_x", a_x},     {"get_y", a_y},          {"get_z", a_z},
                           {"get_values", a_values}, {"current_gesture", a_gesture}, {"is_gesture", a_is_gesture},
                           {"was_gesture", a_was_gesture}, {nullptr, nullptr}};
const luaL_Reg kCompass[] = {{"heading", c_heading}, {"calibrate", c_noop}, {"is_calibrated", c_false}, {nullptr, nullptr}};
const luaL_Reg kRandom[] = {{"randint", r_randint}, {"randrange", r_randrange}, {"random", r_random},
                            {"uniform", r_uniform}, {"choice", r_choice},       {"seed", r_seed},
                            {nullptr, nullptr}};
const luaL_Reg kMusic[] = {{"play", m_play},           {"pitch", m_pitch}, {"stop", m_stop},
                           {"set_tempo", m_set_tempo}, {"reset", m_reset}, {nullptr, nullptr}};
const struct {
    const char *name;
    const luaL_Reg *fns;
} kLibs[] = {{"display", kDisplay}, {"accelerometer", kAccel}, {"compass", kCompass}, {"random", kRandom}, {"music", kMusic}};

// the library table `lib` in the calling thread's (writable) globals, made if it is not there yet; left on the stack
void lib_table(lua_State *L, const char *lib)
{
    lua_getglobal(L, lib);
    if (lua_istable(L, -1)) return;
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, lib);
}
// one member of a library ("display.show", "music.BA_DING", "button_a.was_pressed"), or a whole library ("display")
bool open_member(lua_State *L, const char *lib, const char *fn)
{
    bool button = !strcmp(lib, "button_a") || !strcmp(lib, "button_b");
    const luaL_Reg *fns = nullptr;
    for (auto &l : kLibs)
        if (!strcmp(l.name, lib)) fns = l.fns;
    if (!fns && !button) return false;
    static const luaL_Reg kBtn[] = {{"is_pressed", b_is_pressed}, {"was_pressed", b_was_pressed},
                                    {"get_presses", b_get_presses}, {nullptr, nullptr}};
    if (button) fns = kBtn;
    bool found = false;
    lib_table(L, lib);
    for (const luaL_Reg *r = fns; r->name; ++r)
        if (!fn || !strcmp(r->name, fn)) {
            if (button) lua_pushinteger(L, lib[7] == 'b');
            lua_pushcclosure(L, r->func, r->name, button ? 1 : 0);
            lua_setfield(L, -2, r->name);
            found = true;
        }
    if (fns == kMusic)
        for (const Named &t : kTunes)
            if (!fn || !strcmp(t.name, fn)) {
                lua_pushstring(L, t.rows);
                lua_setfield(L, -2, t.name);
                found = true;
            }
    lua_pop(L, 1);
    return found;
}
// makes one name in the calling thread's (writable) globals; false if the name is unknown
bool open_name(lua_State *L, char *n)
{
    if (char *dot = strchr(n, '.')) {
        *dot = 0;
        return open_member(L, n, dot + 1);
    }
    for (const luaL_Reg *r = kFuncs; r->name; ++r)
        if (!strcmp(r->name, n)) {
            lua_pushcfunction(L, r->func, r->name);
            lua_setglobal(L, n);
            return true;
        }
    if (!strcmp(n, "Image")) {   // a call makes one, Image.NAME is a built-in one
        lua_newtable(L);
        lua_newtable(L);
        lua_pushcfunction(L, img_call, "Image");
        lua_setfield(L, -2, "__call");
        lua_pushcfunction(L, img_builtin, "Image.__index");
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_setglobal(L, n);
        return true;
    }
    if (!strcmp(n, "__print")) {   // Python's print: joins its arguments with spaces, the VM's own print shows them
        lua_getglobal(L, "print");
        lua_pushcclosure(L, f_print, "__print", 1);
        lua_setglobal(L, n);
        return true;
    }
    return open_member(L, n, nullptr);
}
// mb.open("display.show Image __get ..."): the names the program uses, split by spaces
int mb_open_names(lua_State *L)
{
    const char *p = luaL_checkstring(L, 1);
    while (*p) {
        while (*p == ' ') p++;
        const char *e = p;
        while (*e && *e != ' ') e++;
        if (e > p) {
            char name[40];
            size_t n = (size_t)(e - p) < sizeof name - 1 ? (size_t)(e - p) : sizeof name - 1;
            memcpy(name, p, n);
            name[n] = 0;
            char work[40];
            memcpy(work, name, n + 1);
            if (!open_name(L, work)) luaL_error(L, "mb.open: unknown name '%s'", name);
        }
        p = e;
    }
    return 0;
}

}  // namespace

void mb_open(lua_State *L)
{
    memset(g_led, 0, sizeof g_led);
    g_on = true;
    g_now = 0;
    g_iter = 0;
    g_presses[0] = g_presses[1] = 0;
    g_prev[0] = g_prev[1] = false;
    g_gest = 2;
    g_gest_seen = 0;
    g_anim = Anim{};
    g_nnotes = g_note = 0;
    g_note_next = 0;
    g_oct = 4, g_ticks = 4, g_dur = 4, g_bpm = 120;
    g_list_mt = g_img_mt = 0;   // a new VM: made again when needed
    g_rng = 0x9E3779B9u ^ (uint32_t)port_heap_free() ^ (g_rt->now_ms_ << 7);
    if (!g_rng) g_rng = 1;
    static const luaL_Reg mbf[] = {{"open", mb_open_names}, {"tick", mb_tick}, {"wake", mb_wake},
                                   {"due", mb_due},         {"draw", mb_draw}, {nullptr, nullptr}};
    global_lib(L, "mb", mbf);
}

}  // namespace studio::game
