
#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_err.h"

#include "ads1293.h"
#include "ads1293_regs.h"
#include "ecg_wifi.h"
#include "lcd.h"
#include "qrs.h"


#define ECG_FS          200
#define ECG_BATCH       10
_Static_assert(ECG_FS == QRS_SAMPLE_RATE, "QRS requires 200 Hz");
static qrs_t qrs;

// SPI
#define ECG_MOSI_GPIO   GPIO_NUM_11
#define ECG_MISO_GPIO   GPIO_NUM_13
#define ECG_SCLK_GPIO   GPIO_NUM_12
#define ECG_CS_GPIO     GPIO_NUM_10

// ADS1293 interrupt pins
#define ECG_DRDY_GPIO   GPIO_NUM_4
#define ECG_ALARM_GPIO  GPIO_NUM_5

static const char *TAG = "ECG_MAIN";
static TaskHandle_t s_ecg_task = NULL;
static volatile uint32_t drdy_count = 0;


static esp_err_t wait_ads1293_ready(void)
{
    uint8_t rev = 0;

    for (int i = 0; i < 10; i++)
    {
        esp_err_t err = ads1293_read_reg(
            ADS1293_REG_REVID,
            &rev
        );

        if (err == ESP_OK &&
            rev == ADS1293_REVID_DEFAULT)
        {
            ESP_LOGI(TAG, "ADS1293 ready! REVID=0x%02X", rev);
            return ESP_OK;
        }

        ESP_LOGW(TAG,
            "ADS1293 not ready, attempt %d, REVID=0x%02X",
            i + 1,
            rev
        );

        vTaskDelay(pdMS_TO_TICKS(100));
    }

    return ESP_FAIL;
}

// ========================================
// DRDY INTERRUPT
// ========================================
static void IRAM_ATTR drdy_isr(void *arg)
{
    BaseType_t woken = pdFALSE;

    drdy_count++;

    if (s_ecg_task) {
        vTaskNotifyGiveFromISR(s_ecg_task, &woken);
    }

    if (woken) {
        portYIELD_FROM_ISR();
    }
}

// ========================================
// ECG ACQUISITION TASK
// ========================================
static void ecg_acquisition_task(void *arg)
{
    int32_t batch[ECG_BATCH];
    size_t count = 0;
    uint32_t sample_count = 0;

    while (true) {

        uint32_t pending = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
        if (pending == 0) {
            qrs_reset(&qrs);
            count = 0;
            ESP_LOGW(TAG,
                "No DRDY pulses: check GPIO4 and ADS1293");
            continue;
        }

        if (pending > 1) {
            // ADS1293 has no sample queue here: earlier samples were lost.
            qrs_reset(&qrs);
            count = 0;
        }
        int32_t sample;

        esp_err_t err = ads1293_read_ch1(&sample);

        if (err != ESP_OK) {
            ESP_LOGW(TAG,
                "ADS1293 read failed: %s",
                esp_err_to_name(err));
            qrs_reset(&qrs);
            count = 0;
            continue;
        }

        bool qrs_event = qrs_process(&qrs, (float)sample / 8388608.0f);
        lcd_submit_sample((float)sample / 8388608.0f, qrs.index - 1,
                          qrs_event, qrs.last_r, qrs.bpm, qrs.rr_ms, qrs.valid);
        if (qrs_event) {
            ESP_LOGI(TAG, "QRS CH1: sample=%llu, BPM=%u, RR=%u ms, valid=%d",
                     (unsigned long long)qrs.last_r, qrs.bpm, qrs.rr_ms, qrs.valid);
        }
        batch[count++] = sample;
        sample_count++;

        // Print one sample per 200 samples
        if (sample_count % ECG_FS == 0) {
            ESP_LOGI(TAG,
                "ECG RAW = %ld, ALARM GPIO5 = %d",
                (long)sample,
                gpio_get_level(ECG_ALARM_GPIO));
        }

        // Send ECG samples to WebSocket
        if (count == ECG_BATCH) {
            ecg_wifi_send_samples(batch, count, ECG_FS,
                                  qrs.valid ? qrs.bpm : 0,
                                  qrs.valid ? qrs.rr_ms : 0);
            count = 0;
        }
    }
}


// ========================================
// MAIN
// ========================================
void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_err_t lcd_err = lcd_init();
    if (lcd_err != ESP_OK) {
        ESP_LOGW(TAG, "LCD unavailable: %s", esp_err_to_name(lcd_err));
    }
    // ADS1293 SPI configuration
    const ads1293_config_t cfg = {
        .mosi = ECG_MOSI_GPIO,
        .miso = ECG_MISO_GPIO,
        .sclk = ECG_SCLK_GPIO,
        .cs = ECG_CS_GPIO,
        .drdy = ECG_DRDY_GPIO,
        .spi_clock_hz = 1000000
    };

    ESP_ERROR_CHECK(ads1293_init(&cfg));
    if (wait_ads1293_ready() != ESP_OK) {
    ESP_LOGE(TAG, "ADS1293 initialization failed");
    return;
    }

    // Read ADS1293 revision ID
    uint8_t rev = 0;

    ESP_ERROR_CHECK(
        ads1293_read_reg(ADS1293_REG_REVID, &rev)
    );

    ESP_LOGI(TAG, "ADS1293 REVID = 0x%02X", rev);

    if (rev != ADS1293_REVID_DEFAULT) {
        ESP_LOGE(TAG,
            "Unexpected chip ID: check SPI and power");
        return;
    }

    // Configure DRDY GPIO4
    gpio_config_t drdy_io = {
        .pin_bit_mask = 1ULL << ECG_DRDY_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE
    };

    ESP_ERROR_CHECK(gpio_config(&drdy_io));

    // Configure ALARM GPIO5
    gpio_config_t alarm_io = {
        .pin_bit_mask = 1ULL << ECG_ALARM_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    ESP_ERROR_CHECK(gpio_config(&alarm_io));

    // Create ECG acquisition task
    if (xTaskCreate(
        ecg_acquisition_task,
        "ads1293_acq",
        4096,
        NULL,
        6,
        &s_ecg_task
    ) != pdPASS) {
        ESP_LOGE(TAG, "Cannot create ECG task");
        return;
    }

    // Install GPIO interrupt
    ESP_ERROR_CHECK(gpio_install_isr_service(0));

    ESP_ERROR_CHECK(
        gpio_isr_handler_add(
            ECG_DRDY_GPIO,
            drdy_isr,
            NULL
        )
    );

    // Configure ADS1293 for ECG acquisition
    ESP_ERROR_CHECK(
        ads1293_configure_ch1_200sps()
    );
    uint8_t config = 0;
    uint8_t osc = 0;
    uint8_t drdy_src = 0;

    ESP_ERROR_CHECK(ads1293_read_reg(0x00, &config));
    ESP_ERROR_CHECK(ads1293_read_reg(0x12, &osc));
    ESP_ERROR_CHECK(ads1293_read_reg(0x27, &drdy_src));

    ESP_LOGI(TAG, "CONFIG    = 0x%02X", config);
    ESP_LOGI(TAG, "OSC_CN    = 0x%02X", osc);
    ESP_LOGI(TAG, "DRDYB_SRC = 0x%02X", drdy_src);

    // Start WiFi + HTTP + WebSocket
    ecg_wifi_start();

    ESP_LOGI(TAG,
        "ADS1293 ECG acquisition started");

    ESP_LOGI(TAG,
        "DRDY GPIO4, ALARM GPIO5");

    ESP_LOGI(TAG,
        "ECG sample rate: %d SPS", ECG_FS);
}
