// The runtime of Scratch projects converted by Moth Link (pc/src/convert/scratch.ts), in C because the same code in
// Luau took about 45 KB of script memory (Luau functions cost ~3x their bytecode), more than a game gets.
//
// game.json "scratch": true makes one global, `scratch`. The converted main.luau starts with
//   local R = scratch.open("move go wait ...")
// which returns a table with only the functions the project uses (each costs ~110 bytes of script memory), plus:
//   R.vars, R.lists        the stage's variables and lists (by name)
// and main.luau fills in R.backdrops ({name, colour} each), R.stage and R.monitors.
//
// Sprites are Luau tables {name, x, y, dir, size, visible, style, costume, costumes = {{name, w, h, cx, cy, sheet
// index}, ...}, v = variables, l = lists, say}. Every Scratch script is a coroutine. R.update(dt) resumes each one
// once per frame, the way Scratch does: a script runs until its next wait, loop end or broadcast-and-wait.
// Waiting (wait, glide, broadcast and wait) is a yield with the wake-up condition kept in the thread's record, so
// nothing is resumed before it is due.
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <initializer_list>

#include "game_port.h"
#include "game_rt.h"
#include "jx_core.h"
#include "jx_gfx.h"
#include "lua.h"
#include "lualib.h"

namespace studio::game {
namespace {

constexpr double kK = 0.375, kX0 = 120, kY0 = 67.5;
constexpr double kPi = 3.14159265358979323846;   // stage 480 x 360 -> 180 x 135 pixels, centred

int g_R = LUA_NOREF;   // the table scratch.open returned
double g_now = 0, g_timer0 = 0;
int g_backdrop = 1;
uint32_t g_rng = 0x2545F491u;

// case-insensitive compares (ASCII; MSVC has no strcasecmp)
int ci_ncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[i]);
        if (x != y || !x) return x - y;
    }
    return 0;
}
int ci_cmp(const char *a, const char *b) { return ci_ncmp(a, b, (size_t)-1); }
bool is(lua_State *L, int i, const char *s)
{
    const char *t = lua_type(L, i) == LUA_TSTRING ? lua_tostring(L, i) : nullptr;
    return t && !strcmp(t, s);
}

uint32_t rnd()
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}
double rnd01() { return (rnd() >> 8) * (1.0 / 16777216.0); }

// ---- values: Scratch mixes numbers, strings and booleans ----------------------------------------------------------
bool parse_num(const char *s, double *out)
{
    while (*s == ' ' || *s == '\t' || *s == '\n') ++s;
    if (!*s) return false;
    char *end;
    double d = strtod(s, &end);
    if (end == s) return false;
    while (*end == ' ' || *end == '\t' || *end == '\n') ++end;
    if (*end) return false;
    *out = d;
    return true;
}
// a strict number: real numbers, and strings that are all number
bool as_num(lua_State *L, int i, double *out)
{
    int t = lua_type(L, i);
    if (t == LUA_TNUMBER) return *out = lua_tonumber(L, i), true;
    if (t == LUA_TSTRING) return parse_num(lua_tostring(L, i), out);
    return false;
}
double num(lua_State *L, int i)
{
    double d;
    if (as_num(L, i, &d)) return isnan(d) ? 0 : d;
    if (lua_type(L, i) == LUA_TBOOLEAN) return lua_toboolean(L, i);
    return 0;
}
const char *fmt_num(double d, char *buf, size_t cap)
{
    if (isnan(d)) return "NaN";
    if (isinf(d)) return d > 0 ? "Infinity" : "-Infinity";
    if (d == floor(d) && fabs(d) < 1e15) snprintf(buf, cap, "%.0f", d);
    else {
        snprintf(buf, cap, "%.15g", d);
        if (strtod(buf, nullptr) != d) snprintf(buf, cap, "%.17g", d);
    }
    return buf;
}
// any value as text (buf holds numbers)
const char *str(lua_State *L, int i, char *buf, size_t cap)
{
    switch (lua_type(L, i)) {
    case LUA_TSTRING: return lua_tostring(L, i);
    case LUA_TNUMBER: return fmt_num(lua_tonumber(L, i), buf, cap);
    case LUA_TBOOLEAN: return lua_toboolean(L, i) ? "true" : "false";
    default: return "";
    }
}
void push_str(lua_State *L, int i)
{
    char buf[40];
    lua_pushstring(L, str(L, i, buf, sizeof buf));
}
bool truthy(lua_State *L, int i)
{
    int t = lua_type(L, i);
    if (t == LUA_TBOOLEAN) return lua_toboolean(L, i);
    if (t == LUA_TNUMBER) return lua_tonumber(L, i) != 0;
    if (t != LUA_TSTRING) return false;
    const char *s = lua_tostring(L, i);
    return *s && strcmp(s, "0") && ci_cmp(s, "false");
}
int cmp(lua_State *L, int a, int b)
{
    double x, y;
    if (as_num(L, a, &x) && as_num(L, b, &y)) return x < y ? -1 : x > y ? 1 : 0;
    char b1[40], b2[40];
    return ci_cmp(str(L, a, b1, sizeof b1), str(L, b, b2, sizeof b2));
}

