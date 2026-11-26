#include "ecg_filter.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
static float gain(float hz)
{
    ecg_filter_t f;ecg_filter_reset(&f);
    double input_energy=0,output_energy=0;
    for(unsigned n=0;n<12000;n++){
        float x=sinf(6.28318530718f*hz*n/200.0f),y=ecg_filter_process(&f,x);
        assert(isfinite(y));
        if(n>=4000){input_energy+=x*x;output_energy+=y*y;}
    }
    return sqrt(output_energy/input_energy);
}
int main(void)
{
    float pass=gain(10),drift=gain(.1f),mains=gain(50),high=gain(80);
    printf("Amplitude gains: 10Hz=%.4f, 0.1Hz=%.4f, 50Hz=%.4f, 80Hz=%.4f\n",pass,drift,mains,high);
    assert(pass>.95f&&pass<1.05f);assert(drift<.08f);assert(mains<.01f);assert(high<.1f);
    ecg_filter_t channels[3];for(unsigned ch=0;ch<3;ch++)ecg_filter_reset(&channels[ch]);
    for(unsigned n=0;n<10000;n++){
        float y=ecg_filter_process(&channels[0],sinf(n*.3f));assert(isfinite(y));
        assert(fabsf(ecg_filter_process(&channels[1],.2f))<.0001f);
        assert(fabsf(ecg_filter_process(&channels[2],-.4f))<.0001f);
    }
    assert(ecg_filter_process(&channels[0],NAN)==0);
    assert(fabsf(ecg_filter_process(&channels[0],.3f))<.0001f);
    puts("PASS: ECG display filter passband, drift, mains, high-frequency rejection, channel isolation, reset");
}
