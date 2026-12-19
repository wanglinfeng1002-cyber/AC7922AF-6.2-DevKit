/* SPDX-License-Identifier: Apache-2.0 */
#include "app_config.h"

#if defined(USE_LVGL_V9_UI_DEMO) && defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP

#include "angry_cat_app.h"

#include "asm/dcache.h"
#include "asm/dma2d_driver.h"
#include "perf_counter/perf_counter.h"

#include "devkit_backlight.h"
#include "system/includes.h"
#include "syscfg/syscfg_id.h"
#include "user_cfg_id.h"
#include "usb/device/cdc.h"
#include "usb/otg.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern void dma2d_combine_copy_frame(u8 *, u8 *, u16, u16, u16, u16, u16, u16, u16);
#include "angry_cat_scene.h"

extern int fb_lcd_cat_present(const uint8_t *,u16,u16,u32 *,u32 *);
extern int lv_port_cat_idle(lv_display_t *);
static lv_display_t *panel_display;
static const usb_dev cat_usb_id=1;
enum { USB_IDLE_MS=60, USB_ACTIVE_MS=5 };
static lv_image_dsc_t images[2];
static lv_obj_t *screen_image;
static uint8_t *snapshot;
static uint32_t snapshot_at;
static const uint8_t *submitted,*pending_submitted;
static uint32_t last_host,last_render,frames;
static bool s_host_online;
static char s_rx_line[96];
static size_t s_rx_len;
static bool s_rx_discard;

/* 只保存选择，不把键鼠数据写入 VM。合并连续操作，校验失败沿用默认值。 */
static uint16_t saved_choice,pending_choice;
static uint32_t changed_at,save_retry_ms=1000;
static void load_choice(void)
{
    uint8_t data[4];
    if(syscfg_read(CFG_ANGRY_CAT_DESK,data,sizeof(data))==sizeof(data))sound_restore(data);
    saved_choice=pending_choice=sound_choice(role);
    printf("[AngryCat] restored role=%u theme=%u pack=%u volume=%u mute=%u\n",
           role,theme,sfx_pack,sfx_volume,sfx_muted);
}
static void save_choice(void)
{
    unsigned target_role=selected_role();
    if(sound_ui.action==AUDIO_VOLUME)return;
    uint16_t choice=sound_choice(target_role);
    if(choice!=pending_choice){pending_choice=choice;changed_at=now;save_retry_ms=1000;}
    if(choice==saved_choice || now-changed_at<save_retry_ms)return;
    uint8_t data[]={0xcb,choice&255,choice>>8,0};
    data[3]=data[0]^data[1]^data[2];
    int result=syscfg_write(CFG_ANGRY_CAT_DESK,data,sizeof(data));
    if(result==sizeof(data)){
        saved_choice=choice;
        save_retry_ms=1000;
    }else if(save_retry_ms<30000){
        save_retry_ms*=2;
    }
    changed_at=now;
    printf("[AngryCat] save role=%u theme=%u bytes=%d\n",target_role,theme,result);
}

