idf_component_register(SRCS "console.cpp" "settings.cpp" "clock.cpp" "wifi.cpp" "sound.cpp" "mp3_decoder.cpp" "media.cpp"
                            "jrt.cpp" "jrt_builtins.cpp" "alarm_logic.cpp" "alarms.cpp" "core_console.cpp"
                            "storage.cpp" "timer.cpp" "reminders.cpp" "wake.cpp" "link.cpp"
                            "status_led.cpp" "userconf.cpp"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "."
                       REQUIRES jx_hal jx_boot esp_driver_usb_serial_jtag esp_timer esp_app_format
                                nvs_flash esp_wifi esp_netif esp_event lwip fatfs wear_levelling)
