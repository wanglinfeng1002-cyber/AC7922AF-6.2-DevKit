/* 设备与 RGB565 预览共用触摸状态机，面板打开时截住所有底层手势。 */
#pragma once
enum { AUDIO_NONE, AUDIO_BUTTON, AUDIO_OPENED, AUDIO_VOLUME, AUDIO_TILE,
       AUDIO_DISMISS, AUDIO_BLOCKED, AUDIO_HOLD_MS=450 };
static struct {
    int visible,action,x,y,tile;
    uint32_t start;
} sound_ui;

// 面板按听感分组。序号仍沿用 USB 和 VM 的顺序，末格只切换静音。
enum { TILE_X=39, TILE_Y=81, TILE_W=129, TILE_H=52, PITCH_X=136, PITCH_Y=60,
       DIGIT_LABEL=PACKS+2 };
static const uint8_t sound_order[]={0,5,6,2,7,1,3,4,PACKS};
_Static_assert(PACKS<=8 && sizeof(sound_order)==PACKS+1,"sound grid and 3-bit VM");
_Static_assert(sizeof(sound_labels)/sizeof(*sound_labels)==DIGIT_LABEL+11,"sound labels");

static int sound_tile(int x,int y)
{
    x-=TILE_X;y-=TILE_Y;
    if(x<0 || y<0 || x>=3*PITCH_X || y>=3*PITCH_Y ||
       x%PITCH_X>=TILE_W || y%PITCH_Y>=TILE_H)return -1;
    return sound_order[(y/PITCH_Y)*3+x/PITCH_X];
}
static void sound_slider(int x)
{
    unsigned value=x<=105?0:x>=370?100:((x-105)*100+132)/265;
    sound_set(sfx_pack,value,!value);
}
static int sound_down(int x,int y)
{
    sound_ui.start=now;
    sound_ui.x=x;sound_ui.y=y;
    sound_ui.action=AUDIO_NONE;
    if(!sound_ui.visible){
        if(x<366 || x>428 || abs(y-251)>27)return 0;
        sound_ui.action=AUDIO_BUTTON;
    }else if(x>=89 && x<=383 && y>=260 && y<=305){
        sound_ui.action=AUDIO_VOLUME;
        sound_slider(x);
    }else if((x>=385 && y<=72) || x<24 || x>=454 || y<16 || y>=314){
        sound_ui.action=AUDIO_DISMISS;
    }else{
        sound_ui.tile=sound_tile(x,y);
        sound_ui.action=sound_ui.tile<0?AUDIO_BLOCKED:AUDIO_TILE;
    }
    return 1;
}
static void sound_poll(void)
{
    if(sound_ui.action==AUDIO_BUTTON && now-sound_ui.start>=AUDIO_HOLD_MS){
        sound_ui.visible=1;
        sound_ui.action=AUDIO_OPENED;
    }
}
static int sound_move(int x,int y)
{
    if(!sound_ui.action)return 0;
    if(sound_ui.action==AUDIO_VOLUME)sound_slider(x);
    else if(abs(x-sound_ui.x)>15 || abs(y-sound_ui.y)>15)sound_ui.action=AUDIO_BLOCKED;
    sound_poll();
    return 1;
}
static int sound_up(int x,int y,int lost)
{
    if(!sound_ui.action)return 0;
    if(!lost){
        sound_move(x,y);
        switch(sound_ui.action){
        case AUDIO_DISMISS:sound_ui.visible=0;break;
        case AUDIO_BUTTON:sound_set(sfx_pack,sfx_volume,!sfx_muted);break;
        case AUDIO_TILE:
            if(sound_tile(x,y)!=sound_ui.tile)break;
            if(sound_ui.tile==PACKS){sound_set(sfx_pack,sfx_volume,1);break;}
            sound_set(sound_ui.tile,sfx_volume,0);
            sfx_key(SFX_KEY,30);
            break;
        case AUDIO_VOLUME:sfx_key(SFX_KEY,30);break;
        }
    }
    sound_ui.action=AUDIO_NONE;
    return 1;
}

// 保持原四字节 VM 槽位，旧版角色和配色在首次读取时补上奶油轴。
static uint16_t sound_choice(unsigned actor)
{
    return (actor<<13)|(theme<<11)|(sfx_pack<<8)|(sfx_muted<<7)|sfx_volume;
}
static int sound_restore(const uint8_t *v)
{
    if(v[0]==0xca && v[1]==1 && (v[2]^v[3])==255 && v[2]/16<ROLE_COUNT && v[2]%16<THEME_COUNT){
        select_role(v[2]/16);select_theme(v[2]%16);
        sound_set(0,SFX_LEVEL,0);
        return 1;
    }
    unsigned actor=v[2]>>5,skin=(v[2]>>3)&3,pack=v[2]&7,vol=v[1]&127;
    if(v[0]!=0xcb || (v[0]^v[1]^v[2])!=v[3] || actor>=ROLE_COUNT ||
       skin>=THEME_COUNT || pack>=PACKS || !vol || vol>100)return 0;
    select_role(actor);select_theme(skin);
    sound_set(pack,vol,v[1]>>7);
    return 1;
}

