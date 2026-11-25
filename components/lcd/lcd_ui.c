#include "lcd_ui.h"
#include <math.h>
#include <stdio.h>

#define RGB(r,g,b) (((r)>>3)<<11 | ((g)>>2)<<5 | ((b)>>3))
enum { BG=RGB(7,16,21), PANEL=RGB(20,35,44), TEXT=RGB(225,237,242),
       MUTED=RGB(147,172,185), GRID=RGB(22,43,51), GREEN=RGB(94,240,162),
       AMBER=RGB(255,191,105) };
typedef struct { uint16_t *p; int y, rows; } canvas_t;

// Original compact 5x7 bitmap glyphs, columns LSB at the top.
static const uint8_t digits[10][5] = {
 {62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},
 {24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},
 {54,73,73,73,54},{6,73,73,41,30}
};
static const uint8_t letters[26][5] = {
 {126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
 {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
 {0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
 {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
 {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
 {63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},
 {7,8,112,8,7},{97,81,73,69,67}
};
static void pixel(canvas_t *c,int x,int y,uint16_t color)
{ if(x>=0&&x<UI_WIDTH&&y>=c->y&&y<c->y+c->rows)c->p[(y-c->y)*UI_WIDTH+x]=color; }
static void rect(canvas_t *c,int x,int y,int w,int h,uint16_t color)
{
    int first=y>c->y?y:c->y, last=y+h<c->y+c->rows?y+h:c->y+c->rows;
    for(int j=first;j<last;j++)for(int i=x;i<x+w;i++)pixel(c,i,j,color);
}
static void text(canvas_t *c,int x,int y,const char *s,int scale,uint16_t color)
{
    for(;*s;s++,x+=6*scale){
        uint8_t punctuation[5]={0}; const uint8_t *glyph=punctuation;
        if(*s>='0'&&*s<='9')glyph=digits[*s-'0'];
        else if(*s>='A'&&*s<='Z')glyph=letters[*s-'A'];
        else if(*s=='-')for(int i=0;i<5;i++)punctuation[i]=8;
        else if(*s==':')punctuation[2]=0x24;
        else if(*s=='.')punctuation[2]=64;
        else if(*s=='_')for(int i=0;i<5;i++)punctuation[i]=64;
        else if(*s=='/')for(int i=0;i<5;i++)punctuation[i]=1<<(6-i);
        else if(*s=='>'){punctuation[1]=65;punctuation[2]=34;punctuation[3]=20;punctuation[4]=8;}
        for(int i=0;i<5;i++)for(int j=0;j<7;j++)if(glyph[i]&(1<<j))rect(c,x+i*scale,y+j*scale,scale,scale,color);
    }
}
static void line(canvas_t *c,int x0,int y0,int x1,int y1,uint16_t color)
{
    int dy=y1>y0?y1-y0:y0-y1, sy=y0<y1?1:-1, dx=x1-x0, err=dx-dy;
    while(1){pixel(c,x0,y0,color);if(x0==x1&&y0==y1)break;int e=2*err;if(e>-dy){err-=dy;x0++;}if(e<dx){err+=dx;y0+=sy;}}
}
static void trace(canvas_t *c,const lcd_ui_state_t *s,int top,int height,unsigned channel)
{
    text(c,5,top+5,channel==0?"CH1":channel==1?"CH2":"CH3",1,TEXT);
    if(channel==s->selected)rect(c,0,top,2,height-1,GREEN);
    for(int x=40;x<320;x+=20)rect(c,x,top,1,height-1,GRID);
    for(int y=top+height/2;y<top+height;y+=10)rect(c,40,y,280,1,GRID);
    if(channel!=0||!s->signal_present||s->count<2){
        text(c,83,top+height/2-3,channel==0?"CHO TIN HIEU":"CHUA CO DU LIEU",1,MUTED);return;
    }
    float min=s->samples[0],max=min;
    for(unsigned i=1;i<s->count;i++){min=fminf(min,s->samples[i]);max=fmaxf(max,s->samples[i]);}
    float mid=(min+max)*.5f, span=fmaxf(max-min,0.00001f)*1.25f;
    int previous=0;
    for(unsigned i=0;i<s->count;i++){
        int x=42+UI_POINTS-s->count+i;
        int y=top+height/2-(int)((s->samples[i]-mid)/span*(height-10));
        if(i)line(c,x-1,previous,x,y,GREEN);
        if(s->peaks[i])rect(c,x-1,y-2,3,3,AMBER);
        previous=y;
    }
}
void lcd_ui_render(const lcd_ui_state_t *s,uint16_t *pixels,int y,int rows)
{
    canvas_t c={pixels,y,rows};
    rect(&c,0,y,320,rows,BG);
    rect(&c,0,0,320,24,PANEL);
    text(&c,8,8,"ECG / ADS1293",1,TEXT);
    text(&c,236,8,!s->wifi_ready?"WI-FI: --":s->wifi_on?"WI-FI: ON":"WI-FI: OFF",1,MUTED);
    char value[24];
    text(&c,8,32,"BPM",1,MUTED);
    if(s->valid&&s->signal_present)snprintf(value,sizeof(value),"%u",s->bpm);else snprintf(value,sizeof(value),"--");
    text(&c,38,29,value,3,TEXT);
    if(s->valid&&s->signal_present)snprintf(value,sizeof(value),"RR %u MS",s->rr_ms);else snprintf(value,sizeof(value),"RR -- MS");
    text(&c,162,31,value,1,MUTED);
    text(&c,162,45,"QRS: PAN-TOMPKINS",1,GREEN);
    if(s->focus)trace(&c,s,64,132,s->selected);
    else for(unsigned i=0;i<3;i++)trace(&c,s,64+44*i,44,i);
    text(&c,8,204,"200 HZ / AUTO Y",1,MUTED);
    text(&c,164,204,"CH1: IN2-IN1",1,MUTED);
    if(s->menu){
        rect(&c,0,24,320,194,BG);
        text(&c,12,38,"CAI DAT",2,TEXT);
        rect(&c,8,72,304,35,PANEL);
        text(&c,16,85,"> WI-FI AP",1,TEXT);
        text(&c,254,85,!s->wifi_ready?"--":s->wifi_on?"BAT":"TAT",1,GREEN);
        text(&c,16,124,s->wifi_error?"LOI DOI TRANG THAI WI-FI":!s->wifi_ready?"WI-FI CHUA SAN SANG":s->wifi_on?"SSID: ESP32S3_ECG":"DA TAT DIEM TRUY CAP",1,s->wifi_error?AMBER:MUTED);
        if(s->wifi_on)text(&c,16,142,"IP: 192.168.4.1",1,MUTED);
        text(&c,16,172,"ECG VAN HIEN THI KHI TAT WI-FI",1,MUTED);
    }
    rect(&c,0,218,320,22,PANEL);
    text(&c,8,226,s->menu?"MENU: VE":"MENU",1,TEXT);
    text(&c,95,226,"LEN",1,MUTED);text(&c,155,226,"XUONG",1,MUTED);
    text(&c,238,226,s->menu?"OK: DOI":s->focus?"OK: VE":"OK: XEM",1,TEXT);
}
