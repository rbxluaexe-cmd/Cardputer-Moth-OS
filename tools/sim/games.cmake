# Phase 6 task C: the STUDIO game runtime in the simulator (included from tools/sim/CMakeLists.txt, after luau.cmake
# and gfx3d.cmake). Build + run with tools/sim/games.ps1 (32-bit, so object sizes and memory numbers match the device).
#   app_sim (SIM_APPS has "game"): + jx_luau + jx_3d + game_sim.cpp
#   demo_gen: builds the demo game scenes (tools/demo_games/build.ps1)
if(NOT TARGET jx_luau)
    add_subdirectory(${JX_COMPONENTS}/jx_luau ${CMAKE_BINARY_DIR}/jx_luau)
endif()
if(NOT TARGET jx_3d)
    add_subdirectory(${JX_COMPONENTS}/jx_3d ${CMAKE_BINARY_DIR}/jx_3d)
endif()

if(TARGET app_sim AND "game" IN_LIST SIM_APPS)
    target_sources(app_sim PRIVATE ${CMAKE_CURRENT_LIST_DIR}/game_sim.cpp)
    target_link_libraries(app_sim PRIVATE jx_luau jx_3d)
    target_compile_definitions(app_sim PRIVATE SIM_DEMO_DIR="${CMAKE_CURRENT_LIST_DIR}/../demo_games")
endif()

add_executable(demo_gen ${CMAKE_CURRENT_LIST_DIR}/../demo_games/demo_gen.cpp)
target_link_libraries(demo_gen PRIVATE jx_3d jx_gfx)
if(MSVC)
    target_compile_definitions(demo_gen PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    target_compile_options(demo_gen PRIVATE /W4 /utf-8)
endif()
