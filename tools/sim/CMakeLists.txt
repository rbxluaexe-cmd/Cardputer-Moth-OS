cmake_minimum_required(VERSION 3.16)
project(jx_sim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(JX_COMPONENTS ${CMAKE_CURRENT_LIST_DIR}/../../firmware/components)
add_subdirectory(${JX_COMPONENTS}/jx_gfx ${CMAKE_BINARY_DIR}/jx_gfx)
add_subdirectory(${JX_COMPONENTS}/jx_assets ${CMAKE_BINARY_DIR}/jx_assets)
add_subdirectory(${JX_COMPONENTS}/jx_ui ${CMAKE_BINARY_DIR}/jx_ui)

add_executable(gfx_demo main.cpp png.cpp)
target_link_libraries(gfx_demo PRIVATE jx_gfx jx_assets)
target_compile_definitions(gfx_demo PRIVATE _CRT_SECURE_NO_WARNINGS SIM_OUT_DIR="${CMAKE_CURRENT_LIST_DIR}/out")
if(MSVC)
    target_compile_options(gfx_demo PRIVATE /W4)
else()
    target_compile_options(gfx_demo PRIVATE -Wall -Wextra)
endif()

# Boot screen preview (Moth logo splash and boot log): tools/sim/out/splash_*.png
add_executable(splash_preview splash_preview.cpp png.cpp ${JX_COMPONENTS}/jx_shell/moth_logo.cpp)
target_include_directories(splash_preview PRIVATE ${JX_COMPONENTS}/jx_shell/include)
target_link_libraries(splash_preview PRIVATE jx_ui jx_gfx jx_assets)
target_compile_definitions(splash_preview PRIVATE _CRT_SECURE_NO_WARNINGS SIM_OUT_DIR="${CMAKE_CURRENT_LIST_DIR}/out")

# Status light colour editor + charging screen: renders led_*.png and checks the editor's keys (exit 1 on failure)
add_executable(led_preview led_preview.cpp png.cpp ${JX_COMPONENTS}/jx_shell/charge_art.cpp)
target_include_directories(led_preview PRIVATE ${JX_COMPONENTS}/jx_shell/include)
target_link_libraries(led_preview PRIVATE jx_ui jx_gfx jx_assets)
target_compile_definitions(led_preview PRIVATE _CRT_SECURE_NO_WARNINGS SIM_OUT_DIR="${CMAKE_CURRENT_LIST_DIR}/out")

# Host tests of the moth.conf / theme parser
add_executable(userconf_test userconf_test.cpp ${JX_COMPONENTS}/jx_core/userconf.cpp)
target_include_directories(userconf_test PRIVATE ${JX_COMPONENTS}/jx_core/include)

# UI gallery: renders every widget of jx_ui in both faces to tools/sim/out/gallery_*.png
add_executable(ui_gallery gallery.cpp png.cpp)
target_link_libraries(ui_gallery PRIVATE jx_ui jx_gfx jx_assets)
target_compile_definitions(ui_gallery PRIVATE _CRT_SECURE_NO_WARNINGS SIM_OUT_DIR="${CMAKE_CURRENT_LIST_DIR}/out")
if(MSVC)
    target_compile_options(ui_gallery PRIVATE /W4)
    target_compile_options(jx_ui PRIVATE /W3)
else()
    target_compile_options(ui_gallery PRIVATE -Wall -Wextra)
    target_compile_options(jx_ui PRIVATE -Wall -Wextra)
endif()

# App simulator: one or more SCHOOL apps driven by a key script (tools/sim/app.ps1 -App calc -Script ...).
# SIM_APPS picks which apps are compiled, so one app's half-written code never breaks another's build.
set(SIM_APPS "" CACHE STRING "apps built into app_sim: SCHOOL calc;notes;timer;timetable;reminders  STUDIO media;files;lab;remote  system settings")
if(SIM_APPS)
    set(JXC ${JX_COMPONENTS}/jx_core)
    set(SCHOOL_MAIN ${CMAKE_CURRENT_LIST_DIR}/../../firmware/apps/school/main)
    set(STUDIO_MAIN ${CMAKE_CURRENT_LIST_DIR}/../../firmware/apps/studio/main)
    file(GLOB APP_SRCS CONFIGURE_DEPENDS ${SCHOOL_MAIN}/school_*.cpp)
    set(APP_DEFS)
    if("remote" IN_LIST SIM_APPS AND NOT "lab" IN_LIST SIM_APPS)
        list(APPEND SIM_APPS lab)  # Remote sends through the Lab IR port (lab_stub.cpp)
    endif()
    if("files" IN_LIST SIM_APPS AND NOT "media" IN_LIST SIM_APPS)
        list(APPEND SIM_APPS media)  # Files plays through the Media player
    endif()
    foreach(a ${SIM_APPS})
        file(GLOB s CONFIGURE_DEPENDS ${SCHOOL_MAIN}/${a}_*.cpp ${STUDIO_MAIN}/${a}_*.cpp)
        list(APPEND APP_SRCS ${s})
        string(TOUPPER ${a} A)
        list(APPEND APP_DEFS SIM_HAS_${A})
    endforeach()
    add_executable(app_sim app_sim.cpp png.cpp core_stub.cpp ${JXC}/storage.cpp ${JXC}/timer.cpp
                   ${JXC}/reminders.cpp ${JXC}/wake.cpp ${JXC}/media.cpp ${APP_SRCS})
    if("settings" IN_LIST SIM_APPS)  # Settings (jx_sysapps) with fake hardware values (sys_stub.cpp)
        set(SYSA ${JX_COMPONENTS}/jx_sysapps)
        target_sources(app_sim PRIVATE sys_stub.cpp ${SYSA}/settings_app.cpp)
        target_include_directories(app_sim PRIVATE ${CMAKE_CURRENT_LIST_DIR}/stub_sys ${SYSA}/include
                                   ${JX_COMPONENTS}/jx_hal/include ${JX_COMPONENTS}/jx_boot/include)
    endif()
    if("lab" IN_LIST SIM_APPS)
        set(JXL ${JX_COMPONENTS}/jx_lab)
        target_sources(app_sim PRIVATE lab_stub.cpp ${JXL}/ir_encode.cpp ${JXL}/ir_db.cpp ${JXL}/ir_db_data.cpp
                       ${JXL}/ir_file.cpp ${JXL}/net_util.cpp)
        target_include_directories(app_sim PRIVATE ${JX_COMPONENTS}/jx_lab/include)
    endif()
    target_include_directories(app_sim PRIVATE ${CMAKE_CURRENT_LIST_DIR}/stub ${CMAKE_CURRENT_LIST_DIR}
                               ${JXC}/include ${JXC} ${SCHOOL_MAIN} ${STUDIO_MAIN})
    target_include_directories(app_sim PRIVATE ${JX_COMPONENTS}/jx_hal/include)  # jx_rowhash.h (panel model)
    target_link_libraries(app_sim PRIVATE jx_ui jx_gfx jx_assets)
    target_compile_definitions(app_sim PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX ${APP_DEFS}
                               SIM_OUT_DIR="${CMAKE_CURRENT_LIST_DIR}/out" SIM_FS_DIR="${CMAKE_CURRENT_LIST_DIR}")
    if(MSVC)
        target_compile_options(app_sim PRIVATE /W4 /utf-8 /wd4100 /wd4996)
    endif()
endif()

# media.cpp reads files with plain fopen(): in the simulator that must hit the simulated card folder
if(MSVC)
    set_source_files_properties(${JX_COMPONENTS}/jx_core/media.cpp PROPERTIES COMPILE_OPTIONS "/FIsim_fopen.h")
endif()

# Host tests of the platform-free jx_core parts (tools/sim/core_test.ps1)
set(JXC_T ${JX_COMPONENTS}/jx_core)
add_executable(core_test core_test.cpp core_stub.cpp ${JXC_T}/storage.cpp ${JXC_T}/timer.cpp ${JXC_T}/reminders.cpp ${JXC_T}/wake.cpp ${JXC_T}/media.cpp)
target_include_directories(core_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/stub ${CMAKE_CURRENT_LIST_DIR} ${JXC_T}/include ${JXC_T})
target_compile_definitions(core_test PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX SIM_FS_DIR="${CMAKE_CURRENT_LIST_DIR}")
if(MSVC)
    target_compile_options(core_test PRIVATE /W4 /utf-8 /wd4100 /wd4996)
endif()

# Phase 6: each builder owns its own file (optional until it exists)
include(${CMAKE_CURRENT_LIST_DIR}/luau.cmake OPTIONAL)
include(${CMAKE_CURRENT_LIST_DIR}/gfx3d.cmake OPTIONAL)
include(${CMAKE_CURRENT_LIST_DIR}/games.cmake OPTIONAL)

# Host tests of the IR encoders, the IR code database and the .ir file reader (tools/ir/ir_test.ps1)
set(JXL_T ${JX_COMPONENTS}/jx_lab)
add_executable(ir_test ${CMAKE_CURRENT_LIST_DIR}/../ir/ir_test.cpp ${JXL_T}/ir_encode.cpp ${JXL_T}/ir_db.cpp
               ${JXL_T}/ir_db_data.cpp ${JXL_T}/ir_file.cpp ${JXL_T}/net_util.cpp)
target_include_directories(ir_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/stub ${JXL_T}/include)
target_compile_definitions(ir_test PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(ir_test PRIVATE /W4 /utf-8 /wd4996)
else()
    target_compile_options(ir_test PRIVATE -Wall -Wextra)
endif()
