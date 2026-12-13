# JANUS spike: Luau VM on the ESP32-S3 (Cardputer ADV). Standalone project, default bootloader.
# Reuses firmware/sdkconfig.common (CPU 240 MHz, QIO 80 MHz flash, -O2, USB-Serial-JTAG console)
# and a copy of firmware/partitions.csv; sdkconfig.defaults here overrides what must differ.
cmake_minimum_required(VERSION 3.16)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../../firmware/sdkconfig.common;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(janus_luau_spike)
