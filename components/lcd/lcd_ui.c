#include "lcd_ui.h"
#include <math.h>
#include <stdio.h>

#define RGB(r,g,b) (((r)>>3)<<11 | ((g)>>2)<<5 | ((b)>>3))
enum { BG=RGB(7,16,21), PANEL=RGB(20,35,44), TEXT=RGB(225,237,242),
       MUTED=RGB(147,172,185), GRID=RGB(22,43,51), GREEN=RGB(94,240,162),
       AMBER=RGB(255,191,105) };
typedef struct { uint16_t *p; int y, rows; } canvas_t;
// Confirmed wiring: IN1=RA, IN2=LA, IN3=LL, IN4=RL.
static const char *lead_names[UI_CHANNELS]={"I","II","III"};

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
static void rounded_rect(canvas_t *c,int x,int y,int w,int h,int radius,uint16_t color)
{
    int first=y>c->y?y:c->y, last=y+h<c->y+c->rows?y+h:c->y+c->rows;
    for(int row=first;row<last;row++){
        int local=row-y, dy=0, inset=0;
        if(local<radius)dy=radius-1-local;
        else if(local>=h-radius)dy=local-(h-radius);
        while(inset<radius && (radius-inset-1)*(radius-inset-1)+dy*dy>radius*radius)++inset;
        rect(c,x+inset,row,w-2*inset,1,color);
    }
}
static void text(canvas_t *c,int x,int y,const char *s,int scale,uint16_t color)
{
    for(;*s;s++,x+=6*scale){
        uint8_t punctuation[5]={0}; const uint8_t *glyph=punctuation;
        if(*s>='0'&&*s<='9')glyph=digits[*s-'0'];
        else if(*s>='A'&&*s<='Z')glyph=letters[*s-'A'];
        else if(*s=='-')for(int i=0;i<5;i++)punctuation[i]=8;
        else if(*s=='+'){punctuation[0]=8;punctuation[1]=8;punctuation[2]=62;punctuation[3]=8;punctuation[4]=8;}
        else if(*s=='%'){punctuation[0]=99;punctuation[1]=19;punctuation[2]=8;punctuation[3]=100;punctuation[4]=99;}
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
    if(c->y>=top+height||c->y+c->rows<=top)return;
    const lcd_ui_channel_t *ch=&s->channel[channel];
    const uint16_t colors[]={GREEN,RGB(105,195,255),RGB(255,191,105)};
    uint16_t color=colors[channel];
    bool inverted=(s->inverted_mask&(1u<<channel))!=0;
    float polarity=inverted?-1.0f:1.0f;
    text(c,5,top+2,lead_names[channel],1,color);
    if(inverted)text(c,5,top+14,"INV",1,AMBER);
    char values[48];
    if(!s->signal_present||!ch->enabled)snprintf(values,sizeof(values),"BPM --  RR -- MS  -- MV");
    else if(ch->valid)snprintf(values,sizeof(values),"BPM %u RR %u MS %.3f MV",ch->bpm,ch->rr_ms,(double)(polarity*ch->millivolts));
    else snprintf(values,sizeof(values),"BPM -- RR -- MS %.3f MV",(double)(polarity*ch->millivolts));
    text(c,40,top+2,values,1,MUTED);
    if(channel==s->selected)rect(c,0,top,2,height-1,color);
    int graph_top=top+13, graph_height=height-14;
    for(int x=40;x<320;x+=20)rect(c,x,graph_top,1,graph_height,GRID);
    for(int y=graph_top+graph_height/2;y<top+height-1;y+=10)rect(c,40,y,280,1,GRID);
    if(!s->signal_present||!ch->enabled||s->count<2){
        text(c,83,graph_top+graph_height/2-3,"CHO TIN HIEU",1,MUTED);return;
    }
    float min=ch->samples[0],max=min;
    for(unsigned i=1;i<s->count;i++){min=fminf(min,ch->samples[i]);max=fmaxf(max,ch->samples[i]);}
    float mid=(min+max)*.5f, span=fmaxf(max-min,0.00001f)*1.25f;
    if(s->scale_mv>0){mid=0;span=2*s->scale_mv;}
    int previous=0;
    for(unsigned i=0;i<s->count;i++){
        int x=42+UI_POINTS-s->count+i;
        int y=graph_top+graph_height/2-(int)(polarity*(ch->samples[i]-mid)/span*(graph_height-6));
        if(y<graph_top+2)y=graph_top+2;
        if(y>graph_top+graph_height-3)y=graph_top+graph_height-3;
        if(i)line(c,x-1,previous,x,y,color);
        if(ch->peaks[i])rect(c,x-1,y-2,3,3,TEXT);
        previous=y;
    }
}
static void settings(canvas_t *c,const lcd_ui_state_t *s)
{
    const uint16_t border=RGB(43,75,84),accent_bg=RGB(16,48,45);
    static const char *labels[]={"DUNG HINH","TAN SO LAY MAU","DO SANG","TOC DO DO THI","THANG DO","DAO TRINH CHINH","LOC SO","WI-FI"};
    text(c,14,34,"CAI DAT",2,TEXT);
    char value[40];
    snprintf(value,sizeof(value),"%u/%u",s->menu_selected+1,UI_MENU_COUNT);
    text(c,280,39,value,1,MUTED);
    unsigned first=s->menu_selected<4?0:s->menu_selected-3;
    for(unsigned row=0;row<4;row++){
        unsigned item=first+row;int top=60+row*29;
        bool selected=item==s->menu_selected;
        rounded_rect(c,12,top,296,26,5,selected?GREEN:border);
        rounded_rect(c,13,top+1,294,24,4,selected?accent_bg:PANEL);
        if(selected)text(c,18,top+9,">",1,GREEN);
        text(c,29,top+9,labels[item],1,selected?TEXT:MUTED);
        switch(item){
        case UI_MENU_FREEZE:snprintf(value,sizeof(value),"%s",s->frozen?"DANG GIU":"TRUC TIEP");break;
        case UI_MENU_RATE:
            if(s->requested_rate)snprintf(value,sizeof(value),"> %u SPS",s->requested_rate);
            else if(s->sample_rate)snprintf(value,sizeof(value),"%u SPS",s->sample_rate);
            else snprintf(value,sizeof(value),"CHUA SAN SANG");
            break;
        case UI_MENU_BRIGHTNESS:snprintf(value,sizeof(value),"%u%%",s->brightness);break;
        case UI_MENU_SPEED:snprintf(value,sizeof(value),"%s",s->speed==0?"0.5X":s->speed==2?"2X":"1X");break;
        case UI_MENU_SCALE:
            if(s->scale_mv>0)snprintf(value,sizeof(value),"+/-%.1f MV",(double)s->scale_mv);
            else snprintf(value,sizeof(value),"TU DONG");
            break;
        case UI_MENU_FILTER:snprintf(value,sizeof(value),"%s",s->filter_on?"BAT":"TAT");break;
        case UI_MENU_LEAD:snprintf(value,sizeof(value),"%s",lead_names[s->selected]);break;
        default:snprintf(value,sizeof(value),"%s",!s->wifi_ready?"DANG CHO":s->wifi_on?"BAT":"TAT");break;
        }
        text(c,216,top+9,value,1,selected?GREEN:TEXT);
    }
    const char *hint="OK: DOI GIA TRI";
    uint16_t hint_color=MUTED;
    switch(s->menu_selected){
    case UI_MENU_FREEZE:hint=s->frozen?"OK: TIEP TUC HIEN THI SONG":"OK: GIU SONG VA SO DO HIEN TAI";break;
    case UI_MENU_RATE:
        hint=s->requested_rate?"DANG DOI TAN SO...":s->rate_error?"DOI TAN SO LOI - OK THU LAI":"ADC: 200 / 400 / 800 SPS MOI DAO TRINH";
        if(s->rate_error)hint_color=AMBER;
        break;
    case UI_MENU_BRIGHTNESS:hint="DEN NEN: 25 / 50 / 75 / 100%";break;
    case UI_MENU_SPEED:hint=s->speed==0?"CUA SO: 11.04 GIAY":s->speed==2?"CUA SO: 2.76 GIAY":"CUA SO: 5.52 GIAY";break;
    case UI_MENU_SCALE:hint="BIEN DO QUANH DUONG NEN / MV";break;
    case UI_MENU_FILTER:hint=s->filter_on?"0.5-40 HZ / CHAN NHIEU 50 HZ":"TAT LOC HIEN THI / VAN LOC QRS";break;
    case UI_MENU_LEAD:hint="BPM/RR LON THEO DAO TRINH DA CHON";break;
    case UI_MENU_WIFI:hint=s->wifi_error?"LOI WI-FI - OK THU LAI":s->wifi_on?"ESP32S3_ECG / 192.168.4.1":"OK DE BAT DIEM TRUY CAP";if(s->wifi_error)hint_color=AMBER;break;
    }
    if(s->setting_error){hint=s->frozen?"TIEP TUC HIEN THI TRUOC KHI DOI":"KHONG DOI DUOC - OK THU LAI";hint_color=AMBER;}
    text(c,15,185,hint,1,hint_color);
    text(c,15,201,"CAI DAT CHO PHIEN HIEN TAI",1,MUTED);
    rect(c,0,218,320,22,PANEL);
    text(c,8,226,"MENU: VE",1,TEXT);text(c,84,226,"LEN",1,MUTED);
    text(c,131,226,"XUONG",1,MUTED);text(c,239,226,"OK: DOI",1,GREEN);
}

void lcd_ui_render(const lcd_ui_state_t *s,uint16_t *pixels,int y,int rows)
{
    canvas_t c={pixels,y,rows};
    rect(&c,0,y,320,rows,BG);
    rect(&c,0,0,320,24,PANEL);
    text(&c,8,8,s->frozen?"DUNG HINH / HOLD":s->filter_on?"ECG / LOC SO":"ECG / ADS1293",1,TEXT);
    text(&c,236,8,!s->wifi_ready?"WI-FI: --":s->wifi_on?"WI-FI: ON":"WI-FI: OFF",1,MUTED);
    if(s->menu){settings(&c,s);return;}
    const lcd_ui_channel_t *selected=&s->channel[s->selected];
    char value[24];
    text(&c,8,32,"BPM",1,MUTED);
    if(selected->enabled&&selected->valid&&s->signal_present)snprintf(value,sizeof(value),"%u",selected->bpm);else snprintf(value,sizeof(value),"--");
    text(&c,38,29,value,3,TEXT);
    if(selected->enabled&&selected->valid&&s->signal_present)snprintf(value,sizeof(value),"RR %u MS",selected->rr_ms);else snprintf(value,sizeof(value),"RR -- MS");
    text(&c,162,31,value,1,MUTED);
    snprintf(value,sizeof(value),"DAO TRINH %s%s",lead_names[s->selected],(s->inverted_mask&(1u<<s->selected))?" INV":"");
    text(&c,162,45,value,1,GREEN);
    if(s->focus)trace(&c,s,64,132,s->selected);
    else for(unsigned i=0;i<UI_CHANNELS;i++)trace(&c,s,64+44*i,44,i);
    snprintf(value,sizeof(value),"%u SPS / %s",s->sample_rate,s->speed==0?"0.5X":s->speed==2?"2X":"1X");
    text(&c,8,204,value,1,MUTED);
    unsigned active=0;
    for(unsigned ch=0;ch<UI_CHANNELS;ch++)if(s->channel[ch].enabled)++active;
    if(s->scale_mv>0)snprintf(value,sizeof(value),"%u DT +/-%.1f MV",active,(double)s->scale_mv);
    else snprintf(value,sizeof(value),"%u DT AUTO MV",active);
    text(&c,164,204,value,1,MUTED);
    rect(&c,0,218,320,22,PANEL);
    text(&c,8,226,s->menu?"MENU: VE":"MENU",1,TEXT);
    text(&c,95,226,"LEN",1,MUTED);text(&c,155,226,"XUONG",1,MUTED);
    text(&c,226,226,s->focus?"OK: 3 DT":"OK: ZOOM",1,TEXT);
}
