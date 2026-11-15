#ifndef ECG_WIFI_H
#define ECG_WIFI_H
#include <stdint.h>
#include <stddef.h>
void ecg_wifi_start(void);
// Non-blocking, buffers exactly one WebSocket batch, max count=10.
void ecg_wifi_send_samples(const int32_t *samples, size_t count, int sample_rate);
#endif
