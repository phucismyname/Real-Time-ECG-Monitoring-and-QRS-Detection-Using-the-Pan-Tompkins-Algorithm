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
#define LCD_PIN_BL     GPIO_NUM_38

// Assumes a native 240x320 module, rotated to landscape.
#define LCD_WIDTH      320
#define LCD_HEIGHT     240
#define LCD_INVERT_COLOR false
#define LCD_MIRROR_X     false
#define LCD_MIRROR_Y     true
#define LCD_BACKLIGHT_ON_LEVEL 1

#define BTN_MENU_GPIO  GPIO_NUM_39
#define BTN_UP_GPIO    GPIO_NUM_41
#define BTN_DOWN_GPIO  GPIO_NUM_40
#define BTN_OK_GPIO    GPIO_NUM_42

// Buttons connect their GPIO to GND when pressed (internal pull-ups).
esp_err_t lcd_init(void);
esp_lcd_panel_handle_t lcd_get_panel(void);
// Non-blocking: display congestion never stalls the acquisition task.
#define LCD_CHANNELS 3
typedef struct {
    float value;
    float millivolts; // Nominal differential input voltage, before baseline removal.
    uint64_t r_index;
    unsigned bpm, rr_ms;
    bool qrs_event, valid, enabled;
} lcd_channel_sample_t;
void lcd_submit_samples(const lcd_channel_sample_t channels[LCD_CHANNELS], uint64_t index, unsigned epoch);

// Cross-task rate request/acknowledgement. Only the acquisition task touches ADS SPI.
unsigned lcd_requested_sample_rate(void);
void lcd_report_sample_rate(unsigned rate, bool failed);

void lcd_finish_sample_rate_request(void);