int f_n(lua_State *L) { return lua_pushnumber(L, num(L, 1)), 1; }
int f_s(lua_State *L) { return push_str(L, 1), 1; }
int f_b(lua_State *L) { return lua_pushboolean(L, truthy(L, 1)), 1; }
int f_eq(lua_State *L) { return lua_pushboolean(L, cmp(L, 1, 2) == 0), 1; }
int f_lt(lua_State *L) { return lua_pushboolean(L, cmp(L, 1, 2) < 0), 1; }
int f_rand(lua_State *L)
{
    double a = num(L, 1), b = num(L, 2);
    if (a > b) { double t = a; a = b; b = t; }
    // Scratch: "1.0" typed as text picks decimals; a number has no such mark (and formatting a huge one is slow)
    auto dotted = [&](int i) { return lua_type(L, i) == LUA_TSTRING && strchr(lua_tostring(L, i), '.') != nullptr; };
    bool ints = a == floor(a) && b == floor(b) && !dotted(1) && !dotted(2);
    double span = b - a + 1;   // more than 32 bits (or infinite) cannot go through a uint32_t: % 0 / overflow
    if (ints && span <= 4294967295.0) lua_pushnumber(L, a + (double)(rnd() % (uint32_t)span));
    else if (ints) lua_pushnumber(L, fmin(b, floor(a + rnd01() * span)));
    else lua_pushnumber(L, a + rnd01() * (b - a));
    return 1;
}
int f_mod(lua_State *L)
{
    double a = num(L, 1), b = num(L, 2);
    lua_pushnumber(L, a - floor(a / b) * b);
    return 1;
}
int f_letter(lua_State *L)
{
    char buf[40];
    const char *s = str(L, 2, buf, sizeof buf);
    int i = (int)floor(num(L, 1));
    if (i >= 1 && i <= (int)strlen(s)) lua_pushlstring(L, s + i - 1, 1);
    else lua_pushstring(L, "");
    return 1;
}
int f_has(lua_State *L)
{
    char b1[40], b2[40];
    const char *h = str(L, 1, b1, sizeof b1), *n = str(L, 2, b2, sizeof b2);
    size_t ln = strlen(n);
    bool found = ln == 0;
    for (const char *p = h; *p && !found; ++p) found = !ci_ncmp(p, n, ln);
    lua_pushboolean(L, found);
    return 1;
}
int f_math(lua_State *L)
{
    const char *op = luaL_checkstring(L, 1);
    double x = num(L, 2), r;
    const double rad = kPi / 180;
    if (!strcmp(op, "abs")) r = fabs(x);
    else if (!strcmp(op, "floor")) r = floor(x);
    else if (!strcmp(op, "ceiling")) r = ceil(x);
    else if (!strcmp(op, "sqrt")) r = sqrt(x);
    else if (!strcmp(op, "sin")) r = round(sin(x * rad) * 1e10) / 1e10;
    else if (!strcmp(op, "cos")) r = round(cos(x * rad) * 1e10) / 1e10;
    else if (!strcmp(op, "tan")) r = tan(x * rad);
    else if (!strcmp(op, "asin")) r = asin(x) / rad;
    else if (!strcmp(op, "acos")) r = acos(x) / rad;
    else if (!strcmp(op, "atan")) r = atan(x) / rad;
    else if (!strcmp(op, "ln")) r = log(x);
    else if (!strcmp(op, "log")) r = log10(x);
    else if (!strcmp(op, "e ^")) r = exp(x);
    else if (!strcmp(op, "10 ^")) r = pow(10, x);
    else r = x;
    lua_pushnumber(L, r);
    return 1;
}

// ---- lists (Luau arrays, 1-based like Scratch); an index may be a number, "last", "random" or "any" ----------------
int index_of(lua_State *L, int list, int i, int extra)
{
    int n = (int)lua_objlen(L, list);
    if (lua_type(L, i) == LUA_TSTRING) {
        const char *s = lua_tostring(L, i);
        if (!strcmp(s, "last")) return n + extra;
        if (!strcmp(s, "random") || !strcmp(s, "any")) return n + extra > 0 ? 1 + (int)(rnd() % (uint32_t)(n + extra)) : 1;
    }
    return (int)floor(num(L, i));
}
int f_item(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    int i = index_of(L, 1, 2, 0);
    lua_rawgeti(L, 1, i);
    if (lua_isnil(L, -1)) lua_pushstring(L, "");
    return 1;
}
int f_listtext(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    int n = (int)lua_objlen(L, 1);
    bool single = true;
    char buf[40];
    for (int i = 1; i <= n && single; ++i) {
        lua_rawgeti(L, 1, i);
        single = strlen(str(L, -1, buf, sizeof buf)) == 1;
        lua_pop(L, 1);
    }
    // a Luau buffer, not std::string: errors are longjmps here (LUA_USE_LONGJMP), which skip C++ destructors, so an
    // out-of-memory error while building the text would leak the string's heap block. The buffer's stack slot must
    // stay at the top (or just below the value luaL_addvalue adds) whenever text is added.
    luaL_Strbuf b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        if (i > 1 && !single) luaL_addchar(&b, ' ');
        lua_rawgeti(L, 1, i);
        if (lua_type(L, -1) == LUA_TSTRING) {
            luaL_addvalue(&b);   // pops it
        } else {
            const char *s = str(L, -1, buf, sizeof buf);   // buf or a literal
            lua_pop(L, 1);
            luaL_addstring(&b, s);
        }
    }
    luaL_pushresult(&b);
    return 1;
}
int f_find(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    int n = (int)lua_objlen(L, 1);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, i);
        bool same = cmp(L, -1, 2) == 0;
        lua_pop(L, 1);
        if (same) return lua_pushinteger(L, i), 1;
    }
    lua_pushinteger(L, 0);
    return 1;
}
void list_remove(lua_State *L, int t, int i)
{
    int n = (int)lua_objlen(L, t);
    if (i < 1 || i > n) return;
    for (int k = i; k < n; ++k) {
        lua_rawgeti(L, t, k + 1);
        lua_rawseti(L, t, k);
    }
    lua_pushnil(L);
    lua_rawseti(L, t, n);
}
void list_insert(lua_State *L, int t, int i, int v)
{
    int n = (int)lua_objlen(L, t);
    if (i < 1 || i > n + 1) return;
    for (int k = n; k >= i; --k) {
        lua_rawgeti(L, t, k);
        lua_rawseti(L, t, k + 1);
    }
    lua_pushvalue(L, v);
    lua_rawseti(L, t, i);
}
int f_del(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    if (lua_type(L, 2) == LUA_TSTRING && is(L, 2, "all")) {
        lua_cleartable(L, 1);
        return 0;
    }
    list_remove(L, 1, index_of(L, 1, 2, 0));
    return 0;
}
int f_ins(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    list_insert(L, 1, index_of(L, 1, 2, 1), 3);
    return 0;
}
int f_rep(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    int i = index_of(L, 1, 2, 0);
    if (i >= 1 && i <= (int)lua_objlen(L, 1)) {
        lua_pushvalue(L, 3);
        lua_rawseti(L, 1, i);
    }
    return 0;
}

