/* 1280 × 452 RGB565 共用场景。静态层和键位由 tests/angry_cat_preview/bake.cpp 导出。 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

typedef struct { int scan,x,y,w,h,off; } CatKey;
typedef struct { int advance,x,y,w,h,off; } CatGlyph;
typedef struct { int layout,selector,keyboard,pressed; } CatSkin;
#include "generated/desk.h"
enum { KEY_COUNT=sizeof(layouts[0])/sizeof(layouts[0][0]) };
static const CatKey *keys=layouts[0];
_Static_assert(KEY_COUNT==87,"TKL only");
enum { CW=1280, CH=452, BYTES=CW*CH*2, DAY_BASE=84, BUTTON_BASE=91, BADGE_BASE=94 };
#define RGB(c) (uint16_t)((((c)>>8)&0xf800)|(((c)>>5)&0x7e0)|(((c)>>3)&31))
#define INK RGB(0x2e221d)
#define FUR RGB(0x271f1c)
#define SUN RGB(0xffde24)
#define PAPER RGB(0xfff5e1)
typedef struct { int down; uint32_t hit,release; } KeyState;
typedef struct { int x,y; } Position;
enum { CAT, CAPYBARA, PANDA, SHIBA, RABBIT, ROLE_COUNT };
_Static_assert(ROLE_COUNT==sizeof(role_offsets)/sizeof(role_offsets[0]),"role assets");
_Static_assert(DESK_BYTES>=ROLE_COUNT*BYTES,"missing role backgrounds");
static unsigned theme,role;
static int clock_dirty,base_dirty;
static uint32_t last_action;
static uint16_t text_color=INK;
static int mask,mouseX=500,mouseY=500;
static uint32_t now,moved,clickAt[3],keyCount,clickCount;
static KeyState held[KEY_COUNT];
enum { POPUP_COUNT=3, POPUP_HOLD=650, POPUP_FLIGHT=300, POPUP_PITCH=72 };
static int recent[POPUP_COUNT],nRecent;
typedef struct { int key,slot,dx,rise; uint32_t start; } KeyFlight;
static KeyFlight flights[POPUP_COUNT];
static int nFlights;
static uint32_t popup_at;
static void launch_key(int key,int slot,int dx,int rise,uint32_t start)
{
    // 高速连打只淘汰最早的飞出残影，三个在跳的键帽单独保留。
    if(nFlights==POPUP_COUNT){
        memmove(flights,flights+1,(POPUP_COUNT-1)*sizeof(*flights));
        nFlights--;
    }
    flights[nFlights++]=(KeyFlight){key,slot,dx,rise,start};
}
static void advance_popups(void)
{
    int keep=0;
    for(int i=0;i<nFlights;i++)
        if(now-flights[i].start<POPUP_FLIGHT)flights[keep++]=flights[i];
    nFlights=keep;
    uint32_t elapsed=now-popup_at;
    if(!nRecent || elapsed<POPUP_HOLD)return;
    // 以最后一次敲击计时。即使跳帧或在飞出途中重新输入，也不会把旧键带回队列。
    if(elapsed<POPUP_HOLD+POPUP_FLIGHT){
        for(int i=0;i<nRecent;i++){
            int spread=2*i-(nRecent-1);
            launch_key(recent[i],nRecent-1-i,spread*32-14,154-22*abs(spread),popup_at+POPUP_HOLD);
        }
    }
    nRecent=0;
}
static float energy; /* 单次敲击的冲量，与连续打字积累的怒气分开。 */
enum { RAGE_HOLD=2500, RAGE_STEP=130, RAGE_LIMIT=100 };
static unsigned rage,stage;
static uint32_t last_key,decay_tick,burst_at;
static int bursting;
static void cool_down(void)
{
    uint32_t idle=now-last_key;
    if(bursting && now-burst_at>=900)bursting=0;
    if(!rage || idle<RAGE_HOLD)return;
    uint32_t count=(now-decay_tick)/RAGE_STEP;
    rage=count>=rage?0:rage-count;
    decay_tick+=count*RAGE_STEP;
}
static void gain_rage(void)
{
    cool_down();
    uint32_t gap=now-last_key;
    unsigned gain=!rage?1:gap<=120?3:gap<=240?2:1;
    if(rage<RAGE_LIMIT && rage+gain>=RAGE_LIMIT){
        burst_at=now;
        bursting=1;
    }
    rage+=gain;
    if(rage>RAGE_LIMIT)rage=RAGE_LIMIT;
    last_key=now;
    decay_tick=now+RAGE_HOLD;
}
static void reset_rage(void)
{
    rage=stage=bursting=0;
    energy=0;
}
_Static_assert(BOARD_Y+BOARD_H==CH && BOARD_X+BOARD_W<=CW,"keyboard bounds");
enum { LEFT_REST=551, RIGHT_REST=1015, REST_Y=BOARD_Y-7 };
static Position paws[2]={{LEFT_REST,REST_Y},{RIGHT_REST,REST_Y}},mouse={401,362};
static uint16_t *base,*dst;
extern const unsigned char cat_data[];
static int year,month,day,weekday,seconds;
static uint32_t clockTick;

