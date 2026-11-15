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
esp_err_t ads1293_configure_ch1_200sps(void);
esp_err_t ads1293_read_ch1(int32_t *sample);
int ads1293_drdy_pin(void);

#endif