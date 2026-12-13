# JANUS software renderer. Pure C++17; builds as an ESP-IDF component and as a host static library.
set(JX_GFX_SRCS src/jx_gfx.cpp src/jx_shapes.cpp)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${JX_GFX_SRCS}
                           INCLUDE_DIRS include
                           PRIV_INCLUDE_DIRS src)
    # -fno-math-errno lets GCC inline sqrtf with the S3 FPU sequence instead of calling libm
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -O2 -fno-math-errno)
else()
    list(TRANSFORM JX_GFX_SRCS PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
    add_library(jx_gfx STATIC ${JX_GFX_SRCS})
    target_include_directories(jx_gfx PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
    target_include_directories(jx_gfx PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)
    target_compile_features(jx_gfx PUBLIC cxx_std_17)
    if(MSVC)
        target_compile_options(jx_gfx PRIVATE /W4 /O2)
    else()
        target_compile_options(jx_gfx PRIVATE -Wall -Wextra -O2)
    endif()
endif()
