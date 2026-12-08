#include "lcd.h"
#include "lcd_ui.h"
#include "ecg_filter.h"
#include "ecg_wifi.h"
#include <math.h>
#include <string.h>
#include <stdatomic.h>
#include "driver/ledc.h"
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
#define FRAME_INTERVAL_US 20000
static const char *TAG="LCD";
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t io;
static SemaphoreHandle_t transfer_done;
static QueueHandle_t samples;
static uint16_t *strip;
static uint16_t *previous_strip;
static lcd_ui_state_t ui={.color_invert=LCD_INVERT_COLOR,.brightness=100,.speed=2,.filter_on=true,.inverted_mask=0x03};
static atomic_uint requested_rate=0,reported_rate=0;
static atomic_bool reported_error=false;
static bool reset_display;
unsigned lcd_requested_sample_rate(void){return atomic_load(&requested_rate);}
void lcd_report_sample_rate(unsigned rate,bool failed)
{
    atomic_store(&reported_rate,rate);atomic_store(&reported_error,failed);
}
void lcd_finish_sample_rate_request(void){atomic_store(&requested_rate,0);}
static esp_err_t backlight(unsigned percent)
{
    if(percent>100)return ESP_ERR_INVALID_ARG;
    unsigned duty=1023*percent/100;
    // Only display_task updates this channel, so no fade service or
    // cross-task duty locking is needed.
    esp_err_t err=ledc_set_duty(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_0,duty);
    if(err!=ESP_OK)return err;
    return ledc_update_duty(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_0);
}
static lcd_ui_state_t painted_ui;
static bool have_painted;
static uint64_t column_index[UI_POINTS];
typedef struct {
    lcd_channel_sample_t channel[LCD_CHANNELS];
    uint64_t index;
    unsigned epoch;
} sample_t;
_Static_assert(LCD_CHANNELS == UI_CHANNELS, "LCD channel counts must match");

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
        // Re-render the last displayed state to avoid a full framebuffer cache.
        // Compare host-order pixels before converting the DMA buffer to wire order.
        if(have_painted){
            lcd_ui_render(&painted_ui,previous_strip,y,STRIP_ROWS);
            if(memcmp(strip,previous_strip,LCD_WIDTH*STRIP_ROWS*sizeof(uint16_t))==0)continue;
        }
        // ST7789 expects RGB565 MSB first; ESP32 memory is little endian.
        for(unsigned i=0;i<LCD_WIDTH*STRIP_ROWS;i++){
            uint16_t pixel=strip[i];
            strip[i]=(pixel<<8)|(pixel>>8);
        }
        esp_err_t err=esp_lcd_panel_draw_bitmap(panel,0,y,LCD_WIDTH,y+STRIP_ROWS,strip);
        if(err!=ESP_OK)return err;
        // Never reuse DMA storage until the transfer has completed.
        if(xSemaphoreTake(transfer_done,pdMS_TO_TICKS(1000))!=pdTRUE)return ESP_ERR_TIMEOUT;
    }
    painted_ui=ui;
    have_painted=true;
    return ESP_OK;
}

