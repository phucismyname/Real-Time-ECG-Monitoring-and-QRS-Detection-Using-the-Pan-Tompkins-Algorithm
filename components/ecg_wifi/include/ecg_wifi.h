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
void ecg_wifi_send_samples(const int32_t *samples, size_t count, int sample_rate, unsigned bpm, unsigned rr_ms);
#endif
