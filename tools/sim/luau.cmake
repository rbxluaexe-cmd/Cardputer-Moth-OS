# Phase 6 task A: luau_sim, the Luau VM test runner (same jx_luau sources as the device).
# Included from tools/sim/CMakeLists.txt (x64, with the other simulator targets) and from
# tools/luau/sim/CMakeLists.txt (32-bit build, so pointer/object sizes and memory numbers match the ESP32-S3;
# that is the one tools/luau/build.ps1 -Test uses).
if(NOT DEFINED JX_COMPONENTS)
    set(JX_COMPONENTS ${CMAKE_CURRENT_LIST_DIR}/../../firmware/components)
endif()
if(NOT TARGET jx_luau)
    add_subdirectory(${JX_COMPONENTS}/jx_luau ${CMAKE_BINARY_DIR}/jx_luau)
endif()

add_executable(luau_sim ${CMAKE_CURRENT_LIST_DIR}/luau_sim.cpp)
target_link_libraries(luau_sim PRIVATE jx_luau)
if(MSVC)
    target_compile_definitions(luau_sim PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    target_compile_options(luau_sim PRIVATE /W4 /utf-8 /EHsc)
endif()