static void receive_samples(void)
{
    static uint64_t last_index;
    static bool have_sample;
    static unsigned decimation,last_epoch;
    static float baseline[UI_CHANNELS], extreme[UI_CHANNELS];
    static ecg_filter_t filter[UI_CHANNELS];
    static int64_t last_received;
    // Drain new samples while inspecting the snapshot, without changing it.
    // Acquisition and WebSocket transmission continue independently.
    if(ui.frozen){
        sample_t discarded;
        for(unsigned n=0;n<128 && xQueueReceive(samples,&discarded,0)==pdTRUE;n++){}
        return;
    }
    const unsigned decimate=ui.speed==0?8:ui.speed==2?2:4;
    if(reset_display){
        have_sample=false;
        ui.count=0;
        reset_display=false;
    }
    sample_t s;
    for(unsigned n=0;n<128 && xQueueReceive(samples,&s,0)==pdTRUE;n++){
        if(!have_sample||s.index!=last_index+1||s.epoch!=last_epoch){
            ui.count=0;decimation=0;
            for(unsigned ch=0;ch<UI_CHANNELS;ch++){
                baseline[ch]=s.channel[ch].value;extreme[ch]=0;
                ecg_filter_reset(&filter[ch]);
                memset(ui.channel[ch].peaks,0,sizeof(ui.channel[ch].peaks));
            }
        }
        have_sample=true;last_epoch=s.epoch;last_index=s.index;last_received=esp_timer_get_time();
        float filtered_mv[UI_CHANNELS];
        for(unsigned ch=0;ch<UI_CHANNELS;ch++){
            filtered_mv[ch]=ecg_filter_process(&filter[ch],s.channel[ch].value-0.5f)*(4800.0f/3.5f);
            baseline[ch]+=.01f*(s.channel[ch].value-baseline[ch]);
            float centered=ui.filter_on?filtered_mv[ch]:(s.channel[ch].value-baseline[ch])*(4800.0f/3.5f);
            if(fabsf(centered)>fabsf(extreme[ch]))extreme[ch]=centered;
        }
        if(++decimation==decimate){
            if(ui.count==UI_POINTS){
                for(unsigned ch=0;ch<UI_CHANNELS;ch++){
                    lcd_ui_channel_t *c=&ui.channel[ch];
                    memmove(c->samples,c->samples+1,(UI_POINTS-1)*sizeof(float));
                    memmove(c->peaks,c->peaks+1,(UI_POINTS-1)*sizeof(bool));
                }
                memmove(column_index,column_index+1,(UI_POINTS-1)*sizeof(uint64_t));
                --ui.count;
            }
            column_index[ui.count]=s.index;
            for(unsigned ch=0;ch<UI_CHANNELS;ch++){
                ui.channel[ch].samples[ui.count]=extreme[ch];
                ui.channel[ch].peaks[ui.count]=false;extreme[ch]=0;
            }
            ++ui.count;decimation=0;
        }
        for(unsigned ch=0;ch<UI_CHANNELS;ch++){
            const lcd_channel_sample_t *in=&s.channel[ch];
            lcd_ui_channel_t *out=&ui.channel[ch];
            if(in->qrs_event){
                for(unsigned i=0;i<ui.count;i++){
                    if(column_index[i]>=in->r_index&&column_index[i]-in->r_index<decimate){out->peaks[i]=true;break;}
                }
            }
            out->bpm=in->bpm;out->rr_ms=in->rr_ms;out->valid=in->valid;out->millivolts=ui.filter_on?filtered_mv[ch]:in->millivolts;out->enabled=in->enabled;
        }
    }
    ui.signal_present=have_sample&&esp_timer_get_time()-last_received<1000000;
    if(!ui.signal_present)for(unsigned ch=0;ch<UI_CHANNELS;ch++)ui.channel[ch].valid=false;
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
        if(ui.color_test){
            if(i==0){ui.color_test=false;ui.menu=true;}
            else if(i==3){
                esp_err_t err=esp_lcd_panel_invert_color(panel,!ui.color_invert);
                if(err==ESP_OK)ui.color_invert=!ui.color_invert;
                else ESP_LOGW(TAG,"Color inversion failed: %s",esp_err_to_name(err));
            }
            have_painted=false;
            continue;
        }
        if(i==0){ui.menu=!ui.menu;ui.wifi_error=false;ui.setting_error=false;}
        else if(i==1){
            if(ui.menu)ui.menu_selected=(ui.menu_selected+UI_MENU_COUNT-1)%UI_MENU_COUNT;
            else ui.selected=(ui.selected+2)%3;
        }else if(i==2){
            if(ui.menu)ui.menu_selected=(ui.menu_selected+1)%UI_MENU_COUNT;
            else ui.selected=(ui.selected+1)%3;
        }else if(i==3){
            if(!ui.menu){ui.focus=!ui.focus;continue;}
            ui.setting_error=false;
            if(ui.frozen&&(ui.menu_selected==UI_MENU_RATE||
               ui.menu_selected==UI_MENU_SPEED||ui.menu_selected==UI_MENU_FILTER)){
                ui.setting_error=true;continue;
            }
            switch(ui.menu_selected){
            case UI_MENU_THEME:ui.light_theme=!ui.light_theme;break;
            case UI_MENU_COLOR:ui.color_test=true;ui.menu=false;break;
            case UI_MENU_FREEZE:
                ui.frozen=!ui.frozen;
                if(!ui.frozen){
                    xQueueReset(samples);reset_display=true;
                    ui.signal_present=false;
                    for(unsigned ch=0;ch<UI_CHANNELS;ch++)ui.channel[ch].valid=false;
                }
                ui.menu=false;
                break;
            case UI_MENU_RATE:
                if(!atomic_load(&requested_rate)){
                    unsigned rate=atomic_load(&reported_rate),expected=0;
                    unsigned next=rate==200?400:rate==400?800:200;
                    atomic_compare_exchange_strong(&requested_rate,&expected,next);
                }
                break;
            case UI_MENU_BRIGHTNESS:{
                unsigned next=ui.brightness>=100?25:ui.brightness+25;
                esp_err_t err=backlight(next);
                if(err==ESP_OK)ui.brightness=next;else ui.setting_error=true;
                break;}
            case UI_MENU_SPEED:ui.speed=(ui.speed+1)%3;reset_display=true;break;
            case UI_MENU_SCALE:
                ui.scale_mv=ui.scale_mv==0?0.5f:ui.scale_mv==0.5f?1:ui.scale_mv==1?2:ui.scale_mv==2?5:0;
                break;
            case UI_MENU_LEAD:ui.selected=(ui.selected+1)%UI_CHANNELS;break;
            case UI_MENU_FILTER:ui.filter_on=!ui.filter_on;reset_display=true;break;
            case UI_MENU_WIFI:{
                esp_err_t err=ecg_wifi_set_enabled(!ecg_wifi_is_enabled());
                ui.wifi_error=err!=ESP_OK;
                if(err!=ESP_OK)ESP_LOGW(TAG,"Wi-Fi toggle failed: %s",esp_err_to_name(err));
                break;}
            }
        }
    }
}

