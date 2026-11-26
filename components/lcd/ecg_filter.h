#pragma once
#include <stdbool.h>
// Display path runs at 200 Hz after the acquisition resampler.
typedef struct {
    float b0,b1,b2,a1,a2,z1,z2;
} ecg_biquad_t;
typedef struct {
    ecg_biquad_t stage[3];
    bool primed;
} ecg_filter_t;
void ecg_filter_reset(ecg_filter_t *filter);
// Centered input/output in the same units; non-finite input resets the filter.
float ecg_filter_process(ecg_filter_t *filter,float input);
