idf_component_register(SRCS "shell.cpp" "power.cpp" "system_screens.cpp" "splash.cpp" "moth_logo.cpp" "user_theme.cpp" "charge_art.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES jx_ui jx_core jx_hal jx_boot jx_assets esp_pm esp_timer)
