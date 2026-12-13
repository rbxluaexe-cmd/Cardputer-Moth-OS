# JANUS 3D engine. Platform-free C++17 (host static library for tools/sim); on the device it also builds the
# "g3d" console bench (src/g3d_console.cpp, the only file with ESP-IDF includes).
set(JX_3D_SRCS src/g3d_math.cpp src/g3d_scene.cpp src/g3d_render.cpp src/g3d_build.cpp)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${JX_3D_SRCS} src/g3d_console.cpp
                           INCLUDE_DIRS include
                           REQUIRES jx_gfx
                           PRIV_REQUIRES jx_core jx_hal jx_ui esp_timer heap freertos)
    # -fno-math-errno: sqrtf inline with the S3 FPU. JX3D_IRAM=1 would put the span loops in IRAM (~0.3 KB);
    # off by default: the loops are small and stay in the flash cache during a frame.
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -O2 -fno-math-errno)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE JX3D_IRAM=0)
else()
    list(TRANSFORM JX_3D_SRCS PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
    add_library(jx_3d STATIC ${JX_3D_SRCS})
    target_include_directories(jx_3d PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
    target_link_libraries(jx_3d PUBLIC jx_gfx)
    target_compile_features(jx_3d PUBLIC cxx_std_17)
    if(MSVC)
        target_compile_options(jx_3d PRIVATE /W4 /O2 /fp:precise /D_CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(jx_3d PRIVATE -Wall -Wextra -O2)
    endif()
endif()
