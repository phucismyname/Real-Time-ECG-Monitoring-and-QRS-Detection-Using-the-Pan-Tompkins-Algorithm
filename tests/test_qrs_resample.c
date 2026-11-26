#include "qrs_resample.h"
#include "qrs.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void check_rate(unsigned rate)
{
    qrs_resampler_t s;
    assert(qrs_resampler_init(&s,rate));
    qrs_t q[3];for(unsigned ch=0;ch<3;ch++)qrs_reset(&q[ch]);
    unsigned outputs=0,beats[3]={0};
    for(unsigned n=0;n<rate*30;n++){
        float in[3],out[3];
        for(unsigned ch=0;ch<3;ch++){
            double period=ch==0?1.0:ch==1?0.75:0.5;
            double t=fmod((double)n/rate,period)-0.2;
            in[ch]=0.5f+(ch==1?-1:1)*.15f*exp(-t*t/.0002);
        }
        if(!qrs_resampler_process(&s,in,out))continue;
        ++outputs;
        for(unsigned ch=0;ch<3;ch++)if(qrs_process(&q[ch],out[ch]-0.5f)&&outputs>800)++beats[ch];
    }
    assert(outputs==6000);
    for(unsigned ch=0;ch<3;ch++){
        unsigned bpm=ch==0?60:ch==1?80:120;
        assert(q[ch].valid);
        assert(abs((int)q[ch].bpm-(int)bpm)<=2);
        assert(abs((int)q[ch].rr_ms-(int)(60000/bpm))<=20);
        assert(beats[ch]>20);
    }
    // Reinitialization removes state from previous rate/recording.
    assert(qrs_resampler_init(&s,rate));
    float dc[3]={.3f,.5f,.7f},out[3];outputs=0;
    for(unsigned n=0;n<rate;n++)if(qrs_resampler_process(&s,dc,out)){
        ++outputs;for(unsigned ch=0;ch<3;ch++)assert(fabsf(out[ch]-dc[ch])<0.0001f);
    }
    assert(outputs==200);
    if(rate>200){
        qrs_resampler_init(&s,rate);float peak=0;
        for(unsigned n=0;n<rate*2;n++){
            float x=sinf(6.28318530718f*150*n/rate),in[3]={x,x,x};
            if(qrs_resampler_process(&s,in,out)&&n>rate)peak=fmaxf(peak,fabsf(out[0]));
        }
        assert(peak<0.01f); // Reject 150 Hz before it aliases into the 200 Hz stream.
    }
    printf("PASS: %u Hz -> 200 Hz, independent QRS, DC reset, anti-aliasing\n",rate);
}
int main(void)
{
    qrs_resampler_t s;
    assert(!qrs_resampler_init(&s,250));
    check_rate(200);check_rate(400);check_rate(800);
}
