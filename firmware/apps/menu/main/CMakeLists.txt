idf_component_register(SRCS "main.cpp" "boot_screen.cpp" "drive_screen.cpp" "drive_usb.cpp"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "start_here.txt"
                       REQUIRES jx_shell jx_ui jx_core jx_hal jx_boot jx_assets
                       PRIV_REQUIRES fatfs sdmmc esp_driver_sdspi hal soc esp_system)
# espressif/esp_tinyusb comes from idf_component.yml (component manager), menu app only.

# After an eject the drive must answer "no medium". esp_tinyusb defines tud_msc_test_unit_ready_cb itself, so the
# call from TinyUSB's msc_device.c is redirected to __wrap_tud_msc_test_unit_ready_cb (drive_usb.cpp), which falls
# through to esp_tinyusb's version (__real_...) while the drive is not ejected.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=tud_msc_test_unit_ready_cb" "-Wl,--wrap=sdmmc_write_sectors" "-Wl,--wrap=sdmmc_read_sectors")
