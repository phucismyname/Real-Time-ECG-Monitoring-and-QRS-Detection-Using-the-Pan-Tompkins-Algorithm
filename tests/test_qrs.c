#include "qrs.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void rhythm(unsigned period, float polarity)
{
    qrs_t q;
    qrs_reset(&q);
    unsigned beats = 0;
    for (unsigned n = 0; n < 6000; ++n) {
        double t = (int)(n % period) - 40;
        float x = polarity * .15 * exp(-t*t/8)
                  + .002 * sin(n * .017) + .0002 * sin(n * 1.57);
        if (qrs_process(&q, x) && n > 800) {
            ++beats;
            assert(q.valid);
            assert(abs((int)q.rr_ms - (int)period * 5) <= 20);
        }
    }
    unsigned expected = 5200 / period;
    assert(beats >= expected - 1 && beats <= expected + 1);
    assert(abs((int)q.bpm - (int)(12000 / period)) <= 2);
    for (unsigned n = 0; n < 1000; ++n) qrs_process(&q, 0);
    assert(!q.valid && q.bpm == 0);
    qrs_process(&q, NAN);
    assert(q.index == 0 && !q.valid);
    printf("PASS: period=%u, polarity=%.0f, beats=%u\n", period, polarity, beats);
}

int main(void)
{
    qrs_t q;
    qrs_reset(&q);
    for (unsigned n = 0; n < 5000; ++n) assert(!qrs_process(&q, .2f));
    assert(!q.valid);
    rhythm(200, 1);
    rhythm(200, -1);
    rhythm(100, 1);
    rhythm(300, 1);
    puts("QRS synthetic tests passed");
}
