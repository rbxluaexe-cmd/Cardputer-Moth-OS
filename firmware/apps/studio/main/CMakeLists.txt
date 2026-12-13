# main.cpp + every STUDIO app (<app>_*.cpp). Re-run the build (cmake) after adding a file.
file(GLOB APP_SRCS "${CMAKE_CURRENT_LIST_DIR}/*_*.cpp")
idf_component_register(SRCS "main.cpp" ${APP_SRCS} INCLUDE_DIRS "."
                       REQUIRES jx_shell jx_sysapps jx_ui jx_core jx_hal jx_boot jx_assets jx_lab jx_luau jx_3d)
