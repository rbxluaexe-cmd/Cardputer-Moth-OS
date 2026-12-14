idf_component_register(SRCS "busy.cpp" "alarms_app.cpp" "wifi_app.cpp" "settings_app.cpp" "customize_app.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES jx_ui jx_core jx_hal jx_boot esp_app_format esp_hw_support)
