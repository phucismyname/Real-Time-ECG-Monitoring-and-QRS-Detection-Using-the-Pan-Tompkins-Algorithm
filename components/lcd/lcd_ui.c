#include "lcd_ui.h"
#include <math.h>
#include <stdio.h>

#define RGB(r,g,b) (((r)>>3)<<11 | ((g)>>2)<<5 | ((b)>>3))
typedef struct { uint16_t *p; int y, rows; bool light; } canvas_t;
#define BG (c->light?RGB(246,249,252):RGB(7,16,21))
#define PANEL (c->light?RGB(226,235,242):RGB(20,35,44))
#define TEXT (c->light?RGB(14,31,43):RGB(225,237,242))
#define MUTED (c->light?RGB(63,84,101):RGB(147,172,185))
#define GRID (c->light?RGB(204,218,228):RGB(22,43,51))
#define GREEN (c->light?RGB(0,105,66):RGB(94,240,162))
#define AMBER (c->light?RGB(148,74,0):RGB(255,191,105))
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
typedef struct { unsigned code; char base; unsigned marks; } viet_glyph_t;
static const viet_glyph_t viet_glyphs[]={
    {0x00c0, 'A', 2},
    {0x00c1, 'A', 1},
    {0x00c2, 'A', 32},
    {0x00c3, 'A', 8},
    {0x00c8, 'E', 2},
    {0x00ca, 'E', 32},
    {0x00cc, 'I', 2},
    {0x00cd, 'I', 1},
    {0x00d3, 'O', 1},
    {0x00d4, 'O', 32},
    {0x0110, 'D', 128},
    {0x01a0, 'O', 256},
    {0x01af, 'U', 256},
    {0x1ea0, 'A', 16},
    {0x1ea2, 'A', 4},
    {0x1ea4, 'A', 33},
    {0x1ea6, 'A', 34},
    {0x1eaa, 'A', 40},
    {0x1eac, 'A', 48},
    {0x1eae, 'A', 65},
    {0x1eb4, 'A', 72},
    {0x1eb6, 'A', 80},
    {0x1ebe, 'E', 33},
    {0x1ec0, 'E', 34},
    {0x1ec2, 'E', 36},
    {0x1ec4, 'E', 40},
    {0x1ec6, 'E', 48},
    {0x1eca, 'I', 16},
    {0x1ecc, 'O', 16},
    {0x1ece, 'O', 4},
    {0x1ed0, 'O', 33},
    {0x1ed2, 'O', 34},
    {0x1ed4, 'O', 36},
    {0x1ed6, 'O', 40},
    {0x1ed8, 'O', 48},
    {0x1eda, 'O', 257},
    {0x1edc, 'O', 258},
    {0x1ede, 'O', 260},
    {0x1ee2, 'O', 272},
    {0x1ee4, 'U', 16},
    {0x1eea, 'U', 258},
    {0x1eec, 'U', 260},
    {0x1eee, 'U', 264},
    {0x1ef0, 'U', 272},
};
static unsigned next_codepoint(const char **str)
{
    const unsigned char *p=(const unsigned char *)*str;
    unsigned code=*p++, count=0;
    if(code>=0xe0 && code<0xf0){code&=15;count=2;}
    else if(code>=0xc0 && code<0xe0){code&=31;count=1;}
    for(unsigned i=0;i<count;i++){
        if((*p&0xc0)!=0x80){*str=(const char *)p;return '?';}
        code=(code<<6)|(*p++&63);
    }
    *str=(const char *)p;return code;
}
static void text(canvas_t *c,int x,int y,const char *s,int scale,uint16_t color)
{
    while(*s){
        unsigned code=next_codepoint(&s),marks=0;
        for(unsigned k=0;k<sizeof(viet_glyphs)/sizeof(viet_glyphs[0]);k++)
            if(viet_glyphs[k].code==code){code=viet_glyphs[k].base;marks=viet_glyphs[k].marks;break;}
        char letter=(char)code;

        uint8_t punctuation[5]={0}; const uint8_t *glyph=punctuation;
        if(letter>='0'&&letter<='9')glyph=digits[letter-'0'];
        else if(letter>='A'&&letter<='Z')glyph=letters[letter-'A'];
        else if(letter=='-')for(int i=0;i<5;i++)punctuation[i]=8;
        else if(letter=='+'){punctuation[0]=8;punctuation[1]=8;punctuation[2]=62;punctuation[3]=8;punctuation[4]=8;}
        else if(letter=='%'){punctuation[0]=99;punctuation[1]=19;punctuation[2]=8;punctuation[3]=100;punctuation[4]=99;}
        else if(letter==':')punctuation[2]=0x24;
        else if(letter=='.')punctuation[2]=64;
        else if(letter=='_')for(int i=0;i<5;i++)punctuation[i]=64;
        else if(letter=='/')for(int i=0;i<5;i++)punctuation[i]=1<<(6-i);
        else if(letter=='>'){punctuation[1]=65;punctuation[2]=34;punctuation[3]=20;punctuation[4]=8;}
        for(int i=0;i<5;i++)for(int j=0;j<7;j++)if(glyph[i]&(1<<j))rect(c,x+i*scale,y+j*scale,scale,scale,color);
        // Marks sit above the 5x7 body; dot below remains inside row spacing.
        uint8_t accent[5]={0};
        if(marks&1){accent[2]|=2;accent[3]|=1;}
        if(marks&2){accent[1]|=1;accent[2]|=2;}
        if(marks&4){accent[2]|=1;accent[3]|=3;}
        if(marks&8){accent[0]|=2;accent[1]|=1;accent[2]|=2;accent[3]|=1;}
        if(marks&32){accent[1]|=16;accent[2]|=8;accent[3]|=16;}
        if(marks&64){accent[1]|=8;accent[2]|=16;accent[3]|=8;}
        if(marks&256){accent[4]|=24;}
        for(int i=0;i<5;i++)for(int j=0;j<5;j++)if(accent[i]&(1<<j))rect(c,x+i*scale,y+(j-5)*scale,scale,scale,color);
        if(marks&16)rect(c,x+2*scale,y+8*scale,scale,scale,color);
        if(marks&128)rect(c,x,y+3*scale,4*scale,scale,color);
        x+=6*scale;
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
    const uint16_t colors[]={GREEN,c->light?RGB(0,91,172):RGB(105,195,255),AMBER};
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
        text(c,83,graph_top+graph_height/2-3,"CHỜ TÍN HIỆU",1,MUTED);return;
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
        if(ch->peaks[i]){
            // A 9x9 X centred on the detected QRS sample. Clip to this plot
            // so peaks near a boundary do not overwrite labels/other leads.
            for(int d=-4;d<=4;d++){
                int mark_y=y+d;
                if(mark_y<graph_top||mark_y>=top+height-1)continue;
                if(x+d>=40&&x+d<UI_WIDTH)pixel(c,x+d,mark_y,TEXT);
                if(x-d>=40&&x-d<UI_WIDTH)pixel(c,x-d,mark_y,TEXT);
            }
        }
        previous=y;
    }
}
static void settings(canvas_t *c,const lcd_ui_state_t *s)
{
    const uint16_t border=c->light?RGB(170,190,204):RGB(43,75,84),accent_bg=c->light?RGB(204,235,221):RGB(16,48,45);
    static const char *labels[]={"DỪNG HÌNH","TẦN SỐ LẤY MẪU","ĐỘ SÁNG","TỐC ĐỘ ĐỒ THỊ","THANG ĐO","ĐẠO TRÌNH CHÍNH","LỌC SỐ","WI-FI","THỬ MÀU LCD","GIAO DIỆN"};
    text(c,14,34,"CÀI ĐẶT",2,TEXT);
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
        case UI_MENU_THEME:snprintf(value,sizeof(value),"%s",s->light_theme?"SÁNG":"TỐI");break;
        case UI_MENU_COLOR:snprintf(value,sizeof(value),"MỞ TEST");break;
        case UI_MENU_FREEZE:snprintf(value,sizeof(value),"%s",s->frozen?"ĐANG GIỮ":"TRỰC TIẾP");break;
        case UI_MENU_RATE:
            if(s->requested_rate)snprintf(value,sizeof(value),"> %u SPS",s->requested_rate);
            else if(s->sample_rate)snprintf(value,sizeof(value),"%u SPS",s->sample_rate);
            else snprintf(value,sizeof(value),"CHƯA SẴN SÀNG");
            break;
        case UI_MENU_BRIGHTNESS:snprintf(value,sizeof(value),"%u%%",s->brightness);break;
        case UI_MENU_SPEED:snprintf(value,sizeof(value),"%s",s->speed==0?"0.5X":s->speed==2?"2X":"1X");break;
        case UI_MENU_SCALE:
            if(s->scale_mv>0)snprintf(value,sizeof(value),"+/-%.1f MV",(double)s->scale_mv);
            else snprintf(value,sizeof(value),"TỰ ĐỘNG");
            break;
        case UI_MENU_FILTER:snprintf(value,sizeof(value),"%s",s->filter_on?"BẬT":"TẮT");break;
        case UI_MENU_LEAD:snprintf(value,sizeof(value),"%s",lead_names[s->selected]);break;
        default:snprintf(value,sizeof(value),"%s",!s->wifi_ready?"ĐANG CHỜ":s->wifi_on?"BẬT":"TẮT");break;
        }
        text(c,216,top+9,value,1,selected?GREEN:TEXT);
    }
    const char *hint="OK: ĐỔI GIÁ TRỊ";
    uint16_t hint_color=MUTED;
    switch(s->menu_selected){
    case UI_MENU_FREEZE:hint=s->frozen?"OK: TIẾP TỤC HIỂN THỊ SÓNG":"OK: GIỮ SÓNG VÀ SỐ ĐO HIỆN TẠI";break;
    case UI_MENU_RATE:
        hint=s->requested_rate?"ĐANG ĐỔI TẦN SỐ...":s->rate_error?"ĐỔI TẦN SỐ LỖI - OK THỬ LẠI":"ADC: 200 / 400 / 800 SPS MỖI ĐẠO TRÌNH";
        if(s->rate_error)hint_color=AMBER;
        break;
    case UI_MENU_BRIGHTNESS:hint="ĐÈN NỀN: 25 / 50 / 75 / 100%";break;
    case UI_MENU_SPEED:hint=s->speed==0?"CỬA SỔ: 11.04 GIÂY":s->speed==2?"CỬA SỔ: 2.76 GIÂY":"CỬA SỔ: 5.52 GIÂY";break;
    case UI_MENU_SCALE:hint="BIÊN ĐỘ QUANH ĐƯỜNG NỀN / MV";break;
    case UI_MENU_FILTER:hint=s->filter_on?"0.5-40 HZ / CHẶN NHIỄU 50 HZ":"TẮT LỌC HIỂN THỊ / VẪN LỌC QRS";break;
    case UI_MENU_LEAD:hint="BPM/RR LỚN THEO ĐẠO TRÌNH ĐÃ CHỌN";break;
    case UI_MENU_WIFI:hint=s->wifi_error?"LỖI WI-FI - OK THỬ LẠI":s->wifi_on?"ESP32S3_ECG / 192.168.4.1":"OK ĐỂ BẬT ĐIỂM TRUY CẬP";if(s->wifi_error)hint_color=AMBER;break;
    }
    if(s->setting_error){hint=s->frozen?"TIẾP TỤC HIỂN THỊ TRƯỚC KHI ĐỔI":"KHÔNG ĐỔI ĐƯỢC - OK THỬ LẠI";hint_color=AMBER;}
    text(c,15,185,hint,1,hint_color);
    text(c,15,201,"CÀI ĐẶT CHO PHIÊN HIỆN TẠI",1,MUTED);
    rect(c,0,218,320,22,PANEL);
    text(c,8,226,"MENU: VỀ",1,TEXT);text(c,84,226,"LÊN",1,MUTED);
    text(c,131,226,"XUỐNG",1,MUTED);text(c,239,226,"OK: ĐỔI",1,GREEN);
}