static void cdc_reply(const char *txt)
{
    cdc_write_data(cat_usb_id,(u8 *)txt,strlen(txt));
}
static int numbers(const char *s,int *v,int count)
{
    for(int i=0;i<count;i++){
        if(i&&*s++!=' ')return 0;
        if(*s<'0'||*s>'9')return 0;
        int value=0;
        while(*s>='0'&&*s<='9'){
            value=value*10+*s++-'0';
            if(value>9999)return 0;
        }
        v[i]=value;
    }
    return !*s;
}
static void handle_usb_command(const char *s)
{
    int v[7];
    if(strncmp(s,"CAT",3))return;
    now=last_host=lv_tick_get();
    s_host_online=true;
    if(!strcmp(s,"CAT?")){cdc_reply("CAT 4\n");return;}
    if(!strncmp(s,"CAT K ",6)){
        if(numbers(s+6,v,2)&&v[1]<=1)key_event(v[0],v[1]);
        return;
    }
    if(!strncmp(s,"CAT M ",6)){
        if(numbers(s+6,v,3)&&v[0]<=1000&&v[1]<=1000&&v[2]<=7)mouse_event(v[0],v[1],v[2]);
        return;
    }
    /* 只在 USB 主机明确请求时暂存一帧，按八行分块回读。 */
    if(!strncmp(s,"CAT FRAME ",10)&&numbers(s+10,v,1)&&v[0]<CH&&submitted){
        if(!v[0]){
            if(!snapshot)snapshot=malloc(BYTES);
            if(snapshot)memcpy(snapshot,submitted,BYTES);
        }
        if(!snapshot){cdc_reply("ERR frame\n");return;}
        int lines=CH-v[0]<8?CH-v[0]:8;
        snapshot_at=now;
        cdc_write_data(cat_usb_id,snapshot+v[0]*CW*2,lines*CW*2);
        return;
    }
    if(!strcmp(s,"CAT TONE?") || (!strncmp(s,"CAT TONE ",9) && numbers(s+9,v,3) &&
       v[0]<PACKS && v[1]>0 && v[1]<=100 && v[2]<=1)){
        if(s[8]==' '){
            sound_set(v[0],v[1],v[2]);
            sfx_key(SFX_KEY,30);
        }
        char reply[48];
        snprintf(reply,sizeof(reply),"CAT OK %u %u %u\n",sfx_pack,sfx_volume,sfx_muted);
        cdc_reply(reply);return;
    }
    if(!strcmp(s,"CAT SOUND?")||(!strncmp(s,"CAT SOUND ",10)&&numbers(s+10,v,1)&&v[0]<=100)){
        if(!sfx_ready){cdc_reply("ERR sound\n");return;}
        char reply[124];
        if(s[9]==' ')sound_set(sfx_pack,v[0],!v[0]);
        os_mutex_pend(&sfx_lock,0);
        snprintf(reply,sizeof(reply),"CAT OK %d %u %u %u %u %u %u %u %u\n",
                 sfx_level,sfx_count[0],sfx_count[1],sfx_count[2],sfx_count[3],sfx_count[4],sfx_count[5],
                 sfx_bytes,sfx_errors);
        os_mutex_post(&sfx_lock);
        cdc_reply(reply);return;
    }
    if(!strcmp(s,"CAT RAGE?")){
        char reply[48];
        cool_down();
        snprintf(reply,sizeof(reply),"CAT OK %u %u %d\n",rage,rage>=80?5:rage/20+1,bursting);
        cdc_reply(reply);return;
    }
    if(!strcmp(s,"CAT PING")){
        char reply[112];
        int num=0;
        for(int i=0;i<KEY_COUNT;i++)num+=held[i].down;
        snprintf(reply,sizeof(reply),"CAT OK %d %u %u %d %d %u %d %d %d %u %u\n",KEY_COUNT,keyCount,clickCount,num,mask,frames,year,mouseX,mouseY,theme,selected_role());
        cdc_reply(reply);return;
    }
    if(!strcmp(s,"CAT RESET")){release_all();reset_rage();keyCount=clickCount=0;}
    else if(!strcmp(s,"CAT CLEAR"))release_all();
    else if(!strncmp(s,"CAT ROLE ",9)&&numbers(s+9,v,1)&&v[0]<ROLE_COUNT)request_role(v[0]);
    else if(!strncmp(s,"CAT THEME ",10)&&numbers(s+10,v,1)&&v[0]<THEME_COUNT)select_theme(v[0]);
    else if(!strncmp(s,"CAT BRIGHT ",11)&&numbers(s+11,v,1)&&v[0]>=5&&v[0]<=100)
        devkit_backlight_set_percent(v[0]);
    else if(!strncmp(s,"CAT TIME ",9)&&numbers(s+9,v,7)&&v[0]>=2000&&v[1]>=1&&v[1]<=12&&
            v[2]>=1&&v[2]<=31&&v[3]<=6&&v[4]<24&&v[5]<60&&v[6]<60){
        year=v[0];month=v[1];day=v[2];weekday=v[3];
        seconds=v[4]*3600+v[5]*60+v[6];clockTick=now;
    }else{cdc_reply("ERR cmd\n");return;}
    cdc_reply("CAT OK\n");
}
static void poll_usb_cdc(lv_timer_t *timer)
{
    static uint32_t period = USB_IDLE_MS;
    bool online = (usb_otg_online(cat_usb_id) == SLAVE_MODE);
    if (!online) {
        if (s_host_online) {
            s_host_online = false;
            release_all();
        }
        s_rx_len = 0;
        s_rx_discard = false;
        if (period != USB_IDLE_MS) {
            period = USB_IDLE_MS;
            lv_timer_set_period(timer, period);
        }
        return;
    }

    if (period != USB_ACTIVE_MS) {
        period = USB_ACTIVE_MS;
        lv_timer_set_period(timer, period);
    }

    uint8_t buf[256];
    for (int iter = 0; iter < 8; ++iter) {
        u32 n = cdc_read_data(cat_usb_id, buf, sizeof(buf));
        if (!n) break;
        for (u32 i = 0; i < n; ++i) {
            uint8_t c = buf[i];
            if (c == '\n') {
                if (!s_rx_discard && s_rx_len > 0) {
                    s_rx_line[s_rx_len] = '\0';
                    handle_usb_command(s_rx_line);
                }
                s_rx_len = 0;
                s_rx_discard = false;
            } else if (c != '\r') {
                if (s_rx_discard) continue;
                if (c < 32 || c > 126 || s_rx_len >= sizeof(s_rx_line) - 1) {
                    s_rx_discard = true;
                } else {
                    s_rx_line[s_rx_len++] = (char)c;
                }
            }
        }
    }
}

