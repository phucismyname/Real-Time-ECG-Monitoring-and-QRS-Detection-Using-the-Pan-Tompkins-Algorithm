#pragma once
#include <stdbool.h>
#include <stdint.h>

#define UI_WIDTH 320
#define UI_HEIGHT 240
#define UI_POINTS 276
#define UI_CHANNELS 3
enum { UI_MENU_FREEZE, UI_MENU_RATE, UI_MENU_BRIGHTNESS, UI_MENU_SPEED, UI_MENU_SCALE,
       UI_MENU_LEAD, UI_MENU_FILTER, UI_MENU_WIFI, UI_MENU_COLOR, UI_MENU_THEME, UI_MENU_COUNT };
typedef struct {
    float samples[UI_POINTS];
    bool peaks[UI_POINTS];
    unsigned bpm, rr_ms;
    float millivolts; // Nominal differential input voltage, before baseline removal.
    bool valid, enabled;
} lcd_ui_channel_t;
typedef struct {
    lcd_ui_channel_t channel[UI_CHANNELS];
    unsigned count;
    bool signal_present, wifi_on, wifi_ready, menu, focus, wifi_error;
    unsigned selected, menu_selected;
    unsigned inverted_mask; // Display-only polarity inversion, one bit per lead.
    unsigned sample_rate, requested_rate, brightness, speed;
    float scale_mv; // 0 = automatic; otherwise +/- this many mV around baseline.
    bool light_theme;
    bool color_test, color_invert;
    bool rate_error, setting_error, filter_on, frozen;
} lcd_ui_state_t;

// RGB565 in host byte order. Draw only this strip; no framebuffer required.
void lcd_ui_render(const lcd_ui_state_t *state, uint16_t *pixels, int y, int rows);
