idf_component_register(SRCS "board.cpp" "display.cpp" "keyboard.cpp" "audio.cpp" "battery.cpp" "sd.cpp" "led_power.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES jx_common driver esp_lcd esp_adc fatfs sdmmc esp_timer esp_driver_i2c esp_driver_i2s
                                esp_driver_spi esp_driver_ledc esp_driver_rmt esp_driver_gpio esp_driver_usb_serial_jtag
                                esp_driver_sdspi)
