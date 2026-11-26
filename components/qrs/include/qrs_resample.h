#pragma once
#include <stdbool.h>
#define QRS_RESAMPLE_CHANNELS 3
typedef struct {
    float b0[3],b1[3],b2[3],a1[3],a2[3];
    float z1[3][3],z2[3][3];
    unsigned factor,phase;
    bool primed;
} qrs_resampler_t;
// Supported input rates: 200, 400, 800 Hz. Output is always 200 Hz.
bool qrs_resampler_init(qrs_resampler_t *s,unsigned rate);
bool qrs_resampler_process(qrs_resampler_t *s,const float in[3],float out[3]);