// ---- R and its hidden tables ---------------------------------------------------------------------------------------
void push_R(lua_State *L)
{
    lua_getref(L, g_R);
    if (!lua_istable(L, -1)) luaL_error(L, "scratch: call scratch.open first");
}
// R[name] (a hidden table: _sprites, _hats, _threads) on the stack
void push_hidden(lua_State *L, const char *name)
{
    push_R(L);
    lua_rawgetfield(L, -1, name);
    lua_remove(L, -2);
}
double getn(lua_State *L, int t, const char *k)
{
    lua_rawgetfield(L, t, k);
    double d = num(L, -1);
    lua_pop(L, 1);
    return d;
}
void setn(lua_State *L, int t, const char *k, double v)
{
    if (t < 0) t = lua_gettop(L) + t + 1;
    lua_pushnumber(L, v);
    lua_rawsetfield(L, t, k);
}
bool getb(lua_State *L, int t, const char *k)
{
    lua_rawgetfield(L, t, k);
    bool b = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return b;
}
// the sprite called `name` (a string at index i) on the stack, or nothing pushed and false
bool push_sprite_named(lua_State *L, int i)
{
    char buf[40];
    const char *name = str(L, i, buf, sizeof buf);
    if (!strcmp(name, "_stage_")) {
        push_R(L);
        lua_rawgetfield(L, -1, "stage");
        lua_remove(L, -2);
        if (lua_istable(L, -1)) return true;
        lua_pop(L, 1);
        return false;
    }
    push_hidden(L, "_sprites");
    int n = (int)lua_objlen(L, -1);
    for (int k = 1; k <= n; ++k) {
        lua_rawgeti(L, -1, k);
        lua_rawgetfield(L, -1, "name");
        bool same = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), name);
        lua_pop(L, 1);
        if (same) {
            lua_remove(L, -2);
            return true;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return false;
}

