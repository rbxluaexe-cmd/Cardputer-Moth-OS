idf_component_register(SRCS "shell.cpp" "power.cpp" "system_screens.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES jx_ui jx_core jx_hal jx_boot jx_assets esp_pm esp_timer)
