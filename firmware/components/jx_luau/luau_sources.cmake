# Luau VM sources for jx_luau. Shared by the ESP-IDF component (CMakeLists.txt here) and the PC simulator
# (tools/sim/luau.cmake), so the device and the simulator run exactly the same VM.
#
#   jx_luau_vm_sources(<generated dir> <out var>)
#
# The VM comes straight from C:\Janus\ref\luau (pinned commit d87dca357ec377579c12e68651356f7d08fbedfb), which is
# never modified. ONE file is not used as-is: lmem.cpp hard-codes 16 KB / 32 KB allocator pages
# (`const size_t kSmallPageSize = 16 * 1024 - ...`), which makes a fresh state cost ~254 KB. A const cannot be
# overridden by a compile definition, so at configure time lmem.cpp is copied to <generated dir>/lmem_paged.cpp with
# those three constants turned into macros (LUAI_SMALLPAGESIZE, LUAI_LARGEPAGESIZE, LUAI_MAXSMALLSIZE). The copy is
# checked: if Luau changes those lines, configure fails instead of silently using big pages.
# lperf.cpp (lua_clock, used by os.clock) is replaced on the device by luau_port.cpp (esp_timer); the PC uses it.

set(JX_LUAU_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../ref/luau")
if(NOT EXISTS "${JX_LUAU_ROOT}/VM/src/lvmexecute.cpp")
    message(FATAL_ERROR "jx_luau: Luau source missing. Run:\n"
        "  git clone https://github.com/luau-lang/luau ref/luau && git -C ref/luau checkout d87dca357ec377579c12e68651356f7d08fbedfb")
endif()
get_filename_component(JX_LUAU_ROOT "${JX_LUAU_ROOT}" ABSOLUTE)

set(JX_LUAU_VM_FILES
    lapi.cpp laux.cpp lbaselib.cpp lbitlib.cpp lbuffer.cpp lbuflib.cpp lbuiltins.cpp
    lcorolib.cpp ldblib.cpp ldebug.cpp ldo.cpp lfunc.cpp lgc.cpp lgcdebug.cpp linit.cpp
    lmathlib.cpp lnumprint.cpp lobject.cpp loslib.cpp lstate.cpp lstring.cpp
    lstrlib.cpp ltable.cpp ltablib.cpp ltm.cpp ludata.cpp lutf8lib.cpp lveclib.cpp
    lvmexecute.cpp lclass.cpp lclasslib.cpp lvmload.cpp lvmutils.cpp)

function(jx_luau_vm_sources GEN_DIR OUT_VAR)
    set(srcs)
    foreach(f ${JX_LUAU_VM_FILES})
        list(APPEND srcs "${JX_LUAU_ROOT}/VM/src/${f}")
    endforeach()

    set(in "${JX_LUAU_ROOT}/VM/src/lmem.cpp")
    set(out "${GEN_DIR}/lmem_paged.cpp")
    file(READ "${in}" text)
    set(old_small "const size_t kSmallPageSize = 16 * 1024 - kExternalAllocatorMetaDataReduction;")
    set(old_large "const size_t kLargePageSize = 32 * 1024 - kExternalAllocatorMetaDataReduction;")
    set(old_maxsmall "const size_t kMaxSmallSizeUsed = 1024;")
    string(FIND "${text}" "${old_small}" p1)
    string(FIND "${text}" "${old_large}" p2)
    string(FIND "${text}" "${old_maxsmall}" p3)
    if(p1 EQUAL -1 OR p2 EQUAL -1 OR p3 EQUAL -1)
        message(FATAL_ERROR "jx_luau: the page-size lines of ref/luau/VM/src/lmem.cpp were not found (Luau changed?); update luau_sources.cmake")
    endif()
    string(REPLACE "${old_small}" "const size_t kSmallPageSize = LUAI_SMALLPAGESIZE - kExternalAllocatorMetaDataReduction;" text "${text}")
    string(REPLACE "${old_large}" "const size_t kLargePageSize = LUAI_LARGEPAGESIZE - kExternalAllocatorMetaDataReduction;" text "${text}")
    string(REPLACE "${old_maxsmall}" "const size_t kMaxSmallSizeUsed = LUAI_MAXSMALLSIZE;" text "${text}")
    set(text "// GENERATED from ${in} by firmware/components/jx_luau/luau_sources.cmake. Do not edit.\n// Only change: the three page-size constants read LUAI_SMALLPAGESIZE / LUAI_LARGEPAGESIZE / LUAI_MAXSMALLSIZE.\n${text}")
    file(MAKE_DIRECTORY "${GEN_DIR}")
    set(old "")
    if(EXISTS "${out}")
        file(READ "${out}" old)
    endif()
    if(NOT old STREQUAL text)  # rewrite only on change, so it is not recompiled at every configure
        file(WRITE "${out}" "${text}")
    endif()
    list(APPEND srcs "${out}")
    set(${OUT_VAR} ${srcs} PARENT_SCOPE)
endfunction()

set(JX_LUAU_INCLUDES "${JX_LUAU_ROOT}/VM/include" "${JX_LUAU_ROOT}/Common/include")
set(JX_LUAU_PRIV_INCLUDES "${JX_LUAU_ROOT}/VM/src")

# Allocator page configuration (overridable only for experiments: cmake -DJX_LUAU_SMALL_PAGE=... on the simulator).
# Measured in the 32-bit simulator (state + all libraries + script thread): 16K/32K/1024 (stock) ~254 KB,
# 1024/2048/256: 40,944 B, 1024/2048/128: 39,648 B, 768/1536/128: 37,736 B, 512/1024/128: 36,680 B (used),
# 384/768/64: 36,624 B. Script peaks drop by about the same 2-4 KB; run time is unchanged within noise.
# Max small size 48 (objects above it get their own heap block instead of a slot in a page) cut the peaks of real games
# by ~3 KB more: Glowmaze 55,544 -> 52,372 B, the micro:bit IO test 54,816 -> 52,110 B (simulator, 512/1024 pages);
# 64: -2.4 KB, 32: about the same as 48, 256-byte pages or 768+ pages: worse. Script time unchanged.
if(NOT DEFINED JX_LUAU_SMALL_PAGE)
    set(JX_LUAU_SMALL_PAGE 512)
endif()
if(NOT DEFINED JX_LUAU_LARGE_PAGE)
    set(JX_LUAU_LARGE_PAGE 1024)
endif()
if(NOT DEFINED JX_LUAU_MAX_SMALL)
    set(JX_LUAU_MAX_SMALL 48)
endif()

# VM configuration, identical on the device and in the simulator. Why each value: see jx_luau.h ("VM configuration").
set(JX_LUAU_DEFINES
    LUA_USE_LONGJMP=1               # errors via setjmp/longjmp (IDF builds with -fno-exceptions)
    LUAI_MAXCCALLS=20               # nested C->Lua re-entries (pcall, metamethods, sort comparators, gsub callbacks)
    LUAI_MAXCALLS=1000              # nested Lua calls (Lua frames live on the VM heap, inside the budget)
    LUA_IDSIZE=64                   # chunk-id buffers on the native stack (default 256)
    LUA_MEMORY_CATEGORIES=8         # default 256: 2 KB of per-category counters in global_State
    LUA_UTAG_LIMIT=16               # default 128
    LUA_LUTAG_LIMIT=16              # default 128
    LUA_EXECUTION_CALLBACK_STORAGE=16  # default 512 B in global_State; only native codegen uses it (not built)
    LUAI_SMALLPAGESIZE=${JX_LUAU_SMALL_PAGE}   # allocator page per size class (Luau default 16 KB)
    LUAI_LARGEPAGESIZE=${JX_LUAU_LARGE_PAGE}   # (Luau default 32 KB)
    LUAI_MAXSMALLSIZE=${JX_LUAU_MAX_SMALL}     # objects above this get their own block (Luau default 1024)
)