static void display_task(void *arg)
{
    int64_t last_frame=0;
    bool backlight_on=false;
    while(true){
        receive_samples();buttons();
        if(esp_timer_get_time()-last_frame>=FRAME_INTERVAL_US){
            last_frame=esp_timer_get_time();
            if(!ui.frozen)ui.sample_rate=atomic_load(&reported_rate);
            ui.requested_rate=atomic_load(&requested_rate);
            ui.rate_error=atomic_load(&reported_error);
            ui.wifi_ready=ecg_wifi_is_ready();ui.wifi_on=ecg_wifi_is_enabled();
            // Publish the same processed points/settings used by lcd_ui_render.
            static ecg_display_t display;
            static int64_t last_publish;
            if(ui.wifi_on && last_frame-last_publish>=100000){
                last_publish=last_frame;
                _Static_assert(UI_POINTS==ECG_DISPLAY_POINTS, "Display point count");
                display.count=ui.count;display.rate=ui.sample_rate;display.speed=ui.speed;
                display.inverted_mask=ui.inverted_mask;display.scale_mv=ui.scale_mv;
                display.frozen=ui.frozen;display.filter_on=ui.filter_on;
                display.signal_present=ui.signal_present;
                for(unsigned ch=0;ch<UI_CHANNELS;ch++){
                    memcpy(display.channel[ch].samples,ui.channel[ch].samples,sizeof(display.channel[ch].samples));
                    memcpy(display.channel[ch].peaks,ui.channel[ch].peaks,sizeof(display.channel[ch].peaks));
                    display.channel[ch].millivolts=ui.channel[ch].millivolts;
                    display.channel[ch].bpm=ui.channel[ch].bpm;display.channel[ch].rr_ms=ui.channel[ch].rr_ms;
                    display.channel[ch].enabled=ui.channel[ch].enabled;display.channel[ch].valid=ui.channel[ch].valid;
                }
                ecg_wifi_send_display(&display);
            }
            esp_err_t err=paint();
            if(err!=ESP_OK){
                ESP_LOGE(TAG,"Display stopped: %s",esp_err_to_name(err));
                backlight(0);
                // Keep DMA buffer alive on timeout; do not risk reusing it.
                vTaskDelete(NULL);
            }
            if(!backlight_on){
                esp_err_t light_err=backlight(ui.brightness);
                if(light_err!=ESP_OK){
                    ui.setting_error=true;
                    ESP_LOGE(TAG,"Backlight update failed: %s",esp_err_to_name(light_err));
                }
                // Do not reboot acquisition or retry/log on every frame.
                // A brightness menu action can retry the update.
                backlight_on=true;
            }
        }
        // Sleep only until the next frame is due. Always yield at least one
        // tick when rendering exceeds the budget; do not spin to catch up.
        int64_t remaining_us=FRAME_INTERVAL_US-(esp_timer_get_time()-last_frame);
        TickType_t wait_ticks=remaining_us>0?pdMS_TO_TICKS(remaining_us/1000):0;
        vTaskDelay(wait_ticks>0?wait_ticks:1);
    }
}

