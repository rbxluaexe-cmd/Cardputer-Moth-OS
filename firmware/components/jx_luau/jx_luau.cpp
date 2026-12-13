// jx_luau: sandboxed Luau VM with a byte budget, execution limits and a stop flag. Platform-free (device + simulator).
#include "jx_luau.h"

#include "lua.h"
#include "lualib.h"
#include "Luau/Bytecode.h"
#include "Luau/Common.h"
#include "Luau/ExperimentalFlags.h"
#include "lstate.h"  // VM-private (ref/luau/VM/src): GC threshold for the memory-pressure pacing below
#include "lgc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace jx::luau {

// Gives the C callbacks access to Vm internals without making them public.
struct VmAccess {
    static void interrupt(Vm *vm, lua_State *L);
    static int open_protected(lua_State *L);
    static void print(Vm *vm, const char *s, size_t len);
    static void beat(void *arg);
};

namespace {

// Every Luau "Luau*" fast flag on, which is what luau-compile / the luau CLI do (CLI/src/Flags.cpp), so the VM
// behaves like the tools the bytecode was made with.
void enable_flags_once()
{
    static bool done = false;
    if (done) return;
    done = true;
    for (Luau::FValue<bool> *flag = Luau::FValue<bool>::list; flag; flag = flag->next)
        if (strncmp(flag->name, "Luau", 4) == 0 && !Luau::isAnalysisFlagExperimental(flag->name)) flag->value = true;
}

// lua_Alloc with a hard cap. The cap counts requested bytes (the system heap adds its own small per-block header).
//
// Memory-pressure pacing: Luau has no emergency GC (a refused allocation is an error at once) and its collector
// starts a cycle only when the heap passes gc_goal % of the live data. Close to the cap that is too late: the cycle
// cannot finish marking before the cap is hit (and Luau's own byte count, g->totalbytes, does not see the free space
// inside allocator pages, which is several KB here). So when the VM holds more than `early` bytes (75 % of the budget)
// the step multiplier is tripled and an idle collector starts a cycle at the next GC check point; above `urgent`
// (90 %) every check point runs a step. Lowering GCthreshold is what luaC_step itself does; it only makes the existing
// check (luaC_needsGC) fire sooner. Below `early` the normal pacing comes back, so scripts with headroom stay fast.
// Measured (32-bit sim, all libraries, 48 KB): gc_stress.luau fails without this, passes with it (8.6 ms vs 6.6 ms
// unconstrained); with goal 100 / stepmul 1000 always on it passes too but takes 21 ms.
void *budget_alloc(void *ud, void *ptr, size_t osize, size_t nsize)
{
    Vm::Alloc *a = (Vm::Alloc *)ud;
    if (nsize == 0) {
        if (ptr) {
            free(ptr);
            a->cur -= osize;
        }
        return nullptr;
    }
    size_t old = ptr ? osize : 0;
    if (nsize > old && a->cur - old + nsize > a->budget) {
        a->fails++;
        return nullptr;  // Luau raises LUA_ERRMEM ("not enough memory")
    }
    void *p = realloc(ptr, nsize);
    if (!p) {
        a->fails++;
        return nullptr;
    }
    a->cur = a->cur - old + nsize;
    if (a->cur > a->peak) a->peak = a->cur;
    if (a->g) {
        global_State *g = (global_State *)a->g;
        if (a->cur > a->early) {
            g->gcstepmul = a->stepmul_pressed;
            if ((g->gcstate == GCSpause || a->cur > a->urgent) && g->GCthreshold > g->totalbytes)
                g->GCthreshold = g->totalbytes;
        } else if (g->gcstepmul != a->stepmul && g->gcstate == GCSpause) {
            g->gcstepmul = a->stepmul;
        }
    }
    return p;
}

Vm *vm_of(lua_State *L) { return (Vm *)lua_callbacks(L)->userdata; }

void interrupt_cb(lua_State *L, int gc)
{
    if (gc >= 0) return;  // GC safepoint: never raise there
    VmAccess::interrupt(vm_of(L), L);
}

// print(...): arguments converted like the stock print (tostring + tabs), joined, handed to Config::print.
int l_print(lua_State *L)
{
    Vm *vm = vm_of(L);
    int n = lua_gettop(L);
    luaL_checkstack(L, 2 * n + 1, "print: too many arguments");
    int parts = 0;
    for (int i = 1; i <= n; i++) {
        if (i > 1) {
            lua_pushliteral(L, "\t");
            parts++;
        }
        luaL_tolstring(L, i, nullptr);  // pushes the string (honours __tostring)
        parts++;
    }
    if (parts == 0)
        lua_pushliteral(L, "");
    else if (parts > 1)
        lua_concat(L, parts);
    size_t len = 0;
    const char *s = lua_tolstring(L, -1, &len);
    VmAccess::print(vm, s, len);
    return 0;
}

struct LibEntry {
    uint32_t bit;
    const char *name;
    lua_CFunction fn;
};
const LibEntry kLibs[] = {
    {0, "", luaopen_base},
    {LIB_COROUTINE, LUA_COLIBNAME, luaopen_coroutine},
    {LIB_TABLE, LUA_TABLIBNAME, luaopen_table},
    {LIB_OS, LUA_OSLIBNAME, luaopen_os},
    {LIB_STRING, LUA_STRLIBNAME, luaopen_string},
    {LIB_MATH, LUA_MATHLIBNAME, luaopen_math},
    {LIB_DEBUG, LUA_DBLIBNAME, luaopen_debug},
    {LIB_UTF8, LUA_UTF8LIBNAME, luaopen_utf8},
    {LIB_BIT32, LUA_BITLIBNAME, luaopen_bit32},
    {LIB_BUFFER, LUA_BUFFERLIBNAME, luaopen_buffer},
    {LIB_VECTOR, LUA_VECLIBNAME, luaopen_vector},
};

void copy_msg(char *dst, size_t cap, const char *src)
{
    snprintf(dst, cap, "%s", src ? src : "");
}

// Error value -> text without running any Lua code (no __tostring here: we may be outside a protected call).
void error_text(lua_State *L, int idx, char *dst, size_t cap)
{
    if (lua_type(L, idx) == LUA_TSTRING)
        copy_msg(dst, cap, lua_tostring(L, idx));
    else if (lua_type(L, idx) == LUA_TNUMBER)  // not lua_tostring: converting allocates (unprotected here)
        snprintf(dst, cap, "%.14g", lua_tonumber(L, idx));
    else
        snprintf(dst, cap, "(error object is a %s value)", luaL_typename(L, idx));
}

bool is_mem_msg(const char *m) { return m && strcmp(m, "not enough memory") == 0; }

}  // namespace

