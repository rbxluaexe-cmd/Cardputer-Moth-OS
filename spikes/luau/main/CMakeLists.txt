idf_component_register(
    SRCS main.cpp bench.cpp
    INCLUDE_DIRS .
    PRIV_REQUIRES luau_vm esp_timer)