static void release_all(void)
{
    mask=nRecent=nFlights=0;
    moved=now-1000;
    for(int i=0;i<3;i++) clickAt[i]=moved;
    for(int i=0;i<KEY_COUNT;i++) held[i]=(KeyState){0,moved,moved};
}
static void blit(uint16_t *p,int x,int y,int w,int h,int off)
{
    for(int i=0;i<h;i++) memcpy(p+(y+i)*CW+x,cat_data+off+i*w*2,w*2);
}
static void select_theme(unsigned index)
{
    if(index>=THEME_COUNT)return;
    base_dirty=1;
    theme=index;
    keys=layouts[skins[index].layout];
    // 所有底图已包含圆角和投影。只换不透明内侧，避免把黑猫的桌面带进夜景。
    for(int y=3;y<43;y++)
        memcpy(base+(227+y)*CW+85,cat_data+skins[theme].selector+2*(y*302+25),252*2);
    for(int y=1;y<147;y++){
        int pad=y<11?11-y:y>=136?y-135:0;
        memcpy(base+(BOARD_Y+y)*CW+BOARD_X+pad,cat_data+skins[theme].keyboard+2*(y*BOARD_W+pad),(BOARD_W-2*pad)*2);
    }
}
static void select_role(unsigned index)
{
    if(index>=ROLE_COUNT)return;
    role=index;
    clock_dirty=1;
    memcpy(base,cat_data+role_offsets[role],BYTES);
    select_theme(theme);
    last_action=now;
}
static int is_role_hit(int x,int y)
{
    return x>=520 && x<976 && y>=8 && y<255;
}
static void init_scene(void)
{
    release_all();
    theme=0;
    reset_rage();
    select_role(CAT);
}
static int key_event(int scan,int down)
{
    int i=0;
    while(i<KEY_COUNT&&keys[i].scan!=scan)i++;
    if(i>=KEY_COUNT||held[i].down==down)return 0;
    held[i].down=down;
    if(!down){held[i].release=now;return 1;}
    gain_rage();
    keyCount++;
    last_action=now;
    held[i].hit=now;
    energy+=0.28f;
    if(energy>1)energy=1;
    advance_popups();
    if(nRecent==POPUP_COUNT){
        launch_key(recent[0],POPUP_COUNT-1,-83,107,now);
        memmove(recent,recent+1,(POPUP_COUNT-1)*sizeof(*recent));
        nRecent--;
    }
    recent[nRecent++]=i;
    popup_at=now;
    return 1;
}
static void mouse_event(int x,int y,int bits)
{
    for(int i=0;i<3;i++)if((bits&~mask)&(1<<i)){clickCount++;clickAt[i]=now;}
    if(bits!=mask||x!=mouseX||y!=mouseY)last_action=now;
    mask=bits;mouseX=x;mouseY=y;moved=now;
}
static uint16_t blend(uint16_t a,uint16_t b,int alpha)
{
    int inv=256-alpha;
    int red=((a&0xf800)*inv+(b&0xf800)*alpha)>>8;
    int green=((a&0x7e0)*inv+(b&0x7e0)*alpha)>>8;
    int blue=((a&31)*inv+(b&31)*alpha)>>8;
    return (red&0xf800)|(green&0x7e0)|blue;
}
static void glyph(int id,int x,int y,int opacity)
{
    const CatGlyph *g=&glyphs[id];
    const unsigned char *p=cat_data+g->off;
    for(int j=0;j<g->h;j++){
        uint16_t *d=dst+(y+g->y+j)*CW+x+g->x;
        for(int i=0;i<g->w;i++){
            int alpha=(*p++*opacity)>>8;
            if(alpha)d[i]=blend(d[i],text_color,alpha);
        }
    }
}
static void centered(int id,int x,int y,int alpha)
{
    glyph(id,x-glyphs[id].advance/2,y,alpha);
}
static void digits(int x,int y,int style,const char *str,int gap)
{
    const char *chars="0123456789:,-/";
    int ids[24],width=0,n=0;
    while(*str&&n<24){
        int id=style*14+(int)(strchr(chars,*str++)-chars);
        ids[n++]=id;width+=glyphs[id].advance+gap;
    }
    x-=(width-gap)/2;
    for(int i=0;i<n;i++){glyph(ids[i],x,y,256);x+=glyphs[ids[i]].advance+gap;}
}
static void advance_clock(void)
{
    if(!year)return;
    uint32_t elapsed=(now-clockTick)/1000;
    clockTick+=elapsed*1000;
    seconds+=elapsed;
    while(seconds>=86400){
        static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
        int leap=month==2&&year%4==0&&(year%100!=0||year%400==0);
        seconds-=86400;weekday=(weekday+1)%7;
        if(++day>days[month-1]+leap){day=1;if(++month>12){month=1;year++;}}
    }
}
/* 日期与分钟只在变化时写入底图。计数和鼠标提示留在动态层。 */
static void cache_clock(void)
{
    static int minute=-1,last_day=-1,last_month=-1,last_week=-1,valid;
    char s[32];
    advance_clock();
    if(!clock_dirty && minute==seconds/60 && last_day==day && last_month==month &&
       last_week==weekday && valid==!!year)return;
    if(!clock_dirty){
        for(int y=0;y<175;y++)memcpy(base+y*CW,cat_data+role_offsets[role]+y*CW*2,418*2);
    }
    base_dirty=1;
    clock_dirty=0;
    minute=seconds/60;last_day=day;last_month=month;last_week=weekday;valid=!!year;
    dst=base;
    text_color=role==RABBIT?RGB(0xffefca):INK;
    if(year){
        centered(DAY_BASE+weekday,145,38,256);
        snprintf(s,sizeof(s),"%02d/%02d",month,day);
        digits(316,38,1,s,1);
        snprintf(s,sizeof(s),"%02d:%02d",seconds/3600,seconds/60%60);
    }else{
        digits(230,38,1,"--/--",1);strcpy(s,"--:--");
    }
    digits(215,116,0,s,-4);
}
static void stats(void)
{
    char s[32];
    text_color=role==RABBIT?RGB(0xffefca):INK;
    unsigned k=keyCount%100000000,c=clickCount%10000000;
    if(k<1000)snprintf(s,sizeof(s),"%u",k);
    else snprintf(s,sizeof(s),"%u,%03u",k/1000,k%1000);
    digits(163,198,k>=1000000?5:k>=100000?4:k>=10000?3:2,s,0);
    snprintf(s,sizeof(s),"%u",c);
    digits(322,198,c>=100000?5:c>=10000?4:c>=1000?3:2,s,0);
    text_color=INK;
}
static void box(int x,int y,int w,int h,int r,uint16_t color,int alpha)
{
    for(int j=0;j<h;j++){
        int a=j<r?r-1-j:j>=h-r?j-h+r:0;
        int cut=0;
        while((r-cut)*(r-cut)+a*a>r*r)cut++;
        int start=x+cut,end=x+w-cut;
        if(start<0)start=0;
        if(end>CW)end=CW;
        if(y+j<0||y+j>=CH)continue;
        uint16_t *row=dst+(y+j)*CW;
        if(alpha==256)for(int i=start;i<end;i++)row[i]=color;
        else for(int i=start;i<end;i++)row[i]=blend(row[i],color,alpha);
    }
}
static void panel(int x,int y,int w,int h,int r,uint16_t color,int alpha)
{
    box(x,y,w,h,r,INK,alpha);
    box(x+3,y+3,w-6,h-6,r-3,color,alpha);
}
static void stroke(int x,int y,int X,int Y,int r,uint16_t color)
{
    enum { STROKE_R_MAX=21, STROKE_DY_MAX=48, STROKE_SPAN=STROKE_DY_MAX+2*STROKE_R_MAX+1 };
    int dx=X-x,dy=Y-y,n=(abs(dx)+abs(dy))/(1+r/4)+1;
    int lo=y<Y?y:Y,hi=y>Y?y:Y;
    if(r>=15 && r<=STROKE_R_MAX && hi-lo<=STROKE_DY_MAX && hi-lo+2*r<STROKE_SPAN){
        // 粗笔划的每个短线段逐行只填一次，避免十多个重叠圆重复写内存。
        int left[STROKE_SPAN],right[STROKE_SPAN],cut[STROKE_R_MAX+1];
        for(int j=0;j<=r;j++){
            int k=0;
            while((r-k)*(r-k)+j*j>r*r)k++;
            cut[j]=k;
        }
        for(int j=0;j<=hi-lo+2*r;j++){left[j]=CW;right[j]=-1;}
        for(int i=0;i<=n;i++){
            int cx=x+i*dx/n,cy=y+i*dy/n-lo;
            for(int k=0;k<=2*r;k++){
                int w=r-cut[k<r?r-1-k:k>r+1?k-r-1:0];
                if(left[cy+k]>cx-w)left[cy+k]=cx-w;
                if(right[cy+k]<cx+w)right[cy+k]=cx+w;
            }
        }
        for(int j=0;j<=hi-lo+2*r;j++)
            box(left[j],lo-r+j,right[j]-left[j]+1,1,0,color,256);
        return;
    }
    for(int i=0;i<=n;i++)box(x+i*dx/n-r,y+i*dy/n-r,2*r+1,2*r+1,r,color,256);
}
static void curve(int x,int y,int bx,int by,int cx,int cy,int ex,int ey,int r,uint16_t color)
{
    int px=x,py=y;
    for(int i=1;i<=32;i++){
        int u=32-i,a=u*u*u,b=3*u*u*i,c=3*u*i*i,d=i*i*i;
        int nx=(a*x+b*bx+c*cx+d*ex+16384)>>15,ny=(a*y+b*by+c*cy+d*ey+16384)>>15;
        stroke(px,py,nx,ny,r,color);px=nx;py=ny;
    }
}
static void rays(int x,int y,uint32_t age)
{
    if(age>=190)return;
    int r=16+age/18;
    for(int i=-1;i<=1;i+=2){
        stroke(x+i*r,y-6,x+i*(r+9),y-14,2,RGB(0xffab00));
        stroke(x+i*r,y+1,x+i*(r+11),y,1,SUN);
    }
}
static void decorations(void)
{
    float t=(now%600000)*.001f;
    int dx=32*sinf(t*(3.7f+stage))+energy*34*sinf(t*13);
    int dy=27*cosf(t*3.7f)+15*energy;
    curve(956,331,1205,350,1270,71+dy,1150+dx,119+dy,21,FUR);
    for(int y=BOARD_Y;y<360;y++)memcpy(dst+y*CW+920,base+y*CW+920,(CW-920)*2);
    if(stage>=3){
        for(int j=0;j<5;j++){
            int x=1150+dx+j*8;
            stroke(x,119+dy,x-16,84+dy+(j%2)*14,5,FUR);
        }
    }
    if(energy>.2f){
        stroke(1152+dx,85+dy,1135+dx,72+dy,2,INK);
        stroke(1174+dx,78+dy,1160+dx,58+dy,2,INK);
    }
    int shift=sinf(t*2.8f)*10;
    curve(111,319,78+shift,303,148+shift,297,122+shift,279,2,RGB(0xfffdf3));
    if(!stage&&now%4090>=3920)for(int i=0;i<2;i++){
        int x=i?846:691;
        box(x-58,148,116,48,8,FUR,256);
        stroke(x-36,171,x+32,i?165:177,2,SUN);
    }
    if(!stage&&energy>.08f&&rage>12){
        int r=8+energy*10;
        for(int a=-1;a<=1;a+=2)for(int b=-1;b<=1;b+=2)
            curve(906+a*5,55+b*r,906+a*5,55+b*6,906+a*6,55+b*5,906+a*r,55+b*5,2,RGB(0xf14623));
    }
}
static void sparkle(int x,int y,int r)
{
    for(int j=-r;j<=r;j++){
        int w=(r-abs(j))*(r-abs(j))*3/(4*r);
        box(x-w,y+j,w*2+1,1,0,j&1?RGB(0xfff097):RGB(0xffeb88),235);
    }
}
/* 从未叠加动态层的背景取样。移动端沿轮廓滑动，连接点留在前景遮挡下。 */
static void slide_piece(int x,int y,int width,int height,int dx,int dy)
{
    for(int row=0;row<height;row++)
        memcpy(dst+(y+row)*CW+x,base+(y+row-dy)*CW+x-dx,width*2);
}
static void role_effects(void)
{
    float t=(now%600000)*.001f;
    int beat=(int)(energy*8);
    switch(role){
    case CAPYBARA:{
        int dx=(int)((2+beat)*sinf(t*6));
        for(int y=0;y<57;y++)slide_piece(671,y,138,1,y<45?dx:dx*(57-y)/12,0);
        for(int j=0;j<2;j++){
            int x=1000+32*j+(int)(6*sinf(t*2+j)),y=124-((now/32+23*j)%54);
            curve(x,y,x+10,y-12,x-12,y-18,x+4,y-28,2,RGB(0xfffae1));
        }
        break;
    }
    case PANDA:
        if(now-last_action>4500 && !mask){
            for(int i=0;i<KEY_COUNT;i++)if(held[i].down)return;
            for(int i=0;i<2;i++){
                int x=i?810:657;
                box(x-39,137,76,30,15,RGB(0x36231c),256);
                stroke(x-32,i?138:148,x+32,i?148:138,6,RGB(0x36231c));
                curve(x-24,148,x-12,158,x+11,158,x+24,148,2,RGB(0xebdb98));
                int px=968+i*26,py=80-i*25+(int)(4*sinf(t*2+i)),r=6+i*2;
                stroke(px-r,py-r,px+r,py-r,2,INK);
                stroke(px+r,py-r,px-r,py+r,2,INK);
                stroke(px-r,py+r,px+r,py+r,2,INK);
            }
        }else if(beat)rays(984,72,80);
        break;
    case SHIBA:{
        int wag=(int)((3+beat)*sinf(t*4+energy*5*sinf(t*9)));
        // 只移动卷尾，保留脸部和领巾遮挡。
        for(int y=85;y<286;y++){
            int left=y<142?894:y<191?909:y<220?909-(y-191):882;
            int delta=wag*(y<193?y-85:286-y)/108;
            for(int x=left;x<left+24;x++)
                dst[y*CW+x]=base[y*CW+x-delta*(x-left)/24];
            slide_piece(left+24,y,1050-left-24,1,delta,0);
        }
        break;
    }
    case RABBIT:{
        int lift=(int)((2+beat)*sinf(4*t));
        // 按相同的纵向偏移合并列，避免每帧数万次单像素 memcpy。
        for(int x=416;x<529;){
            int dy=lift*(529-x)/113;
            if(!dy)break;
            int end=x+1;
            while(end<529 && lift*(529-end)/113==dy)end++;
            for(int y=114-(end-417)/2;y<251;y++){
                int a=416+2*(114-y);
                if(a<x)a=x;
                if(a>=end)continue;
                memcpy(dst+y*CW+a,base+(y-dy)*CW+a,(end-a)*2);
                memcpy(dst+y*CW+1469-end,base+(y+dy)*CW+1469-end,(end-a)*2);
            }
            x=end;
        }
        int r=4+beat+(int)(2*sinf(5*t));
        sparkle(553,136,r);sparkle(924,136,r);
        sparkle(1124,68,5+(int)(3*cosf(3*t)));
        break;
    }
    }
}
static int active(int i){return (mask&(1<<i))||now-clickAt[i]<150;}
static void draw_mouse(void)
{
    int x=mouse.x,y=mouse.y;
    box(x-43,y-23,92,73,34,RGB(0x924021),78);
    panel(x-44,y-33,88,76,34,RGB(0xb99981),256);
    panel(x-44,y-35,88,70,34,PAPER,256);
    for(int i=0;i<2;i++)if(active(i))box(x+(i?-38:3),y+2,35,27,13,SUN,256);
    box(x-41,y-2,82,2,0,INK,256);
    box(x-1,y,2,33,0,INK,256);
    panel(x-6,y+5,13,21,6,active(2)?SUN:RGB(0xc3aa95),256);
}
#include "angry_cat_effects.h"
static void badges(void)
{
    key_popups();
    int y=212;
    for(int i=0;i<3;i++)if((mask&(1<<i))||now-clickAt[i]<400){
        panel(371,y-17,68,34,13,SUN,256);
        centered(BUTTON_BASE+i,405,y-1,256);
        rays(mouse.x,mouse.y+15,now-clickAt[i]);y-=36;
    }
}
static int approach(int x,int target,int dt,int speed)
{
    return target+(x-target)*speed/(speed+dt);
}
static void draw_arm(int i,int index,int useMouse,int dt)
{
    static const struct { int left,right;uint16_t edge,arm,paw; } fur[]={
        {631,873,FUR,FUR,FUR},
        {621,866,RGB(0x5e321c),RGB(0xe99540),RGB(0xf2a44c)},
        {625,866,RGB(0x2e201a),RGB(0x392822),RGB(0x392822)},
        {625,836,RGB(0x552918),RGB(0xff8e26),RGB(0xffebce)},
        {625,852,RGB(0x351549),RGB(0xfff0ec),RGB(0xfff0ec)}
    };
    int ax=i?fur[role].right:fur[role].left,dir=i?1:-1;
    if(stage && role!=CAT)ax+=i?-21:30;
    else if(!i)ax+=12;
    int x=i?RIGHT_REST:LEFT_REST,y=REST_Y+3*sinf(now%600000*.004f+i),speed=65;
    if(useMouse){
        x=mouse.x+(active(0)?18:active(1)?-18:0);
        y=mouse.y+6;speed=5;
    }else if(index>=0){
        const CatKey *k=keys+index;
        x=k->x+k->w/2;y=k->y+k->h/2-16;speed=2;
    }
    x=paws[i].x=approach(paws[i].x,x,dt,speed);
    y=paws[i].y=approach(paws[i].y,y,dt,speed);
    int lift=stage*(int)(energy*5);
    if(!useMouse&&index<0)y-=lift;
    int elbow=x+dir*(65+lift);
    if(elbow<420)elbow=420;
    if(elbow>1215)elbow=1215;
    int reaching_mouse=x<BOARD_X;
    if(reaching_mouse)elbow=x+84;
    else if(!useMouse && index<0)elbow=x-dir*9;
    // 对侧长距离够键时让前臂经过下巴下方。
    int bend=abs(x-ax)>235 && !reaching_mouse?284:(reaching_mouse?207:239)-lift;
    int shoulder=abs(x-ax)>235 && !reaching_mouse?268:247-lift;
    int upper=ax+dir*65;
    if(!useMouse && index<0){
        upper=ax+dir*36;
        shoulder=244-lift;
        bend=222-lift;
    }
    if(role!=CAT){
        uint16_t edge=fur[role].edge;
        curve(ax,275,upper,shoulder,elbow,bend,x,y-4,18,edge);
        box(x-21,y-20,43,35,16,edge,256);
        for(int f=-1;f<=1;f++)box(x+f*12-9,y-6,19,22,9,edge,256);
    }
    curve(ax,275,upper,shoulder,elbow,bend,x,y-4,15,fur[role].arm);
    box(x-18,y-17,37,29,14,fur[role].paw,256);
    for(int f=-1;f<=1;f++)box(x+f*12-7,y-4,15,18,7,fur[role].paw,256);
    for(int f=-1;f<=1;f+=2)box(x+f*6,y+7,2,6,1,RGB(0x503d30),256);
    if(index>=0)rays(x,y+9,now-held[index].hit);
}
#include "angry_cat_motion.h"
static void restore_background(void)
{
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    static int dma_state;
    if(dma_state>=0){
        if(base_dirty){
            DcuFlushRegion((u32 *)base,BYTES);
            base_dirty=0;
        }
        // 上一次送屏前已清出缓存。转场预绘会临时写入同一工作帧。
        if(slide.active)DcuFlushinvRegion((u32 *)dst,BYTES);
        dma2d_combine_copy_frame((u8 *)dst,(u8 *)base,0,0,CW,CH,CW,CH,JLDMA2D_FORMAT_RGB565);
        DcuInvalidRegion((u32 *)dst,BYTES);
        if(!dma_state){
            dma_state=memcmp(dst,base,BYTES)?-1:1;
            printf("[AngryCat] DMA2D base verified=%d\n",dma_state>0);
        }
        if(dma_state>0)return;
    }
#endif
    memcpy(dst,base,BYTES);
}
static void render_scene(uint16_t *target,int dt)
{
    step_slide();
    cache_clock();
    dst=target;
    cool_down();
    stage=rage>=80?4:rage/20;
    energy*=400.f/(400+dt);
    if(slide.active)prepare_slide();
    restore_background();
    stats();
    animate_face();
    int last=-1,prev=-1;
    for(int i=0;i<KEY_COUNT;i++){
        const CatKey *k=keys+i;
        if(!k->w)continue;
        uint32_t age=now-held[i].hit;
        if(held[i].down||age<135||now-held[i].release<55)
            blit(dst,k->x,k->y,k->w,k->h,skins[theme].pressed+k->off);
        if(!held[i].down&&age>=125)continue;
        if(last<0||age<=now-held[last].hit){prev=last;last=i;}
        else if(prev<0||age<now-held[prev].hit)prev=i;
    }
    mouse.x=approach(mouse.x,364+mouseX*74/1000,dt,30);
    mouse.y=approach(mouse.y,346+mouseY*32/1000,dt,30);
    int useMouse=mask||(now-moved<650&&(last<0||now-moved<=now-held[last].hit));
    int aim[2]={-1,-1};
    if(last>=0){
        if(useMouse)aim[1]=last;
        else if(prev>=0&&abs(keys[last].x-keys[prev].x)>40){
            int right=keys[last].x>keys[prev].x;
            aim[right]=last;aim[!right]=prev;
        }else aim[keys[last].x+keys[last].w/2>BOARD_X+10*UNIT_W]=last;
    }
    if(slide.active){
        resting_arms(dt);
        composite_slide();
        draw_mouse();
    }else{
        draw_mouse();
        draw_arm(0,aim[0],useMouse,dt);
        draw_arm(1,aim[1],0,dt);
    }
    badges();
}