// ---- sprites ---------------------------------------------------------------------------------------------------------
int f_sprite(lua_State *L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_newtable(L);
    lua_rawsetfield(L, 1, "v");
    lua_newtable(L);
    lua_rawsetfield(L, 1, "l");
    lua_pushstring(L, "");
    lua_rawsetfield(L, 1, "say");
    if (!getb(L, 1, "stage")) {
        push_hidden(L, "_sprites");
        lua_pushvalue(L, 1);
        lua_rawseti(L, -2, (int)lua_objlen(L, -2) + 1);
        lua_pop(L, 1);
    }
    lua_settop(L, 1);
    return 1;
}
void go(lua_State *L, int S, double x, double y)
{
    setn(L, S, "x", fmin(fmax(x, -280), 280));
    setn(L, S, "y", fmin(fmax(y, -220), 220));
}
int f_go(lua_State *L) { return go(L, 1, num(L, 2), num(L, 3)), 0; }
void set_dir(lua_State *L, int S, double d)
{
    d = fmod(d, 360);
    if (d < 0) d += 360;
    setn(L, S, "dir", d > 180 ? d - 360 : d);
}
int f_dir(lua_State *L) { return set_dir(L, 1, num(L, 2)), 0; }
int f_move(lua_State *L)
{
    double r = (90 - getn(L, 1, "dir")) * kPi / 180, d = num(L, 2);
    go(L, 1, getn(L, 1, "x") + d * cos(r), getn(L, 1, "y") + d * sin(r));
    return 0;
}
int f_to(lua_State *L)
{
    if (lua_type(L, 2) == LUA_TSTRING && is(L, 2, "_random_"))
        return go(L, 1, (double)(int)(rnd() % 481) - 240, (double)(int)(rnd() % 361) - 180), 0;
    if (push_sprite_named(L, 2)) go(L, 1, getn(L, -1, "x"), getn(L, -1, "y"));
    return 0;
}
int f_towards(lua_State *L)
{
    if (!push_sprite_named(L, 2)) return 0;
    double dx = getn(L, -1, "x") - getn(L, 1, "x"), dy = getn(L, -1, "y") - getn(L, 1, "y");
    if (dx || dy) set_dir(L, 1, 90 - atan2(dy, dx) * 180 / kPi);
    return 0;
}
int f_dist(lua_State *L)
{
    if (!push_sprite_named(L, 2)) return lua_pushnumber(L, 10000), 1;
    double dx = getn(L, -1, "x") - getn(L, 1, "x"), dy = getn(L, -1, "y") - getn(L, 1, "y");
    lua_pushnumber(L, sqrt(dx * dx + dy * dy));
    return 1;
}
// a costume tuple {name, w, h, cx, cy, index} of sprite S (stack index), pushed; false (nothing pushed) if none
bool push_costume(lua_State *L, int S)
{
    lua_rawgetfield(L, S, "costumes");
    if (!lua_istable(L, -1)) return lua_pop(L, 1), false;
    lua_rawgeti(L, -1, (int)getn(L, S, "costume"));
    lua_remove(L, -2);
    if (lua_istable(L, -1)) return true;
    lua_pop(L, 1);
    return false;
}
double tup(lua_State *L, int t, int k)
{
    lua_rawgeti(L, t, k);
    double d = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return d;
}
// how much bigger than its costumes in the sheet a sprite is drawn: size / size0 (the size they were drawn at)
double scale(lua_State *L, int S)
{
    double s0 = getn(L, S, "size0"), s = getn(L, S, "size");
    if (s0 <= 0) return 1;
    double k = s / s0;
    return k < 0.05 ? 0.05 : k > 8 ? 8 : k;
}
// left, bottom, right, top in stage units
void box(lua_State *L, int S, double b[4])
{
    double x = getn(L, S, "x"), y = getn(L, S, "y");
    if (!push_costume(L, S)) {
        b[0] = b[2] = x;
        b[1] = b[3] = y;
        return;
    }
    int c = lua_gettop(L);
    double sc = scale(L, S) / kK;
    double l = x - tup(L, c, 4) * sc, t = y + tup(L, c, 5) * sc;
    b[0] = l;
    b[1] = t - tup(L, c, 3) * sc;
    b[2] = l + tup(L, c, 2) * sc;
    b[3] = t;
    lua_pop(L, 1);
}
int f_touch(lua_State *L)
{
    if (!getb(L, 1, "visible")) return lua_pushboolean(L, false), 1;
    double a[4];
    box(L, 1, a);
    if (lua_type(L, 2) == LUA_TSTRING && is(L, 2, "_edge_"))
        return lua_pushboolean(L, a[0] < -240 || a[2] > 240 || a[1] < -180 || a[3] > 180), 1;
    if (!push_sprite_named(L, 2) || !getb(L, -1, "visible")) return lua_pushboolean(L, false), 1;
    double b[4];
    box(L, lua_gettop(L), b);
    lua_pushboolean(L, a[0] < b[2] && b[0] < a[2] && a[1] < b[3] && b[1] < a[3]);
    return 1;
}
int f_bounce(lua_State *L)
{
    double b[4];
    box(L, 1, b);
    double r = (90 - getn(L, 1, "dir")) * kPi / 180, dx = cos(r), dy = sin(r);
    double x = getn(L, 1, "x"), y = getn(L, 1, "y");
    if (b[0] < -240) dx = fabs(dx), x += -240 - b[0];
    else if (b[2] > 240) dx = -fabs(dx), x -= b[2] - 240;
    if (b[1] < -180) dy = fabs(dy), y += -180 - b[1];
    else if (b[3] > 180) dy = -fabs(dy), y -= b[3] - 180;
    setn(L, 1, "x", x);
    setn(L, 1, "y", y);
    set_dir(L, 1, 90 - atan2(dy, dx) * 180 / kPi);
    return 0;
}
// costume / backdrop choice: a number, a name, or "next ..." / "previous ..." / "random ..."
int pick(lua_State *L, int list, int cur, int v)
{
    int n = (int)lua_objlen(L, list);
    if (n == 0) return cur;
    double d;
    if (as_num(L, v, &d)) return (((int)floor(d) - 1) % n + n) % n + 1;
    char buf[40];
    const char *s = str(L, v, buf, sizeof buf);
    if (!strncmp(s, "next ", 5)) return cur % n + 1;
    if (!strncmp(s, "previous ", 9)) return (cur - 2 + n) % n + 1;
    if (!strncmp(s, "random ", 7)) return 1 + (int)(rnd() % (uint32_t)n);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, list, i);
        lua_rawgeti(L, -1, 1);
        bool same = lua_isstring(L, -1) && !strcmp(lua_tostring(L, -1), s);
        lua_pop(L, 2);
        if (same) return i;
    }
    return cur;
}
int f_costume(lua_State *L)
{
    lua_rawgetfield(L, 1, "costumes");
    if (lua_istable(L, -1)) setn(L, 1, "costume", pick(L, lua_gettop(L), (int)getn(L, 1, "costume"), 2));
    return 0;
}
int f_costumeof(lua_State *L)
{
    if (lua_type(L, 2) == LUA_TSTRING && is(L, 2, "name")) {
        if (!push_costume(L, 1)) return lua_pushstring(L, ""), 1;
        lua_rawgeti(L, -1, 1);
        return 1;
    }
    lua_rawgetfield(L, 1, "costume");
    return 1;
}
// moves sprite S (index 1) to position `pos` (1 = back) of the drawing order
void place(lua_State *L, int pos)
{
    push_hidden(L, "_sprites");
    int t = lua_gettop(L), n = (int)lua_objlen(L, t), at = 0;
    for (int i = 1; i <= n && !at; ++i) {
        lua_rawgeti(L, t, i);
        if (lua_rawequal(L, -1, 1)) at = i;
        lua_pop(L, 1);
    }
    if (!at) return lua_pop(L, 1);
    list_remove(L, t, at);
    if (pos < 1) pos = 1;
    if (pos > n) pos = n;
    list_insert(L, t, pos, 1);
    lua_pop(L, 1);
}
int f_layer(lua_State *L) { return place(L, lua_toboolean(L, 2) ? 1 << 20 : 1), 0; }
int f_layers(lua_State *L)
{
    push_hidden(L, "_sprites");
    int t = lua_gettop(L), n = (int)lua_objlen(L, t), at = 1;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, t, i);
        if (lua_rawequal(L, -1, 1)) at = i;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    place(L, at + (int)floor(num(L, 2)));
    return 0;
}
int f_say(lua_State *L)
{
    push_str(L, 2);
    lua_rawsetfield(L, 1, "say");
    return 0;
}

