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
    lcd_ui_state_t ui={.count=UI_POINTS,.bpm=60,.rr_ms=1000,.valid=true,
        .signal_present=true,.wifi_ready=true,.wifi_on=true};
    for(unsigned i=0;i<UI_POINTS;i++){
        float phase=(int)(i%50)-20;
        ui.samples[i]=.15f*expf(-phase*phase/2)-.025f*expf(-(phase-2)*(phase-2)/2)
                        +.03f*expf(-(phase-11)*(phase-11)/8);
        ui.peaks[i]=i%50==20;
    }
    char path[512];
    snprintf(path,sizeof(path),"%s/tft-monitor.ppm",argv[1]);save(&ui,path);
    ui.menu=true;
    snprintf(path,sizeof(path),"%s/tft-menu.ppm",argv[1]);save(&ui,path);
    ui.wifi_on=false;ui.wifi_error=true;
    snprintf(path,sizeof(path),"%s/tft-menu-error.ppm",argv[1]);save(&ui,path);
    ui.menu=false;ui.focus=true;
    snprintf(path,sizeof(path),"%s/tft-focus.ppm",argv[1]);save(&ui,path);
    ui.selected=2;ui.signal_present=ui.valid=false;
    snprintf(path,sizeof(path),"%s/tft-no-data.ppm",argv[1]);save(&ui,path);
    puts("PASS: strip bounds, monitor, menu, Wi-Fi error, focus, no data");
}
