#ifndef ECG_WIFI_H
#define ECG_WIFI_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"
void ecg_wifi_start(void);
bool ecg_wifi_is_ready(void);
bool ecg_wifi_is_enabled(void);
// Called by the LCD task; retains HTTP server/resources across AP toggles.
esp_err_t ecg_wifi_set_enabled(bool enabled);
// Non-blocking, buffers exactly one WebSocket batch, max count=10.
void ecg_wifi_send_samples(const int32_t samples[][3], size_t count, int sample_rate, const unsigned bpm[3], const unsigned rr_ms[3]);
// Snapshot of the actual LCD plot, copied without blocking the display task.
#define ECG_DISPLAY_POINTS 276
typedef struct {
    unsigned count, rate, speed, inverted_mask;
    float scale_mv;
    bool frozen, filter_on, signal_present;
    struct {
        float samples[ECG_DISPLAY_POINTS], millivolts;
        unsigned bpm, rr_ms;
        bool enabled, valid;
        bool peaks[ECG_DISPLAY_POINTS];
    } channel[3];
} ecg_display_t;
void ecg_wifi_send_display(const ecg_display_t *display);
#endif
