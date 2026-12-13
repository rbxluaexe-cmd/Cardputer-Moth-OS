# Moth OS Lite: one system with every app. The apps themselves stay in apps/school/main and apps/studio/main (the
# dual-boot edition still builds them there); Lite compiles the same files into one image.
set(SCHOOL "${CMAKE_CURRENT_LIST_DIR}/../../school/main")
set(STUDIO "${CMAKE_CURRENT_LIST_DIR}/../../studio/main")
file(GLOB APP_SRCS "${CMAKE_CURRENT_LIST_DIR}/*_*.cpp" "${SCHOOL}/*_*.cpp" "${STUDIO}/*_*.cpp")
idf_component_register(SRCS "main.cpp" ${APP_SRCS} INCLUDE_DIRS "." "${SCHOOL}" "${STUDIO}"
                       REQUIRES jx_shell jx_sysapps jx_ui jx_core jx_hal jx_boot jx_assets jx_lab jx_luau jx_3d)
