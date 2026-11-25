#include "lcd.h"
#include "lcd_ui.h"
#include "ecg_wifi.h"
#include <math.h>
#include <string.h>
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define STRIP_ROWS 16
static const char *TAG="LCD";
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t io;
static SemaphoreHandle_t transfer_done;
static QueueHandle_t samples;
static uint16_t *strip;
static lcd_ui_state_t ui;
static uint64_t column_index[UI_POINTS];
typedef struct {
    float value;
    uint64_t index, r_index;
    unsigned bpm, rr_ms;
    bool qrs_event, valid;
} sample_t;

static bool color_done(esp_lcd_panel_io_handle_t handle,
                       esp_lcd_panel_io_event_data_t *event, void *ctx)
{
    BaseType_t woken=pdFALSE;
    xSemaphoreGiveFromISR(transfer_done,&woken);
    return woken==pdTRUE;
}

static esp_err_t paint(void)
{
    for(int y=0;y<LCD_HEIGHT;y+=STRIP_ROWS){
        lcd_ui_render(&ui,strip,y,STRIP_ROWS);
        // ST7789 expects RGB565 MSB first; ESP32 memory is little endian.
        for(unsigned i=0;i<LCD_WIDTH*STRIP_ROWS;i++)strip[i]=(strip[i]<<8)|(strip[i]>>8);
        esp_err_t err=esp_lcd_panel_draw_bitmap(panel,0,y,LCD_WIDTH,y+STRIP_ROWS,strip);
        if(err!=ESP_OK)return err;
        // Never reuse DMA storage until the transfer has completed.
        if(xSemaphoreTake(transfer_done,pdMS_TO_TICKS(1000))!=pdTRUE)return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

static void receive_samples(void)
{
    static uint64_t last_index;
    static bool have_sample;
    static unsigned decimation;
    static float baseline, extreme;
    static int64_t last_received;
    sample_t s;
    while(xQueueReceive(samples,&s,0)==pdTRUE){
        if(!have_sample||s.index!=last_index+1){
            ui.count=0;decimation=0;baseline=s.value;extreme=0;
            memset(ui.peaks,0,sizeof(ui.peaks));
        }
        have_sample=true;last_index=s.index;last_received=esp_timer_get_time();
        baseline+=.01f*(s.value-baseline);
        float centered=s.value-baseline;
        if(fabsf(centered)>fabsf(extreme))extreme=centered;
        if(++decimation==4){
            if(ui.count==UI_POINTS){
                memmove(ui.samples,ui.samples+1,(UI_POINTS-1)*sizeof(float));
                memmove(ui.peaks,ui.peaks+1,(UI_POINTS-1)*sizeof(bool));
                memmove(column_index,column_index+1,(UI_POINTS-1)*sizeof(uint64_t));
                --ui.count;
            }
            column_index[ui.count]=s.index;
            ui.samples[ui.count]=extreme;ui.peaks[ui.count]=false;++ui.count;
            extreme=0;decimation=0;
        }
        if(s.qrs_event){
            for(unsigned i=0;i<ui.count;i++){
                if(column_index[i]>=s.r_index&&column_index[i]-s.r_index<4){ui.peaks[i]=true;break;}
            }
        }
        ui.bpm=s.bpm;ui.rr_ms=s.rr_ms;ui.valid=s.valid;
    }
    ui.signal_present=have_sample&&esp_timer_get_time()-last_received<1000000;
    if(!ui.signal_present)ui.valid=false;
}

static void buttons(void)
{
    static const gpio_num_t pins[]={BTN_MENU_GPIO,BTN_UP_GPIO,BTN_DOWN_GPIO,BTN_OK_GPIO};
    static bool raw[4],stable[4];
    static int64_t changed[4];
    int64_t now=esp_timer_get_time();
    for(unsigned i=0;i<4;i++){
        bool down=gpio_get_level(pins[i])==0;
        if(down!=raw[i]){raw[i]=down;changed[i]=now;}
        if(down==stable[i]||now-changed[i]<30000)continue;
        stable[i]=down;if(!down)continue;
        if(i==0){ui.menu=!ui.menu;ui.wifi_error=false;}
        else if(!ui.menu&&i==1)ui.selected=(ui.selected+2)%3;
        else if(!ui.menu&&i==2)ui.selected=(ui.selected+1)%3;
        else if(i==3){
            if(ui.menu){
                esp_err_t err=ecg_wifi_set_enabled(!ecg_wifi_is_enabled());
                ui.wifi_error=err!=ESP_OK;
                if(err!=ESP_OK)ESP_LOGW(TAG,"Wi-Fi toggle failed: %s",esp_err_to_name(err));
            }else ui.focus=!ui.focus;
        }
    }
}

static void display_task(void *arg)
{
    int64_t last_frame=0;
    bool backlight_on=false;
    while(true){
        receive_samples();buttons();
        if(esp_timer_get_time()-last_frame>=100000){
            last_frame=esp_timer_get_time();
            ui.wifi_ready=ecg_wifi_is_ready();ui.wifi_on=ecg_wifi_is_enabled();
            esp_err_t err=paint();
            if(err!=ESP_OK){
                ESP_LOGE(TAG,"Display stopped: %s",esp_err_to_name(err));
                gpio_set_level(LCD_PIN_BL,!LCD_BACKLIGHT_ON_LEVEL);
                // Keep DMA buffer alive on timeout; do not risk reusing it.
                vTaskDelete(NULL);
            }
            if(!backlight_on){gpio_set_level(LCD_PIN_BL,LCD_BACKLIGHT_ON_LEVEL);backlight_on=true;}
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

esp_err_t lcd_init(void)
{
    if(panel)return ESP_ERR_INVALID_STATE;
    esp_err_t ret=ESP_OK;
    bool bus_ready=false;
    transfer_done=xSemaphoreCreateBinary();
    samples=xQueueCreate(128,sizeof(sample_t));
    strip=heap_caps_malloc(LCD_WIDTH*STRIP_ROWS*sizeof(uint16_t),MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    ESP_GOTO_ON_FALSE(transfer_done&&samples&&strip,ESP_ERR_NO_MEM,fail,TAG,"LCD allocation failed");
    gpio_config_t bl={.pin_bit_mask=1ULL<<LCD_PIN_BL,.mode=GPIO_MODE_OUTPUT};
    ESP_GOTO_ON_ERROR(gpio_config(&bl),fail,TAG,"Backlight GPIO");
    gpio_set_level(LCD_PIN_BL,!LCD_BACKLIGHT_ON_LEVEL);
    gpio_config_t keys={.pin_bit_mask=(1ULL<<BTN_MENU_GPIO)|(1ULL<<BTN_UP_GPIO)|(1ULL<<BTN_DOWN_GPIO)|(1ULL<<BTN_OK_GPIO),
                        .mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
    ESP_GOTO_ON_ERROR(gpio_config(&keys),fail,TAG,"Button GPIOs");
    spi_bus_config_t bus={.mosi_io_num=LCD_PIN_MOSI,.miso_io_num=-1,.sclk_io_num=LCD_PIN_SCLK,
                          .quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=LCD_WIDTH*STRIP_ROWS*2};
    ESP_GOTO_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST,&bus,SPI_DMA_CH_AUTO),fail,TAG,"SPI3 bus");
    bus_ready=true;
    esp_lcd_panel_io_spi_config_t io_cfg={.cs_gpio_num=LCD_PIN_CS,.dc_gpio_num=LCD_PIN_DC,
        .spi_mode=0,.pclk_hz=20000000,.trans_queue_depth=1,.lcd_cmd_bits=8,.lcd_param_bits=8,
        .on_color_trans_done=color_done};
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_spi(LCD_SPI_HOST,&io_cfg,&io),fail,TAG,"LCD IO");
    esp_lcd_panel_dev_config_t cfg={.reset_gpio_num=LCD_PIN_RST,
        .rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB,.bits_per_pixel=16};
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_st7789(io,&cfg,&panel),fail,TAG,"ST7789 panel");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_reset(panel),fail,TAG,"Panel reset");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(panel),fail,TAG,"Panel init");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_invert_color(panel,LCD_INVERT_COLOR),fail,TAG,"Panel inversion");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_swap_xy(panel,true),fail,TAG,"Landscape");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_mirror(panel,LCD_MIRROR_X,LCD_MIRROR_Y),fail,TAG,"Orientation");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_disp_on_off(panel,true),fail,TAG,"Panel on");
    ESP_GOTO_ON_FALSE(xTaskCreate(display_task,"lcd_ui",4096,NULL,3,NULL)==pdPASS,
                      ESP_ERR_NO_MEM,fail,TAG,"LCD task");
    return ESP_OK;
fail:
    if(panel){esp_lcd_panel_del(panel);panel=NULL;}
    if(io){esp_lcd_panel_io_del(io);io=NULL;}
    if(bus_ready)spi_bus_free(LCD_SPI_HOST);
    if(samples){vQueueDelete(samples);samples=NULL;}
    if(transfer_done){vSemaphoreDelete(transfer_done);transfer_done=NULL;}
    heap_caps_free(strip);strip=NULL;
    return ret;
}

esp_lcd_panel_handle_t lcd_get_panel(void){return panel;}

void lcd_submit_sample(float value,uint64_t index,bool qrs_event,uint64_t r_index,
                       unsigned bpm,unsigned rr_ms,bool valid)
{
    if(!samples)return;
    sample_t sample={.value=value,.index=index,.qrs_event=qrs_event,.r_index=r_index,
                      .bpm=bpm,.rr_ms=rr_ms,.valid=valid};
    xQueueSend(samples,&sample,0);
}
