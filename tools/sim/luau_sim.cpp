// luau_sim: runs Luau bytecode (.luac) with the same jx_luau sources and limits as the device.
//
//   luau_sim [--budget KB] [--time MS] [--ticks N] [--stop-after MS] [--gcgoal %] [--stepmul %] [--libmask 0x..] [--check] [--libs] file.luac...
//
// Every file runs in a fresh VM (so its peak is its own). With --check, the first "--@expect" line of the sibling
// .luau source sets the expected result and per-test options, e.g.
//   --@expect status=ok print=75025
//   --@expect status=error message=error.luau:9:
//   --@expect status=timeout time=300
//   --@expect status=stopped stop_after=200 time=0
//   --@expect status=memory after=alive        (then calls global alive() in the same VM: must succeed)
// --libs prints what the state and each standard library cost.
// Exit code = number of failed checks. Build: tools/luau/build.ps1 -Test (32-bit, like the ESP32-S3).
#include "jx_luau.h"
#include "lua.h"

#include <atomic>
#include <chrono>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

using namespace jx::luau;

struct Opts {
    size_t budget_kb = 48;
    uint32_t time_ms = 5000;
    uint32_t ticks = 0;
    int stop_after_ms = -1;
};
static int g_gcgoal = 0, g_stepmul = 0;  // 0 = jx_luau defaults
static uint32_t g_libs = LIB_GAME;

struct Expect {
    bool have = false;
    std::string status, print, message, after;
};

static std::vector<std::string> g_prints;

static void print_cb(void *, const char *s, size_t n)
{
    g_prints.emplace_back(s, n);
    printf("    | %.*s\n", (int)n, s);
}

static std::string sibling_source(const std::string &luac)
{
    std::string s = luac;
    if (s.size() > 5 && s.compare(s.size() - 5, 5, ".luac") == 0) s[s.size() - 1] = 'u';
    return s;
}

// "--@expect key=value key=value": values run to the next " key=" (so messages may contain spaces)
static void parse_expect(const std::string &src_path, Opts &o, Expect &e)
{
    FILE *f = fopen(src_path.c_str(), "rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        const char *p = strstr(line, "--@expect");
        if (!p) continue;
        e.have = true;
        std::string rest = p + 9;
        while (!rest.empty() && (rest.back() == '\n' || rest.back() == '\r')) rest.pop_back();
        size_t i = 0;
        while (i < rest.size()) {
            while (i < rest.size() && rest[i] == ' ') i++;
            size_t eq = rest.find('=', i);
            if (eq == std::string::npos) break;
            std::string key = rest.substr(i, eq - i);
            size_t next = eq + 1, end = rest.size();
            for (size_t k = eq + 1; k < rest.size(); k++) {
                if (rest[k] == ' ') {
                    size_t eq2 = rest.find('=', k + 1), sp2 = rest.find(' ', k + 1);
                    if (eq2 != std::string::npos && (sp2 == std::string::npos || eq2 < sp2)) {
                        end = k;
                        break;
                    }
                }
            }
            std::string val = rest.substr(next, end - next);
            if (key == "status") e.status = val;
            else if (key == "print") e.print = val;
            else if (key == "message") e.message = val;
            else if (key == "after") e.after = val;
            else if (key == "time") o.time_ms = (uint32_t)atoi(val.c_str());
            else if (key == "ticks") o.ticks = (uint32_t)atoi(val.c_str());
            else if (key == "budget") o.budget_kb = (size_t)atoi(val.c_str());
            else if (key == "stop_after") o.stop_after_ms = atoi(val.c_str());
            i = end;
        }
        break;
    }
    fclose(f);
}

