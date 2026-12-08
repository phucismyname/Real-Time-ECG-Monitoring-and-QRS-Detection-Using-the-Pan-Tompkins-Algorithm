
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_err.h"

#include "ads1293.h"
#include "ads1293_units.h"
#include "ads1293_regs.h"
#include "ecg_wifi.h"
#include "lcd.h"
#include "qrs.h"
#include "qrs_resample.h"


#define ECG_FS          200
#define ECG_BATCH       10
_Static_assert(ECG_FS == QRS_SAMPLE_RATE, "QRS requires 200 Hz");
#define ECG_ACTIVE_CHANNELS ADS1293_CHANNELS
// Default wiring assumption: CH1=IN2-IN1, CH2=IN3-IN1, CH3=IN3-IN2.
// RLD remains on IN4. Adjust these routes to match the actual electrodes.
static const ads1293_routes_t ecg_routes = {
    .positive = {2, 3, 3},
    .negative = {1, 1, 2},
    .common_mode_mask = 0x07, // IN1, IN2, IN3
    .rld_input = 4,
};
_Static_assert(ADS1293_CHANNELS == LCD_CHANNELS, "Channel counts must match");
static qrs_t qrs[ADS1293_CHANNELS];
static qrs_resampler_t resampler;
static unsigned acquisition_rate=ECG_FS, stream_epoch;
static atomic_bool acquisition_ready=false;
static void reset_qrs_channels(void)
{
    for(unsigned ch=0;ch<ADS1293_CHANNELS;ch++)qrs_reset(&qrs[ch]);
    qrs_resampler_init(&resampler,acquisition_rate);
    ++stream_epoch;
}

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

