cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../../sdkconfig.common;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
set(JANUS_APP_SUBTYPE ota_1)  # size check against the STUDIO slot (3.5 MB), see jx_boot/project_include.cmake
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(janus_studio)
