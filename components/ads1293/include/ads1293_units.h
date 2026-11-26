#pragma once
#include <stdint.h>

// TI ADS1293 datasheet, section 8.4.3, equation 13 and Table 9.
// Valid for this project's 200/400/800 SPS setup: fSDM=102.4 kHz, R1=2,
// R2=4, R3=64/32/16, ADCMAX=0x800000, internal VREF=2.4 V, INA gain=3.5.
// ADC output is offset binary: 0x400000 represents zero differential input.
// Nominal input voltage, before baseline removal; no board calibration applied.
static inline float ads1293_code_to_mv(int32_t code)
{
    return ((float)code - 4194304.0f) * (4800.0f / (3.5f * 8388608.0f));
}
