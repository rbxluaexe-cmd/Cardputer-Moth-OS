# Phase 6 task B: jx_3d engine in the simulator (included from tools/sim/CMakeLists.txt).
#   gfx3d_demo: test scenes -> tools/sim/out/g3d_*.png (+ .j3d), coverage / fuzz / robustness checks, PC timings.
#   Build + run: powershell -ExecutionPolicy Bypass -File tools/sim/gfx3d.ps1
add_subdirectory(${JX_COMPONENTS}/jx_3d ${CMAKE_BINARY_DIR}/jx_3d)

add_executable(gfx3d_demo ${CMAKE_CURRENT_LIST_DIR}/gfx3d_demo.cpp ${CMAKE_CURRENT_LIST_DIR}/png.cpp)
target_link_libraries(gfx3d_demo PRIVATE jx_3d jx_gfx)
target_compile_definitions(gfx3d_demo PRIVATE _CRT_SECURE_NO_WARNINGS SIM_OUT_DIR="${CMAKE_CURRENT_LIST_DIR}/out")
if(MSVC)
    target_compile_options(gfx3d_demo PRIVATE /W4 /utf-8)
else()
    target_compile_options(gfx3d_demo PRIVATE -Wall -Wextra)
endif()