esp_err_t lcd_init(void)
{
    if(panel)return ESP_ERR_INVALID_STATE;
    esp_err_t ret=ESP_OK;
    bool bus_ready=false,ledc_ready=false;
    transfer_done=xSemaphoreCreateBinary();
    samples=xQueueCreate(128,sizeof(sample_t));
    strip=heap_caps_malloc(LCD_WIDTH*STRIP_ROWS*sizeof(uint16_t),MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    previous_strip=heap_caps_malloc(LCD_WIDTH*STRIP_ROWS*sizeof(uint16_t),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    ESP_GOTO_ON_FALSE(transfer_done&&samples&&strip&&previous_strip,ESP_ERR_NO_MEM,fail,TAG,"LCD allocation failed");
    // LEDC owns the backlight GPIO and starts with duty=0 (off).
    // Preconfiguring it with gpio_config reserves the pin a second time.
    ledc_timer_config_t timer={.speed_mode=LEDC_LOW_SPEED_MODE,.timer_num=LEDC_TIMER_0,
        .duty_resolution=LEDC_TIMER_10_BIT,.freq_hz=5000,.clk_cfg=LEDC_AUTO_CLK};
    ESP_GOTO_ON_ERROR(ledc_timer_config(&timer),fail,TAG,"Backlight PWM timer");
    ledc_channel_config_t light={.gpio_num=LCD_PIN_BL,.speed_mode=LEDC_LOW_SPEED_MODE,
        .channel=LEDC_CHANNEL_0,.timer_sel=LEDC_TIMER_0,.duty=0,
        .flags.output_invert=!LCD_BACKLIGHT_ON_LEVEL};
    ESP_GOTO_ON_ERROR(ledc_channel_config(&light),fail,TAG,"Backlight PWM channel");
    ledc_ready=true;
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
    if(ledc_ready)ledc_stop(LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_0,!LCD_BACKLIGHT_ON_LEVEL);
    if(panel){esp_lcd_panel_del(panel);panel=NULL;}
    if(io){esp_lcd_panel_io_del(io);io=NULL;}
    if(bus_ready)spi_bus_free(LCD_SPI_HOST);
    if(samples){vQueueDelete(samples);samples=NULL;}
    if(transfer_done){vSemaphoreDelete(transfer_done);transfer_done=NULL;}
    heap_caps_free(strip);strip=NULL;
    heap_caps_free(previous_strip);previous_strip=NULL;
    return ret;
}

esp_lcd_panel_handle_t lcd_get_panel(void){return panel;}

void lcd_submit_samples(const lcd_channel_sample_t channels[LCD_CHANNELS],uint64_t index,unsigned epoch)
{
    if(!samples||!channels)return;
    sample_t sample={.index=index,.epoch=epoch};
    memcpy(sample.channel,channels,sizeof(sample.channel));
    xQueueSend(samples,&sample,0);
}