// ---- backdrops: R.backdrops = {{name, colour}, ...} -----------------------------------------------------------------
void start_hat(lua_State *L, int hat);
int f_backdrop(lua_State *L)
{
    push_R(L);
    lua_rawgetfield(L, -1, "backdrops");
    int bd = lua_gettop(L);
    if (!lua_istable(L, bd) || lua_objlen(L, bd) == 0) return 0;
    g_backdrop = pick(L, bd, g_backdrop, 1);
    lua_rawgeti(L, bd, g_backdrop);
    lua_rawgeti(L, -1, 1);
    int name = lua_gettop(L);
    push_hidden(L, "_hats");
    int hats = lua_gettop(L), n = (int)lua_objlen(L, hats);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, hats, i);
        int h = lua_gettop(L);
        lua_rawgetfield(L, h, "kind");
        lua_rawgetfield(L, h, "arg");
        bool go = is(L, -2, "backdrop") && lua_isstring(L, -1) && lua_rawequal(L, -1, name);
        lua_pop(L, 2);
        if (go) {
            start_hat(L, h);
            lua_pop(L, 1);
        }
        lua_settop(L, hats);
    }
    return 0;
}
int f_backdropof(lua_State *L)
{
    if (lua_type(L, 1) == LUA_TSTRING && is(L, 1, "name")) {
        push_R(L);
        lua_rawgetfield(L, -1, "backdrops");
        if (!lua_istable(L, -1)) return lua_pushstring(L, ""), 1;
        lua_rawgeti(L, -1, g_backdrop);
        if (!lua_istable(L, -1)) return lua_pushstring(L, ""), 1;
        lua_rawgeti(L, -1, 1);
        return 1;
    }
    lua_pushinteger(L, g_backdrop);
    return 1;
}
int f_of(lua_State *L)
{
    char buf[40];
    const char *prop = str(L, 2, buf, sizeof buf);
    if (!push_sprite_named(L, 1)) return lua_pushnumber(L, 0), 1;
    int o = lua_gettop(L);
    if (!strcmp(prop, "x position")) lua_rawgetfield(L, o, "x");
    else if (!strcmp(prop, "y position")) lua_rawgetfield(L, o, "y");
    else if (!strcmp(prop, "direction")) lua_rawgetfield(L, o, "dir");
    else if (!strcmp(prop, "costume #")) lua_rawgetfield(L, o, "costume");
    else if (!strcmp(prop, "size")) lua_rawgetfield(L, o, "size");
    else if (!strcmp(prop, "backdrop #")) lua_pushinteger(L, g_backdrop);
    else if (!strcmp(prop, "costume name")) {
        if (push_costume(L, o)) lua_rawgeti(L, -1, 1);
        else lua_pushstring(L, "");
    } else if (!strcmp(prop, "backdrop name")) {
        lua_settop(L, 0);
        lua_pushstring(L, "name");
        return f_backdropof(L);
    } else {
        lua_rawgetfield(L, o, "v");
        lua_rawgetfield(L, -1, prop);
        if (lua_isnil(L, -1)) {
            push_R(L);
            lua_rawgetfield(L, -1, "vars");
            lua_rawgetfield(L, -1, prop);
        }
        if (lua_isnil(L, -1)) lua_pushnumber(L, 0);
    }
    return 1;
}

