// JANUS Luau feasibility spike: portable benchmark core (device + PC harness).
// Bytecode comes from bytecode_blobs.h, generated on the PC by spikes/luau_host/compile.ps1.
#include "bench_platform.h"
#include "bytecode_blobs.h"

#include "lua.h"
#include "lualib.h"
#include "luau_port.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Reference results from the 32-bit PC harness (float/double rounding may differ in the last bits).
#ifndef EXPECT_FRAME_VEC
#define EXPECT_FRAME_VEC (-10861.352933)
#endif
#ifndef EXPECT_FRAME_TBL
#define EXPECT_FRAME_TBL (-10861.349693)
#endif

// GC pacing used on the device (see the comment in bench_run). Luau defaults: 200 / 200 / 1.
#ifndef BENCH_GCGOAL
#define BENCH_GCGOAL 120
#endif
#ifndef BENCH_GCSTEPMUL
#define BENCH_GCSTEPMUL 400
#endif
#ifndef BENCH_GCSTEPSIZE
#define BENCH_GCSTEPSIZE 1
#endif

// ---------------------------------------------------------------------------------------------
// Tracking allocator (lua_newstate(alloc, ud)): current/peak bytes requested by the VM, plus an
// optional hard cap used by the out-of-memory test.

struct Tracker
{
    size_t cur;
    size_t peak;
    size_t limit; // 0 = unlimited
    size_t calls;
    size_t live;
    size_t largest;
    size_t fails;
    size_t misaligned8; // blocks the system heap returned that are not 8-byte aligned
};

static Tracker g_tr;
char g_bench_summary[640];
static bool g_trace;

static void* tracking_alloc(void* ud, void* ptr, size_t osize, size_t nsize)
{
    Tracker* t = (Tracker*)ud;
    t->calls++;
    if (nsize == 0)
    {
        if (ptr)
        {
            free(ptr);
            t->cur -= osize;
            t->live--;
        }
        return NULL;
    }
    size_t old = ptr ? osize : 0;
    if (t->limit && nsize > old && t->cur + (nsize - old) > t->limit)
    {
        t->fails++;
        return NULL;
    }
    void* p = realloc(ptr, nsize);
    if (!p)
    {
        t->fails++;
        return NULL;
    }
    if (!ptr)
        t->live++;
    if (((uintptr_t)p & 7) != 0)
        t->misaligned8++;
    t->cur = t->cur - old + nsize;
    if (t->cur > t->peak)
        t->peak = t->cur;
    if (g_trace)
        printf("    alloc %u -> %u (cur %u)\n", unsigned(old), unsigned(nsize), unsigned(t->cur));
    if (nsize > t->largest)
        t->largest = nsize;
    return p;
}

// ---------------------------------------------------------------------------------------------
// C functions exposed to scripts

static uint32_t g_pixels;
static uint32_t g_pixel_hash;

static int l_draw_pixel(lua_State* L)
{
    int x = luaL_checkinteger(L, 1);
    int y = luaL_checkinteger(L, 2);
    int c = luaL_checkinteger(L, 3);
    g_pixels++;
    g_pixel_hash += uint32_t(x * 31 + y * 7 + c);
    return 0;
}

static int l_draw_pixel_count(lua_State* L)
{
    lua_pushinteger(L, int(g_pixels));
    return 1;
}

// ---------------------------------------------------------------------------------------------
// helpers

static double ms_since(uint64_t t0)
{
    return double(plat_time_us() - t0) / 1000.0;
}

static void heap_line(const char* label)
{
    size_t fr = 0, lg = 0, mn = 0;
    if (plat_heap(&fr, &lg, &mn))
        printf("  %-34s vm cur=%7u peak=%7u | heap free=%7u largest=%7u min=%7u\n", label, unsigned(g_tr.cur), unsigned(g_tr.peak),
            unsigned(fr), unsigned(lg), unsigned(mn));
    else
        printf("  %-34s vm cur=%7u peak=%7u\n", label, unsigned(g_tr.cur), unsigned(g_tr.peak));
}

static const BytecodeBlob* find_blob(const char* name)
{
    for (size_t i = 0; i < kBlobCount; i++)
        if (strcmp(kBlobs[i].name, name) == 0)
            return &kBlobs[i];
    return NULL;
}