static void lib_costs()
{
    struct L {
        const char *name;
        uint32_t bit;
    } libs[] = {{"coroutine", LIB_COROUTINE}, {"table", LIB_TABLE}, {"os", LIB_OS},       {"string", LIB_STRING},
                {"math", LIB_MATH},           {"debug", LIB_DEBUG}, {"utf8", LIB_UTF8},   {"bit32", LIB_BIT32},
                {"buffer", LIB_BUFFER},       {"vector", LIB_VECTOR}};
    Config c;
    c.budget = 1 << 20;
    c.libs = 0;
    Vm vm;
    vm.open(c);
    size_t base = vm.mem().cur;
    printf("state + base library + script thread: %u B (open peak %u B)\n", (unsigned)base, (unsigned)vm.mem().peak);
    vm.close();
    for (auto &l : libs) {
        c.libs = l.bit;
        vm.open(c);
        printf("  + %-9s %5d B\n", l.name, (int)(vm.mem().cur - base));
        vm.close();
    }
    c.libs = LIB_GAME;
    vm.open(c);
    printf("LIB_GAME (default): %u B, open peak %u B\n", (unsigned)vm.mem().cur, (unsigned)vm.mem().peak);
    vm.close();
    c.libs = LIB_ALL;
    vm.open(c);
    printf("LIB_ALL: %u B, open peak %u B\n", (unsigned)vm.mem().cur, (unsigned)vm.mem().peak);
    vm.close();
}

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    Opts base;
    bool check = false;
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--budget" && i + 1 < argc) base.budget_kb = (size_t)atoi(argv[++i]);
        else if (a == "--time" && i + 1 < argc) base.time_ms = (uint32_t)atoi(argv[++i]);
        else if (a == "--ticks" && i + 1 < argc) base.ticks = (uint32_t)atoi(argv[++i]);
        else if (a == "--stop-after" && i + 1 < argc) base.stop_after_ms = atoi(argv[++i]);
        else if (a == "--gcgoal" && i + 1 < argc) g_gcgoal = atoi(argv[++i]);
        else if (a == "--stepmul" && i + 1 < argc) g_stepmul = atoi(argv[++i]);
        else if (a == "--libmask" && i + 1 < argc) g_libs = (uint32_t)strtoul(argv[++i], nullptr, 0);
        else if (a == "--check") check = true;
        else if (a == "--libs") lib_costs();
        else files.push_back(a);
    }
    printf("luau_sim: %d-bit build, budget %u KB default\n", (int)(sizeof(void *) * 8), (unsigned)base.budget_kb);

    int failures = 0;
    for (const std::string &path : files) {
        Opts o = base;
        Expect e;
        if (check) parse_expect(sibling_source(path), o, e);
        const char *name = path.c_str();
        for (const char *p = name; *p; p++)
            if (*p == '/' || *p == '\\') name = p + 1;

        Vm vm;
        Config cfg;
        cfg.budget = o.budget_kb * 1024;
        cfg.print = print_cb;
        cfg.limits.time_ms = o.time_ms;
        cfg.limits.ticks = o.ticks;
        cfg.libs = g_libs;
        if (g_gcgoal) cfg.gc_goal = g_gcgoal;
        if (g_stepmul) cfg.gc_stepmul = g_stepmul;
        g_prints.clear();
        printf("%s\n", name);
        if (!vm.open(cfg)) {
            printf("  FAIL open: %s\n", vm.last().message);
            failures++;
            continue;
        }
        size_t open_bytes = vm.mem().cur;
        vm.reset_peak();

        std::thread stopper;
        std::atomic<bool> finished{false};
        if (o.stop_after_ms >= 0) {
            stopper = std::thread([&] {
                auto t_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(o.stop_after_ms);
                while (!finished && std::chrono::steady_clock::now() < t_end)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (!finished) vm.request_stop();
            });
        }
        Result r = vm.load_file(path.c_str());
        finished = true;
        if (stopper.joinable()) stopper.join();
        Mem m = vm.mem();

        bool after_ok = true;
        std::string after_msg;
        if (!e.after.empty()) {
            vm.clear_stop();
            Result a = vm.call_global(e.after.c_str(), 0, 1);
            after_ok = a.ok();
            after_msg = a.ok() ? "ok" : a.message;
            lua_settop(vm.script(), 0);
        }
        vm.close();
        size_t leak = vm.mem().cur;

        printf("  status=%s time=%.3f ms peak=%u B (open %u B, script +%d B) budget=%u B refused=%u%s%s\n",
               status_name(r.status), r.us / 1000.0, (unsigned)r.peak, (unsigned)open_bytes,
               (int)(r.peak - open_bytes), (unsigned)cfg.budget, (unsigned)m.fails, leak ? " LEAK=" : "",
               leak ? std::to_string(leak).c_str() : "");
        if (r.message[0]) printf("  message: %s\n", r.message);
        if (!e.after.empty()) printf("  after: %s() -> %s\n", e.after.c_str(), after_msg.c_str());

        if (check) {
            std::string why;
            if (!e.have) why = "no --@expect line";
            else if (!e.status.empty() && e.status != status_name(r.status)) why = "status " + std::string(status_name(r.status)) + ", expected " + e.status;
            else if (!e.message.empty() && !strstr(r.message, e.message.c_str())) why = "message lacks '" + e.message + "'";
            else if (!e.print.empty()) {
                bool found = false;
                for (auto &s : g_prints) found = found || s.find(e.print) != std::string::npos;
                if (!found) why = "no print containing '" + e.print + "'";
            }
            if (why.empty() && !after_ok) why = "state not usable afterwards: " + after_msg;
            if (why.empty() && leak) why = "memory leak after close";
            printf("  %s%s\n", why.empty() ? "PASS" : "FAIL: ", why.c_str());
            failures += !why.empty();
        }
    }
    if (check) printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures;
}
