#ifndef ADS1293_H
#define ADS1293_H

#include "esp_err.h"
#include <stdint.h>
#include "driver/spi_master.h"

typedef struct
{
    int mosi;
    int miso;
    int sclk;
    int cs;
    int drdy;
    int spi_clock_hz;
} ads1293_config_t;

esp_err_t ads1293_init(const ads1293_config_t *config);
esp_err_t ads1293_read_reg(uint8_t address, uint8_t *value);
esp_err_t ads1293_write_reg(uint8_t address, uint8_t value);
#define ADS1293_CHANNELS 3
typedef struct {
    uint8_t positive[ADS1293_CHANNELS]; // IN1..IN6 (1..6)
    uint8_t negative[ADS1293_CHANNELS];
    uint8_t common_mode_mask; // CMDET_EN input bits
    uint8_t rld_input; // 0 disables routing, otherwise IN1..IN6
} ads1293_routes_t;
// All three channels use the same filter settings; supported rates 200/400/800 SPS.
esp_err_t ads1293_configure_3ch(const ads1293_routes_t *routes,unsigned rate);
esp_err_t ads1293_configure_3ch_200sps(const ads1293_routes_t *routes);
esp_err_t ads1293_configure_ch1_200sps(void);
// One 80-clock SPI transaction reads CH1, CH2, CH3 (unsigned ADC codes).
esp_err_t ads1293_read_channels(int32_t samples[ADS1293_CHANNELS]);
esp_err_t ads1293_read_ch1(int32_t *sample);
int ads1293_drdy_pin(void);

#endif