// ---- scripts ------------------------------------------------------------------------------------------------------
// R.hat(S, kind, arg, f): kind "flag", "key", "msg" or "backdrop"
int f_hat(lua_State *L)
{
    luaL_checktype(L, 4, LUA_TFUNCTION);
    lua_createtable(L, 0, 4);
    lua_pushvalue(L, 1);
    lua_rawsetfield(L, -2, "S");
    lua_pushvalue(L, 2);
    lua_rawsetfield(L, -2, "kind");
    lua_pushvalue(L, 3);
    lua_rawsetfield(L, -2, "arg");
    lua_pushvalue(L, 4);
    lua_rawsetfield(L, -2, "f");
    push_hidden(L, "_hats");
    lua_pushvalue(L, -2);
    lua_rawseti(L, -2, (int)lua_objlen(L, -2) + 1);
    return 0;
}
// position in _threads of the record whose field `k` is the value at index v (0 if none)
int thread_pos(lua_State *L, int threads, const char *k, int v)
{
    int n = (int)lua_objlen(L, threads);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, threads, i);
        if (k) lua_rawgetfield(L, -1, k);
        bool same = lua_rawequal(L, -1, v);
        lua_pop(L, k ? 2 : 1);
        if (same) return i;
    }
    return 0;
}
// starts (or restarts) the hat at index `hat`; pushes its thread record
void start_hat(lua_State *L, int hat)
{
    if (hat < 0) hat = lua_gettop(L) + hat + 1;
    push_hidden(L, "_threads");
    int threads = lua_gettop(L), at;
    while ((at = thread_pos(L, threads, "h", hat)) != 0) list_remove(L, threads, at);
    lua_createtable(L, 0, 4);
    int rec = lua_gettop(L);
    lua_State *co = lua_newthread(L);
    lua_rawsetfield(L, rec, "co");
    lua_rawgetfield(L, hat, "f");
    lua_xmove(L, co, 1);
    lua_pushvalue(L, hat);
    lua_rawsetfield(L, rec, "h");
    lua_pushvalue(L, rec);
    lua_rawseti(L, threads, (int)lua_objlen(L, threads) + 1);
    lua_remove(L, threads);
}
// starts every "msg" hat for message m (index i); pushes the list of their records
void broadcast(lua_State *L, int i)
{
    char buf[40];
    const char *m = str(L, i, buf, sizeof buf);
    lua_newtable(L);
    int list = lua_gettop(L);
    push_hidden(L, "_hats");
    int hats = lua_gettop(L), n = (int)lua_objlen(L, hats);
    for (int k = 1; k <= n; ++k) {
        lua_rawgeti(L, hats, k);
        int h = lua_gettop(L);
        lua_rawgetfield(L, h, "kind");
        lua_rawgetfield(L, h, "arg");
        bool go = is(L, -2, "msg") && lua_isstring(L, -1) && !ci_cmp(lua_tostring(L, -1), m);
        lua_pop(L, 2);
        if (go) {
            start_hat(L, h);
            lua_rawseti(L, list, (int)lua_objlen(L, list) + 1);
        }
        lua_settop(L, hats);
    }
    lua_pop(L, 1);
}
int f_broadcast(lua_State *L) { return broadcast(L, 1), 0; }
// the record of the running thread L, pushed; false (nothing pushed) if L is a script that is no longer listed: it
// was stopped or restarted (a script that broadcasts its own message restarts itself, as in Scratch) and its old run
// ends at this wait. A script error if L is not a Scratch script at all.
bool push_me(lua_State *L)
{
    push_hidden(L, "_threads");
    int threads = lua_gettop(L);
    bool main = lua_pushthread(L);
    int at = thread_pos(L, threads, "co", lua_gettop(L));
    if (!at && main) luaL_error(L, "scratch: waiting works only inside a Scratch script");
    if (!at) return lua_settop(L, threads - 1), false;
    lua_rawgeti(L, threads, at);
    lua_replace(L, threads);
    lua_settop(L, threads);
    return true;
}
int f_broadcastwait(lua_State *L)
{
    broadcast(L, 1);
    if (!push_me(L)) return lua_settop(L, 0), lua_yield(L, 0);
    lua_pushvalue(L, -2);
    lua_rawsetfield(L, -2, "wl");
    lua_settop(L, 0);
    return lua_yield(L, 0);
}
int f_wait(lua_State *L)
{
    double t = num(L, 1);
    if (push_me(L)) setn(L, -1, "wk", g_now + t);
    lua_settop(L, 0);
    return lua_yield(L, 0);
}
int f_yield(lua_State *L) { return lua_settop(L, 0), lua_yield(L, 0); }
void glide(lua_State *L, int S, double t, double x, double y)
{
    if (!push_me(L)) return;
    lua_createtable(L, 7, 0);
    double v[7] = {getn(L, S, "x"), getn(L, S, "y"), x, y, g_now, t};
    for (int i = 0; i < 6; ++i) {
        lua_pushnumber(L, v[i]);
        lua_rawseti(L, -2, i + 1);
    }
    lua_pushvalue(L, S);
    lua_rawseti(L, -2, 7);
    lua_rawsetfield(L, -2, "gl");
}
int f_glide(lua_State *L)
{
    glide(L, 1, num(L, 2), num(L, 3), num(L, 4));
    lua_settop(L, 0);
    return lua_yield(L, 0);
}
int f_glideto(lua_State *L)
{
    double x, y;
    if (lua_type(L, 3) == LUA_TSTRING && is(L, 3, "_random_"))
        x = (double)(int)(rnd() % 481) - 240, y = (double)(int)(rnd() % 361) - 180;
    else if (push_sprite_named(L, 3)) x = getn(L, -1, "x"), y = getn(L, -1, "y");
    else return 0;
    glide(L, 1, num(L, 2), x, y);
    lua_settop(L, 0);
    return lua_yield(L, 0);
}
int f_stopall(lua_State *L)
{
    push_hidden(L, "_threads");
    lua_cleartable(L, -1);
    lua_settop(L, 0);
    return lua_yield(L, 0);
}
int f_stopothers(lua_State *L)
{
    push_hidden(L, "_threads");
    int threads = lua_gettop(L);
    for (int i = (int)lua_objlen(L, threads); i >= 1; --i) {
        lua_rawgeti(L, threads, i);
        int rec = lua_gettop(L);
        lua_rawgetfield(L, rec, "h");
        lua_rawgetfield(L, -1, "S");
        bool mine = lua_rawequal(L, -1, 1);
        lua_rawgetfield(L, rec, "co");
        bool me = lua_tothread(L, -1) == L;
        lua_settop(L, threads);
        if (mine && !me) list_remove(L, threads, i);
    }
    return 0;
}
int f_timer(lua_State *L) { return lua_pushnumber(L, g_now - g_timer0), 1; }
int f_resettimer(lua_State *) { return g_timer0 = g_now, 0; }

// Scratch key names -> the game's keys ("any": any letter, digit, arrow, space or enter)
int key_idx(const char *k)
{
    static const struct { const char *n; uint16_t base; } kNames[] = {
        {"space", ' '}, {"up arrow", ';'}, {"down arrow", '.'}, {"left arrow", ','}, {"right arrow", '/'},
        {"enter", jx::K_ENTER},
    };
    for (auto &e : kNames)
        if (!strcmp(e.n, k)) return Runtime::key_index(e.base);
    if (strlen(k) == 1) return Runtime::key_index((uint8_t)tolower((unsigned char)k[0]));
    return -1;
}
bool key_test(const char *k, bool pressed)
{
    const Runtime &R = *g_rt;
    auto test = [&](int i) { return i >= 0 && (pressed ? R.key_pressed(i) : R.key_down(i)); };
    if (strcmp(k, "any")) return test(key_idx(k));
    static const char kAny[] = " ;.,/abcdefghijklmnopqrstuvwxyz0123456789";
    for (const char *p = kAny; *p; ++p)
        if (test(Runtime::key_index((uint8_t)*p))) return true;
    return test(Runtime::key_index(jx::K_ENTER));
}
int f_key(lua_State *L)
{
    char buf[40];
    lua_pushboolean(L, key_test(str(L, 1, buf, sizeof buf), false));
    return 1;
}
int f_monitor(lua_State *L)
{
    push_R(L);
    lua_rawgetfield(L, -1, "monitors");
    int ms = lua_gettop(L);
    if (!lua_istable(L, ms)) return 0;
    for (int i = 1; i <= (int)lua_objlen(L, ms); ++i) {
        lua_rawgeti(L, ms, i);
        lua_rawgetfield(L, -1, "name");
        if (lua_rawequal(L, -1, 1)) {
            lua_pushboolean(L, lua_toboolean(L, 2));
            lua_rawsetfield(L, -3, "on");
        }
        lua_settop(L, ms);
    }
    return 0;
}
int f_start_project(lua_State *L)
{
    push_hidden(L, "_hats");
    int hats = lua_gettop(L), n = (int)lua_objlen(L, hats);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, hats, i);
        lua_rawgetfield(L, -1, "kind");
        bool flag = is(L, -1, "flag");
        lua_pop(L, 1);
        if (flag) start_hat(L, -1);
        lua_settop(L, hats);
    }
    return 0;
}