struct RunOut
{
    int status;          // lua_pcall status (0 = ok)
    double ms;           // run time (excludes load)
    double load_ms;      // luau_load time
    size_t load_bytes;   // VM bytes held right after load (protos, constants)
    size_t peak_delta;   // peak VM bytes during the run, above the pre-load level
    size_t after_run;    // VM bytes right after the run (garbage still around)
    size_t after_gc;     // VM bytes after a full GC
    double num[4];
    char str[2][96];
    char err[160];
};

// Loads a blob into a fresh sandboxed thread, runs it with numeric args, keeps up to 4 results.
static bool run_blob(lua_State* L, const char* name, const double* args, int nargs, int nres, RunOut& o)
{
    memset(&o, 0, sizeof(o));
    const BytecodeBlob* b = find_blob(name);
    if (!b)
    {
        snprintf(o.err, sizeof(o.err), "no blob '%s'", name);
        o.status = -1;
        return false;
    }

    lua_gc(L, LUA_GCCOLLECT, 0);
    size_t base = g_tr.cur;

    lua_State* T = lua_newthread(L);
    luaL_sandboxthread(T);

    uint64_t t0 = plat_time_us();
    int st = luau_load(T, name, (const char*)b->data, b->size, 0);
    o.load_ms = ms_since(t0);
    o.load_bytes = g_tr.cur - base;
    if (st != 0)
    {
        snprintf(o.err, sizeof(o.err), "load: %s", lua_tostring(T, -1));
        o.status = -2;
        lua_pop(L, 1);
        return false;
    }
    for (int i = 0; i < nargs; i++)
        lua_pushnumber(T, args[i]);

    g_tr.peak = g_tr.cur;
    t0 = plat_time_us();
    o.status = lua_pcall(T, nargs, nres, 0);
    o.ms = ms_since(t0);
    o.peak_delta = g_tr.peak - base;

    if (o.status != 0)
    {
        const char* e = lua_tostring(T, -1);
        snprintf(o.err, sizeof(o.err), "%s", e ? e : "(non-string error)");
    }
    else
    {
        int s = 0;
        for (int i = 0; i < nres && i < 4; i++)
        {
            int idx = -nres + i;
            if (lua_type(T, idx) == LUA_TNUMBER)
                o.num[i] = lua_tonumber(T, idx);
            else if (lua_type(T, idx) == LUA_TSTRING && s < 2)
                snprintf(o.str[s++], sizeof(o.str[0]), "%s", lua_tostring(T, idx));
        }
    }
    lua_settop(T, 0);
    lua_pop(L, 1); // drop the thread
    o.after_run = g_tr.cur - base;
    lua_gc(L, LUA_GCCOLLECT, 0);
    o.after_gc = g_tr.cur;
    plat_yield();
    return o.status == 0;
}

static void print_run(const char* label, const RunOut& o, bool pass, const char* extra)
{
    size_t fr = 0, lg = 0, mn = 0;
    bool hv = plat_heap(&fr, &lg, &mn);
    printf("[%-10s] %s %9.2f ms | load %4.2f ms +%u B | peak +%u B | left +%u B | after GC vm=%u", label, pass ? "OK  " : "FAIL", o.ms,
        o.load_ms, unsigned(o.load_bytes), unsigned(o.peak_delta), unsigned(o.after_run), unsigned(o.after_gc));
    if (hv)
        printf(" heap=%u/%u", unsigned(fr), unsigned(lg));
    printf("%s%s\n", extra && *extra ? " | " : "", extra ? extra : "");
    if (o.err[0])
        printf("             error: %s\n", o.err);
}

static bool near(double a, double b, double rel)
{
    double d = fabs(a - b);
    double m = fabs(b) > 1.0 ? fabs(b) : 1.0;
    return d <= rel * m;
}

// ---------------------------------------------------------------------------------------------

