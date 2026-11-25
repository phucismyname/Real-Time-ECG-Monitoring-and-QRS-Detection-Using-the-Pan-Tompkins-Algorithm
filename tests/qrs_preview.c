#include "qrs.h"
#include <math.h>
#include <stdio.h>

static double pulse(double x, double center, double width, double height)
{ return height * exp(-pow((x-center)/width, 2)); }
static float waveform(int n, int period, int polarity)
{
    double value = .002 * sin(n * .017) + .0002 * sin(n * 1.57);
    for (int beat = -1; beat < 30; ++beat) {
        double t = (n - (beat * period + 40)) / 200.0;
        value += polarity * (pulse(t, -.16, .035, .015)
                            + pulse(t, -.025, .009, -.03)
                            + pulse(t, 0, .014, .15)
                            + pulse(t, .026, .012, -.045)
                            + pulse(t, .22, .055, .035));
    }
    return value;
}
int main(void)
{
    int periods[] = {300, 200, 100};
    puts("[");
    for (int mode = 0; mode < 6; ++mode) {
        int period = periods[mode / 2], polarity = mode % 2 ? -1 : 1;
        qrs_t q; qrs_reset(&q);
        printf("%s{\"rate\":%d,\"inverted\":%s,\"samples\":[", mode ? "," : "", 12000/period, polarity<0?"true":"false");
        for (int n = 800; n < 2000; ++n)
            printf("%s%.6f", n==800?"":",", waveform(n,period,polarity));
        printf("],\"expected\":[");
        int count=0;
        for (int n=800;n<2000;++n) if ((n-40)%period==0)
            printf("%s%d", count++?",":"",n-800);
        printf("],\"events\":["); count=0;
        for(int n=0;n<2100;++n) {
            if(qrs_process(&q,waveform(n,period,polarity)) && q.last_r>=800 && q.last_r<2000) {
                printf("%s{\"r\":%llu,\"detected\":%d,\"bpm\":%u,\"rr\":%u}",count++?",":"",(unsigned long long)(q.last_r-800),n-800,q.bpm,q.rr_ms);
            }
        }
        printf("]}");
    }
    puts("]");
}