// Error registers are read-to-clear: log the captured value immediately.
static void log_ads1293_diagnostics(void)
{
    static const struct { uint8_t address; const char *name; } regs[] = {
        {ADS1293_REG_REVID, "REVID"},
        {ADS1293_REG_CONFIG, "CONFIG"},
        {ADS1293_REG_OSC_CN, "OSC_CN"},
        {ADS1293_REG_DRDYB_SRC, "DRDYB_SRC"},
        {ADS1293_REG_MASK_DRDYB, "MASK_DRDYB"},
        {ADS1293_REG_DATA_STATUS, "DATA_STATUS"},
        {ADS1293_REG_ERROR_STATUS, "ERROR_STATUS"},
        {ADS1293_REG_ERROR_LOD, "ERROR_LOD"},
        {ADS1293_REG_ERROR_RANGE1, "ERROR_RANGE1"},
        {ADS1293_REG_ERROR_RANGE2, "ERROR_RANGE2"},
        {ADS1293_REG_ERROR_RANGE3, "ERROR_RANGE3"},
        {ADS1293_REG_ERROR_SYNC, "ERROR_SYNC"},
        {ADS1293_REG_ERROR_MISC, "ERROR_MISC"},
    };
    ESP_LOGW(TAG, "ADS diagnostic: DRDY=%d ALARMB=%d ISR count=%lu",
             gpio_get_level(ECG_DRDY_GPIO), gpio_get_level(ECG_ALARM_GPIO),
             (unsigned long)drdy_count);
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        uint8_t value;
        esp_err_t err = ads1293_read_reg(regs[i].address, &value);
        if (err == ESP_OK) {
            ESP_LOGW(TAG, "%s=0x%02X", regs[i].name, value);
        } else {
            ESP_LOGW(TAG, "%s read failed: %s", regs[i].name, esp_err_to_name(err));
        }
    }
}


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
    int32_t batch[ECG_BATCH][3];
    size_t count = 0;
    uint32_t sample_count = 0;
    bool recovery_attempted = false;
    bool alarm_logged = false;

    while(!atomic_load(&acquisition_ready))vTaskDelay(1);
    reset_qrs_channels();
    bool configured=true;
    while (true) {
        unsigned requested=lcd_requested_sample_rate();
        if(requested){
            gpio_intr_disable(ECG_DRDY_GPIO);
            esp_err_t change=ads1293_configure_3ch(&ecg_routes,requested);
            if(change==ESP_OK){acquisition_rate=requested;configured=true;}
            else configured=ads1293_configure_3ch(&ecg_routes,acquisition_rate)==ESP_OK;
            ulTaskNotifyTake(pdTRUE,0); // Discard notifications from the old filter setup.
            reset_qrs_channels();count=0;sample_count=0;recovery_attempted=false;
            gpio_intr_enable(ECG_DRDY_GPIO);
            lcd_report_sample_rate(configured?acquisition_rate:0,change!=ESP_OK);
            lcd_finish_sample_rate_request();
            ESP_LOGI(TAG,"Sample rate request %u: %s; active=%u SPS",requested,
                     esp_err_to_name(change),configured?acquisition_rate:0);
            continue;
        }
        uint32_t pending = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
        if (pending == 0) {
            reset_qrs_channels();
            count = 0;
            ESP_LOGW(TAG,
                "No DRDY pulses: check GPIO4 and ADS1293");
            if (!recovery_attempted) {
                recovery_attempted = true;
                log_ads1293_diagnostics();
                uint8_t rev = 0;
                esp_err_t err = ads1293_read_reg(ADS1293_REG_REVID, &rev);
                if (err == ESP_OK && rev == ADS1293_REVID_DEFAULT) {
                    // Restart once per outage; never fabricate samples by polling.
                    err = ads1293_configure_3ch(&ecg_routes,acquisition_rate);
                    configured=err==ESP_OK;
                    lcd_report_sample_rate(configured?acquisition_rate:0,err!=ESP_OK);
                    ESP_LOGW(TAG, "ADS1293 restart attempt: %s; waiting for DRDY",
                             esp_err_to_name(err));
                } else {
                    ESP_LOGE(TAG, "ADS1293 unavailable: SPI=%s REVID=0x%02X; check power/SPI wiring",
                             esp_err_to_name(err), rev);
                }
            }
            continue;
        }

        if(!configured)continue;
        if (pending > 1) {
            // ADS1293 has no sample queue here: earlier samples were lost.
            reset_qrs_channels();
            count = 0;
        }
        int32_t channel_samples[ADS1293_CHANNELS];

        esp_err_t err = ads1293_read_channels(channel_samples);

        if (err != ESP_OK) {
            ESP_LOGW(TAG,
                "ADS1293 read failed: %s",
                esp_err_to_name(err));
            reset_qrs_channels();
            count = 0;
            continue;
        }
        if (recovery_attempted) {
            ESP_LOGI(TAG, "DRDY and sample reads resumed");
            recovery_attempted = false;
        }

        float input[ADS1293_CHANNELS],filtered[ADS1293_CHANNELS];
        for(unsigned ch=0;ch<ECG_ACTIVE_CHANNELS;ch++)input[ch]=(float)channel_samples[ch]/8388608.0f;
        if(qrs_resampler_process(&resampler,input,filtered)){
            lcd_channel_sample_t display[LCD_CHANNELS] = {0};
            for(unsigned ch=0;ch<ECG_ACTIVE_CHANNELS;ch++) {
                qrs_t *q=&qrs[ch];
                bool event=qrs_process(q,filtered[ch]-0.5f);
                display[ch]=(lcd_channel_sample_t){
                    .value=filtered[ch], .millivolts=ads1293_code_to_mv(channel_samples[ch]),
                    .qrs_event=event, .r_index=q->last_r,
                    .bpm=q->bpm, .rr_ms=q->rr_ms, .valid=q->valid, .enabled=true,
                };
            }
            lcd_submit_samples(display,qrs[0].index-1,stream_epoch);
        }
        for(unsigned ch=0;ch<3;ch++)batch[count][ch]=channel_samples[ch];
        ++count;
        sample_count++;

        // Print one sample per 200 samples
        if (sample_count % acquisition_rate == 0) {
            ESP_LOGI(TAG,
                "ECG mV I=%.3f II=%.3f III=%.3f, ALARM GPIO5=%d",
                (double)ads1293_code_to_mv(channel_samples[0]),
                (double)ads1293_code_to_mv(channel_samples[1]),
                (double)ads1293_code_to_mv(channel_samples[2]),
                gpio_get_level(ECG_ALARM_GPIO));
            if (!alarm_logged && gpio_get_level(ECG_ALARM_GPIO) == 0) {
                alarm_logged = true;
                log_ads1293_diagnostics();
                // Diagnostic reads/logging may span sample intervals.
                reset_qrs_channels();
                count = 0;
            }
        }

        // Send ECG samples to WebSocket
        if (count == ECG_BATCH) {
            unsigned bpm[3],rr_ms[3];
            for(unsigned ch=0;ch<3;ch++){
                bpm[ch]=qrs[ch].valid?qrs[ch].bpm:0;
                rr_ms[ch]=qrs[ch].valid?qrs[ch].rr_ms:0;
            }
            ecg_wifi_send_samples(batch,count,acquisition_rate,bpm,rr_ms);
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
        // ADS1293 ALARMB is open-drain and active low.
        .pull_up_en = GPIO_PULLUP_ENABLE,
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
        ads1293_configure_3ch_200sps(&ecg_routes)
    );
    lcd_report_sample_rate(ECG_FS,false);
    uint8_t config = 0;
    uint8_t osc = 0;
    uint8_t drdy_src = 0;

    ESP_ERROR_CHECK(ads1293_read_reg(0x00, &config));
    ESP_ERROR_CHECK(ads1293_read_reg(0x12, &osc));
    ESP_ERROR_CHECK(ads1293_read_reg(0x27, &drdy_src));

    ESP_LOGI(TAG, "CONFIG    = 0x%02X", config);
    ESP_LOGI(TAG, "OSC_CN    = 0x%02X", osc);
    ESP_LOGI(TAG, "DRDYB_SRC = 0x%02X", drdy_src);

    atomic_store(&acquisition_ready,true);

    // Start WiFi + HTTP + WebSocket
    ecg_wifi_start();

    ESP_LOGI(TAG,
        "ADS1293 ECG acquisition started");

    ESP_LOGI(TAG,
        "DRDY GPIO4, ALARM GPIO5");

    ESP_LOGI(TAG,
        "ECG sample rate: %d SPS per channel, %d channels", ECG_FS, ECG_ACTIVE_CHANNELS);
    ESP_LOGI(TAG, "Leads: I=IN2-IN1, II=IN3-IN1, III=IN3-IN2; RLD=IN4");
}
