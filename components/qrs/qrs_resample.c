#include "qrs_resample.h"
#include <math.h>
#include <string.h>
bool qrs_resampler_init(qrs_resampler_t *s,unsigned rate)
{
    if(rate!=200&&rate!=400&&rate!=800)return false;
    memset(s,0,sizeof(*s));s->factor=rate/200;
    // Sixth-order Butterworth low-pass at 40 Hz before downsampling.
    const float q[]={0.51763809f,0.70710678f,1.93185165f};
    float w=6.28318530718f*40/rate,c=cosf(w),sn=sinf(w);
    for(unsigned i=0;i<3;i++){
        float alpha=sn/(2*q[i]),a0=1+alpha;
        s->b0[i]=s->b2[i]=(1-c)/(2*a0);s->b1[i]=(1-c)/a0;
        s->a1[i]=-2*c/a0;s->a2[i]=(1-alpha)/a0;
    }
    return true;
}
bool qrs_resampler_process(qrs_resampler_t *s,const float in[3],float out[3])
{
    if(s->factor==0)return false;
    if(s->factor==1){memcpy(out,in,3*sizeof(float));return true;}
    for(unsigned ch=0;ch<3;ch++){
        float x=in[ch];
        for(unsigned i=0;i<3;i++){
            if(!s->primed){s->z1[ch][i]=x*(1-s->b0[i]);s->z2[ch][i]=x*(s->b2[i]-s->a2[i]);}
            float y=s->b0[i]*x+s->z1[ch][i];
            s->z1[ch][i]=s->b1[i]*x-s->a1[i]*y+s->z2[ch][i];
            s->z2[ch][i]=s->b2[i]*x-s->a2[i]*y;x=y;
        }
        out[ch]=x;
    }
    s->primed=true;
    if(++s->phase<s->factor)return false;
    s->phase=0;return true;
}