const char *status_name(Result::Status s)
{
    switch (s) {
        case Result::Ok: return "ok";
        case Result::Error: return "error";
        case Result::Memory: return "memory";
        case Result::Timeout: return "timeout";
        case Result::TickLimit: return "ticks";
        case Result::Stopped: return "stopped";
        case Result::LoadError: return "load";
        case Result::FileError: return "file";
        case Result::NotOpen: return "closed";
    }
    return "?";
}

// ---------------------------------------------------------------------------------------------------------------
// interrupt. Luau calls lua_callbacks(L)->interrupt at every safepoint (loop back-edge, call, return) while it is
// set, and that costs: fib(25) runs 47 % slower with it always set. So it is normally NULL and gets installed only
//   - by the heartbeat (a platform timer, every Config::poll_ms while a call with a time limit or a poll hook runs),
//   - by request_stop(),
//   - for the whole call when Limits::ticks is used (counting needs every safepoint).
// Each install is answered at the script's next safepoint: limits/poll are checked, and if nothing ends the call the
// callback removes itself again. Raising a Lua error from here unwinds the script. The reason stays set until the
// call ends, so a script that catches the error with pcall is interrupted again at its next safepoint.

void VmAccess::interrupt(Vm *vm, lua_State *L)
{
    if (!vm) return;
    if (!vm->running_.load(std::memory_order_relaxed)) {
        if (!vm->stop_.load()) lua_callbacks(L)->interrupt = nullptr;
        return;
    }
    if (!vm->reason_) {
        if (vm->stop_.load(std::memory_order_relaxed)) {
            vm->reason_ = Result::Stopped;
        } else {
            bool check = true;
            if (vm->tick_limit_) {
                uint32_t t = ++vm->ticks_;
                if (t >= vm->tick_limit_) vm->reason_ = Result::TickLimit;
                check = (t & 1023) == 0;  // in tick mode this runs at every safepoint: look at the clock rarely
            }
            if (!vm->reason_ && check) {
                uint64_t now = now_us();
                if (vm->deadline_us_ && now >= vm->deadline_us_) {
                    vm->reason_ = Result::Timeout;
                } else if (vm->cfg_.poll && now >= vm->next_poll_us_) {
                    vm->next_poll_us_ = now + uint64_t(vm->cfg_.poll_ms) * 1000 / 2;
                    if (vm->cfg_.poll(vm->cfg_.poll_ud)) vm->reason_ = Result::Stopped;
                }
            }
        }
        if (!vm->reason_) {
            if (!vm->tick_limit_ && !vm->stop_.load()) lua_callbacks(L)->interrupt = nullptr;  // until the next beat
            return;
        }
    }
    lua_rawcheckstack(L, 1);  // room for the message
    switch (vm->reason_) {
        case Result::Timeout: luaL_error(L, "time limit (%u ms) reached", (unsigned)vm->limits.time_ms); break;
        case Result::TickLimit: luaL_error(L, "tick limit (%u) reached", (unsigned)vm->limits.ticks); break;
        default: luaL_error(L, "script stopped"); break;
    }
}

