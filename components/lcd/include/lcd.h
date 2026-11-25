#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"

// ADS1293 uses SPI2_HOST; reserve SPI3_HOST for the LCD.
#define LCD_SPI_HOST   SPI3_HOST

#define LCD_PIN_SCLK   GPIO_NUM_14
#define LCD_PIN_MOSI   GPIO_NUM_15
#define LCD_PIN_CS     GPIO_NUM_16
#define LCD_PIN_DC     GPIO_NUM_17
#define LCD_PIN_RST    GPIO_NUM_18
#define LCD_PIN_BL     GPIO_NUM_21

// Assumes a native 240x320 module, rotated to landscape.
#define LCD_WIDTH      320
#define LCD_HEIGHT     240
#define LCD_INVERT_COLOR true
#define LCD_MIRROR_X     true
#define LCD_MIRROR_Y     false
#define LCD_BACKLIGHT_ON_LEVEL 1

#define BTN_MENU_GPIO  GPIO_NUM_6
#define BTN_UP_GPIO    GPIO_NUM_7
#define BTN_DOWN_GPIO  GPIO_NUM_8
#define BTN_OK_GPIO    GPIO_NUM_9

// Buttons connect their GPIO to GND when pressed (internal pull-ups).
esp_err_t lcd_init(void);
esp_lcd_panel_handle_t lcd_get_panel(void);
// Non-blocking: display congestion never stalls the acquisition task.
void lcd_submit_sample(float sample, uint64_t index, bool qrs_event,
                       uint64_t r_index, unsigned bpm, unsigned rr_ms, bool valid);