static void on_frame(lv_event_t *event)
{
    lv_display_t *disp = lv_event_get_current_target(event);
    if (!lv_display_flush_is_last(disp)) return;
    if(!submitted)printf("[AngryCat] first frame submitted\n");
    if(pending_submitted)submitted=pending_submitted;
}

static void touch(lv_event_t *event)
{
    lv_point_t pt;
    lv_indev_t *dev=lv_indev_active();
    if(!dev)return;
    lv_indev_get_point(dev,&pt);
    now=lv_tick_get();
    lv_event_code_t code=lv_event_get_code(event);
    if(code==LV_EVENT_PRESSED && sound_down(pt.x,pt.y))return;
    if(code==LV_EVENT_PRESSING && sound_move(pt.x,pt.y))return;
    if((code==LV_EVENT_PRESS_LOST || code==LV_EVENT_RELEASED) &&
       sound_up(pt.x,pt.y,code==LV_EVENT_PRESS_LOST))return;
    if(code==LV_EVENT_PRESSED){gesture_down(pt.x,pt.y);return;}
    if(code==LV_EVENT_PRESSING){gesture_move(pt.x,pt.y);return;}
    if(code==LV_EVENT_PRESS_LOST){gesture_up(1);return;}
    if(code!=LV_EVENT_RELEASED)return;
    if(finger.tracking){
        gesture_move(pt.x,pt.y);
        gesture_up(0);
        return;
    }
    if(abs(pt.x-finger.x)>14 || abs(pt.y-finger.y)>14)return;
    if(pt.x>=60&&pt.x<361&&pt.y>=227&&pt.y<=273){
        select_theme(pt.x<=61?0:(pt.x-61)*THEME_COUNT/300);return;
    }
    for(int i=0;i<KEY_COUNT;i++){
        const CatKey *k=keys+i;
        if(k->w&&pt.x>=k->x&&pt.x<k->x+k->w&&pt.y>=k->y&&pt.y<k->y+k->h){
            if(key_event(k->scan,1))key_event(k->scan,0);
            return;
        }
    }
    if(abs(pt.x-mouse.x)<45&&abs(pt.y-mouse.y)<40){
        int old=mask;
        mouse_event(mouseX,mouseY,mask|(pt.x>=mouse.x?1:2));
        mouse_event(mouseX,mouseY,old);
    }else if(pt.x>500)energy=1.0f;
}