// Heartbeat (platform timer task / thread): ask the running script to come by the interrupt callback.
void VmAccess::beat(void *arg)
{
    Vm *vm = (Vm *)arg;
    lua_State *L = vm->L_;
    if (L && vm->running_.load(std::memory_order_relaxed)) lua_callbacks(L)->interrupt = interrupt_cb;
}

void VmAccess::print(Vm *vm, const char *s, size_t len)
{
    if (vm && vm->cfg_.print)
        vm->cfg_.print(vm->cfg_.print_ud, s, len);
    else {
        fwrite(s, 1, len, stdout);
        fputc('\n', stdout);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// open

int VmAccess::open_protected(lua_State *L)
{
    Vm *vm = (Vm *)lua_touserdata(L, 1);
    lua_pop(L, 1);
    for (const LibEntry &e : kLibs) {
        if (e.bit && !(vm->cfg_.libs & e.bit)) continue;
        lua_pushcfunction(L, e.fn, nullptr);
        lua_pushstring(L, e.name);
        lua_call(L, 1, 0);
    }
    lua_pushcfunction(L, l_print, "print");
    lua_setglobal(L, "print");
    if (vm->cfg_.open_extra) vm->cfg_.open_extra(L, vm->cfg_.open_ud);
    luaL_sandbox(L);  // libraries + globals read-only

    lua_State *T = lua_newthread(L);
    luaL_sandboxthread(T);  // writable globals for the script, falling back to the read-only ones
    vm->T_ref_ = lua_ref(L, -1);
    lua_pop(L, 1);
    vm->T_ = T;
    return 0;
}

bool Vm::open(const Config &cfg)
{
    close();
    enable_flags_once();
    cfg_ = cfg;
    limits = cfg.limits;
    stop_.store(false);
    last_ = Result();
    a_ = {0, 0, (size_t)-1, 0, (size_t)-1, (size_t)-1, cfg.gc_stepmul, cfg.gc_stepmul * 3, nullptr};  // no cap until we are inside a protected call
                                                                    // (an unprotected out-of-memory aborts)

    L_ = lua_newstate(budget_alloc, &a_);
    if (!L_) {
        last_.status = Result::Memory;
        copy_msg(last_.message, sizeof last_.message, "lua_newstate failed");
        return false;
    }
    lua_callbacks(L_)->userdata = this;
    lua_gc(L_, LUA_GCSETGOAL, cfg.gc_goal);
    lua_gc(L_, LUA_GCSETSTEPMUL, cfg.gc_stepmul);
    lua_gc(L_, LUA_GCSETSTEPSIZE, 1);  // KB of allocation between GC steps (Luau default 1)

    lua_pushcfunction(L_, VmAccess::open_protected, "open");
    lua_pushlightuserdata(L_, this);
    a_.budget = cfg.budget;  // from here on an allocation over the cap is a clean LUA_ERRMEM
    a_.early = cfg.budget / 4 * 3;
    a_.urgent = cfg.budget / 10 * 9;
    a_.g = L_->global;
    int st = lua_pcall(L_, 1, 0, 0);
    if (st != LUA_OK) {
        last_.status = st == LUA_ERRMEM ? Result::Memory : Result::Error;
        error_text(L_, -1, last_.message, sizeof last_.message);
        T_ = nullptr;
        close();
        return false;
    }
    lua_gc(L_, LUA_GCCOLLECT, 0);
    last_.status = Result::Ok;
    last_.peak = a_.peak;
    snprintf(last_.message, sizeof last_.message, "open: %u bytes", (unsigned)a_.cur);
    return true;
}

void Vm::close()
{
    if (hb_) heartbeat_stop(hb_);  // waits for a beat in progress
    hb_ = nullptr;
    if (L_) lua_close(L_);
    a_.g = nullptr;
    L_ = nullptr;
    T_ = nullptr;
    T_ref_ = -1;
    running_ = false;
}

// ---------------------------------------------------------------------------------------------------------------
// calls

void Vm::request_stop()
{
    stop_.store(true);
    lua_State *L = L_;
    if (L) lua_callbacks(L)->interrupt = interrupt_cb;  // a single pointer store: safe from another task
}

void Vm::clear_stop() { stop_.store(false); }

void Vm::arm_interrupt()
{
    if ((limits.time_ms || cfg_.poll) && !hb_) hb_ = heartbeat_start(cfg_.poll_ms ? cfg_.poll_ms : 10, VmAccess::beat, this);
    bool now = limits.ticks || stop_.load();
    lua_callbacks(L_)->interrupt = now ? interrupt_cb : nullptr;
}

void Vm::begin_call()
{
    uint64_t now = now_us();
    reason_ = 0;
    ticks_ = 0;
    tick_limit_ = limits.ticks;
    deadline_us_ = limits.time_ms ? now + uint64_t(limits.time_ms) * 1000 : 0;
    next_poll_us_ = 0;
    arm_interrupt();
}

Result Vm::run_protected(lua_State *T, int nargs, int nresults, uint64_t t0)
{
    Result r;
    int base = lua_gettop(T) - nargs - 1;
    size_t saved_peak = a_.peak;
    a_.peak = a_.cur;
    running_ = true;
    int st = lua_pcall(T, nargs, nresults, 0);
    running_ = false;
    if (!stop_.load()) lua_callbacks(L_)->interrupt = nullptr;
    r.us = uint32_t(now_us() - t0);
    r.peak = a_.peak;
    if (saved_peak > a_.peak) a_.peak = saved_peak;
    if (st == LUA_OK) {
        r.status = Result::Ok;
    } else {
        error_text(T, -1, r.message, sizeof r.message);
        if (st == LUA_ERRMEM || is_mem_msg(r.message))
            r.status = Result::Memory;
        else if (reason_)
            r.status = (Result::Status)reason_;
        else
            r.status = Result::Error;
        lua_settop(T, base < 0 ? 0 : base);
    }
    reason_ = 0;
    last_ = r;
    return r;
}

Result Vm::pcall(int nargs, int nresults)
{
    if (!L_) {
        last_ = Result();
        copy_msg(last_.message, sizeof last_.message, "vm not open");
        return last_;
    }
    uint64_t t0 = now_us();
    begin_call();
    return run_protected(T_, nargs, nresults, t0);
}

Result Vm::call_global(const char *name, int nargs, int nresults)
{
    if (!L_) return pcall(nargs, nresults);
    lua_getglobal(T_, name);
    if (!lua_isfunction(T_, -1)) {
        lua_pop(T_, 1 + nargs);
        Result r;
        r.status = Result::Error;
        snprintf(r.message, sizeof r.message, "no function '%s'", name);
        last_ = r;
        return r;
    }
    lua_insert(T_, -(nargs + 1));
    return pcall(nargs, nresults);
}

Result Vm::load_buffer(const char *chunkname, const void *bytecode, size_t size)
{
    Result r;
    if (!L_) {
        copy_msg(r.message, sizeof r.message, "vm not open");
        return last_ = r;
    }
    uint64_t t0 = now_us();
    const uint8_t *b = (const uint8_t *)bytecode;
    if (size < 2) {
        r.status = Result::LoadError;
        copy_msg(r.message, sizeof r.message, "empty bytecode");
        return last_ = r;
    }
    if (b[0] == 0) {  // luau-compile wrote a compile error instead of bytecode
        r.status = Result::LoadError;
        snprintf(r.message, sizeof r.message, "compile error: %.*s", (int)(size - 1 > 120 ? 120 : size - 1),
                 (const char *)b + 1);
        return last_ = r;
    }
    if (b[0] < LBC_VERSION_MIN || b[0] > LBC_VERSION_MAX) {
        r.status = Result::LoadError;
        snprintf(r.message, sizeof r.message, "bytecode version %d, this VM reads %d..%d (recompile with tools/luau)",
                 b[0], (int)LBC_VERSION_MIN, (int)LBC_VERSION_MAX);
        return last_ = r;
    }
    size_t saved_peak = a_.peak;
    a_.peak = a_.cur;
    int st = luau_load(T_, chunkname ? chunkname : "=script", (const char *)bytecode, size, 0);
    if (st != 0) {
        error_text(T_, -1, r.message, sizeof r.message);
        lua_pop(T_, 1);
        r.status = is_mem_msg(r.message) ? Result::Memory : Result::LoadError;
        r.peak = a_.peak;
        if (saved_peak > a_.peak) a_.peak = saved_peak;
        r.us = uint32_t(now_us() - t0);
        return last_ = r;
    }
    size_t load_peak = a_.peak;
    if (saved_peak > a_.peak) a_.peak = saved_peak;
    begin_call();
    r = run_protected(T_, 0, 0, t0);
    if (load_peak > r.peak) r.peak = load_peak;
    r.us = uint32_t(now_us() - t0);
    return last_ = r;
}

Result Vm::load_file(const char *path)
{
    Result r;
    if (!L_) {
        copy_msg(r.message, sizeof r.message, "vm not open");
        return last_ = r;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        r.status = Result::FileError;
        snprintf(r.message, sizeof r.message, "cannot open %s", path);
        return last_ = r;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) {
        fclose(f);
        r.status = n == 0 ? Result::LoadError : Result::FileError;
        snprintf(r.message, sizeof r.message, n == 0 ? "empty file %s" : "cannot read %s", path);
        return last_ = r;
    }
    // The file buffer counts against the budget while it exists (it is real heap). 16 zero bytes of padding: the
    // Luau loader trusts its input and does not bounds-check, so a truncated file reads zeros instead of the heap.
    const size_t kPad = 16;
    size_t need = size_t(n) + kPad;
    if (a_.cur + need > a_.budget) {
        fclose(f);
        r.status = Result::Memory;
        snprintf(r.message, sizeof r.message, "bytecode file (%ld bytes) does not fit in the budget", n);
        return last_ = r;
    }
    char *buf = (char *)malloc(need);
    if (!buf) {
        fclose(f);
        r.status = Result::Memory;
        copy_msg(r.message, sizeof r.message, "no heap for the bytecode file");
        return last_ = r;
    }
    a_.cur += need;
    if (a_.cur > a_.peak) a_.peak = a_.cur;
    size_t got = fread(buf, 1, size_t(n), f);
    fclose(f);
    memset(buf + n, 0, kPad);

    // chunk name "=name.luau": errors read "name.luau:12: message"
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    char chunk[LUA_IDSIZE];
    snprintf(chunk, sizeof chunk, "=%s", base);
    size_t cl = strlen(chunk);
    if (cl > 5 && strcmp(chunk + cl - 5, ".luac") == 0) chunk[cl - 1] = 'u';

    if (got != size_t(n)) {
        r.status = Result::FileError;
        snprintf(r.message, sizeof r.message, "short read %s", path);
    } else {
        r = load_buffer(chunk, buf, size_t(n));
        // the buffer was part of the peak; it is freed now
    }
    free(buf);
    a_.cur -= need;
    return last_ = r;
}

Mem Vm::mem() const { return Mem{a_.cur, a_.peak, cfg_.budget, a_.fails}; }

void Vm::reset_peak() { a_.peak = a_.cur; }

void Vm::gc()
{
    if (L_) lua_gc(L_, LUA_GCCOLLECT, 0);
}

}  // namespace jx::luau
