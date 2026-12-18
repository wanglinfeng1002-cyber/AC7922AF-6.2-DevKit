#include "lvgl.h"
#include <assert.h>
#include "../../firmware/codex_pet/components/codex_pet/src/angry_cat_scene.h"
static uint16_t background[CW*CH],pixels[CW*CH],screen[CW*CH];
static lv_image_dsc_t image;
static lv_display_t *disp;
static lv_obj_t *widget;
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p){lv_display_flush_ready(d);}
static void snapshot(const char *name)
{
    render_scene(pixels,33);
    lv_obj_invalidate(widget);
    lv_refr_now(disp);
    assert(memcmp(screen,pixels,BYTES)==0);
    FILE *f=fopen(name,"wb");assert(f);
    fwrite(screen,1,BYTES,f);fclose(f);
}
static const CatKey *by_scan(int scan)
{
    for(int i=0;i<KEY_COUNT;i++)if(keys[i].scan==scan)return &keys[i];
    assert(0);
    return NULL;
}
static void check_layout(unsigned skin)
{
    const int six=skin==2;
    const int pitch=six?22:26;
    const int counts[]={10,14,14,15,15,15};
    int rows[6]={0},off=0;
    for(int i=0;i<KEY_COUNT;i++){
        const CatKey *k=keys+i;
        assert(layouts[0][i].scan==layouts[1][i].scan);
        if(!k->w){assert(!k->h);continue;}
        assert(k->x>=BOARD_X+7&&k->x+k->w<=BOARD_X+BOARD_W-7);
        assert(k->y>=BOARD_Y+7&&k->y+k->h<=CH-13);
        int row=(k->y-BOARD_Y-7-!six)/pitch;
        assert(row>=0 && row<(six?6:5));
        rows[row]++;
        assert(k->off==off);
        off+=k->w*k->h*2;
    }
    for(int i=0;i<6;i++)assert(rows[i]==(i==5&&!six?0:counts[i]));
    assert(skins[skin].pressed+off==(skin+1<THEME_COUNT?skins[skin+1].selector:glyphs[0].off));
    assert(by_scan(1)->y==by_scan(2)->y+(six?pitch:0));
    assert(by_scan(1)->x==by_scan(29)->x+by_scan(29)->w-by_scan(1)->w);
    assert(by_scan(328)->x==by_scan(336)->x && by_scan(328)->y==by_scan(336)->y+pitch);
    assert(by_scan(328)->x+by_scan(328)->w+2==by_scan(54)->x);
    assert(by_scan(333)->x==by_scan(339)->x && by_scan(333)->y==by_scan(57)->y);
    // 6.25u 和 1.75u 的长键由两端分别取整。
    assert(abs(4*(by_scan(57)->w+2)-25*UNIT_W)<=3);
    assert(abs(4*(by_scan(54)->w+2)-7*UNIT_W)<=3);
    assert(BOARD_X==490 && BOARD_Y==300 && BOARD_W==670 && CW-BOARD_X-BOARD_W==120);
    for(int x=BOARD_X+14;x<BOARD_X+BOARD_W-14;x++){
        assert(base[(CH-1)*CW+x]==RGB(0x24232a));
        assert(base[BOARD_Y*CW+x]==RGB(0x182334));
    }
}
/* 以 20 Hz 重放固定输入，导出 LVGL 实际刷新帧。 */
static void test_rage(void)
{
    int scan=33;
    release_all();reset_rage();
    assert(key_event(scan,1));
    for(int i=0;i<100;i++){now+=20;assert(!key_event(scan,1));}
    assert(rage==1);key_event(scan,0);
    mouse_event(320,260,1);mouse_event(500,500,0);
    assert(rage==1);
    for(int i=1;i<20;i++){
        now+=300;key_event(scan,1);key_event(scan,0);
    }
    assert(rage==20);
    now+=180;key_event(scan,1);key_event(scan,0);assert(rage==22);
    for(int i=0;i<26;i++){now+=95;key_event(scan,1);key_event(scan,0);}
    assert(rage==100&&bursting);
    uint32_t start=burst_at;
    now+=100;key_event(scan,1);key_event(scan,0);assert(burst_at==start);
    // 停手 2.5 秒后每 130 ms 降一点，15.5 秒归零。
    now+=2629;cool_down();assert(rage==100&&!bursting);
    now++;cool_down();assert(rage==99);
    now+=12869;cool_down();assert(rage==1);
    now++;cool_down();assert(!rage);
    now=0xffffff00u;
    key_event(scan,1);key_event(scan,0);
    now+=2629;cool_down();assert(rage==1);
    now++;cool_down();assert(!rage);
    now=2944; // 固定表情截图的动画相位，与 desk-v7 同一帧对照。
    for(int ch=0;ch<5;ch++){
        select_role(ch);select_theme(ch==4?2:0);
        release_all();reset_rage();
        for(int k=0;k<5;k++){
            now+=900;release_all();
            rage=k==4?99:k*20;last_key=now-300;
            keyCount=88;clickCount=0;
            mouse_event(800,600,1);key_event(33,1);
            for(int i=0;i<3;i++){now+=33;render_scene(pixels,33);}
            assert(stage==k);
            now+=270;render_scene(pixels,33);
            assert(!face.changing && face.shown==k);
            char path[128];
            snprintf(path,sizeof(path),"output/AngryCat-LVGL/rage-%d-%d.raw",ch,k);
            snapshot(path);
            // 配色栏下方保持原始背景，满怒时也不显示进度条。
            for(int y=279;y<307;y++)
                assert(!memcmp(screen+y*CW+200,base+y*CW+200,128*sizeof(*screen)));
            key_event(33,0);mouse_event(800,600,0);
        }
    }
    now=5000;clockTick=now;reset_rage();release_all();select_role(CAT);
    printf("PASS rage levels + idle + timer wrap + 25 expressions\n");
}
static void test_motion(void)
{
    select_role(CAT);select_theme(0);reset_rage();release_all();
    now+=1000;render_scene(pixels,33);
    gesture_down(700,110);gesture_move(665,115);gesture_up(0);
    now+=200;render_scene(pixels,33);assert(role==CAT&&!slide.active);
    gesture_down(700,110);gesture_move(680,168);gesture_up(0);assert(!slide.active);
    for(int dir=-1;dir<=1;dir+=2)for(int i=0;i<ROLE_COUNT;i++){
        unsigned next=(role+ROLE_COUNT-dir)%ROLE_COUNT;
        gesture_down(700,150);
        for(int j=1;j<=6;j++){
            gesture_move(700+dir*j*70,147);
            now+=33;render_scene(pixels,33);
            assert(slide.active&&slide.drag&&slide.offset==j*70);
            if(j==6){
                char name[100];snprintf(name,sizeof(name),"output/AngryCat-LVGL/swipe-%d-%d.raw",role,next);
                snapshot(name);
            }
        }
        gesture_up(0);
        assert(selected_role()==next);
        for(int f=0;f<13;f++){now+=33;render_scene(pixels,33);}
        assert(!slide.active&&role==next&&theme==0);
    }
    gesture_down(740,150);gesture_move(500,140);gesture_move(980,150);
    assert(slide.dir==1);gesture_up(1);
    now+=220;render_scene(pixels,33);assert(role==CAT);
    gesture_down(740,150);gesture_up(0);
    assert(selected_role()==CAPYBARA);render_scene(pixels,33);
    now+=80;render_scene(pixels,33);request_role(CAT);
    now+=170;render_scene(pixels,33);assert(role==CAT&&!slide.active);
    now+=500;key_event(33,1);rage=40;
    render_scene(pixels,33);assert(face.changing);
    now+=80;snapshot("output/AngryCat-LVGL/nod.raw");
    now+=200;render_scene(pixels,33);assert(face.shown==2);
    request_role(SHIBA);render_scene(pixels,33);
    now+=400;render_scene(pixels,33);
    assert(role==SHIBA && rage==40 && key_event(33,0));
    release_all();reset_rage();select_role(CAT);
    printf("PASS slide both ways, wrap, cancel, reversal, tap, mood, held key\n");
}
static void record_demo(void)
{
    FILE *file=fopen(".build/rage-demo.raw","wb");assert(file);
    static const int scans[]={30,31,32,33,57,35,36,37,38,28,17,18,19,20,331,333};
    const int order[]={0,1,2,3,4};
    keyCount=0;clickCount=0;seconds=23*3600+22*60;clockTick=now;
    for(int i=0;i<5;i++){
        release_all();
        select_role(order[i]);
        select_theme(i%THEME_COUNT);
        reset_rage();
        if(role==PANDA)last_action=now-5400;
        int sc=0;
        for(int frame=0;frame<160;frame++){
            now+=50;
            if(frame>=16&&frame<130){
                int step=frame-16;
                if(step%2==0){
                    sc=scans[(step/2)%16];
                    key_event(sc,1);
                }else key_event(sc,0);
            }
            if(frame>=94&&frame<=138){
                float angle=(frame-94)*.2f;
                mouse_event(520+420*sinf(angle),490+430*cosf(angle),
                    frame>=99&&frame<119?1:frame>=125&&frame<132?2:0);
            }
            render_scene(pixels,50);lv_obj_invalidate(widget);lv_refr_now(disp);
            assert(memcmp(screen,pixels,BYTES)==0);
            assert(fwrite(screen,1,BYTES,file)==BYTES);
        }
    }
    fclose(file);
}
static void tap_key(int scan)
{
    assert(key_event(scan,1));assert(!key_event(scan,1));
    assert(key_event(scan,0));
}
static void test_trio(void)
{
    release_all();reset_rage();
    uint32_t saved=now;
    now=0xffffff00u;
    for(int i=0;i<3;i++){
        tap_key(30+i);
        now+=300;advance_popups();
        assert(nRecent==i+1&&!nFlights);
    }
    tap_key(33);
    assert(nRecent==3 && nFlights==1 && keys[flights[0].key].scan==30);
    for(int i=0;i<3;i++)assert(keys[recent[i]].scan==31+i);
    now+=649;advance_popups();assert(nRecent==3&&!nFlights);
    now++;advance_popups();assert(!nRecent&&nFlights==3);
    for(int i=0;i<3;i++){
        assert(keys[flights[i].key].scan==31+i && flights[i].start==now);
        if(i)assert(flights[i].dx>flights[i-1].dx);
    }
    now+=140;tap_key(30);assert(nRecent==1&&nFlights==3);
    now+=160;advance_popups();assert(!nFlights&&nRecent==1);
    now+=500;tap_key(30);assert(nFlights==1&&nRecent==1);
    now+=1000;tap_key(33);assert(!nFlights&&nRecent==1);
    for(int i=0;i<32;i++)tap_key(33);
    assert(nRecent==3&&nFlights==3);
    release_all();assert(!nRecent&&!nFlights);
    reset_rage();now=saved;
    printf("PASS three bouncing keys, fourth eviction, group flight, re-entry, repeat, timer wrap\\n");
}
static void record_trio(void)
{
    FILE *out=fopen(".build/trio.raw","wb");assert(out);
    select_role(PANDA);select_theme(1);release_all();reset_rage();
    keyCount=clickCount=0;clockTick=now;
    static const int sequence[]={30,31,32,33};
    static const int wide[]={14,28,57};
    for(int frame=0;frame<300;frame++){
        int dt=frame%3==2?34:33;
        now+=dt;
        if(frame>=12&&frame<=54&&(frame-12)%14==0)tap_key(sequence[(frame-12)/14]);
        if(frame>=99&&frame<=207&&frame%3==0)tap_key(sequence[(frame/3-33)%4]);
        if(frame>=249&&frame<=267&&(frame-249)%9==0)tap_key(wide[(frame-249)/9]);
        render_scene(pixels,dt);
        if(frame==52)assert(nRecent==3&&!nFlights);
        if(frame==58)assert(nRecent==3&&nFlights==1);
        if(frame==77)assert(!nRecent&&nFlights==3);
        if(frame==84)assert(!nRecent&&!nFlights);
        lv_obj_invalidate(widget);lv_refr_now(disp);
        assert(!memcmp(screen,pixels,BYTES));
        assert(fwrite(screen,1,BYTES,out)==BYTES);
    }
    fclose(out);
}
/* 以实际时间回放连击、爆发及完整的五级消气过程。 */
static void record_cooldown(void)
{
    static const int seq[]={30,31,32,33,57,35,36,37,38,28};
    FILE *out=fopen(".build/cooldown.raw","wb");assert(out);
    select_role(PANDA);select_theme(1);release_all();reset_rage();
    keyCount=clickCount=0;clockTick=now;
    int sc=0;
    for(int frame=0;frame<660;frame++){
        int dt=frame%3==2?34:33;
        now+=dt;
        int k=frame-30;
        if(k>=0&&k<102){
            if(k%3==0){sc=seq[(k/3)%10];key_event(sc,1);}
            if(k%3==2)key_event(sc,0);
        }
        render_scene(pixels,dt);
        lv_obj_invalidate(widget);lv_refr_now(disp);
        assert(!memcmp(screen,pixels,BYTES));
        if(frame==129)assert(rage==100&&bursting);
        if(frame==593)assert(rage==1);
        if(frame==594)assert(!rage);
        assert(fwrite(screen,1,BYTES,out)==BYTES);
    }
    assert(!face.changing&&!face.shown);
    fclose(out);
}
static void record_motion(void)
{
    static const int seq[]={30,31,32,33,57,35,36,37,38,28,17,18,19,20};
    FILE *out=fopen(".build/motion.raw","wb");assert(out);
    seconds=23*3600+22*60;clockTick=now;
    release_all();
    for(int frame=0;frame<540;frame++){
        int dt=frame%3==2?34:33;
        now+=dt;
        int dir=frame<150?-1:1;
        if(frame<180){
            int phase=frame%30;
            if(phase==6)gesture_down(800,152);
            if(phase>6&&phase<=16)gesture_move(800+dir*(phase-6)*42,150);
            if(phase==17)gesture_up(0);
        }
        int k=frame-188;
        if(k>=0&&k<117){
            if(k%3==0)key_event(seq[(k/3)%14],1);
            if(k%3==2)key_event(seq[(k/3)%14],0);
        }
        if(frame==330)request_role(CAT);
        if(frame==382)request_role(CAPYBARA);
        if(frame==448)request_role(PANDA);
        if(frame==495)request_role(SHIBA);
        render_scene(pixels,dt);
        lv_obj_invalidate(widget);lv_refr_now(disp);
        assert(memcmp(screen,pixels,BYTES)==0);
        assert(fwrite(screen,1,BYTES,out)==BYTES);
    }
    fclose(out);
}
int main(int argc,char **argv)
{
    lv_init();
    disp=lv_display_create(CW,CH);
    lv_display_set_color_format(disp,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp,screen,NULL,BYTES,LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp,flush);
    image.header.magic=LV_IMAGE_HEADER_MAGIC;
    image.header.cf=LV_COLOR_FORMAT_RGB565;
    image.header.w=CW;image.header.h=CH;image.header.stride=CW*2;
    image.data_size=BYTES;image.data=(uint8_t *)pixels;
    widget=lv_image_create(lv_screen_active());lv_image_set_src(widget,&image);
    base=background;year=2026;month=12;day=17;weekday=4;seconds=16*3600+53*60;
    init_scene();
    if(argc==2&&!strcmp(argv[1],"--demo")){record_demo();return 0;}
    if(argc==2&&!strcmp(argv[1],"--motion")){record_motion();return 0;}
    if(argc==2&&!strcmp(argv[1],"--cooldown")){record_cooldown();return 0;}
    if(argc==2&&!strcmp(argv[1],"--trio")){record_trio();return 0;}
    test_trio();
    test_rage();
    test_motion();
    for(int edge=0;edge<=1000;edge+=1000){
        mouse_event(edge,edge,1);
        for(int f=0;f<12;f++){now+=33;render_scene(pixels,33);}
        assert(mouse.x>=364 && mouse.x+49<BOARD_X);
        assert(mouse.y-35>=BOARD_Y && mouse.y+50<CH);
        mouse_event(edge,edge,0);
    }
    assert(!is_role_hit(145,244)&&!is_role_hit(780,300));
    for(unsigned i=0;i<ROLE_COUNT;i++){
        gesture_down(740,122);gesture_up(0);
        render_scene(pixels,33);now+=400;render_scene(pixels,33);
        assert(role==(i+1)%ROLE_COUNT);
    }
    for(unsigned character=0;character<ROLE_COUNT;character++)
    for(unsigned skin=0;skin<THEME_COUNT;skin++){
        reset_rage();select_role(character);
        assert(role==character);
        select_role(ROLE_COUNT);select_theme(THEME_COUNT);
        assert(role==character);
        for(int j=0;j<30;j++){
            now+=33;energy=1;render_scene(pixels,33);
        }
        energy=0;now+=1000;
        int n=KEY_COUNT;
        select_theme(skin);
        for(int j=0;j<135;j++)assert(!memcmp(base+(BOARD_Y+5+j)*CW+BOARD_X+6,
            cat_data+skins[skin].keyboard+2*((5+j)*BOARD_W+6),(BOARD_W-12)*2));
        check_layout(skin);
        release_all();
        keyCount=clickCount=0;
        for(int i=0;i<n;i++){
            now+=160;
            int sc=keys[i].scan;
            assert(key_event(sc,1));assert(!key_event(sc,1));
            render_scene(pixels,33);
            assert(recent[nRecent-1]==i);
            if(keys[i].w){
                // 按住至落爪。长键按几何中心检查，键面下半部须与按下切片一致。
                const CatKey *k=keys+i;
                for(int j=0;j<3;j++){now+=33;render_scene(pixels,33);}
                int hand=k->x+k->w/2>BOARD_X+10*UNIT_W;
                assert(paws[hand].x==k->x+k->w/2 && paws[hand].y+16==k->y+k->h/2);
                int row=k->h-4;
                const uint8_t *pressed=cat_data+skins[skin].pressed+k->off+2*row*k->w;
                assert(!memcmp(pixels+(k->y+row)*CW+k->x+5,pressed+10,(k->w-10)*2));
            }else{
                // 等前一个可见按键的回爪动作完成，再检查键盘区域。
                for(int j=0;j<11;j++){now+=33;render_scene(pixels,33);}
                // 跳过待机爪尖，核对键盘区域。
                for(int y=BOARD_Y+14;y<CH;y++)
                    for(int x=BOARD_X+7;x<BOARD_X+BOARD_W-7;x++)if(pixels[y*CW+x]!=base[y*CW+x]){
                        fprintf(stderr,"skin=%u sc=%d x=%d y=%d paws=%d %d %d %d\n",skin,sc,x,y,paws[0].x,paws[0].y,paws[1].x,paws[1].y);
                        assert(0);
                    }
            }
            assert(key_event(sc,0));assert(!key_event(sc,0));
        }
        assert(keyCount==n);
        int pad[]={69,309,55,74,71,72,73,78,75,76,77,79,80,81,284,82,83};
        for(int i=0;i<17;i++)assert(!key_event(pad[i],1));
        assert(keyCount==87);
        key_event(30,1);select_theme((skin+1)%THEME_COUNT);
        assert(keyCount==88 && key_event(30,0));select_theme(skin);
        now+=900;release_all();
        select_theme(0);
        assert(!by_scan(66)->w && key_event(66,1));
        int badge=recent[0];
        select_theme(2);
        assert(held[badge].down && keys[badge].scan==66 && keys[badge].w);
        render_scene(pixels,33);
        select_theme(1);
        assert(!keys[badge].w && held[badge].down && keyCount==89);
        assert(key_event(66,0));select_theme(skin);
        now+=900;
        release_all();
        seconds=23*3600+22*60;clockTick=now;
        keyCount=88;clickCount=0;
        mouse_event(900,540,1);key_event(33,1);
        for(int i=0;i<3;i++){now+=33;render_scene(pixels,33);}
        char path[128];snprintf(path,sizeof(path),"output/AngryCat-LVGL/skin%u.raw",skin);
        if(!character)snapshot(path);
        snprintf(path,sizeof(path),"output/AngryCat-LVGL/role%u-%u.raw",character,skin);
        snapshot(path);
        select_role((character+1)%ROLE_COUNT);
        assert(held[recent[nRecent-1]].down && mask==1 && theme==skin && keyCount==89 && clickCount==1);
        select_role(character);
        assert(key_event(33,0));mouse_event(900,540,0);
        now+=21000;release_all();
        for(int j=0;j<12;j++){now+=33;render_scene(pixels,33);}
        snprintf(path,sizeof(path),"output/AngryCat-LVGL/rest%u-%u.raw",character,skin);
        snapshot(path);
        printf("PASS role %u theme %u, 87 keys + 17 ignored + RGB565 LVGL\n",character,skin);
    }
    seconds=86399;day=31;clockTick=now;now+=1000;
    advance_clock();assert(year==2027&&day==1&&month==1&&seconds==0);
    return 0;
}
