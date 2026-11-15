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
