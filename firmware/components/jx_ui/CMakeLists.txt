# JANUS UI framework (platform-free). ESP-IDF component or host static lib (tools/sim).
set(JX_UI_SRCS ui.cpp themes.cpp)
if(ESP_PLATFORM)
    file(GLOB JX_UI_EXTRA ${CMAKE_CURRENT_LIST_DIR}/widgets/*.cpp)  # IDF also runs this in script mode
else()
    file(GLOB JX_UI_EXTRA CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/widgets/*.cpp)
endif()
if(ESP_PLATFORM)
    idf_component_register(SRCS ${JX_UI_SRCS} ${JX_UI_EXTRA}
                           INCLUDE_DIRS include
                           REQUIRES jx_gfx jx_assets jx_common)
else()
    list(TRANSFORM JX_UI_SRCS PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
    add_library(jx_ui STATIC ${JX_UI_SRCS} ${JX_UI_EXTRA})
    target_include_directories(jx_ui PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include ${CMAKE_CURRENT_LIST_DIR}/../jx_common/include)
    target_link_libraries(jx_ui PUBLIC jx_gfx jx_assets)
    target_compile_features(jx_ui PUBLIC cxx_std_17)
endif()
