# luau_vm: Luau VM (VM/ + Common/ headers) for ESP32-S3. Compiler/Ast stay on the PC.
include(${CMAKE_CURRENT_LIST_DIR}/luau_sources.cmake)
set(LUAU_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../third_party/luau")

set(srcs port/luau_port.cpp)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    luau_vm_sources("${LUAU_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/gen" vm_srcs)
    list(APPEND srcs ${vm_srcs})
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS include "${LUAU_ROOT}/VM/include" "${LUAU_ROOT}/Common/include"
    PRIV_INCLUDE_DIRS "${LUAU_ROOT}/VM/src"
    PRIV_REQUIRES esp_timer)

target_compile_definitions(${COMPONENT_LIB} PUBLIC ${LUAU_VM_DEFINES})
# -fstack-usage writes <obj>.su next to each object so native stack cost per function can be read.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -fno-math-errno -fstack-usage
    # lgc.cpp: false-positive array-bounds in a template branch that is dead for the type; lgcdebug.cpp:
    # uint32_t is "long" on xtensa so %u warns. Both stay warnings, not errors.
    -Wno-error=array-bounds -Wno-error=format
    -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable
    -Wno-maybe-uninitialized -Wno-class-memaccess -Wno-implicit-fallthrough)
