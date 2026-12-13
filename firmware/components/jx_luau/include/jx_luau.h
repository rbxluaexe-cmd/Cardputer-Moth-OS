// jx_luau: the Luau VM on the Cardputer (and, from the same sources, in the PC simulator).
//
// Only the VM is on the device: scripts are compiled to bytecode on the PC by luau-compile built from the SAME
// Luau commit (ref/luau @ d87dca357ec377579c12e68651356f7d08fbedfb, it writes bytecode v14; this VM reads v3..v14).
// tools/luau/build.ps1 builds the compiler and compiles tools/luau/tests/*.luau.
//
// Typical use (game runtime):
//
//     jx::luau::Config cfg;                 // 48 KB budget, LIB_GAME libraries
//     cfg.print = my_print;                 // print() output
//     cfg.open_extra = register_engine;     // your bindings, registered before the globals are made read-only
//     jx::luau::Vm vm;
//     if (!vm.open(cfg)) ...                // vm.last().message says why
//     vm.limits.time_ms = 50;               // per call: a frame's update() may not run longer than this
//     jx::luau::Result r = vm.load_file("/sd/janus/games/x/main.luac");   // runs the top-level chunk
//     ...each frame:  lua_pushnumber(vm.script(), dt);  r = vm.call_global("update", 1, 0);
//     ...ESC (any task):  vm.request_stop();
//     vm.close();
//
// Memory: every byte the VM asks for goes through a budget allocator. `Mem::cur` is what the VM holds now, `peak`
// the highest value since reset_peak(), `budget` the hard cap. An allocation over the cap fails, which Luau turns into
// a "not enough memory" error (status Result::Memory); the state stays usable afterwards. Luau has no emergency GC,
// so the collector runs close behind the allocations (gc goal 120 %, step multiplier 400 %, tripled above 75 % of the
// budget; see budget_alloc in jx_luau.cpp).
// Costs (32-bit simulator = same object sizes as the ESP32-S3; tools/luau/build.ps1 -Test prints them):
//   state + base library + script thread ~14.4 KB; LIB_GAME ~30.2 KB; LIB_ALL ~36.7 KB. The rest of the budget is the
//   script's: its bytecode while loading, functions, tables, strings, the Lua stack.
// Bytecode files are trusted input: Luau's loader checks the version byte but not the structure, so a corrupt file
// can crash. Check a size/CRC (game package) before loading files that did not come from luau-compile.
//
// Threads: a Vm is used from one task at a time. request_stop() is the exception: any task may call it.
//
// VM configuration (compile definitions in luau_sources.cmake, shared with the simulator):
//   LUA_USE_LONGJMP=1          errors via setjmp/longjmp, no C++ exceptions
//   LUAI_SMALLPAGESIZE=512, LUAI_LARGEPAGESIZE=1024, LUAI_MAXSMALLSIZE=128
//                              Luau allocates small objects from per-size-class pages; stock 16/32 KB pages cost
//                              ~254 KB for an empty state. Objects over 128 B get their own heap block. (lmem.cpp is compiled from a generated copy with
//                              these constants as macros; see luau_sources.cmake. ref/luau is untouched.)
//   LUAI_MAXCCALLS=20          C->Lua nesting (pcall, metamethods, sort comparators, string pattern depth);
//                              each level costs ~0.5 KB of native stack
//   LUAI_MAXCALLS=1000         Lua call depth ("stack overflow" error beyond; frames are on the VM heap)
//   LUA_IDSIZE=64, LUA_MEMORY_CATEGORIES=8, LUA_UTAG_LIMIT=16, LUA_LUTAG_LIMIT=16,
//   LUA_EXECUTION_CALLBACK_STORAGE=16   smaller fixed tables inside global_State
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <atomic>

struct lua_State;

