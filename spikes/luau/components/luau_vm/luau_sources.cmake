# Shared by the ESP-IDF component (this folder) and the PC harness (spikes/luau_host/harness).
# Produces the list of Luau VM sources to compile, with lmem.cpp rewritten so the allocator
# page sizes become macros (LUAI_SMALLPAGESIZE / LUAI_LARGEPAGESIZE). third_party/ stays pristine.
#
#   luau_vm_sources(<luau root> <generated dir> <out var>)
#
# lperf.cpp (lua_clock) is left out on purpose: each platform provides lua_clock itself.

set(LUAU_VM_FILES
    lapi.cpp laux.cpp lbaselib.cpp lbitlib.cpp lbuffer.cpp lbuflib.cpp lbuiltins.cpp
    lcorolib.cpp ldblib.cpp ldebug.cpp ldo.cpp lfunc.cpp lgc.cpp lgcdebug.cpp linit.cpp
    lmathlib.cpp lnumprint.cpp lobject.cpp loslib.cpp lstate.cpp lstring.cpp
    lstrlib.cpp ltable.cpp ltablib.cpp ltm.cpp ludata.cpp lutf8lib.cpp lveclib.cpp
    lvmexecute.cpp lclass.cpp lclasslib.cpp lvmload.cpp lvmutils.cpp)

function(luau_vm_sources LUAU_ROOT GEN_DIR OUT_VAR)
    set(srcs)
    foreach(f ${LUAU_VM_FILES})
        list(APPEND srcs "${LUAU_ROOT}/VM/src/${f}")
    endforeach()

    # lmem.cpp with configurable page sizes
    set(in "${LUAU_ROOT}/VM/src/lmem.cpp")
    set(out "${GEN_DIR}/lmem_paged.cpp")
    file(READ "${in}" text)
    set(old_small "const size_t kSmallPageSize = 16 * 1024 - kExternalAllocatorMetaDataReduction;")
    set(old_large "const size_t kLargePageSize = 32 * 1024 - kExternalAllocatorMetaDataReduction;")
    set(old_maxsmall "const size_t kMaxSmallSizeUsed = 1024;")
    string(FIND "${text}" "${old_maxsmall}" p3)
    string(FIND "${text}" "${old_small}" p1)
    string(FIND "${text}" "${old_large}" p2)
    if(p1 EQUAL -1 OR p2 EQUAL -1 OR p3 EQUAL -1)
        message(FATAL_ERROR "luau_vm: lmem.cpp page-size lines not found; the Luau version changed, update luau_sources.cmake")
    endif()
    string(REPLACE "${old_small}" "const size_t kSmallPageSize = LUAI_SMALLPAGESIZE - kExternalAllocatorMetaDataReduction;" text "${text}")
    string(REPLACE "${old_maxsmall}" "const size_t kMaxSmallSizeUsed = LUAI_MAXSMALLSIZE;" text "${text}")
    string(REPLACE "${old_large}" "const size_t kLargePageSize = LUAI_LARGEPAGESIZE - kExternalAllocatorMetaDataReduction;" text "${text}")
    set(text "// GENERATED from ${in} by luau_sources.cmake. Do not edit.\n#ifndef LUAI_SMALLPAGESIZE\n#define LUAI_SMALLPAGESIZE (16 * 1024)\n#endif\n#ifndef LUAI_LARGEPAGESIZE\n#define LUAI_LARGEPAGESIZE (32 * 1024)\n#endif\n#ifndef LUAI_MAXSMALLSIZE\n#define LUAI_MAXSMALLSIZE 1024\n#endif\n${text}")
    file(MAKE_DIRECTORY "${GEN_DIR}")
    # only rewrite when changed, so the file is not rebuilt every configure
    if(EXISTS "${out}")
        file(READ "${out}" old)
    else()
        set(old "")
    endif()
    if(NOT old STREQUAL text)
        file(WRITE "${out}" "${text}")
    endif()
    list(APPEND srcs "${out}")
    set(${OUT_VAR} ${srcs} PARENT_SCOPE)
endfunction()

# Device/PC-independent configuration. Keep in sync with README.md.
if(NOT DEFINED LUAU_SMALL_PAGE)
    set(LUAU_SMALL_PAGE 1024)
endif()
if(NOT DEFINED LUAU_MAX_SMALL)
    set(LUAU_MAX_SMALL 256)
endif()
if(NOT DEFINED LUAU_LARGE_PAGE)
    set(LUAU_LARGE_PAGE 2048)
endif()
set(LUAU_VM_DEFINES
    LUA_USE_LONGJMP=1          # errors via setjmp/longjmp, no C++ exceptions needed
    LUAI_MAXCCALLS=20          # nested C->Lua re-entries; ~0.5 KB native stack each (see README)
    LUAI_MAXCALLS=1000         # nested Lua calls (Lua stack lives on the heap)
    LUA_IDSIZE=64              # chunk-id buffers on the native stack
    LUA_MEMORY_CATEGORIES=8    # default 256 (1 KB of counters in global_State)
    LUA_UTAG_LIMIT=16          # default 128
    LUA_LUTAG_LIMIT=16         # default 128
    LUAI_SMALLPAGESIZE=${LUAU_SMALL_PAGE}   # Luau default 16 KB pages per size class
    LUAI_LARGEPAGESIZE=${LUAU_LARGE_PAGE}   # Luau default 32 KB
    LUAI_MAXSMALLSIZE=${LUAU_MAX_SMALL}     # objects above this get their own block; Luau default 1024
)