// ---- the frame: start key scripts, resume every script once, draw ---------------------------------------------------
void rect(int x, int y, int w, int h, uint32_t rgb)
{
    Runtime &R = *g_rt;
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
void sprite(int i, int x, int y, bool mirror, double sc)
{
    Runtime &R = *g_rt;
    const Runtime::Sprite *s = R.sprite(i);
    if (!s || R.nhud_ >= Runtime::kHudItems) return;
    int w = (int)lround(s->w * sc), hh = (int)lround(s->h * sc);
    if (w < 1 || hh < 1) return;
    if (x >= 240 || y >= 135 || x + w <= 0 || y + hh <= 0) return;
    Runtime::HudItem &h = R.hud_[R.nhud_++];
    h.x = (int16_t)x;
    h.y = (int16_t)y;
    h.w = (int16_t)w;
    h.h = (int16_t)hh;
    h.kind = 2;
    h.font = mirror ? 1 : 0;
    h.str = (uint16_t)i;
    h.color = h.back = 0;
    h.frac = 0;
}
void draw(lua_State *L)
{
    int top = lua_gettop(L);
    push_R(L);
    int R = lua_gettop(L);
    lua_rawgetfield(L, R, "backdrops");
    if (lua_istable(L, -1)) {
        lua_rawgeti(L, -1, g_backdrop);
        if (lua_istable(L, -1)) rect(30, 0, 180, 135, (uint32_t)tup(L, lua_gettop(L), 2));
    }
    lua_settop(L, R);
    lua_rawgetfield(L, R, "_sprites");
    int sp = lua_gettop(L);
    for (int i = 1; i <= (int)lua_objlen(L, sp); ++i) {
        lua_rawgeti(L, sp, i);
        int S = lua_gettop(L);
        if (getb(L, S, "visible") && push_costume(L, S)) {
            int c = lua_gettop(L);
            double sc = scale(L, S);
            double w = tup(L, c, 2) * sc, cx = tup(L, c, 4) * sc, cy = tup(L, c, 5) * sc;
            lua_rawgetfield(L, S, "style");
            bool flip = lua_isstring(L, -1) && is(L, -1, "left-right") && getn(L, S, "dir") < 0;
            double x = kX0 + getn(L, S, "x") * kK, y = kY0 - getn(L, S, "y") * kK - cy;
            sprite((int)tup(L, c, 6), (int)lround(x - (flip ? w - cx : cx)), (int)lround(y), flip, sc);
            lua_rawgetfield(L, S, "say");
            size_t n = 0;
            const char *say = lua_tolstring(L, -1, &n);
            if (say && n) hud_push_text((int)x + 4, (int)y - 14, say, n, jx::hex(0xFFFFFF), 1);
        }
        lua_settop(L, sp);
    }
    lua_settop(L, R);
    lua_rawgetfield(L, R, "monitors");
    int ms = lua_gettop(L);
    if (lua_istable(L, ms)) {
        for (int i = 1; i <= (int)lua_objlen(L, ms); ++i) {
            lua_rawgeti(L, ms, i);
            int m = lua_gettop(L);
            if (getb(L, m, "on")) {
                lua_rawgetfield(L, m, "list");
                if (lua_istable(L, -1)) lua_pushinteger(L, (int)lua_objlen(L, -1));
                else {
                    lua_rawgetfield(L, m, "S");
                    if (lua_istable(L, -1)) lua_rawgetfield(L, -1, "v");
                    else lua_rawgetfield(L, R, "vars");
                    lua_rawgetfield(L, m, "name");
                    lua_rawget(L, -2);
                }
                char buf[40], line[96];
                lua_rawgetfield(L, m, "label");
                snprintf(line, sizeof line, "%s: %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "", str(L, -2, buf, sizeof buf));
                hud_push_text((int)getn(L, m, "x"), (int)getn(L, m, "y"), line, strlen(line), jx::hex(0xFFFFFF), 1);
            }
            lua_settop(L, ms);
        }
    }
    lua_settop(L, top);
}
int f_update(lua_State *L)
{
    g_now += fmax(0.0, num(L, 1));
    lua_settop(L, 0);
    // "when key pressed" scripts that are not running yet
    push_hidden(L, "_hats");
    push_hidden(L, "_threads");
    const int hats = 1, threads = 2;
    for (int i = 1; i <= (int)lua_objlen(L, hats); ++i) {
        lua_rawgeti(L, hats, i);
        int h = lua_gettop(L);
        lua_rawgetfield(L, h, "kind");
        lua_rawgetfield(L, h, "arg");
        char buf[40];
        bool go = is(L, -2, "key") && key_test(str(L, -1, buf, sizeof buf), true) && !thread_pos(L, threads, "h", h);
        lua_settop(L, h);
        if (go) start_hat(L, h);
        lua_settop(L, threads);
    }
    // every script once, from a copy (scripts start and stop others while running)
    lua_clonetable(L, threads);
    const int snap = 3;
    for (int i = 1; i <= (int)lua_objlen(L, snap); ++i) {
        lua_rawgeti(L, snap, i);
        int rec = lua_gettop(L);
        if (!thread_pos(L, threads, nullptr, rec)) {
            lua_settop(L, snap);
            continue;
        }
        if (g_now < getn(L, rec, "wk")) {
            lua_settop(L, snap);
            continue;
        }
        lua_rawgetfield(L, rec, "gl");   // gliding: x0, y0, x1, y1, t0, t, S
        if (lua_istable(L, -1)) {
            int g = lua_gettop(L);
            double f = tup(L, g, 6) > 0 ? (g_now - tup(L, g, 5)) / tup(L, g, 6) : 1;
            lua_rawgeti(L, g, 7);
            int S = lua_gettop(L);
            if (f < 1) {
                go(L, S, tup(L, g, 1) + (tup(L, g, 3) - tup(L, g, 1)) * f, tup(L, g, 2) + (tup(L, g, 4) - tup(L, g, 2)) * f);
                lua_settop(L, snap);
                continue;
            }
            go(L, S, tup(L, g, 3), tup(L, g, 4));
            lua_pushnil(L);
            lua_rawsetfield(L, rec, "gl");
        }
        lua_settop(L, rec);
        lua_rawgetfield(L, rec, "wl");   // broadcast and wait: until those scripts end
        if (lua_istable(L, -1)) {
            int wl = lua_gettop(L);
            bool busy = false;
            for (int k = 1; k <= (int)lua_objlen(L, wl) && !busy; ++k) {
                lua_rawgeti(L, wl, k);
                busy = thread_pos(L, threads, nullptr, lua_gettop(L)) != 0;
                lua_pop(L, 1);
            }
            if (busy) {
                lua_settop(L, snap);
                continue;
            }
            lua_pushnil(L);
            lua_rawsetfield(L, rec, "wl");
        }
        lua_settop(L, rec);
        lua_rawgetfield(L, rec, "co");
        lua_State *co = lua_tothread(L, -1);
        int nargs = 0;
        if (!getb(L, rec, "st")) {   // first run: the script gets its sprite
            lua_pushboolean(L, true);
            lua_rawsetfield(L, rec, "st");
            lua_rawgetfield(L, rec, "h");
            lua_rawgetfield(L, -1, "S");
            lua_xmove(L, co, 1);
            nargs = 1;
        }
        int st = lua_resume(co, L, nargs);
        if (st == LUA_YIELD) lua_settop(co, 0);
        else if (st == LUA_OK) {
            int at = thread_pos(L, threads, nullptr, rec);
            if (at) list_remove(L, threads, at);
        } else {
            lua_xmove(co, L, 1);
            lua_error(L);
        }
        lua_settop(L, snap);
    }
    lua_settop(L, 0);
    draw(L);
    return 0;
}

const luaL_Reg kFuncs[] = {
    {"n", f_n}, {"s", f_s}, {"b", f_b}, {"eq", f_eq}, {"lt", f_lt}, {"rand", f_rand}, {"mod", f_mod},
    {"letter", f_letter}, {"has", f_has}, {"math", f_math}, {"item", f_item}, {"listtext", f_listtext},
    {"find", f_find}, {"del", f_del}, {"ins", f_ins}, {"rep", f_rep}, {"sprite", f_sprite}, {"go", f_go},
    {"move", f_move}, {"dir", f_dir}, {"to", f_to}, {"towards", f_towards}, {"dist", f_dist}, {"glide", f_glide},
    {"glideto", f_glideto}, {"touch", f_touch}, {"bounce", f_bounce}, {"costume", f_costume},
    {"costumeof", f_costumeof}, {"layer", f_layer}, {"layers", f_layers}, {"of", f_of}, {"backdrop", f_backdrop},
    {"backdropof", f_backdropof}, {"hat", f_hat}, {"broadcast", f_broadcast}, {"broadcastwait", f_broadcastwait},
    {"wait", f_wait}, {"yield", f_yield}, {"stopall", f_stopall}, {"stopothers", f_stopothers}, {"timer", f_timer},
    {"resettimer", f_resettimer}, {"say", f_say}, {"key", f_key}, {"monitor", f_monitor},
    {"start_project", f_start_project}, {"update", f_update}, {nullptr, nullptr},
};

// scratch.open("move go ..."): R with the named functions (an unknown name is an error)
int f_open(lua_State *L)
{
    const char *names = luaL_checkstring(L, 1);
    lua_newtable(L);
    int R = lua_gettop(L);
    for (const char *k : {"vars", "lists", "_sprites", "_hats", "_threads"}) {
        lua_newtable(L);
        lua_rawsetfield(L, R, k);
    }
    for (const char *p = names; *p;) {
        while (*p == ' ') ++p;
        size_t n = strcspn(p, " ");
        if (!n) break;
        const luaL_Reg *r = kFuncs;
        while (r->name && (strlen(r->name) != n || strncmp(r->name, p, n))) ++r;
        if (!r->name) luaL_error(L, "scratch.open: unknown name '%.*s'", (int)n, p);
        lua_pushcfunction(L, r->func, r->name);
        lua_rawsetfield(L, R, r->name);
        p += n;
    }
    if (g_R != LUA_NOREF) lua_unref(L, g_R);
    g_R = lua_ref(L, R);
    g_now = g_timer0 = 0;
    g_backdrop = 1;
    return 1;
}

}  // namespace

void scratch_open(lua_State *L)
{
    g_R = LUA_NOREF;   // a new VM: the old reference went with the old one
    g_now = g_timer0 = 0;
    g_backdrop = 1;
    g_rng = 0x2545F491u ^ (uint32_t)port_heap_free();
    lua_newtable(L);
    lua_pushcfunction(L, f_open, "scratch.open");
    lua_rawsetfield(L, -2, "open");
    lua_setglobal(L, "scratch");
}

}  // namespace studio::game
