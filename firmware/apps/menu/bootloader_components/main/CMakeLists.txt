idf_component_register(SRCS "bootloader_start.c"
                    INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../../../components/jx_boot/include"
                    REQUIRES bootloader bootloader_support esp_rom)

idf_build_get_property(scripts BOOTLOADER_LINKER_SCRIPT)
target_linker_script(${COMPONENT_LIB} INTERFACE "${scripts}")
