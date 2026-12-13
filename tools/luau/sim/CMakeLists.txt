# Stand-alone 32-bit build of luau_sim (tools/sim/luau.cmake): object sizes match the ESP32-S3.
# Used by tools/luau/build.ps1 -Test.
cmake_minimum_required(VERSION 3.16)
project(luau_sim32 CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(${CMAKE_CURRENT_LIST_DIR}/../../sim/luau.cmake)