namespace jx::luau {

// Standard libraries (bit mask for Config::libs). The base library (print, pairs, pcall, type, ...) is always opened.
enum Lib : uint32_t {
    LIB_COROUTINE = 1u << 0,
    LIB_TABLE = 1u << 1,
    LIB_OS = 1u << 2,      // os.clock / os.time / os.date / os.difftime only (Luau has no os.execute etc.)
    LIB_STRING = 1u << 3,
    LIB_MATH = 1u << 4,
    LIB_DEBUG = 1u << 5,   // debug.traceback / debug.info only
    LIB_UTF8 = 1u << 6,
    LIB_BIT32 = 1u << 7,
    LIB_BUFFER = 1u << 8,
    LIB_VECTOR = 1u << 9,
    LIB_ALL = (1u << 10) - 1,  // ~36.7 KB with the state
    // Default: what a game script needs (time comes from the engine, so no os). ~30.2 KB with the state.
    LIB_GAME = LIB_COROUTINE | LIB_TABLE | LIB_STRING | LIB_MATH | LIB_BIT32 | LIB_VECTOR,
};

using PrintFn = void (*)(void *ud, const char *text, size_t len);  // one print() call, no trailing newline
using OpenFn = void (*)(lua_State *L, void *ud);                    // register extra globals/libraries on L
using PollFn = bool (*)(void *ud);                                   // return true to stop the script

// Per-call execution limits (apply to every load_file/load_buffer/pcall/call_global). 0 = no limit.
struct Limits {
    uint32_t time_ms = 0;  // wall time of one call (checked every Config::poll_ms by a timer: no cost per instruction)
    uint32_t ticks = 0;    // VM safepoints of one call (loop back-edges + calls + returns). Costs ~50 % speed on
                           // call-heavy code (the VM calls back at every safepoint); prefer time_ms.
};

struct Config {
    size_t budget = 48 * 1024;  // hard cap on bytes held by the VM (state + libraries + script + its data)
    uint32_t libs = LIB_GAME;
    PrintFn print = nullptr;    // nullptr: print() writes to stdout
    void *print_ud = nullptr;
    OpenFn open_extra = nullptr;  // called after the standard libraries, BEFORE the globals are made read-only
    void *open_ud = nullptr;
    PollFn poll = nullptr;        // called on the script's task about every poll_ms while a script runs (ESC check,
    void *poll_ud = nullptr;      // feeding the watchdog); returning true stops the script (Result::Stopped)
    uint32_t poll_ms = 10;        // heartbeat period: also the resolution of Limits::time_ms
    Limits limits;                // initial Vm::limits
    int gc_goal = 120;            // Luau defaults 200 / 200; see the note on memory above
    int gc_stepmul = 400;
};

struct Mem {
    size_t cur;      // bytes the VM holds now
    size_t peak;     // highest cur since open() or reset_peak()
    size_t budget;
    uint32_t fails;  // allocations refused by the budget since open()
};

struct Result {
    enum Status : uint8_t {
        Ok,
        Error,    // runtime error (message has "file.luau:line: ..." when the bytecode has line info, i.e. -g1)
        Memory,   // the budget was hit ("not enough memory")
        Timeout,  // Limits::time_ms
        TickLimit,// Limits::ticks
        Stopped,  // request_stop() or poll() returned true
        LoadError,// bad/corrupt bytecode or wrong bytecode version
        FileError,// file missing/unreadable
        NotOpen,
    };
    Status status = NotOpen;
    uint32_t us = 0;       // wall time of the call (load + run for load_*)
    size_t peak = 0;       // VM peak during the call (bytes, absolute)
    char message[160] = {};
    bool ok() const { return status == Ok; }
};

const char *status_name(Result::Status s);  // "ok", "error", "memory", "timeout", "ticks", "stopped", "load", "file", "closed"

class Vm {
public:
    Vm() = default;
    ~Vm() { close(); }
    Vm(const Vm &) = delete;
    Vm &operator=(const Vm &) = delete;

    // Creates the state, opens the libraries, calls cfg.open_extra, makes the globals read-only (luaL_sandbox) and
    // creates the script thread (its own writable global table that falls back to the read-only one).
    bool open(const Config &cfg);
    void close();  // frees everything (Mem::cur is 0 afterwards)
    bool is_open() const { return L_ != nullptr; }

    // Load bytecode (file or memory) into the script thread and run its top-level chunk under `limits`.
    // chunkname: shown in error messages; load_file uses the file name with ".luac" shown as ".luau".
    Result load_file(const char *path);
    Result load_buffer(const char *chunkname, const void *bytecode, size_t size);

    // Call the function below the nargs arguments on top of script()'s stack, under `limits`. Results stay on
    // script()'s stack on success (the caller pops them); on failure the stack is restored to below the function.
    Result pcall(int nargs, int nresults);
    // Same for a global function of the script: push the arguments on script() first. Missing function -> Error.
    Result call_global(const char *name, int nargs, int nresults);

    void request_stop();       // any task: the running (or next) call ends with Result::Stopped
    void clear_stop();         // done automatically at the start of each call

    Mem mem() const;
    void reset_peak();
    void gc();                 // full collection
    const Result &last() const { return last_; }  // result of the last call (or of open())

    lua_State *state() const { return L_; }   // main state: register bindings here (only before open() returns:
                                              // use Config::open_extra), registry, etc.
    lua_State *script() const { return T_; }  // the thread scripts run on: push args / read results here

    Limits limits;

    // ---- internal (used by the C callbacks) ----
    struct Alloc {
        size_t cur, peak, budget;
        uint32_t fails;
        size_t early, urgent;  // GC pressure thresholds (bytes), see budget_alloc in jx_luau.cpp
        int stepmul, stepmul_pressed;
        void *g;               // the VM's global_State
    };

private:
    friend struct VmAccess;
    Result run_protected(lua_State *T, int nargs, int nresults, uint64_t t0);
    void begin_call();
    void arm_interrupt();

    lua_State *L_ = nullptr;
    lua_State *T_ = nullptr;
    int T_ref_ = -1;
    Alloc a_ = {};
    Config cfg_;
    Result last_;

    // interrupt state (per call)
    struct Heartbeat *hb_ = nullptr;
    std::atomic<bool> stop_{false};
    uint8_t reason_ = 0;          // Result::Status that ended the call, 0 = none
    uint64_t deadline_us_ = 0;
    uint64_t next_poll_us_ = 0;
    uint32_t ticks_ = 0;
    uint32_t tick_limit_ = 0;
    std::atomic<bool> running_{false};
};

// Platform glue (luau_port.cpp): monotonic microseconds, and a periodic timer that calls fn(arg) from another
// task/thread every period_ms until heartbeat_stop() (which waits for a call in progress to finish).
uint64_t now_us();
struct Heartbeat;
Heartbeat *heartbeat_start(uint32_t period_ms, void (*fn)(void *), void *arg);
void heartbeat_stop(Heartbeat *hb);

// Console commands (device only): `luau run <path.luac> [budget_kb] [time_ms]`, `luau mem`.
// The lead calls this from the app's on_ready (STUDIO).
void register_console();

}  // namespace jx::luau
