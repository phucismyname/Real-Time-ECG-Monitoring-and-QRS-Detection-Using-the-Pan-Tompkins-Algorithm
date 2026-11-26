"""Host test of the real ADS driver against a register-level SPI stub."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
headers = {
    'esp_err.h': '''#pragma once
#include <stddef.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_INVALID_RESPONSE 2
''',
    'driver/spi_master.h': '''#pragma once
#include "esp_err.h"
#include <stdint.h>
typedef void *spi_device_handle_t;
typedef struct {int mosi_io_num,miso_io_num,sclk_io_num,quadwp_io_num,quadhd_io_num,max_transfer_sz;} spi_bus_config_t;
typedef struct {int clock_speed_hz,mode,spics_io_num,queue_size;} spi_device_interface_config_t;
typedef struct {unsigned length;const void *tx_buffer;void *rx_buffer;} spi_transaction_t;
#define SPI2_HOST 2
#define SPI_DMA_DISABLED 0
esp_err_t spi_bus_initialize(int,const spi_bus_config_t*,int);
esp_err_t spi_bus_add_device(int,const spi_device_interface_config_t*,spi_device_handle_t*);
esp_err_t spi_bus_free(int);
esp_err_t spi_device_transmit(spi_device_handle_t,spi_transaction_t*);
''',
    'freertos/FreeRTOS.h': '#pragma once\n#define pdMS_TO_TICKS(x) (x)\n',
    'freertos/task.h': '#pragma once\nvoid vTaskDelay(unsigned ticks);\n',
    'esp_check.h': '''#pragma once
#define ESP_RETURN_ON_ERROR(expr,tag,msg) do {int e=(expr);if(e!=ESP_OK)return e;}while(0)
''',
}
source = r'''
#include "ads1293.h"
#include "ads1293_regs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t regs[128];
static unsigned writes,reads80;
static int faulty=-1;
esp_err_t spi_bus_initialize(int h,const spi_bus_config_t *c,int d){(void)h;(void)c;(void)d;return ESP_OK;}
esp_err_t spi_bus_add_device(int h,const spi_device_interface_config_t*c,spi_device_handle_t*out){(void)h;(void)c;*out=regs;return ESP_OK;}
esp_err_t spi_bus_free(int h){(void)h;return ESP_OK;}
void vTaskDelay(unsigned ticks){(void)ticks;}
esp_err_t spi_device_transmit(spi_device_handle_t h,spi_transaction_t*t){
    (void)h;const uint8_t *tx=t->tx_buffer;uint8_t *rx=t->rx_buffer;unsigned addr=tx[0]&127;
    if(t->length==80){
        assert(tx[0]==0xB7);++reads80;
        // Offset binary, including a value with bit 23 set (must not sign-extend).
        const uint8_t bytes[]={0,0x40,0,0,0x12,0x34,0x56,0x80,0,0};
        memcpy(rx,bytes,sizeof(bytes));return ESP_OK;
    }
    assert(t->length==16);
    if(tx[0]&128)rx[1]=regs[addr]^(addr==(unsigned)faulty?1:0);
    else{regs[addr]=tx[1];++writes;}
    return ESP_OK;
}
int main(void){
    ads1293_config_t cfg={.spi_clock_hz=1000000};assert(ads1293_init(&cfg)==ESP_OK);
    ads1293_routes_t routes={.positive={2,3,3},.negative={1,1,2},.common_mode_mask=7,.rld_input=4};
    const unsigned rates[]={200,400,800};const uint8_t r3[]={0x40,0x20,0x10};
    for(unsigned n=0;n<3;n++){
        assert(ads1293_configure_3ch(&routes,rates[n])==ESP_OK);
        assert(regs[0]==1&&regs[1]==0x11&&regs[2]==0x19&&regs[3]==0x1A);
        assert(regs[0x25]==7&&regs[0x21]==1&&regs[0x27]==8);
        for(unsigned ch=0;ch<3;ch++)assert(regs[0x22+ch]==r3[n]);
    }
    unsigned before=writes;
    assert(ads1293_configure_3ch(&routes,250)==ESP_ERR_INVALID_ARG&&writes==before);
    routes.positive[1]=4;
    assert(ads1293_configure_3ch(&routes,200)==ESP_ERR_INVALID_ARG&&writes==before);
    routes.positive[1]=3;faulty=0x23;
    assert(ads1293_configure_3ch(&routes,400)==ESP_ERR_INVALID_RESPONSE);
    assert(regs[0]!=1); // Failed verification must not start conversions.
    faulty=-1;assert(ads1293_configure_3ch(&routes,200)==ESP_OK);
    int32_t data[3];assert(ads1293_read_channels(data)==ESP_OK&&reads80==1);
    assert(data[0]==0x400000&&data[1]==0x123456&&data[2]==0x800000);
    puts("PASS: all ADC rates, routing, readback failure, recovery and 3-channel burst decode");
}
'''
with tempfile.TemporaryDirectory() as directory:
    tmp = pathlib.Path(directory)
    for name, content in headers.items():
        path = tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content)
    (tmp / 'test.c').write_text(source)
    subprocess.run(['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-I' + str(tmp), '-I' + str(root / 'components/ads1293/include'),
                    str(tmp / 'test.c'), str(root / 'components/ads1293/ads1293.c'),
                    '-o', str(tmp / 'test')], check=True)
    subprocess.run([str(tmp / 'test')], check=True)
