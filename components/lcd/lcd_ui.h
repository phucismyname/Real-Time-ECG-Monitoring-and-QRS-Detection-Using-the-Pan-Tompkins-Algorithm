#pragma once
#include <stdbool.h>
#include <stdint.h>

#define UI_WIDTH 320
#define UI_HEIGHT 240
#define UI_POINTS 276
typedef struct {
    float samples[UI_POINTS];
    bool peaks[UI_POINTS];
    unsigned count, bpm, rr_ms;
    bool valid, signal_present, wifi_on, wifi_ready, menu, focus, wifi_error;
    unsigned selected;
} lcd_ui_state_t;

// RGB565 in host byte order. Draw only this strip; no framebuffer required.
void lcd_ui_render(const lcd_ui_state_t *state, uint16_t *pixels, int y, int rows);
