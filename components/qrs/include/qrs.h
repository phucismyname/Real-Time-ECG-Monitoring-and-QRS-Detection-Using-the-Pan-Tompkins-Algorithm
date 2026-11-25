#pragma once
#include <stdbool.h>
#include <stdint.h>

// Streaming Pan-Tompkins variant, fixed at 200 samples/second.
// One instance per channel; call reset after any discontinuity.
#define QRS_SAMPLE_RATE 200
typedef struct {
    double lp1[6], lp2[6], hp[32], derivative[5], energy[30];
    double band[64], slope[64];
    double sum1, sum2, sumhp, sume, previous, before_previous;
    double signal, noise, learning_max, learning_sum, last_slope;
    double candidate_energy, candidate_slope;
    uint64_t index, last_r, candidate_r;
    unsigned rr[8], rr_count, rr_pos;
    unsigned rr_ms, bpm;
    bool have_r, valid;
} qrs_t;

void qrs_reset(qrs_t *q);
// Input: ADC code normalized to [-1, 1]. Returns true for a detected QRS.
// last_r is a delay-compensated estimate, not an exact annotated R apex.
bool qrs_process(qrs_t *q, float sample);
