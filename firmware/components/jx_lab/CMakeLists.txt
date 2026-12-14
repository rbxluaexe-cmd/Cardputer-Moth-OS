# Lab hardware experiments (phase 5). Linked by STUDIO only; Bluetooth parts compile to stubs where
# CONFIG_BT_NIMBLE_ENABLED is off (SCHOOL, MENU), so the component builds everywhere.
# bt is always required (its headers only exist when Bluetooth is on; the code is #if-guarded).
set(req jx_hal jx_core esp_driver_rmt esp_driver_gpio esp_driver_ledc esp_driver_i2c esp_adc esp_timer lwip bt)
idf_component_register(SRCS "imu.cpp" "mic.cpp" "ir.cpp" "ir_encode.cpp" "ir_db.cpp" "ir_db_data.cpp" "ir_file.cpp" "net.cpp" "net_util.cpp" "ble.cpp" "grove.cpp" "lab_console.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES ${req})