int bench_run()
{
    int failures = 0;
    char extra[200];
    printf("\n==== JANUS Luau spike on %s ====\n", plat_name());
    printf("blobs: %u, sizeof(void*)=%u sizeof(lua_Number)=%u LUA_VECTOR_SIZE=%d\n", unsigned(kBlobCount), unsigned(sizeof(void*)),
        unsigned(sizeof(double)), LUA_VECTOR_SIZE);

    size_t h0 = 0, l0 = 0, m0 = 0;
    bool have_heap = plat_heap(&h0, &l0, &m0);

    // ---- state creation cost -----------------------------------------------------------------
    printf("\n-- state --\n");
    heap_line("before lua_newstate");
    luau_port_enable_flags();
    g_trace = getenv("BENCH_TRACE") != NULL;
    lua_State* L = lua_newstate(tracking_alloc, &g_tr);
    if (!L)
    {
        printf("LUAU_SPIKE FAIL lua_newstate returned NULL\n");
        return 1;
    }
    size_t vm_state = g_tr.cur;
    heap_line("after lua_newstate");

    luaL_openlibs(L);
    size_t vm_libs = g_tr.cur;
    g_trace = false;
    heap_line("after luaL_openlibs");

    lua_pushcfunction(L, l_draw_pixel, "draw_pixel");
    lua_setglobal(L, "draw_pixel");
    lua_pushcfunction(L, l_draw_pixel_count, "draw_pixel_count");
    lua_setglobal(L, "draw_pixel_count");
    luaL_sandbox(L);
    heap_line("after bindings + luaL_sandbox");

    // GC pacing. Luau has no emergency GC: a failed allocation is an immediate "not enough memory"
    // even when most of the heap is garbage, so on a small heap the collector must stay close.
    int gcgoal = BENCH_GCGOAL, gcstepmul = BENCH_GCSTEPMUL, gcstepsize = BENCH_GCSTEPSIZE;
    if (const char* e = getenv("BENCH_GCGOAL"))
        gcgoal = atoi(e);
    if (const char* e = getenv("BENCH_GCSTEPMUL"))
        gcstepmul = atoi(e);
    if (const char* e = getenv("BENCH_GCSTEPSIZE"))
        gcstepsize = atoi(e);
    int def_goal = lua_gc(L, LUA_GCSETGOAL, gcgoal);
    int def_mul = lua_gc(L, LUA_GCSETSTEPMUL, gcstepmul);
    int def_size = lua_gc(L, LUA_GCSETSTEPSIZE, gcstepsize);
    printf("  GC: goal %d%% (Luau default %d), stepmul %d%% (default %d), stepsize %d KB (default %d)\n", gcgoal, def_goal, gcstepmul, def_mul,
        gcstepsize, def_size);

    lua_gc(L, LUA_GCCOLLECT, 0);
    size_t vm_ready = g_tr.cur;
    size_t vm_ready_peak = g_tr.peak;
    heap_line("after full GC");
    size_t h1 = 0, l1 = 0, m1 = 0;
    plat_heap(&h1, &l1, &m1);
    printf("  allocator: %u calls, %u live blocks, largest request %u B, %u blocks not 8-byte aligned\n", unsigned(g_tr.calls),
        unsigned(g_tr.live), unsigned(g_tr.largest), unsigned(g_tr.misaligned8));
    if (have_heap)
        printf("  => fresh sandboxed state: %u B requested by VM, %u B taken from system heap\n", unsigned(vm_ready), unsigned(h0 - h1));

    // ---- benchmarks --------------------------------------------------------------------------
    printf("\n-- benchmarks (time excludes luau_load; peak/left are VM bytes above the pre-load level) --\n");
    RunOut o;
    double a[2];

    a[0] = 25;
    bool ok = run_blob(L, "fib", a, 1, 1, o) && o.num[0] == 75025;
    snprintf(extra, sizeof(extra), "fib(25)=%.0f", o.num[0]);
    print_run("fib", o, ok, extra);
    failures += !ok;
    double t_fib = o.ms;

    // 10,000 numbers: may not fit (16 B per array slot, power-of-two growth); then try 2,000.
    double t_tbl10k = -1, t_tbl2k = -1;
    size_t peak_tbl10k = 0;
    const int tn[2] = {10000, 2000};
    for (int k = 0; k < 2; k++)
    {
        int n = tn[k];
        int m = n / 10;
        double expect = 2.0 * (0.5 * n * (n + 1) / 2.0) + n + double(m) * (m + 1) / 2.0;
        a[0] = n;
        ok = run_blob(L, "tables", a, 1, 1, o) && o.num[0] == expect;
        snprintf(extra, sizeof(extra), "n=%d sum=%.1f", n, o.num[0]);
        print_run(k == 0 ? "tables10k" : "tables2k", o, ok, extra);
        if (k == 0)
        {
            t_tbl10k = ok ? o.ms : -1;
            peak_tbl10k = o.peak_delta;
            if (!ok && o.status == LUA_ERRMEM)
                printf("             (10,000-number table did not fit: out of memory is a result, not a VM bug)\n");
            else
                failures += !ok;
        }
        else
        {
            t_tbl2k = o.ms;
            failures += !ok;
        }
    }

    a[0] = 2000;
    ok = run_blob(L, "strings", a, 1, 1, o) && o.num[0] == 18911;
    snprintf(extra, sizeof(extra), "len sum=%.0f", o.num[0]);
    print_run("strings", o, ok, extra);
    failures += !ok;
    double t_str = o.ms;

    a[0] = 200;
    a[1] = 60;
    ok = run_blob(L, "frame_vec", a, 2, 1, o) && near(o.num[0], EXPECT_FRAME_VEC, 1e-4);
    snprintf(extra, sizeof(extra), "200 ents x 60 frames, %.3f ms/frame, sum=%.6f", o.ms / 60.0, o.num[0]);
    print_run("frame_vec", o, ok, extra);
    failures += !ok;
    double t_vec = o.ms;

    ok = run_blob(L, "frame_tbl", a, 2, 1, o) && near(o.num[0], EXPECT_FRAME_TBL, 1e-8);
    snprintf(extra, sizeof(extra), "200 ents x 60 frames, %.3f ms/frame, sum=%.6f", o.ms / 60.0, o.num[0]);
    print_run("frame_tbl", o, ok, extra);
    failures += !ok;
    double t_tblf = o.ms;

    a[0] = 20000;
    ok = run_blob(L, "gc", a, 1, 1, o) && o.num[0] == 400020200.0;
    snprintf(extra, sizeof(extra), "20,000 tables + closures, result=%.0f", o.num[0]);
    print_run("gc", o, ok, extra);
    failures += !ok;
    double t_gc = o.ms;
    size_t peak_gc = o.peak_delta;

    a[0] = 100000;
    ok = run_blob(L, "arith", a, 1, 4, o) && o.num[0] == 2500100000.0;
    double ns_dbl = (o.num[1] - o.num[3]) * 1e9 / 100000, ns_vec = (o.num[2] - o.num[3]) * 1e9 / 100000, ns_loop = o.num[3] * 1e9 / 100000;
    snprintf(extra, sizeof(extra), "per iter: empty %.0f ns, +double mul-add %.0f ns, +vector mul-add %.0f ns", ns_loop, ns_dbl, ns_vec);
    print_run("arith", o, ok, extra);
    failures += !ok;

    // ---- binding overhead --------------------------------------------------------------------
    printf("\n-- bindings --\n");
    g_pixels = 0;
    a[0] = 10000;
    ok = run_blob(L, "bind", a, 1, 4, o) && o.num[0] == 10000 && g_pixels == 10000;
    double ns_empty = o.num[1] * 1e9 / 10000, ns_luacall = (o.num[2] - o.num[1]) * 1e9 / 10000,
           ns_ccall = (o.num[3] - o.num[1]) * 1e9 / 10000;
    snprintf(extra, sizeof(extra), "10,000 calls: Lua->C draw_pixel %.0f ns/call, Lua->Lua %.0f ns/call (loop %.0f ns)", ns_ccall, ns_luacall,
        ns_empty);
    print_run("bind", o, ok, extra);
    failures += !ok;

    // C -> Lua: host calls a Lua update(dt) 10,000 times with lua_pcall
    double ns_c2lua = -1;
    {
        const BytecodeBlob* b = find_blob("callback");
        lua_State* T = lua_newthread(L);
        luaL_sandboxthread(T);
        bool cok = b && luau_load(T, "callback", (const char*)b->data, b->size, 0) == 0 && lua_pcall(T, 0, 1, 0) == 0 &&
                   lua_type(T, -1) == LUA_TFUNCTION;
        double last = 0;
        uint64_t t0 = plat_time_us();
        for (int i = 0; cok && i < 10000; i++)
        {
            lua_pushvalue(T, -1);
            lua_pushnumber(T, 1.0 / 60.0);
            if (lua_pcall(T, 1, 1, 0) != 0)
            {
                cok = false;
                break;
            }
            last = lua_tonumber(T, -1);
            lua_pop(T, 1);
        }
        double ms = ms_since(t0);
        cok = cok && last == 10000;
        ns_c2lua = ms * 1e6 / 10000;
        printf("[%-10s] %s %9.2f ms | 10,000 C->Lua lua_pcall(update, dt): %.0f ns/call\n", "callback", cok ? "OK  " : "FAIL", ms, ns_c2lua);
        failures += !cok;
        lua_settop(T, 0);
        lua_pop(L, 1);
        lua_gc(L, LUA_GCCOLLECT, 0);
    }

    // ---- error handling ----------------------------------------------------------------------
    printf("\n-- errors (longjmp) --\n");
    ok = run_blob(L, "errors", NULL, 0, 3, o) && o.num[0] == 15;
    snprintf(extra, sizeof(extra), "mask=%.0f (15 = all four caught)", o.num[0]);
    print_run("errors", o, ok, extra);
    printf("             C arg error: %s\n             recursion:   %s\n", o.str[0], o.str[1]);
    failures += !ok;
    size_t peak_err = o.peak_delta;

    // deepest native recursion the VM allows (LUAI_MAXCCALLS), with a big C frame on top
    ok = run_blob(L, "cdepth", NULL, 0, 2, o) && o.num[0] >= 10 && strstr(o.str[0], "C stack overflow") != NULL;
    int cdepth = int(o.num[0]);
    size_t stack_after_cdepth = plat_stack_unused();
    snprintf(extra, sizeof(extra), "reached %d nested C->Lua calls (LUAI_MAXCCALLS=%d), stack never used so far: %u B", cdepth, LUAI_MAXCCALLS,
        unsigned(stack_after_cdepth));
    print_run("cdepth", o, ok, extra);
    printf("             error: %s\n", o.str[0]);
    failures += !ok;

    // out of memory under a 48 KB cap, then prove the state still works
    size_t cap_base = g_tr.cur;
    g_tr.limit = g_tr.cur + 48 * 1024;
    size_t fails_before = g_tr.fails;
    run_blob(L, "oom", NULL, 0, 0, o);
    g_tr.limit = 0;
    bool oom_ok = o.status == LUA_ERRMEM;
    snprintf(extra, sizeof(extra), "status=%d (LUA_ERRMEM=%d), %u refused allocations", o.status, LUA_ERRMEM, unsigned(g_tr.fails - fails_before));
    print_run("oom", o, oom_ok, extra);
    a[0] = 15;
    bool alive = run_blob(L, "fib", a, 1, 1, o) && o.num[0] == 610;
    printf("             state usable after OOM: %s (fib(15)=%.0f), vm=%u B (was %u B before the cap)\n", alive ? "yes" : "NO", o.num[0],
        unsigned(g_tr.cur), unsigned(cap_base));
    failures += !(oom_ok && alive);

    // ---- teardown ----------------------------------------------------------------------------
    printf("\n-- teardown --\n");
    heap_line("before lua_close");
    lua_close(L);
    heap_line("after lua_close");
    size_t h2 = 0, l2 = 0, m2 = 0;
    plat_heap(&h2, &l2, &m2);
    bool leak = g_tr.cur != 0;
    if (leak)
        printf("  LEAK: %u VM bytes still allocated after lua_close\n", unsigned(g_tr.cur));
    failures += leak;
    size_t stack_unused = plat_stack_unused();
    printf("  native stack never used: %u B\n", unsigned(stack_unused));
    printf("  allocator: %u calls, largest request %u B, %u not 8-byte aligned\n", unsigned(g_tr.calls), unsigned(g_tr.largest),
        unsigned(g_tr.misaligned8));

    snprintf(g_bench_summary, sizeof(g_bench_summary), "LUAU_SPIKE %s fails=%d state=%uB libs=%uB ready=%uB(peak %uB) sysheap_cost=%uB fib25=%.0fms tbl10k=%.1fms(peak %uB) "
           "tbl2k=%.1fms str=%.1fms vec=%.3fms/f tblf=%.3fms/f gc=%.1fms(peak %uB) c_call=%.0fns lua_call=%.0fns c2lua=%.0fns "
           "dbl_op=%.0fns vec_op=%.0fns err_peak=%uB cdepth=%d minheap=%u stack_unused=%uB",
        failures ? "FAIL" : "OK", failures, unsigned(vm_state), unsigned(vm_libs), unsigned(vm_ready), unsigned(vm_ready_peak),
        unsigned(have_heap ? h0 - h1 : 0), t_fib, t_tbl10k, unsigned(peak_tbl10k), t_tbl2k, t_str, t_vec / 60.0, t_tblf / 60.0, t_gc,
        unsigned(peak_gc), ns_ccall, ns_luacall, ns_c2lua, ns_dbl, ns_vec, unsigned(peak_err), cdepth, unsigned(m2), unsigned(stack_unused));
    printf("\n%s\n", g_bench_summary);
    return failures;
}