static void sound_label(int id,int x,int y)
{
    int w=sound_labels[id].w,h=sound_labels[id].h;
    const uint8_t *p=cat_sound+sound_labels[id].off;
    for(int j=0;j<h;j++){
        uint16_t *d=dst+(y-h/2+j)*CW+x-w/2;
        for(int i=0;i<w;i++,p++)if(*p)d[i]=blend(d[i],INK,*p);
    }
}
static void speaker_icon(int x,int y,int mute)
{
    box(x-18,y-7,13,14,3,INK,256);
    for(int i=0;i<10;i++)box(x-11+i,y-6-i,2,13+2*i,0,INK,256);
    curve(x+6,y-7,x+10,y-4,x+10,y+4,x+6,y+7,2,INK);
    curve(x+12,y-13,x+21,y-7,x+21,y+7,x+12,y+13,2,INK);
    if(mute){
        stroke(x-14,y+16,x+16,y-16,3,PAPER);
        stroke(x-14,y+16,x+16,y-16,2,RGB(0xed5020));
    }
}
static void sound_icon(int id,int x,int y)
{
    const uint16_t blue=RGB(0x1682d6),orange=RGB(0xee972e),red=RGB(0xe73624);
    if(id==0){
        panel(x-14,y-11,29,30,5,RGB(0xfffdf3),256);
        panel(x-11,y-18,23,11,4,blue,256);
        box(x-11,y-7,23,5,0,RGB(0x59befe),256);
        box(x-5,y+6,10,7,3,INK,256);
        for(int j=-1;j<=1;j++)box(x+5*j-2,y+abs(j)*2,4,4,2,INK,256);
    }else if(id==1){
        for(int j=0;j<3;j++){
            int a=x+(j?13:-6),b=y+(j==1?-11:j?12:3),r=j?7:15;
            panel(a-r,b-r,2*r,2*r,r,RGB(0x66ccff),256);
            box(a-r/2,b-r/2,5,4,2,PAPER,256);
        }
    }else if(id==2 || (id>=5 && id<PACKS)){
        uint16_t stem=id==2?blue:id==5?red:id==6?RGB(0xab6939):RGB(0x444349);
        panel(x-14,y,28,13,4,RGB(0xc7c3bf),256);
        panel(x-17,y-6,34,14,5,PAPER,256);
        panel(x-8,y-15,16,13,3,stem,256);
    }else if(id==3){
        panel(x-16,y-12,32,24,5,orange,256);
        box(x-13,y-8,26,6,1,RGB(0xffcc76),256);
        for(int j=0;j<3;j++)stroke(x-12,y+1+j*3,x+11,y+2+j*3,1,RGB(0xb25725));
    }else if(id==4){
        panel(x-18,y-11,36,23,11,RGB(0xffda94),256);
        stroke(x-8,y-4,x-8,y+4,1,INK);stroke(x-12,y,x-4,y,1,INK);
        box(x+3,y,5,5,2,red,256);box(x+9,y-5,5,5,2,red,256);
    }else speaker_icon(x,y,1);
}
static void sound_panel(void)
{
    sound_poll();
    if(!sound_ui.visible){
        box(368,227,58,58,29,INK,68);
        panel(368,222,58,58,29,sound_ui.action==AUDIO_BUTTON?SUN:PAPER,256);
        speaker_icon(397,251,sfx_muted);
        return;
    }
    const uint16_t butter=RGB(0xffda45);
    box(24,20,431,298,34,INK,78);
    panel(24,15,431,298,34,RGB(0xffecb8),256);
    sound_label(0,236,51);
    for(int x=164;x<=308;x+=144)
        for(int i=-12;i<=12;i++){
            int r=(12-abs(i))*(12-abs(i))/16;
            box(x-r,51+i,r*2+1,1,0,RGB(0xff9612),256);
        }
    panel(394,31,38,38,19,PAPER,256);
    stroke(407,44,419,56,2,INK);stroke(407,56,419,44,2,INK);
    for(int i=0;i<=PACKS;i++){
        int x=TILE_X+i%3*PITCH_X,y=TILE_Y+i/3*PITCH_Y;
        int id=sound_order[i],active=(int)(sfx_muted?PACKS:sfx_pack)==id;
        panel(x,y,TILE_W,TILE_H,15,active?butter:PAPER,256);
        int long_name=sound_labels[id+1].w>70;
        sound_icon(id,x+(long_name?23:31),y+TILE_H/2);
        sound_label(id+1,x+(long_name?84:87),y+TILE_H/2);
    }
    speaker_icon(68,282,sfx_muted);
    int level=sfx_muted?0:sfx_volume,thumb=105+level*265/100;
    panel(100,272,275,20,10,RGB(0xffe198),256);
    box(104,276,thumb-104,12,0,butter,256);
    panel(thumb-15,267,30,30,15,PAPER,256);
    if(level==100)sound_label(DIGIT_LABEL+1,383,282);
    if(level>=10)sound_label(DIGIT_LABEL+level/10%10,397,282);
    sound_label(DIGIT_LABEL+level%10,412,282);sound_label(DIGIT_LABEL+10,430,282);
}
