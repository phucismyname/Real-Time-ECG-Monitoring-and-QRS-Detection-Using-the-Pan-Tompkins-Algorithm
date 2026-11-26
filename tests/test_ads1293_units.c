#include "ads1293_units.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void)
{
    assert(ads1293_code_to_mv(0x400000)==0.0f);
    // Equation 13: +/-300 mV gives ADCMAX*(0.5 +/- 3.5*0.3/4.8).
    assert(fabsf(ads1293_code_to_mv(0x5C0000)-300.0f)<0.0001f);
    assert(fabsf(ads1293_code_to_mv(0x240000)+300.0f)<0.0001f);
    assert(ads1293_code_to_mv(0x400001)>0.0f);
    assert(ads1293_code_to_mv(0x3FFFFF)<0.0f);
    assert(fabsf(ads1293_code_to_mv(0x800000)-685.714286f)<0.001f);
    puts("PASS: ADS1293 offset binary to mV, zero, polarity and scale");
}
