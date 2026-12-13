# PC harness: the same Luau VM sources + bench.cpp built as a 32-bit Windows exe, so object
# sizes (pointers, TValue, page headers) match the ESP32-S3 and memory numbers can be checked
# before anything is flashed. Page sizes: -DLUAU_SMALL_PAGE=.. -DLUAU_LARGE_PAGE=..
cmake_minimum_required(VERSION 3.16)
project(luau_spike_host CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SPIKE "${CMAKE_CURRENT_LIST_DIR}/../../luau")
set(LUAU_ROOT "${SPIKE}/third_party/luau")
include("${SPIKE}/components/luau_vm/luau_sources.cmake")
luau_vm_sources("${LUAU_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/gen" vm_srcs)

add_executable(luau_spike_host
    host_main.cpp
    "${SPIKE}/main/bench.cpp"
    "${SPIKE}/components/luau_vm/port/luau_port.cpp"
    "${LUAU_ROOT}/VM/src/lperf.cpp"
    ${vm_srcs})
target_include_directories(luau_spike_host PRIVATE
    "${SPIKE}/main" "${SPIKE}/components/luau_vm/include"
    "${LUAU_ROOT}/VM/include" "${LUAU_ROOT}/Common/include" "${LUAU_ROOT}/VM/src")
target_compile_definitions(luau_spike_host PRIVATE ${LUAU_VM_DEFINES} _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(luau_spike_host PRIVATE /W1 /EHsc)
    set_source_files_properties("${LUAU_ROOT}/VM/src/lvmexecute.cpp" PROPERTIES COMPILE_FLAGS /d2ssa-pre-)
endif()
