#include "lcd_ui.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void save(const lcd_ui_state_t *ui,const char *path)
{
    FILE *file=fopen(path,"wb");assert(file);
    fprintf(file,"P6\n320 240\n255\n");
    uint16_t guarded[320*16+2];
    uint16_t *full=malloc(UI_WIDTH*UI_HEIGHT*sizeof(uint16_t));assert(full);
    lcd_ui_render(ui,full,0,UI_HEIGHT);
    guarded[0]=guarded[320*16+1]=0x1234;
    for(int y=0;y<240;y+=16){
        lcd_ui_render(ui,guarded+1,y,16);
        assert(guarded[0]==0x1234&&guarded[320*16+1]==0x1234);
        assert(memcmp(full+y*UI_WIDTH,guarded+1,UI_WIDTH*16*sizeof(uint16_t))==0);
        for(int i=1;i<=320*16;i++){
            uint16_t color=guarded[i];
            unsigned char rgb[]={((color>>11)&31)*255/31,((color>>5)&63)*255/63,(color&31)*255/31};
            assert(fwrite(rgb,1,3,file)==3);
        }
    }
    assert(fclose(file)==0);
    free(full);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    lcd_ui_state_t ui={.count=UI_POINTS,
        .signal_present=true,.wifi_ready=true,.wifi_on=true,
        .sample_rate=200,.brightness=100,.speed=2,.filter_on=true,.inverted_mask=3};
    for(unsigned ch=0;ch<UI_CHANNELS;ch++){
        lcd_ui_channel_t *c=&ui.channel[ch];
        c->bpm=60+ch*10;c->rr_ms=60000/c->bpm;c->valid=c->enabled=true;
        c->millivolts=((int)ch-1)*1.234f;
        for(unsigned i=0;i<UI_POINTS;i++){
            float phase=(int)((i+ch*7)%50)-20;
            c->samples[i]=.15f*expf(-phase*phase/2)-.025f*expf(-(phase-2)*(phase-2)/2)
                            +.03f*expf(-(phase-11)*(phase-11)/8);
            c->peaks[i]=(i+ch*7)%50==20;
        }
    }
    char path[512];
    snprintf(path,sizeof(path),"%s/tft-monitor.ppm",argv[1]);save(&ui,path);
    ui.frozen=true;
    snprintf(path,sizeof(path),"%s/tft-frozen.ppm",argv[1]);save(&ui,path);
    ui.focus=true;
    snprintf(path,sizeof(path),"%s/tft-frozen-zoom.ppm",argv[1]);save(&ui,path);
    ui.focus=false;ui.frozen=false;
    ui.menu=true;
    for(unsigned item=0;item<UI_MENU_COUNT;item++){
        ui.menu_selected=item;
        snprintf(path,sizeof(path),"%s/tft-setting-%u.ppm",argv[1],item);save(&ui,path);
    }
    ui.menu_selected=UI_MENU_FILTER;ui.filter_on=false;
    snprintf(path,sizeof(path),"%s/tft-filter-off.ppm",argv[1]);save(&ui,path);
    ui.filter_on=true;
    ui.menu_selected=UI_MENU_RATE;ui.requested_rate=800;
    snprintf(path,sizeof(path),"%s/tft-rate-pending.ppm",argv[1]);save(&ui,path);
    ui.requested_rate=0;ui.rate_error=true;
    snprintf(path,sizeof(path),"%s/tft-rate-error.ppm",argv[1]);save(&ui,path);
    ui.rate_error=false;ui.menu_selected=UI_MENU_WIFI;
    snprintf(path,sizeof(path),"%s/tft-menu.ppm",argv[1]);save(&ui,path);
    ui.wifi_on=false;
    snprintf(path,sizeof(path),"%s/tft-menu-off.ppm",argv[1]);save(&ui,path);
    ui.wifi_ready=false;
    snprintf(path,sizeof(path),"%s/tft-menu-loading.ppm",argv[1]);save(&ui,path);
    ui.wifi_ready=true;ui.wifi_error=true;
    snprintf(path,sizeof(path),"%s/tft-menu-error.ppm",argv[1]);save(&ui,path);
    ui.menu=false;
    for(unsigned selected=0;selected<UI_CHANNELS;selected++){
        ui.selected=selected;ui.focus=true;
        snprintf(path,sizeof(path),"%s/tft-zoom-%u.ppm",argv[1],selected);save(&ui,path);
        ui.scale_mv=0.5f;
        snprintf(path,sizeof(path),"%s/tft-zoom-fixed-%u.ppm",argv[1],selected);save(&ui,path);
        ui.scale_mv=0;
    }
    ui.focus=false;ui.selected=0;
    snprintf(path,sizeof(path),"%s/tft-zoom-return.ppm",argv[1]);save(&ui,path);
    ui.scale_mv=0.5f;
    for(unsigned ch=0;ch<UI_CHANNELS;ch++)for(unsigned i=0;i<UI_POINTS;i++)ui.channel[ch].samples[i]*=100;
    snprintf(path,sizeof(path),"%s/tft-fixed-clipped.ppm",argv[1]);save(&ui,path);
    ui.scale_mv=0;
    snprintf(path,sizeof(path),"%s/tft-selected.ppm",argv[1]);save(&ui,path);
    ui.selected=1;
    snprintf(path,sizeof(path),"%s/tft-selected-ch2.ppm",argv[1]);save(&ui,path);
    ui.selected=2;
    snprintf(path,sizeof(path),"%s/tft-selected-ch3.ppm",argv[1]);save(&ui,path);
    ui.signal_present=false;
    snprintf(path,sizeof(path),"%s/tft-no-data.ppm",argv[1]);save(&ui,path);
    ui.signal_present=true;ui.menu=false;ui.light_theme=true;
    snprintf(path,sizeof(path),"%s/tft-light.ppm",argv[1]);save(&ui,path);
    ui.menu=true;
    for(unsigned item=0;item<UI_MENU_COUNT;item++){
        ui.menu_selected=item;
        snprintf(path,sizeof(path),"%s/tft-light-setting-%u.ppm",argv[1],item);save(&ui,path);
    }
    ui.color_test=true;
    snprintf(path,sizeof(path),"%s/tft-colors.ppm",argv[1]);save(&ui,path);
    puts("PASS: strip bounds, monitor, menu, Wi-Fi error, selected channel, zoom, no data");
}
