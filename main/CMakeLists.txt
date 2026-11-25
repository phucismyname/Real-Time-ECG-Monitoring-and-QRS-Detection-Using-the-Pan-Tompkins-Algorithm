idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES qrs ads1293 ecg_wifi lcd esp_driver_gpio
)