static void refresh(lv_timer_t *timer)
{
    static uint32_t report,previous,draw_us,flush_us,rot_us,swap_us,direct,worst,slow;
    uint32_t begin=get_system_us(),rotate=0,swap=0;
    now=lv_tick_get();
    save_choice();
    extern void devkit_cat_power_apply(void);
    devkit_cat_power_apply();
    if(snapshot&&now-snapshot_at>1500){free(snapshot);snapshot=NULL;}
    if(s_host_online&&now-last_host>5000){release_all();s_host_online=false;}
    lv_image_dsc_t *img=images+(frames&1);
    render_scene((uint16_t *)img->data,now-last_render>200?200:(int)(now-last_render));
    last_render=now;
    uint32_t drawn=get_system_us();
    DcuFlushinvRegion((u32 *)img->data,BYTES);
    uint32_t ready=get_system_us();
    if(submitted && lv_port_cat_idle(panel_display) &&
       fb_lcd_cat_present(img->data,CW,CH,&rotate,&swap)){
        direct++;
        submitted=img->data;
    }else{
        pending_submitted=img->data;
        lv_image_set_src(screen_image,img);
        lv_obj_invalidate(screen_image);
    }
    draw_us+=drawn-begin;
    flush_us+=ready-drawn;
    rot_us+=rotate;
    swap_us+=swap;
    if(drawn-begin>worst)worst=drawn-begin;
    if(drawn-begin>30000)slow++;
    frames++;
    if(now-report>=4000){
        printf("[AngryCat] frames=%u dt=%u layout=87 theme=%u role=%u keys=%u clicks=%u host=%d year=%d rage=%u\n",
               frames-previous,now-report,theme,role,keyCount,clickCount,s_host_online,year,rage);
        unsigned n=frames-previous;
        printf("[CatPerf] direct=%u/%u draw_us=%u cache_us=%u rotate_us=%u swap_us=%u max_draw=%u slow=%u\n",
               direct,n,draw_us/n,flush_us/n,rot_us/n,swap_us/n,worst,slow);
        previous=frames;report=now;
        draw_us=flush_us=rot_us=swap_us=direct=worst=slow=0;
    }
}
void angry_cat_bsp_ui_create(lv_display_t *disp)
{
    printf("[AngryCat] desk-v17 tail DMA %s %s RGB565 1280x452 board=%d,%d %dx%d\n",__DATE__,__TIME__,BOARD_X,BOARD_Y,BOARD_W,BOARD_H);
    panel_display=disp;
    lv_obj_t *scr=lv_display_get_screen_active(disp);
    lv_obj_remove_style_all(scr);
    lv_obj_set_size(scr,CW,CH);
    lv_obj_remove_flag(scr,LV_OBJ_FLAG_SCROLLABLE);
    uint8_t *ram=malloc(BYTES*3+31);
    if(!ram){printf("[AngryCat] DDR allocation failed\n");return;}
    base=(uint16_t *)(((uintptr_t)ram+31)&~(uintptr_t)31);
    for(int i=0;i<2;i++){
        lv_image_dsc_t *img=images+i;
        img->header.magic=LV_IMAGE_HEADER_MAGIC;
        img->header.cf=LV_COLOR_FORMAT_RGB565;
        img->header.w=CW;img->header.h=CH;img->header.stride=CW*2;
        img->data_size=BYTES;img->data=(uint8_t *)(base+CW*CH*(1+i));
    }
    now=lv_tick_get();
    DcuFlushinvRegion((u32 *)base,3*BYTES);
    init_scene();
    sfx_start();
    load_choice();
    screen_image=lv_image_create(scr);
    lv_obj_add_flag(screen_image,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen_image,touch,LV_EVENT_PRESSED,NULL);
    lv_obj_add_event_cb(screen_image,touch,LV_EVENT_PRESSING,NULL);
    lv_obj_add_event_cb(screen_image,touch,LV_EVENT_RELEASED,NULL);
    lv_obj_add_event_cb(screen_image,touch,LV_EVENT_PRESS_LOST,NULL);
    lv_display_add_event_cb(disp,on_frame,LV_EVENT_FLUSH_FINISH,NULL);
    refresh(NULL);
    lv_timer_create(poll_usb_cdc,USB_IDLE_MS,NULL);
    lv_timer_create(refresh,22,NULL);
}
#endif
