#include "ads1293.h"
#include "ads1293_regs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_check.h"

static spi_device_handle_t ads_spi = NULL;
static int s_drdy = -1;

esp_err_t ads1293_init(const ads1293_config_t *config)
{
    if (config == NULL || config->spi_clock_hz == 0 || ads_spi != NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    spi_bus_config_t spi_config = {
        .mosi_io_num = config->mosi,
        .miso_io_num = config->miso,
        .sclk_io_num = config->sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 32};

    // 1. Khoi tao SPI bus
    esp_err_t err = spi_bus_initialize(
        SPI2_HOST,
        &spi_config,
        SPI_DMA_DISABLED);

    if (err != ESP_OK)
    {
        return err;
    }

    // 2. Cau hinh thiet bi ADS1293
    spi_device_interface_config_t dev_config = {
        .clock_speed_hz = config->spi_clock_hz,
        .mode = 0,
        .spics_io_num = config->cs,
        .queue_size = 1};

    // 3. Dang ky ADS1293
    err = spi_bus_add_device(
        SPI2_HOST,
        &dev_config,
        &ads_spi);

    if (err != ESP_OK)
    {
        spi_bus_free(SPI2_HOST);
        return err;
    }

    s_drdy = config->drdy;
    return ESP_OK;
}


// ADS1293 SPI: command MSB = 1 for read, 0 for write.
esp_err_t ads1293_read_reg(uint8_t address, uint8_t *value)
{
    if (!ads_spi || !value || address > 0x7F) return ESP_ERR_INVALID_ARG;
    uint8_t tx[2] = { (uint8_t)(address | 0x80), 0x00 };
    uint8_t rx[2] = {0};
    spi_transaction_t t = { .length = 16, .tx_buffer = tx, .rx_buffer = rx };
    esp_err_t err = spi_device_transmit(ads_spi, &t);
    if (err == ESP_OK) *value = rx[1];
    return err;
}

esp_err_t ads1293_write_reg(uint8_t address, uint8_t value)
{
    if (!ads_spi || address > 0x7F) return ESP_ERR_INVALID_ARG;
    uint8_t tx[2] = { (uint8_t)(address & 0x7F), value };
    spi_transaction_t t = { .length = 16, .tx_buffer = tx };
    return spi_device_transmit(ads_spi, &t);
}


// CH1: positive IN2, negative IN1 (FLEX_CH1_CN = 0x11).
// For internal 102.4kHz modulator clock: 102400 / (R1=2 * R2=4 * R3=64) = 200 SPS.
// This is a STARTER configuration; confirm electrode routing and AFE settings
// against your actual CJMCU breakout before attaching to a person.

esp_err_t ads1293_configure_ch1_200sps(void)
{
    const struct {
        uint8_t reg;
        uint8_t val;
    } setup[] = {
        {ADS1293_REG_CONFIG, 0x02},

        // ECG CH1 = IN2 - IN1
        {ADS1293_REG_FLEX_CH1_CN, 0x11},

        // Common-mode detection
        {ADS1293_REG_CMDET_EN, 0x03},

        // RLD on IN4 (only if appropriate for wiring)
        {ADS1293_REG_RLD_CN, 0x04},

        // Sampling rate: 200 SPS
        {ADS1293_REG_R1_RATE, 0x01},
        {ADS1293_REG_R2_RATE, 0x01},
        {ADS1293_REG_R3_RATE_CH1, 0x40},

        // Enable ECG CH1 filter
        {ADS1293_REG_DIS_EFILTER, 0x00},

        // Select CH1 ECG for DRDYB
        {ADS1293_REG_DRDYB_SRC, 0x08},
    };

    for (unsigned i = 0;
         i < sizeof(setup) / sizeof(setup[0]);
         i++) {

        esp_err_t err = ads1293_write_reg(
            setup[i].reg,
            setup[i].val
        );

        if (err != ESP_OK) {
            return err;
        }
    }

    // Allow crystal oscillator to stabilize.
    vTaskDelay(pdMS_TO_TICKS(20));

    // OSC_CN = 0x12, STRTCLK = 1
    ESP_RETURN_ON_ERROR(
        ads1293_write_reg(0x12, 0x04),
        "ADS1293", "Cannot enable digital clock"
    );

    // CONFIG = 0x01: start conversion
    ESP_RETURN_ON_ERROR(
        ads1293_write_reg(ADS1293_REG_CONFIG, 0x01),
        "ADS1293", "Cannot start conversion"
    );

    return ESP_OK;
}

esp_err_t ads1293_configure_3ch_200sps(const ads1293_routes_t *routes)
{
    return ads1293_configure_3ch(routes,200);
}

esp_err_t ads1293_configure_3ch(const ads1293_routes_t *routes,unsigned rate)
{
    uint8_t r3;
    switch(rate){case 200:r3=0x40;break;case 400:r3=0x20;break;case 800:r3=0x10;break;
        default:return ESP_ERR_INVALID_ARG;}
    if (!routes || routes->rld_input > 6 || (routes->common_mode_mask & 0xC0))
        return ESP_ERR_INVALID_ARG;
    for (unsigned ch=0;ch<ADS1293_CHANNELS;ch++) {
        unsigned pos=routes->positive[ch], neg=routes->negative[ch];
        if(pos<1||pos>6||neg<1||neg>6||pos==neg||
           pos==routes->rld_input||neg==routes->rld_input)
            return ESP_ERR_INVALID_ARG;
    }
    const struct { uint8_t reg, value; } setup[]={
        {ADS1293_REG_CONFIG,0x02},
        {ADS1293_REG_FLEX_CH1_CN,(routes->positive[0]<<3)|routes->negative[0]},
        {ADS1293_REG_FLEX_CH2_CN,(routes->positive[1]<<3)|routes->negative[1]},
        {ADS1293_REG_FLEX_CH3_CN,(routes->positive[2]<<3)|routes->negative[2]},
        {ADS1293_REG_CMDET_EN,routes->common_mode_mask},
        {ADS1293_REG_RLD_CN,routes->rld_input},
        {ADS1293_REG_AFE_SHDN_CN,0x00},
        {ADS1293_REG_AFE_RES,0x00}, // 102.4 kHz modulator on all channels
        {ADS1293_REG_R1_RATE,0x07}, // R1=2 on CH1, CH2 AND CH3
        {ADS1293_REG_R2_RATE,0x01}, // R2=4
        {ADS1293_REG_R3_RATE_CH1,r3}, // R3=64/32/16; ADCMAX stays 0x800000
        {ADS1293_REG_R3_RATE_CH2,r3},
        {ADS1293_REG_R3_RATE_CH3,r3},
        {ADS1293_REG_DIS_EFILTER,0x00},
        {ADS1293_REG_DRDYB_SRC,0x08}, // Only CH1 drives DRDY; rates match
        {ADS1293_REG_OSC_CN,0x04},
    };
    for(unsigned i=0;i<sizeof(setup)/sizeof(setup[0]);i++) {
        ESP_RETURN_ON_ERROR(ads1293_write_reg(setup[i].reg,setup[i].value),
                            "ADS1293","3-channel setup write failed");
        uint8_t value=0;
        ESP_RETURN_ON_ERROR(ads1293_read_reg(setup[i].reg,&value),
                            "ADS1293","3-channel setup read failed");
        if(value!=setup[i].value)return ESP_ERR_INVALID_RESPONSE;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    return ads1293_write_reg(ADS1293_REG_CONFIG,0x01);
}

esp_err_t ads1293_read_channels(int32_t samples[ADS1293_CHANNELS])
{
    if(!ads_spi||!samples)return ESP_ERR_INVALID_ARG;
    // Auto-increment 0x37..0x3F while CS remains asserted.
    uint8_t tx[10]={ADS1293_REG_DATA_CH1_ECG|0x80};
    uint8_t rx[10]={0};
    spi_transaction_t t={.length=80,.tx_buffer=tx,.rx_buffer=rx};
    esp_err_t err=spi_device_transmit(ads_spi,&t);
    if(err!=ESP_OK)return err;
    for(unsigned ch=0;ch<ADS1293_CHANNELS;ch++) {
        const uint8_t *bytes=&rx[1+3*ch];
        // ADS1293 uses offset-binary output (ADCMAX/2 is zero input).
        samples[ch]=((uint32_t)bytes[0]<<16)|((uint32_t)bytes[1]<<8)|bytes[2];
    }
    return ESP_OK;
}

esp_err_t ads1293_read_ch1(int32_t *sample)
{
    if (!ads_spi || !sample) return ESP_ERR_INVALID_ARG;
    uint8_t tx[4] = { ADS1293_REG_DATA_CH1_ECG | 0x80, 0, 0, 0 };
    uint8_t rx[4] = {0};
    spi_transaction_t t = { .length = 32, .tx_buffer = tx, .rx_buffer = rx };
    esp_err_t err = spi_device_transmit(ads_spi, &t);
    if (err != ESP_OK) return err;
    uint32_t raw = ((uint32_t)rx[1] << 16) | ((uint32_t)rx[2] << 8) | rx[3];
    // 24-bit two's complement -> signed 32-bit
    *sample = (raw & 0x800000) ? (int32_t)(raw | 0xFF000000U) : (int32_t)raw;
    return ESP_OK;
}

int ads1293_drdy_pin(void) { return s_drdy; }
