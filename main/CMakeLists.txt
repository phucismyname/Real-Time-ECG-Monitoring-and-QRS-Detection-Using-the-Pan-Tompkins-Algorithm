idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES ads1293 ecg_wifi esp_driver_gpio
)
