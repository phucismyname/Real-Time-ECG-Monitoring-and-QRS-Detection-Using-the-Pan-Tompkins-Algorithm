#include "ecg_filter.h"
#include <math.h>
#include <string.h>

void ecg_filter_reset(ecg_filter_t *filter)
{
    memset(filter,0,sizeof(*filter));
    // RBJ biquad coefficients: https://www.w3.org/TR/audio-eq-cookbook/
    // HP 0.5 Hz, notch 50 Hz (Q=25), LP 40 Hz at Fs=200 Hz.
    const float freq[]={0.5f,50.0f,40.0f},q[]={0.70710678f,25.0f,0.70710678f};
    for(unsigned i=0;i<3;i++){
        float w=6.28318530718f*freq[i]/200.0f,c=cosf(w),a=sinf(w)/(2*q[i]),a0=1+a;
        ecg_biquad_t *b=&filter->stage[i];
        b->a1=-2*c/a0;b->a2=(1-a)/a0;
        if(i==0){b->b0=b->b2=(1+c)/(2*a0);b->b1=-(1+c)/a0;}
        else if(i==1){b->b0=b->b2=1/a0;b->b1=-2*c/a0;}
        else{b->b0=b->b2=(1-c)/(2*a0);b->b1=(1-c)/a0;}
    }
}
float ecg_filter_process(ecg_filter_t *filter,float input)
{
    if(!isfinite(input)){ecg_filter_reset(filter);return 0;}
    float x=input;
    for(unsigned i=0;i<3;i++){
        ecg_biquad_t *b=&filter->stage[i];
        if(!filter->primed){
            // Initialize to a constant-input equilibrium, avoiding a DC startup spike.
            float steady=i==0?0:x;
            b->z1=steady-b->b0*x;b->z2=b->b2*x-b->a2*steady;
        }
        float y=b->b0*x+b->z1;
        b->z1=b->b1*x-b->a1*y+b->z2;
        b->z2=b->b2*x-b->a2*y;x=y;
    }
    filter->primed=true;
    return x;
}