void lcd_ui_render(const lcd_ui_state_t *s,uint16_t *pixels,int y,int rows)
{
    canvas_t surface={pixels,y,rows,s->light_theme};
    canvas_t *c=&surface;
    if(s->color_test){
        rect(c,0,y,320,rows,0x0000);
        text(c,8,12,"THỬ MÀU LCD",2,0xffff);
        text(c,8,32,"ORDER: RGB",1,0xffff);
        text(c,164,32,s->color_invert?"INV: ON":"INV: OFF",1,0xffff);
        const uint16_t colors[]={0xf800,0x07e0,0x001f,0xffff,0x0000,0x8410};
        const char *names[]={"ĐỎ","LÁ","DƯƠNG","TRẮNG","ĐEN","XÁM"};
        for(unsigned n=0;n<6;n++){
            int x=8+(n%3)*104,top=52+(n/3)*72;
            rect(c,x,top,96,48,0xffff);
            rect(c,x+1,top+1,94,46,colors[n]);
            text(c,x,top+52,names[n],1,0xffff);
        }
        text(c,8,206,"RGB565 / OK: ĐẢO MÀU",1,0xffff);
        text(c,8,226,"MENU: VỀ / RESET: MẶC ĐỊNH",1,0xffff);
        return;
    }
    rect(c,0,y,320,rows,BG);
    rect(c,0,0,320,24,PANEL);
    text(c,8,8,s->frozen?"DỪNG HÌNH / HOLD":s->filter_on?"ECG / LỌC SỐ":"ECG / ADS1293",1,TEXT);
    text(c,236,8,!s->wifi_ready?"WI-FI: --":s->wifi_on?"WI-FI: ON":"WI-FI: OFF",1,MUTED);
    if(s->menu){settings(c,s);return;}
    const lcd_ui_channel_t *selected=&s->channel[s->selected];
    char value[64];
    text(c,8,32,"BPM",1,MUTED);
    if(selected->enabled&&selected->valid&&s->signal_present)snprintf(value,sizeof(value),"%u",selected->bpm);else snprintf(value,sizeof(value),"--");
    text(c,38,29,value,3,TEXT);
    if(selected->enabled&&selected->valid&&s->signal_present)snprintf(value,sizeof(value),"RR %u MS",selected->rr_ms);else snprintf(value,sizeof(value),"RR -- MS");
    text(c,162,31,value,1,MUTED);
    snprintf(value,sizeof(value),"ĐẠO TRÌNH %s%s",lead_names[s->selected],(s->inverted_mask&(1u<<s->selected))?" INV":"");
    text(c,162,45,value,1,GREEN);
    if(s->focus)trace(c,s,64,132,s->selected);
    else for(unsigned i=0;i<UI_CHANNELS;i++)trace(c,s,64+44*i,44,i);
    snprintf(value,sizeof(value),"%u SPS / %s",s->sample_rate,s->speed==0?"0.5X":s->speed==2?"2X":"1X");
    text(c,8,204,value,1,MUTED);
    unsigned active=0;
    for(unsigned ch=0;ch<UI_CHANNELS;ch++)if(s->channel[ch].enabled)++active;
    if(s->scale_mv>0)snprintf(value,sizeof(value),"%u DT +/-%.1f MV",active,(double)s->scale_mv);
    else snprintf(value,sizeof(value),"%u DT AUTO MV",active);
    text(c,164,204,value,1,MUTED);
    rect(c,0,218,320,22,PANEL);
    text(c,8,226,s->menu?"MENU: VỀ":"MENU",1,TEXT);
    text(c,95,226,"LÊN",1,MUTED);text(c,155,226,"XUỐNG",1,MUTED);
    text(c,226,226,s->focus?"OK: 3 DT":"OK: ZOOM",1,TEXT);
}
