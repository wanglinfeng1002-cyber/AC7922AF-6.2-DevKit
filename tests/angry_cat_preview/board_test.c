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
static void check_highlight(const CatKey *k)
{
    int row=k->h-4;
    const uint8_t *pressed=cat_data+skins[theme].pressed+k->off+2*row*k->w;
    assert(!memcmp(pixels+(k->y+row)*CW+k->x+5,pressed+10,(k->w-10)*2));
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
    // 两秒长按只触发一次，松开时早已过了单点怒气的冷却时间。
    cool_down();assert(!rage);
    for(int i=0;i<20;i++){
        now+=300;key_event(scan,1);key_event(scan,0);
    }
    assert(rage==20);
    now+=180;key_event(scan,1);key_event(scan,0);assert(rage==22);
    for(int i=0;i<26;i++){now+=95;key_event(scan,1);key_event(scan,0);}
    assert(rage==100&&bursting);
    uint32_t start=burst_at;
    now+=100;key_event(scan,1);key_event(scan,0);assert(burst_at==start);
    // 停手 1.25 秒后每 65 ms 降一点，7.75 秒归零。
    now+=1314;cool_down();assert(rage==100&&!bursting);
    now++;cool_down();assert(rage==99);
    now+=6434;cool_down();assert(rage==1);
    now++;cool_down();assert(!rage);
    now=0xffffff00u;
    key_event(scan,1);key_event(scan,0);
    now+=1314;cool_down();assert(rage==1);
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
            if(k){
                // 最大上抬及左右抖动，胸口在整段桌沿均应覆盖背景。
                static const int centers[]={755,728,745,727,741};
                uint16_t paper[BOARD_Y][24];
                for(int y=0;y<BOARD_Y;y++){
                    memcpy(paper[y],base+y*CW+392,sizeof(paper[y]));
                    for(int x=392;x<416;x++)base[y*CW+x]=0xf81f;
                }
                stage=k%4+1;paint_head(0,0);stage=k;
                for(int dx=-12;dx<=12;dx+=24){
                    paint_head(dx,-15);
                    for(int y=BOARD_Y-10;y<BOARD_Y;y++)
                        for(int x=centers[ch]-70;x<=centers[ch]+70;x++)
                            assert(pixels[y*CW+x]!=0xf81f);
                }
                for(int y=0;y<BOARD_Y;y++)
                    memcpy(base+y*CW+392,paper[y],sizeof(paper[y]));
                stage=k%4+1;paint_head(0,0);stage=k;
                // 逐帧抖动时外围真实背景保持逐像素静止，不随人物晃动。
                dst=screen;memcpy(dst,base,BYTES);paint_head(-10,-12);
                dst=pixels;memcpy(dst,base,BYTES);paint_head(10,10);
                for(int y=0;y<BOARD_Y;y++){
                    ArmSpan fa=face_bounds[16+y+12],fb=face_bounds[16+y-10],ts=tail_span[y];
                    for(int x=0;x<CW;x++){
                        if(fa.hi>=fa.lo && x>=fa.lo-11 && x<=fa.hi-9)continue;
                        if(fb.hi>=fb.lo && x>=fb.lo+9 && x<=fb.hi+11)continue;
                        if(ch==SHIBA && ts.hi>=ts.lo && x>=ts.lo-16 && x<=ts.hi+16)continue;
                        assert(screen[y*CW+x]==pixels[y*CW+x]);
                    }
                }
            }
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
static void check_cat_tail(void)
{
    select_role(CAT);release_all();reset_rage();
    int prev=0,travel[2]={0,0};
    // 各档位消气与加怒，跨计时器回绕逐帧检查尾尖、画面边界和摆动连续性。
    uint32_t saved=now;
    now=0xfffff000u;
    for(int f=0;f<360;f++){
        now+=33;
        rage=f<90?0:f<150?(f-90)*100/60:f<240?100:(359-f)*100/120;
        stage=rage/20>4?4:rage/20;
        energy=rage*.01f;
        dst=pixels;restore_background();decorations();
        int top=BOARD_Y,right=0;
        for(int y=0;y<BOARD_Y;y++){
            int runs=0,inside=0;
            for(int x=1040;x<CW;x++){
                int changed=pixels[y*CW+x]!=base[y*CW+x];
                if(changed){
                    assert(pixels[y*CW+x]==FUR);
                    if(y<top)top=y;
                    if(x>right)right=x;
                    if(!inside)runs++;
                }
                inside=changed;
            }
            if(y>=top && y<=top+8)assert(runs==1);
        }
        assert(top>20 && top<125 && right>1170 && right<CW-4);
        if(f)assert(abs(right-prev)<=16);
        if(f>=20 && f<80)travel[0]+=abs(right-prev);
        if(f>=170 && f<230)travel[1]+=abs(right-prev);
        prev=right;
        for(int y=BOARD_Y;y<360;y++)
            assert(!memcmp(pixels+y*CW+920,base+y*CW+920,(CW-920)*2));
    }
    assert(travel[1]>2*travel[0]);
    now=saved;reset_rage();
    printf("PASS cat tail 360 frames, travel idle=%d angry=%d\n",travel[0],travel[1]);
}

static void check_nod_and_tail(void)
{
    // 从完整转场入口检查，单独测 paint_head() 无法检测合成后的整块平移。
    const int times[]={0,33,66,99,100,143,190,210,242,260};
    for(unsigned r=0;r<ROLE_COUNT;r++){
        release_all();reset_rage();select_role(r);face.valid=0;
        now+=1000;rage=20;last_key=now;render_scene(pixels,33);
        assert(face.shown==1);
        // 以已合成的静止帧为准，怒气底图已擦除平静表情的原轮廓。
        memcpy(screen,pixels,BYTES);
        for(int level=2;level>=1;level--){
            uint32_t start=now;
            rage=20*level;
            for(unsigned f=0;f<sizeof(times)/sizeof(times[0]);f++){
                now=start+times[f];
                render_scene(pixels,33);
                assert(face.changing==(times[f]<260));
                for(int y=30;y<103;y++)
                    assert(!memcmp(pixels+y*CW+430,screen+y*CW+430,55*sizeof(*pixels)));
                if(times[f]==99)assert(arm_dy>=10);
            }
            assert(face.shown==(unsigned)level);
        }
    }
    // 对照底图而非两张同相位的尾巴。空行误画的黑点也必须检出。
    select_role(SHIBA);
    for(stage=1;stage<=4;stage++)for(int f=0;f<16;f++){
        now+=49;
        dst=pixels;restore_background();paint_head(0,0);
        for(int y=0;y<BOARD_Y;y++)
            assert(!memcmp(pixels+y*CW,base+y*CW,24*sizeof(*pixels)));
    }
    face.valid=0;reset_rage();release_all();
    puts("PASS 5 roles x up/down nod, fixed background, 64 wag frames vs original left edge");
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
    printf("PASS three bouncing keys, fourth eviction, group flight, re-entry, repeat, timer wrap\n");
}
static void check_reach(void)
{
    for(int r=0;r<ROLE_COUNT;r++){
        release_all();reset_rage();select_role(r);select_theme(1);
        mouse_event(1000,550,1);
        key_event(333,1);
        for(int j=0;j<37;j++){now+=33;render_scene(pixels,33);}
        assert(paws[1].x==role_rest_x(r,1));
        const CatKey *k=by_scan(333);
        assert(paws[0].x==k->x+k->w/2&&paws[0].y+16==k->y+k->h/2);
        int low=by_scan(1)-keys,high=k-keys;
        assert(front_arm((int[]){low,high},0)==0);
        assert(front_arm((int[]){high,low},0)==1);
        assert(front_arm((int[]){-1,high},1)==1);
        char path[128];snprintf(path,sizeof(path),"output/AngryCat-LVGL/reach-%d.raw",r);
        snapshot(path);
    }
}
static void arm_frames(int count)
{
    while(count--){
        now+=33;render_scene(pixels,33);
        assert(paws[0].x<825 && paws[1].x>=825);
    }
}
static void check_split(void)
{
    // 从两侧外缘向中线连续按键。U 在 824，N 在 835，空格中心在 871。
    const int runs[2][4]={{333,14,37,22},{1,30,57,49}};
    for(unsigned r=0;r<ROLE_COUNT;r++)for(int skin=0;skin<THEME_COUNT;skin++){
        select_role(r);select_theme(skin);
        for(int h=0;h<2;h++){
            release_all();reset_rage();arm_frames(24);
            for(int n=0;n<4;n++){
                int scan=runs[h][n];
                assert(key_event(scan,1));
                const CatKey *k=by_scan(scan);
                for(int f=0;f<3;f++){
                    arm_frames(1);
                    assert(paws[!h].x==role_rest_x(r,!h));
                }
                assert(paws[h].x==k->x+k->w/2);
            }
        }
        // 同一毫秒内两侧各多次按下，交换顺序，松开后回到本侧仍按住的键。
        for(int rev=0;rev<2;rev++){
            release_all();reset_rage();arm_frames(24);
            int a=rev?0:3,b=3-a;
            for(int h=0;h<2;h++){
                assert(key_event(runs[h][a],1));
                assert(key_event(runs[h][b],1));
            }
            arm_frames(5);
            for(int h=0;h<2;h++){
                const CatKey *k=by_scan(runs[h][b]);
                assert(paws[h].x==k->x+k->w/2);
                assert(key_event(k->scan,0));
            }
            arm_frames(6);
            for(int h=0;h<2;h++){
                const CatKey *k=by_scan(runs[h][a]);
                assert(paws[h].x==k->x+k->w/2);
            }
        }
        release_all();reset_rage();mouse_event(1000,550,1);arm_frames(20);
        assert(key_event(333,1));arm_frames(6);
        assert(mask==1 && paws[0].x==517 && paws[1].x==role_rest_x(r,1));
        check_highlight(by_scan(333));
        assert(key_event(333,0));arm_frames(7);
        assert(mask==1 && paws[0].x==mouse.x+18 && paws[0].y==mouse.y+6);
        release_all();
    }
    puts("PASS fixed halves, same-side chords, ordered repeats, opposite holds and mouse return");
}
static void check_body_layer(void)
{
    // 不画浮动键帽，直接核对手臂合成前后胸口和围巾的原始像素。
    const int scans[]={33,14,333,22,35};
    for(unsigned r=CAT;r<ROLE_COUNT;r++){
        release_all();reset_rage();select_role(r);select_theme(1);
        mouse_event(1000,550,1);
        for(unsigned level=0;level<5;level++)for(unsigned n=0;n<sizeof(scans)/sizeof(scans[0]);n++){
            int j=by_scan(scans[n])-keys;
            now+=500;stage=level;shoulder_lean=0;
            dst=pixels;restore_background();actor(0);
            lean_to_key(j,200);arm_mask();
            memcpy(screen,pixels,BYTES);
            int h=keys[j].x+keys[j].w/2>=825;
            paws[h]=(Position){keys[j].x+keys[j].w/2,keys[j].y+keys[j].h/2-16};
            draw_arm(!h,-1,h,200,0);draw_arm(h,j,0,200,1);
            // U 和 H 靠近中线。肘部须在身体外连续穿过桌沿，不能只剩桌下的前臂。
            if(scans[n]==22 || scans[n]==35){
                ArmSpan hem=hidden_arm[BOARD_Y-1-COLLAR_TOP];
                if(arm_mood)hem=chest_edge[16+BOARD_Y-1-arm_dy];
                int edge=(h?hem.hi:hem.lo)+arm_dx;
                for(int y=BOARD_Y-14;y<=BOARD_Y+4;y++){
                    // 满怒时飘带会垂到桌沿，统计肘心附近实际可见的截面。
                    int width=0,exposed=0;
                    for(int d=1;d<=70;d++){
                        int x=edge+(h?d:-d);
                        int at=y*CW+x;
                        if(d<=40 && !(arm_mood && y<BOARD_Y && fg_has(16+y-arm_dy,x-face_origin)))
                            exposed++;
                        if(screen[at]!=pixels[at])width++;
                    }
                    if(width<12 && width<exposed)fprintf(stderr,"shoulder r=%u stage=%u key=%d y=%d edge=%d width=%d\n",
                                       r,level,scans[n],y,edge,width);
                    assert(width>=12 || width>=exposed);
                }
            }
            for(int y=215;y<BOARD_Y;y++){
                const ArmSpan h=hidden_arm[y-COLLAR_TOP];
                assert(h.lo>=0 && h.hi<CW && h.lo<700 && h.hi>760);
                assert(h.hi-h.lo>=160);
                // 桌沿的落爪点属于前景，手掌可触及身体最外侧的一小圈。
                for(int col=h.lo;col<=h.hi;col++){
                    if((y>=paws[1].y-25 && abs(col-paws[1].x)<=arm_style[r].palm) ||
                       (y>=paws[0].y-25 && abs(col-paws[0].x)<=arm_style[r].palm))continue;
                    if(arm_mood && !fg_has(16+y-arm_dy,col-face_origin))continue;
                    assert(screen[y*CW+col]==pixels[y*CW+col]);
                }
            }
        }
    }
    release_all();reset_rage();shoulder_lean=0;
    puts("PASS torso in front of both arms, 5 roles x 5 expressions x 5 reaches, continuous elbows");
}
static void check_posture(void)
{
    for(int r=CAT;r<ROLE_COUNT;r++){
        release_all();reset_rage();select_role(r);select_theme(1);
        const CatKey *arrow=by_scan(333),*f=by_scan(33);
        arm_frames(22);mouse_event(240,160,0);
        now+=40;
        key_event(333,1);
        arm_frames(6);
        assert(paws[0].x==arrow->x+arrow->w/2 && paws[1].x==role_rest_x(r,1));
        assert(!shoulder_lean);
        key_event(33,1);
        arm_frames(6);
        assert(paws[0].x==arrow->x+arrow->w/2 && paws[1].x==f->x+f->w/2);
        release_all();
        arm_frames(20);
        assert(!shoulder_lean);
        /* 连按同侧相邻键 A/S 时保持人物静止，仅由右手灵活切换，左手不跨屏重叠。 */
        const CatKey *ks=by_scan(31);
        key_event(30,1);arm_frames(3);
        key_event(31,1);arm_frames(6);
        assert(!shoulder_lean);
        assert(paws[1].x==ks->x+ks->w/2 && paws[0].x<BOARD_X+150);
        release_all();arm_frames(12);
        for(unsigned skin=0;skin<THEME_COUNT;skin++){
            select_theme(skin);
            mouse_event(1000,550,1);
            for(int j=0;j<KEY_COUNT;j++){
                const CatKey *k=keys+j;
                if(!k->w)continue;
                key_event(k->scan,1);arm_frames(5);
                int h=k->x+k->w/2>=825;
                if(h)assert(paws[0].x==mouse.x+18 && paws[0].y==mouse.y+6);
                assert(pixels[paws[h].y*CW+paws[h].x]==arm_style[r].pad);
                assert(paws[h].x==k->x+k->w/2 && paws[h].y+16==k->y+k->h/2);
                check_highlight(k);
                key_event(k->scan,0);
            }
        }
        release_all();reset_rage();select_theme(1);arm_frames(20);
        for(int b=1;b<=2;b++){
            mouse_event(b==1?1000:0,b==1?550:0,b);
            const int scans[]={33,57,14,1,333};
            for(int j=0;j<5;j++){
                int scan=scans[j];
                const CatKey *k=by_scan(scan);
                key_event(scan,1);arm_frames(12);
                int h=k->x+k->w/2>=825;
                if(h)assert(paws[0].x==mouse.x+(b==1?18:-18) && paws[0].y==mouse.y+6);
                assert(pixels[paws[h].y*CW+paws[h].x]==arm_style[r].pad);
                assert(paws[h].x==k->x+k->w/2 && paws[h].y+16==k->y+k->h/2);
                char name[96];
                snprintf(name,sizeof(name),"output/AngryCat-LVGL/pose-%d-%d-%d.raw",r,b,scan);
                snapshot(name);
                key_event(scan,0);
            }
        }
    }
    puts("PASS mouse hold, split keyboard, both buttons, local reach, paw pixels and recovery");
}
static void record_trio(void)
{
    FILE *out=fopen(".build/trio.raw","wb");assert(out);
    FILE *pcm=fopen(".build/trio.pcm","wb");assert(pcm);
    sfx_init();sfx_pending=0;
    unsigned played=0;
    select_role(PANDA);select_theme(1);release_all();reset_rage();
    keyCount=clickCount=0;clockTick=now;
    static const int sequence[]={30,31,32,33};
    static const int wide[]={14,28,57};
    const unsigned roles[]={SHIBA,RABBIT,CAPYBARA,CAT,PANDA};
    for(int frame=0;frame<600;frame++){
        int dt=frame%3==2?34:33;
        now+=dt;
        if(frame>=300){
            int phase=frame%60;
            if(!phase){reset_rage();request_role(roles[(frame-300)/60]);}
            if(phase==10){mouse_event(1000,550,1);key_event(333,1);}
            if(phase==52){key_event(333,0);mouse_event(1000,550,0);}
        }
        if(frame==88||frame==92)mouse_event(550,550,frame==88);
        if(frame>=12&&frame<=54&&(frame-12)%14==0)tap_key(sequence[(frame-12)/14]);
        if(frame>=99&&frame<=207&&frame%3==0)tap_key(sequence[(frame/3-33)%4]);
        if(frame>=249&&frame<=267&&(frame-249)%9==0)tap_key(wide[(frame-249)/9]);
        render_scene(pixels,dt);
        int16_t samples[544];
        played|=sfx_pending;
        sfx_take(sfx_pending);
        sfx_mix(samples,dt*16,SFX_LEVEL);
        assert(fwrite(samples,sizeof(*samples),dt*16,pcm)==dt*16);
        if(frame==52)assert(nRecent==3&&!nFlights);
        if(frame==58)assert(nRecent==3&&nFlights==1);
        if(frame==77)assert(!nRecent&&nFlights==3);
        if(frame==84)assert(!nRecent&&!nFlights);
        lv_obj_invalidate(widget);lv_refr_now(disp);
        assert(!memcmp(screen,pixels,BYTES));
        assert(fwrite(screen,1,BYTES,out)==BYTES);
    }
    assert(played==(1u<<SFX_COUNT)-1);
    fclose(pcm);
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
    for(int frame=0;frame<420;frame++){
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
        if(frame==361)assert(rage==1);
        if(frame==362)assert(!rage);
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
static void test_sound(void)
{
    uint8_t legacy[]={0xca,1,0x42,0xbd};
    assert(sound_restore(legacy) && role==RABBIT && theme==2 && sfx_pack==0 && sfx_level==34);
    for(int r=0;r<ROLE_COUNT;r++)for(int k=0;k<THEME_COUNT;k++){
        select_role(r);select_theme(k);
        for(int j=0;j<PACKS;j++)for(int m=0;m<=1;m++){
            sound_set(j,m?100:1,m);
            unsigned c=sound_choice(r);
            uint8_t v[]={0xcb,c&255,c>>8,0};
            v[3]=v[0]^v[1]^v[2];
            sound_set(0,34,0);
            assert(sound_restore(v) && sound_choice(role)==c);
            v[1]^=1;assert(!sound_restore(v));
        }
    }
    select_role(CAT);select_theme(0);sound_set(0,34,0);
    now=2000;
    assert(!sound_down(361,251));
    assert(sound_down(397,251));now+=80;assert(sound_up(397,251,0));
    assert(!sfx_level && sfx_volume==34);
    sfx_key(SFX_KEY,30);assert(!sfx_pending);
    sound_down(397,251);sound_up(397,251,0);
    assert(sfx_level==34);
    sound_down(397,251);sound_up(397,251,1);assert(!sfx_muted);
    sound_down(397,251);now+=449;sound_poll();assert(!sound_ui.visible);
    now++;sound_poll();assert(sound_ui.visible);sound_up(397,251,0);
    snapshot("output/AngryCat-LVGL/sound-panel.raw");
    FILE *out=fopen(".build/audition.pcm","wb");assert(out);
    int16_t samples[3200];
    const int notes[]={30,31,32,33,57,28,14};
    const int grid[]={0,5,6,2,7,1,3,4,PACKS};
    for(int cell=0;cell<9;cell++){
        int x=39+cell%3*136,y=81+cell/3*60;
        assert(sound_tile(x,y)==grid[cell] && sound_tile(x+128,y+51)==grid[cell]);
        assert(sound_tile(x+129,y)==-1 && sound_tile(x,y+52)==-1);
    }
    for(int j=0;j<PACKS;j++){
        int cell=0;
        while(cell<9 && grid[cell]!=j)cell++;
        assert(cell<9);
        int x=103+cell%3*136,y=107+cell/3*60;
        sound_down(x,y);sound_up(x,y,0);
        assert(sfx_pack==j && sfx_pending==1 && sfx_next[0]/NOTES==j);
        unsigned prev=sfx_next[0];
        for(int k=0;k<9;k++){
            if(k<7){
                sfx_key(SFX_KEY,notes[k]);
                if(k<4)assert(prev!=sfx_next[0]);
                else assert(sfx_next[0]==j*NOTES+k+1);
                prev=sfx_next[0];
            }
            sfx_take(sfx_pending);sfx_mix(samples,3200,sfx_level);
            int peak=0;
            for(int i=0;i<3200;i++)if(abs(samples[i])>peak)peak=abs(samples[i]);
            assert(k<7?peak>900:peak==0);
            assert(fwrite(samples,2,3200,out)==3200);
        }
    }
    fclose(out);
    sound_down(105,282);assert(sfx_level==0);
    sound_move(410,282);assert(sfx_level==100);
    snapshot("output/AngryCat-LVGL/sound-max.raw");
    sound_up(195,282,0);assert(sfx_level==34);
    sound_down(334,226);sound_up(334,226,0);assert(sfx_muted && !sfx_pending);
    sound_down(412,49);sound_up(412,49,0);assert(!sound_ui.visible);
    sound_down(397,251);now+=510;sound_up(397,251,0);assert(sound_ui.visible);
    sound_down(680,99);sound_up(680,99,0);assert(!sound_ui.visible);
    sound_set(0,34,0);sfx_take(0);
    puts("PASS sound panel, timer, capture, slider, 8 banks, mute, legacy VM + 240 roundtrips");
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
    if(argc==2&&!strcmp(argv[1],"--reach")){check_reach();check_posture();check_body_layer();check_split();return 0;}
    test_sound();
    test_trio();
    test_rage();
    check_cat_tail();
    check_nod_and_tail();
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
                int hand=k->x+k->w/2>=825;
                assert(paws[hand].x==k->x+k->w/2 && paws[hand].y+16==k->y+k->h/2);
                check_highlight(k);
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
