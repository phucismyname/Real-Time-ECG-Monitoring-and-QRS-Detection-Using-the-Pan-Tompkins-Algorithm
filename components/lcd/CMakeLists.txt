idf_component_register(
    SRCS "lcd.c" "lcd_ui.c" "ecg_filter.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_lcd esp_driver_gpio esp_driver_spi
    PRIV_REQUIRES esp_driver_ledc freertos esp_timer ecg_wifi
)
