# linksim: the JXL1 link protocol over TCP 127.0.0.1:7878 (PC app development without the device).
#   powershell -ExecutionPolicy Bypass -File tools/sim/linksim/build.ps1   -> tools/sim/linksim/build/Release/linksim.exe
cmake_minimum_required(VERSION 3.16)
project(linksim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SIM ${CMAKE_CURRENT_LIST_DIR}/..)
set(JXC ${CMAKE_CURRENT_LIST_DIR}/../../../firmware/components/jx_core)

# link.cpp is the device's protocol code; storage.cpp maps /data and /sd to folders; core_stub.cpp fakes the rest.
# The manifest switches the process code page to UTF-8, so file names with accents work through the narrow CRT.
add_executable(linksim linksim.cpp ${SIM}/core_stub.cpp ${JXC}/storage.cpp ${JXC}/link.cpp linksim.manifest)
target_include_directories(linksim PRIVATE ${SIM}/stub ${SIM} ${JXC}/include ${JXC})
target_compile_definitions(linksim PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN
                           SIM_FS_DIR="${SIM}")
target_link_libraries(linksim PRIVATE ws2_32)
if(MSVC)
    target_compile_options(linksim PRIVATE /W4 /utf-8 /wd4100 /wd4996)
endif()
