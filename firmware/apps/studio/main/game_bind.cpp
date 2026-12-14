// STUDIO game runtime: the Luau API of docs/GAME_API.md.
//
// Memory: objects and the camera are LIGHT userdata (no allocation per object, no GC): the value is
// (generation << 16) | (slot + 1) with tag 1 (objects) or tag 2 (the camera), and all of them share one read-only
// metatable (__index / __newindex / __namecall / __tostring). A destroyed object's slot gets a new generation, so an
// old reference fails with "object was destroyed" instead of touching whatever was spawned there next.
// The libraries are plain tables of C functions, made read-only by jx_luau's sandbox.
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wformat-truncation"  // messages and names are cut to their buffers on purpose
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_port.h"
#include "game_rt.h"
#include "jx_assets.h"
#include "jx_core.h"
#include "lua.h"
#include "lualib.h"

namespace studio::game {
using namespace jx;
using namespace jx::g3d;

bool g_bind_loading = false;

void hud_push_text(int x, int y, const char *s, size_t len, uint16_t col, int size)
{
    Runtime &R = *g_rt;
    if (R.nhud_ >= Runtime::kHudItems) return;   // full: later items are dropped this frame
    int room = Runtime::kHudChars - R.nchars_ - 1;
    if (room <= 0) return;
    if ((int)len > room) len = (size_t)room;
    if (len > 80) len = 80;
    char *dst = R.hud_chars_ + R.nchars_;
    memcpy(dst, s, len);
    dst[len] = 0;
    const Font &f = size <= 1 ? fonts::studio_12 : size >= 3 ? fonts::studio_b22 : fonts::studio_b16;
    Runtime::HudItem &h = R.hud_[R.nhud_++];
    h.x = (int16_t)x;
    h.y = (int16_t)y;
    h.w = (int16_t)(Canvas::textWidth(f, dst) + 1);
    h.h = (int16_t)(f.line_height + 1);
    h.color = col;
    h.back = 0x0000;
    h.kind = 0;
    h.font = (uint8_t)size;
    h.str = (uint16_t)R.nchars_;
    h.frac = 0;
    R.nchars_ += (int)len + 1;
}

namespace {

constexpr int kTagObj = 1, kTagCam = 2;
constexpr float kDeg = 57.29577951f;

Runtime &RT() { return *g_rt; }

float num(lua_State *L, int i) { return (float)luaL_checknumber(L, i); }
float optnum(lua_State *L, int i, float d) { return (float)luaL_optnumber(L, i, d); }

uint16_t to565(double c)
{
    uint32_t v = c < 0 ? 0 : c > 16777215.0 ? 0xFFFFFF : (uint32_t)c;
    return hex(v);
}
double from565(uint16_t c)
{
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return (double)((((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2)));
}

void push_obj(lua_State *L, int slot)
{
    uintptr_t v = ((uintptr_t)RT().ox_[slot].gen << 16) | (uintptr_t)(slot + 1);
    lua_pushlightuserdatatagged(L, (void *)v, kTagObj);
}

int check_obj(lua_State *L, int idx)
{
    void *p = lua_tolightuserdatatagged(L, idx, kTagObj);
    if (!p) luaL_typeerror(L, idx, "Object");
    uintptr_t v = (uintptr_t)p;
    int slot = (int)(v & 0xFFFF) - 1;
    uint16_t gen = (uint16_t)(v >> 16);
    Runtime &R = RT();
    if (slot < 0 || slot >= R.scene_.object_count() || R.ox_[slot].gen != gen ||
        (R.scene_.object(slot).flags & OBJ_FREE))
        luaL_error(L, "object was destroyed");
    return slot;
}

const char *key_arg(lua_State *L, int i)
{
    const char *k = lua_tostring(L, i);
    if (!k) luaL_error(L, "field names are strings");
    return k;
}

// ---- objects --------------------------------------------------------------------------------------------------
int obj_index(lua_State *L, int slot, const char *k)
{
    Runtime &R = RT();
    const Object &o = R.scene_.object(slot);
    const float *e = R.ox_[slot].e;
    if (k[0] && !k[1]) {
        switch (k[0]) {
            case 'x': lua_pushnumber(L, o.pos.x); return 1;
            case 'y': lua_pushnumber(L, o.pos.y); return 1;
            case 'z': lua_pushnumber(L, o.pos.z); return 1;
        }
    } else if (k[0] && k[1] && !k[2]) {
        if (k[0] == 'r' && k[1] >= 'x' && k[1] <= 'z') { lua_pushnumber(L, e[k[1] - 'x']); return 1; }
        if (k[0] == 's' && k[1] == 'x') { lua_pushnumber(L, o.scale.x); return 1; }
        if (k[0] == 's' && k[1] == 'y') { lua_pushnumber(L, o.scale.y); return 1; }
        if (k[0] == 's' && k[1] == 'z') { lua_pushnumber(L, o.scale.z); return 1; }
    }
    if (!strcmp(k, "visible")) { lua_pushboolean(L, !(o.flags & OBJ_HIDDEN)); return 1; }
    if (!strcmp(k, "color")) { lua_pushnumber(L, o.tint ? from565(o.tint) : 0xFFFFFF); return 1; }
    if (!strcmp(k, "name")) { lua_pushstring(L, R.scene_.object_name(slot)); return 1; }
    if (!strcmp(k, "mesh")) {
        lua_pushstring(L, o.mesh < R.scene_.mesh_count() ? R.scene_.name(R.scene_.mesh(o.mesh).name) : "");
        return 1;
    }
    return -1;
}

int obj_newindex(lua_State *L, int slot, const char *k)
{
    Runtime &R = RT();
    Object &o = R.scene_.object(slot);
    float *e = R.ox_[slot].e;
    if (k[0] && !k[1]) {
        switch (k[0]) {
            case 'x': o.pos.x = num(L, 3); return 0;
            case 'y': o.pos.y = num(L, 3); return 0;
            case 'z': o.pos.z = num(L, 3); return 0;
        }
    } else if (k[0] && k[1] && !k[2]) {
        if (k[0] == 'r' && k[1] >= 'x' && k[1] <= 'z') {
            e[k[1] - 'x'] = num(L, 3);
            R.sync_quat(slot);
            return 0;
        }
        if (k[0] == 's' && k[1] == 'x') { o.scale.x = num(L, 3); return 0; }
        if (k[0] == 's' && k[1] == 'y') { o.scale.y = num(L, 3); return 0; }
        if (k[0] == 's' && k[1] == 'z') { o.scale.z = num(L, 3); return 0; }
    }
    if (!strcmp(k, "visible")) {
        if (lua_toboolean(L, 3)) o.flags &= (uint16_t)~OBJ_HIDDEN;
        else o.flags |= OBJ_HIDDEN;
        return 0;
    }
    if (!strcmp(k, "color")) {
        if (lua_isnil(L, 3)) { o.tint = 0; return 0; }
        uint16_t c = to565(luaL_checknumber(L, 3));
        o.tint = c ? c : 0x0001;   // 0 means "no tint": pure black becomes the darkest blue
        return 0;
    }
    return -1;
}

int obj_destroy(lua_State *L, int slot)
{
    (void)L;
    Runtime &R = RT();
    uint16_t g = (uint16_t)(R.ox_[slot].gen + 1);
    R.ox_[slot].gen = g ? g : 1;
    R.scene_.despawn(slot);
    return 0;
}

// ---- camera ---------------------------------------------------------------------------------------------------
int cam_index(lua_State *L, const char *k)
{
    Runtime &R = RT();
    const Camera &c = R.scene_.camera;
    if (!strcmp(k, "x")) lua_pushnumber(L, c.pos.x);
    else if (!strcmp(k, "y")) lua_pushnumber(L, c.pos.y);
    else if (!strcmp(k, "z")) lua_pushnumber(L, c.pos.z);
    else if (!strcmp(k, "yaw")) lua_pushnumber(L, R.cam_yaw_);
    else if (!strcmp(k, "pitch")) lua_pushnumber(L, R.cam_pitch_);
    else if (!strcmp(k, "fov")) lua_pushnumber(L, c.fov_y);
    else return -1;
    return 1;
}

int cam_newindex(lua_State *L, const char *k)
{
    Runtime &R = RT();
    Camera &c = R.scene_.camera;
    if (!strcmp(k, "x")) c.pos.x = num(L, 3);
    else if (!strcmp(k, "y")) c.pos.y = num(L, 3);
    else if (!strcmp(k, "z")) c.pos.z = num(L, 3);
    else if (!strcmp(k, "yaw")) R.cam_yaw_ = num(L, 3), R.sync_camera();
    else if (!strcmp(k, "pitch")) R.cam_pitch_ = num(L, 3), R.sync_camera();
    else if (!strcmp(k, "fov")) {
        float f = num(L, 3);
        c.fov_y = f < 10 ? 10 : f > 160 ? 160 : f;
    } else return -1;
    return 0;
}

int cam_look_at(lua_State *L)
{
    Runtime &R = RT();
    Vec3 t{num(L, 2), num(L, 3), num(L, 4)};
    Vec3 d = t - R.scene_.camera.pos;
    float h = sqrtf(d.x * d.x + d.z * d.z);
    if (h < 1e-6f && fabsf(d.y) < 1e-6f) return 0;
    R.cam_yaw_ = atan2f(-d.x, -d.z) * kDeg;
    R.cam_pitch_ = atan2f(d.y, h) * kDeg;
    R.sync_camera();
    return 0;
}

// ---- shared metatable -----------------------------------------------------------------------------------------
int mt_index(lua_State *L)
{
    // While bytecode loads, Luau resolves "imports" (global.field chains such as `camera.x` or `math.pi`) once and
    // keeps the values as constants. Fine for library functions, wrong for the camera's live fields: answer nil, so
    // those chains are looked up every time they run.
    if (g_bind_loading) {
        lua_pushnil(L);
        return 1;
    }
    const char *k = key_arg(L, 2);
    int r;
    if (lua_lightuserdatatag(L, 1) == kTagCam) {
        r = cam_index(L, k);
        if (r < 0 && !strcmp(k, "look_at")) {
            lua_pushcfunction(L, cam_look_at, "look_at");
            return 1;
        }
    } else {
        r = obj_index(L, check_obj(L, 1), k);
    }
    if (r < 0) luaL_error(L, "%s has no field '%s'", lua_lightuserdatatag(L, 1) == kTagCam ? "camera" : "object", k);
    return r;
}

int mt_newindex(lua_State *L)
{
    const char *k = key_arg(L, 2);
    int r = lua_lightuserdatatag(L, 1) == kTagCam ? cam_newindex(L, k) : obj_newindex(L, check_obj(L, 1), k);
    if (r < 0) luaL_error(L, "cannot set '%s' of %s", k, lua_lightuserdatatag(L, 1) == kTagCam ? "the camera" : "an object");
    return 0;
}

int mt_namecall(lua_State *L)
{
    const char *m = lua_namecallatom(L, nullptr);
    if (!m) luaL_error(L, "no method name");
    Runtime &R = RT();
    if (lua_lightuserdatatag(L, 1) == kTagCam) {
        if (!strcmp(m, "look_at")) return cam_look_at(L);
        luaL_error(L, "camera has no method '%s'", m);
    }
    int slot = check_obj(L, 1);
    if (!strcmp(m, "move")) {
        Object &o = R.scene_.object(slot);
        o.pos = o.pos + Vec3{optnum(L, 2, 0), optnum(L, 3, 0), optnum(L, 4, 0)};
        return 0;
    }
    if (!strcmp(m, "turn")) {
        float *e = R.ox_[slot].e;
        e[0] += optnum(L, 2, 0);
        e[1] += optnum(L, 3, 0);
        e[2] += optnum(L, 4, 0);
        for (int i = 0; i < 3; ++i) e[i] = fmodf(e[i], 360.0f);
        R.sync_quat(slot);
        return 0;
    }
    if (!strcmp(m, "destroy")) return obj_destroy(L, slot);
    luaL_error(L, "object has no method '%s'", m);
}

int mt_tostring(lua_State *L)
{
    if (lua_lightuserdatatag(L, 1) == kTagCam) {
        lua_pushstring(L, "camera");
        return 1;
    }
    void *p = lua_tolightuserdatatagged(L, 1, kTagObj);
    int slot = (int)((uintptr_t)p & 0xFFFF) - 1;
    Runtime &R = RT();
    if (slot >= 0 && slot < R.scene_.object_count() && R.ox_[slot].gen == (uint16_t)((uintptr_t)p >> 16))
        lua_pushfstring(L, "object(%s)", R.scene_.object_name(slot));
    else
        lua_pushstring(L, "object(destroyed)");
    return 1;
}

// ---- scene ----------------------------------------------------------------------------------------------------
int scene_find(lua_State *L)
{
    int i = RT().scene_.find_object(luaL_checkstring(L, 1));
    if (i < 0) lua_pushnil(L);
    else push_obj(L, i);
    return 1;
}

int scene_spawn(lua_State *L)
{
    Runtime &R = RT();
    const char *mn = luaL_checkstring(L, 1);
    int mesh = -1;
    for (int i = 0; i < R.scene_.mesh_count(); ++i)
        if (!strcmp(R.scene_.name(R.scene_.mesh(i).name), mn)) {
            mesh = i;
            break;
        }
    if (mesh < 0) luaL_error(L, "no mesh called '%s' in this scene", mn);
    int slot = R.scene_.spawn((uint16_t)mesh, Vec3{optnum(L, 2, 0), optnum(L, 3, 0), optnum(L, 4, 0)});
    if (slot < 0) {
        lua_pushnil(L);
        return 1;
    }
    R.ox_[slot].e[0] = R.ox_[slot].e[1] = R.ox_[slot].e[2] = 0;
    push_obj(L, slot);
    return 1;
}

// ---- input ----------------------------------------------------------------------------------------------------
int key_of(lua_State *L, int i)
{
    const char *k = luaL_checkstring(L, i);
    size_t n = strlen(k);
    if (n == 1) {
        int idx = Runtime::key_index((uint8_t)k[0]);
        if (idx >= 0 && k[0] != '`') return idx;
    }
    static const struct { const char *n; uint16_t base; } kNames[] = {
        {"up", ';'}, {"down", '.'}, {"left", ','}, {"right", '/'}, {"space", ' '},
        {"enter", K_ENTER}, {"backspace", K_BACKSPACE}, {"tab", K_TAB},
    };
    for (auto &e : kNames)
        if (!strcmp(e.n, k)) return Runtime::key_index(e.base);
    luaL_error(L, "unknown key '%s' (letters, digits, up down left right ; . , / space enter)", k);
}

int input_down(lua_State *L) { lua_pushboolean(L, RT().key_down(key_of(L, 1))); return 1; }
int input_pressed(lua_State *L) { lua_pushboolean(L, RT().key_pressed(key_of(L, 1))); return 1; }

// ---- hud ------------------------------------------------------------------------------------------------------
// nan clamps to lo: (int)lrint(nan) is undefined
int clampi(double v, int lo, int hi) { return !(v >= lo) ? lo : v > hi ? hi : (int)lrint(v); }

int hud_text(lua_State *L)
{
    int x = clampi(luaL_checknumber(L, 1), -1000, 1000), y = clampi(luaL_checknumber(L, 2), -1000, 1000);
    uint16_t col = to565(luaL_optnumber(L, 4, 0xFFFFFF));
    int size = clampi(luaL_optnumber(L, 5, 2), 1, 3);
    size_t len = 0;
    const char *s = luaL_tolstring(L, 3, &len);   // pushes: read the other arguments first
    hud_push_text(x, y, s, len, col, size);
    return 0;
}

int hud_bar(lua_State *L)
{
    Runtime &R = RT();
    if (R.nhud_ >= Runtime::kHudItems) return 0;
    Runtime::HudItem &h = R.hud_[R.nhud_++];
    h.x = (int16_t)clampi(luaL_checknumber(L, 1), -1000, 1000);
    h.y = (int16_t)clampi(luaL_checknumber(L, 2), -1000, 1000);
    h.w = (int16_t)clampi(luaL_checknumber(L, 3), 0, 240);
    h.h = (int16_t)clampi(luaL_checknumber(L, 4), 0, 135);
    double fr = luaL_checknumber(L, 5);
    h.frac = (float)(fr < 0 ? 0 : fr > 1 ? 1 : fr);
    h.color = to565(luaL_optnumber(L, 6, 0xFFFFFF));
    h.back = to565(luaL_optnumber(L, 7, 0x202430));
    h.kind = 1;
    h.font = 0;
    h.str = 0;
    return 0;
}

// hud.rect(x, y, w, h, color): a filled rectangle (a bar that is always full).
int hud_rect(lua_State *L)
{
    Runtime &R = RT();
    if (R.nhud_ >= Runtime::kHudItems) return 0;
    Runtime::HudItem &h = R.hud_[R.nhud_++];
    h.x = (int16_t)clampi(luaL_checknumber(L, 1), -1000, 1000);
    h.y = (int16_t)clampi(luaL_checknumber(L, 2), -1000, 1000);
    h.w = (int16_t)clampi(luaL_checknumber(L, 3), 0, 240);
    h.h = (int16_t)clampi(luaL_checknumber(L, 4), 0, 135);
    h.frac = 1;
    h.color = h.back = to565(luaL_optnumber(L, 5, 0xFFFFFF));
    h.kind = 1;
    h.font = 0;
    h.str = 0;
    return 0;
}

// hud.sprite(i, x, y [, mirror [, scale]]): sprite i (0-based) of the game's sprite sheet, top-left corner at x, y,
// drawn scale times its size (nearest pixel, 0.1 to 8).
int hud_sprite(lua_State *L)
{
    Runtime &R = RT();
    int i = (int)luaL_checkinteger(L, 1);
    const Runtime::Sprite *s = R.sprite(i);
    if (!s) luaL_error(L, "no sprite %d (the sheet has %d)", i, R.nspr_);
    int x = clampi(luaL_checknumber(L, 2), -1000, 1000), y = clampi(luaL_checknumber(L, 3), -1000, 1000);
    bool mirror = lua_toboolean(L, 4);
    double sc = luaL_optnumber(L, 5, 1.0);
    sc = !(sc >= 0.1) ? 0.1 : sc > 8 ? 8 : sc;   // nan too: lround(nan) is undefined
    int w = (int)lround(s->w * sc), hh = (int)lround(s->h * sc);
    if (w < 1) w = 1;
    if (hh < 1) hh = 1;
    if (R.nhud_ >= Runtime::kHudItems) return 0;
    if (x >= kW || y >= kH || x + w <= 0 || y + hh <= 0) return 0;   // off screen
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
    return 0;
}

// hud.sprite_size(i) -> w, h (pixels)
int hud_sprite_size(lua_State *L)
{
    const Runtime::Sprite *s = RT().sprite((int)luaL_checkinteger(L, 1));
    if (!s) return 0;
    lua_pushinteger(L, s->w);
    lua_pushinteger(L, s->h);
    return 2;
}

// ---- sensor (game.json "sensors": true) -----------------------------------------------------------------------
int sensor_read(lua_State *L, bool temp)
{
    if (!RT().imu_on_) luaL_error(L, "sensor: add \"sensors\": true to game.json");
    float a[3] = {0, 0, 0}, t = 0;
    port_imu_read(a, &t);
    if (temp) {
        lua_pushnumber(L, t);
        return 1;
    }
    lua_pushnumber(L, a[0]);
    lua_pushnumber(L, a[1]);
    lua_pushnumber(L, a[2]);
    return 3;
}
int sensor_accel(lua_State *L) { return sensor_read(L, false); }
int sensor_temp(lua_State *L) { return sensor_read(L, true); }

int hud_width(lua_State *L)
{
    int size = clampi(luaL_optnumber(L, 2, 2), 1, 3);
    size_t len = 0;
    const char *s = luaL_tolstring(L, 1, &len);
    const Font &f = size <= 1 ? fonts::studio_12 : size >= 3 ? fonts::studio_b22 : fonts::studio_b16;
    lua_pushnumber(L, Canvas::textWidthN(f, s, len));
    return 1;
}

// ---- sound / time ---------------------------------------------------------------------------------------------
int sound_beep(lua_State *L)
{
    int hz = clampi(luaL_checknumber(L, 1), 20, 20000), ms = clampi(luaL_optnumber(L, 2, 80), 1, 3000);
    sound::tone((uint16_t)hz, (uint16_t)ms);
    return 0;
}

int sound_play(lua_State *L)
{
    const char *p = luaL_checkstring(L, 1);
    char path[160];
    const Launch &l = RT().launch_;
    if (p[0] == '/') snprintf(path, sizeof path, "%s", p);
    else if (l.dir[0]) snprintf(path, sizeof path, "%s/%s", l.dir, p);
    else luaL_error(L, "sound.play: use a full path (/sd/...) in this game");
    bool ok = !strncmp(path, "/sd/", 4) && !strstr(path, "..") && storage::exists(path) && sound::play(path);
    lua_pushboolean(L, ok);
    return 1;
}

int time_now(lua_State *L) { lua_pushnumber(L, RT().time_s_); return 1; }

// ---- collide / ray --------------------------------------------------------------------------------------------
int f_collide(lua_State *L)
{
    Runtime &R = RT();
    int a = check_obj(L, 1), b = check_obj(L, 2);
    Vec3 la, ha, lb, hb;
    R.world_box(a, la, ha);
    R.world_box(b, lb, hb);
    bool hit = la.x <= hb.x && lb.x <= ha.x && la.y <= hb.y && lb.y <= ha.y && la.z <= hb.z && lb.z <= ha.z;
    lua_pushboolean(L, hit);
    return 1;
}

int f_ray(lua_State *L)
{
    Runtime &R = RT();
    Vec3 o{num(L, 1), num(L, 2), num(L, 3)}, d{num(L, 4), num(L, 5), num(L, 6)};
    float maxd = optnum(L, 7, 1000.0f);
    int ignore = lua_isnoneornil(L, 8) ? -1 : check_obj(L, 8);
    float len = length(d);
    if (!(len > 1e-9f)) luaL_error(L, "ray: the direction is zero");
    float dist = 0;
    int hit = R.raycast(o, d * (1.0f / len), maxd, ignore, &dist);
    if (hit < 0) {
        lua_pushnil(L);
        return 1;
    }
    push_obj(L, hit);
    lua_pushnumber(L, dist);
    return 2;
}

// ---- save -----------------------------------------------------------------------------------------------------
Runtime::SaveEntry *save_find(const char *k, bool create)
{
    Runtime &R = RT();
    Runtime::SaveEntry *free_e = nullptr;
    for (auto &e : R.save_) {
        if (e.type && !strcmp(e.key, k)) return &e;
        if (!e.type && !free_e) free_e = &e;
    }
    return create ? free_e : nullptr;
}

int save_get(lua_State *L)
{
    const Runtime::SaveEntry *e = save_find(luaL_checkstring(L, 1), false);
    if (!e) lua_pushnil(L);
    else if (e->type == 1) lua_pushnumber(L, e->num);
    else if (e->type == 2) lua_pushstring(L, e->str);
    else lua_pushboolean(L, e->num != 0);
    return 1;
}

int save_set(lua_State *L)
{
    const char *k = luaL_checkstring(L, 1);
    size_t kl = strlen(k);
    if (kl == 0 || kl >= sizeof(Runtime::SaveEntry::key)) luaL_error(L, "save key must be 1..23 characters");
    for (const char *p = k; *p; ++p)
        if (*p == ' ' || *p == '\n' || *p == '\r') luaL_error(L, "save keys cannot contain spaces");
    Runtime &R = RT();
    if (lua_isnil(L, 2)) {
        Runtime::SaveEntry *e = save_find(k, false);
        if (e) e->type = 0, R.save_dirty_ = true;
        return 0;
    }
    int t = lua_type(L, 2);
    if (t != LUA_TNUMBER && t != LUA_TSTRING && t != LUA_TBOOLEAN) luaL_error(L, "save values are numbers, strings or booleans");
    size_t sl = 0;
    const char *sv = t == LUA_TSTRING ? lua_tolstring(L, 2, &sl) : nullptr;
    if (sv && (sl >= sizeof(Runtime::SaveEntry::str) || strchr(sv, '\n'))) luaL_error(L, "save strings are one line of up to 47 bytes");
    Runtime::SaveEntry *e = save_find(k, true);
    if (!e) luaL_error(L, "save is full (%d keys)", Runtime::kSaveMax);
    if (!e->type) snprintf(e->key, sizeof e->key, "%s", k);
    if (t == LUA_TNUMBER) e->type = 1, e->num = lua_tonumber(L, 2);
    else if (t == LUA_TBOOLEAN) e->type = 3, e->num = lua_toboolean(L, 2) ? 1 : 0;
    else e->type = 2, snprintf(e->str, sizeof e->str, "%s", sv);
    R.save_dirty_ = true;
    return 0;
}

// ---- require: <name>.luac from the game folder, run once, result cached ----------------------------------------
int f_require(lua_State *L)
{
    const char *name = luaL_checkstring(L, 1);
    size_t n = strlen(name);
    if (n == 0 || n > 32) luaL_error(L, "require: bad module name");
    for (const char *p = name; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
            luaL_error(L, "require: module names use letters, digits and _ only");
    lua_rawgetfield(L, LUA_REGISTRYINDEX, "_jx_modules");
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, LUA_REGISTRYINDEX, "_jx_modules");
    }
    int cache = lua_gettop(L);
    lua_rawgetfield(L, cache, name);
    if (!lua_isnil(L, -1)) return 1;
    lua_pop(L, 1);
    const Launch &l = RT().launch_;
    if (!l.dir[0]) luaL_error(L, "require: this game has no folder");
    char path[160];
    snprintf(path, sizeof path, "%s/%s.luac", l.dir, name);
    FILE *f = storage::open(path, "rb");
    if (!f) luaL_error(L, "require: module '%s' not found (%s.luac)", name, name);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 24 * 1024) {
        fclose(f);
        luaL_error(L, "require: %s.luac has a bad size", name);
    }
    char *buf = (char *)malloc((size_t)sz + 16);
    if (!buf) {
        fclose(f);
        luaL_error(L, "not enough memory");
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    memset(buf + sz, 0, 16);
    char chunk[48];
    snprintf(chunk, sizeof chunk, "=%s.luau", name);
    bool tried = got == (size_t)sz && buf[0] != 0;   // a 0 first byte = a compile error saved as the file
    g_bind_loading = true;
    int st = tried ? luau_load(L, chunk, buf, (size_t)sz, 0) : 1;
    g_bind_loading = false;
    free(buf);
    if (st != 0) {
        if (tried) lua_error(L);   // luau_load left its message on the stack
        luaL_error(L, "require: %s.luac is not valid bytecode", name);
    }
    lua_call(L, 0, 1);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_rawsetfield(L, cache, name);
    return 1;
}

void lib(lua_State *L, const char *name, const luaL_Reg *fns)
{
    lua_newtable(L);
    for (const luaL_Reg *r = fns; r->name; ++r) {
        lua_pushcfunction(L, r->func, r->name);
        lua_setfield(L, -2, r->name);
    }
    lua_setglobal(L, name);
}

}  // namespace

void bind_open(lua_State *L, void *)
{
    lua_setlightuserdataname(L, kTagObj, "Object");
    lua_setlightuserdataname(L, kTagCam, "Camera");
    // one metatable for every light userdata (objects + camera)
    lua_createtable(L, 0, 6);
    lua_pushcfunction(L, mt_index, "__index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, mt_newindex, "__newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, mt_namecall, "__namecall");
    lua_setfield(L, -2, "__namecall");
    lua_pushcfunction(L, mt_tostring, "__tostring");
    lua_setfield(L, -2, "__tostring");
    lua_pushstring(L, "locked");
    lua_setfield(L, -2, "__metatable");
    lua_setreadonly(L, -1, 1);
    lua_pushlightuserdatatagged(L, nullptr, kTagObj);
    lua_pushvalue(L, -2);
    lua_setmetatable(L, -2);   // light userdata: sets the metatable of the TYPE (all of them)
    lua_pop(L, 2);

    static const luaL_Reg scene[] = {{"find", scene_find}, {"spawn", scene_spawn}, {nullptr, nullptr}};
    static const luaL_Reg input[] = {{"down", input_down}, {"pressed", input_pressed}, {nullptr, nullptr}};
    static const luaL_Reg hud[] = {{"text", hud_text},     {"bar", hud_bar},       {"rect", hud_rect},
                                   {"sprite", hud_sprite}, {"sprite_size", hud_sprite_size}, {"width", hud_width},
                                   {nullptr, nullptr}};
    static const luaL_Reg sen[] = {{"accel", sensor_accel}, {"temp", sensor_temp}, {nullptr, nullptr}};
    static const luaL_Reg snd[] = {{"beep", sound_beep}, {"play", sound_play}, {nullptr, nullptr}};
    static const luaL_Reg tim[] = {{"now", time_now}, {nullptr, nullptr}};
    static const luaL_Reg sav[] = {{"get", save_get}, {"set", save_set}, {nullptr, nullptr}};
    lib(L, "scene", scene);
    lib(L, "input", input);
    lib(L, "hud", hud);
    lib(L, "sensor", sen);
    lib(L, "sound", snd);
    lib(L, "time", tim);
    lib(L, "save", sav);
    lua_pushlightuserdatatagged(L, (void *)(uintptr_t)1, kTagCam);
    lua_setglobal(L, "camera");
    lua_pushcfunction(L, f_collide, "collide");
    lua_setglobal(L, "collide");
    lua_pushcfunction(L, f_ray, "ray");
    lua_setglobal(L, "ray");
    lua_pushcfunction(L, f_require, "require");
    lua_setglobal(L, "require");
    if (RT().launch_.microbit) mb_open(L);
    if (RT().launch_.scratch) scratch_open(L);
}

}  // namespace studio::game
