# jx_luau: Luau VM (ref/luau VM + Common headers; no compiler, no codegen) with a budgeted, sandboxed API.
# Builds as an ESP-IDF component and as a host static library for the simulator (tools/sim/luau.cmake).
include(${CMAKE_CURRENT_LIST_DIR}/luau_sources.cmake)

set(JX_LUAU_OWN_SRCS jx_luau.cpp luau_port.cpp)

if(ESP_PLATFORM)
    set(srcs ${JX_LUAU_OWN_SRCS} luau_console.cpp)
    if(NOT CMAKE_BUILD_EARLY_EXPANSION)
        jx_luau_vm_sources("${CMAKE_CURRENT_BINARY_DIR}/gen" vm_srcs)
        list(APPEND srcs ${vm_srcs})
    endif()
    idf_component_register(SRCS ${srcs}
                           INCLUDE_DIRS include ${JX_LUAU_INCLUDES}
                           PRIV_INCLUDE_DIRS ${JX_LUAU_PRIV_INCLUDES}
                           PRIV_REQUIRES jx_core jx_hal esp_timer)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ${JX_LUAU_DEFINES})
    target_compile_options(${COMPONENT_LIB} PRIVATE
        -fno-math-errno
        # Luau sources: lgc.cpp has a false-positive array-bounds warning in a branch that is dead for the type,
        # lgcdebug.cpp prints uint32_t (long on xtensa) with %u. Keep them warnings, not errors.
        -Wno-error=array-bounds -Wno-error=format -Wno-format
        -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable
        -Wno-maybe-uninitialized -Wno-class-memaccess -Wno-implicit-fallthrough -Wno-missing-field-initializers)
    if(JX_LUAU_OPT)  # optional size/speed experiment: idf.py -DJX_LUAU_OPT=-Os build
        target_compile_options(${COMPONENT_LIB} PRIVATE ${JX_LUAU_OPT})
    endif()
else()
    jx_luau_vm_sources("${CMAKE_CURRENT_BINARY_DIR}/gen" vm_srcs)
    list(TRANSFORM JX_LUAU_OWN_SRCS PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
    add_library(jx_luau STATIC ${JX_LUAU_OWN_SRCS} ${vm_srcs} "${JX_LUAU_ROOT}/VM/src/lperf.cpp")
    target_include_directories(jx_luau PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include ${JX_LUAU_INCLUDES})
    target_include_directories(jx_luau PRIVATE ${JX_LUAU_PRIV_INCLUDES})
    target_compile_definitions(jx_luau PUBLIC ${JX_LUAU_DEFINES})
    target_compile_features(jx_luau PUBLIC cxx_std_17)
    if(MSVC)
        target_compile_definitions(jx_luau PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(jx_luau PRIVATE /W1 /O2 /EHsc)
        # same as ref/luau/CMakeLists.txt: MSVC's SSA PRE pass slows the interpreter loop down
        set_source_files_properties("${JX_LUAU_ROOT}/VM/src/lvmexecute.cpp" PROPERTIES COMPILE_OPTIONS /d2ssa-pre-)
    else()
        target_compile_options(jx_luau PRIVATE -O2 -fno-math-errno)
    endif()
endif()
