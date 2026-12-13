# Generated bitmap fonts (see tools/assets/gen.js). Works as an ESP-IDF component and as a host static lib.
if(ESP_PLATFORM)
    file(GLOB JX_ASSETS_SRCS ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)  # IDF also runs this in script mode
else()
    file(GLOB JX_ASSETS_SRCS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
endif()

if(ESP_PLATFORM)
    idf_component_register(SRCS ${JX_ASSETS_SRCS}
                           INCLUDE_DIRS include
                           REQUIRES jx_gfx)
else()
    add_library(jx_assets STATIC ${JX_ASSETS_SRCS})
    target_include_directories(jx_assets PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
    target_link_libraries(jx_assets PUBLIC jx_gfx)
    target_compile_features(jx_assets PUBLIC cxx_std_17)
endif()
