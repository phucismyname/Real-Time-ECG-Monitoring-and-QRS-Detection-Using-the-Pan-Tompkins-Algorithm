#include "qrs.h"
#include <math.h>
#include <string.h>

void qrs_reset(qrs_t *q) { memset(q, 0, sizeof(*q)); }

static double average(double *ring, unsigned length, uint64_t n,
                      double value, double *sum)
{
    unsigned slot = n % length;
    *sum += value - ring[slot];
    ring[slot] = value;
    return *sum / length;
}

static unsigned mean_rr(const qrs_t *q)
{
    unsigned total = 0;
    for (unsigned i = 0; i < q->rr_count; ++i) total += q->rr[i];
    return q->rr_count ? total / q->rr_count : QRS_SAMPLE_RATE;
}

static bool accept(qrs_t *q, uint64_t r, double energy, double slope)
{
    if (q->have_r) {
        if (r <= q->last_r || r - q->last_r < 40) return false;
        unsigned rr = (unsigned)(r - q->last_r);
        q->rr[q->rr_pos] = rr;
        q->rr_pos = (q->rr_pos + 1) % 8;
        if (q->rr_count < 8) ++q->rr_count;
        q->rr_ms = rr * 5;
        q->bpm = (12000 + mean_rr(q) / 2) / mean_rr(q);
        q->valid = true;
    }
    q->last_r = r;
    q->have_r = true;
    q->last_slope = slope;
    q->signal = .125 * energy + .875 * q->signal;
    q->candidate_energy = 0;
    return true;
}

bool qrs_process(qrs_t *q, float sample)
{
    if (!isfinite(sample)) { qrs_reset(q); return false; }
    uint64_t n = q->index++;
    // Start at the input's DC level so startup (and reset) cannot train
    // the adaptive threshold on a zero-to-baseline filter transient.
    if (n == 0) {
        for (unsigned i = 0; i < 6; ++i)
            q->lp1[i] = q->lp2[i] = sample;
        for (unsigned i = 0; i < 32; ++i) q->hp[i] = sample;
        q->sum1 = q->sum2 = 6.0 * sample;
        q->sumhp = 32.0 * sample;
    }
    // Normalized original 200 Hz bandpass: two 6-point averages,
    // followed by a delayed sample minus a 32-point average.
    double lp = average(q->lp1, 6, n, sample, &q->sum1);
    lp = average(q->lp2, 6, n, lp, &q->sum2);
    double hpmean = average(q->hp, 32, n, lp, &q->sumhp);
    double band = q->hp[(n + 32 - 16) % 32] - hpmean;
    q->band[n % 64] = band;
    q->derivative[n % 5] = band;
    double d = (2 * band + q->derivative[(n + 4) % 5]
               - q->derivative[(n + 2) % 5]
               - 2 * q->derivative[(n + 1) % 5]) / 8;
    q->slope[n % 64] = fabs(d);
    double integrated = average(q->energy, 30, n, d * d, &q->sume);
    if (integrated < 0) integrated = 0; // floating-point cancellation
    if (n < 400) {
        q->learning_sum += integrated;
        if (integrated > q->learning_max) q->learning_max = integrated;
        if (n == 399) {
            q->signal = q->learning_max * .5;
            q->noise = q->learning_sum / 400 * .5;
        }
        q->before_previous = q->previous;
        q->previous = integrated;
        return false;
    }
    // Do not retain BPM indefinitely after loss of beats.
    if (q->have_r && n - q->last_r > 600) {
        q->valid = q->have_r = false;
        q->bpm = q->rr_ms = q->rr_count = q->rr_pos = 0;
        q->candidate_energy = 0;
    }
    double threshold = q->noise + .25 * fmax(0, q->signal - q->noise);
    threshold = fmax(threshold, 1e-14);
    bool detected = false;
    if (q->previous > q->before_previous && q->previous >= integrated) {
        // Locate the strongest bandpass excursion before the energy peak.
        uint64_t peak = n - 1;
        double amplitude = 0, slope = 0;
        for (uint64_t j = n - 40; j < n; ++j) {
            if (fabs(q->band[j % 64]) > amplitude) {
                amplitude = fabs(q->band[j % 64]); peak = j;
            }
            slope = fmax(slope, q->slope[j % 64]);
        }
        uint64_t r = peak > 21 ? peak - 21 : 0;
        bool eligible = !q->have_r || (r > q->last_r && r - q->last_r >= 40);
        bool twave = q->have_r && eligible && r - q->last_r < 72
                     && slope < .5 * q->last_slope;
        if (eligible && !twave && q->previous >= threshold) {
            detected = accept(q, r, q->previous, slope);
        } else if (eligible && !twave) {
            q->noise = .125 * q->previous + .875 * q->noise;
            if (q->previous >= threshold * .5 && q->previous > q->candidate_energy) {
                q->candidate_energy = q->previous;
                q->candidate_r = r;
                q->candidate_slope = slope;
            }
        }
    }
    // Search back for a weaker candidate after 1.66 times the average RR.
    if (!detected && q->have_r && q->candidate_energy >= threshold * .5
        && n - q->last_r > (uint64_t)(1.66 * mean_rr(q)) + 40) {
        detected = accept(q, q->candidate_r, q->candidate_energy, q->candidate_slope);
    }
    q->before_previous = q->previous;
    q->previous = integrated;
    return detected;
}
