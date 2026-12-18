#include "aquarium.h"
#include "aquarium_3d.h"
#include "aquarium_dave.h"
#include "aquarium_sound.h"
#include "aquarium_link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define setenv(key, value, overwrite) _putenv_s((key), (value))
#define unsetenv(key) _putenv_s((key), "")
#endif

static uint16_t draw[AQUARIUM_W * AQUARIUM_H];
static uint16_t screen[AQUARIUM_W * AQUARIUM_H];
static lv_point_t pointer;
static lv_indev_state_t state;
static bool vm_enabled;
static uint32_t vm[2][41];
static uint16_t vm_size[2];

int aquarium_test_vm_read(uint16_t key,void *data,uint16_t size)
{
    int slot=key-32;
    if(!vm_enabled || (unsigned)slot>=2 || !vm_size[slot] || vm_size[slot]>size) return -1;
    memcpy(data,vm[slot],vm_size[slot]);
    return vm_size[slot];
}

int aquarium_test_vm_write(uint16_t key,const void *data,uint16_t size)
{
    int slot=key-32;
    if(!vm_enabled || (unsigned)slot>=2 || size>sizeof(vm[slot])) return -1;
    memcpy(vm[slot],data,size);
    return vm_size[slot]=size;
}

static void require(bool ok, const char *message)
{
    if (!ok) { fprintf(stderr,"FAIL: %s\n",message); exit(1); }
}

static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *data)
{
    require(area->x1==0 && area->y1==0 && area->x2==AQUARIUM_W-1 && area->y2==AQUARIUM_H-1,"full framebuffer");
    memcpy(screen,data,sizeof(screen));
    lv_display_flush_ready(display);
}

static void read_pointer(lv_indev_t *input,lv_indev_data_t *data)
{
    (void)input;
    data->point=pointer;
    data->state=state;
}

static void input(lv_indev_t *indev,int x,int y,lv_indev_state_t next)
{
    pointer=(lv_point_t){x,y}; state=next;
    lv_tick_inc(30);
    lv_indev_read(indev);
}

static void save(lv_display_t *display,const char *name)
{
    lv_refr_now(display);
    FILE *fp=fopen(name,"wb");
    require(fp!=NULL,"open snapshot");
    fprintf(fp,"P6\n%d %d\n255\n",AQUARIUM_W,AQUARIUM_H);
    unsigned char row[AQUARIUM_W * 3];
    for (int y=0;y<AQUARIUM_H;++y) {
        for (int x=0;x<AQUARIUM_W;++x) {
            uint16_t c=screen[y*AQUARIUM_W+x];
            row[x*3]=(unsigned char)((c>>11)*255/31);
            row[x*3+1]=(unsigned char)(((c>>5)&63)*255/63);
            row[x*3+2]=(unsigned char)((c&31)*255/31);
        }
        require(fwrite(row,1,sizeof(row),fp)==sizeof(row),"write snapshot");
    }
    require(fclose(fp)==0,"close snapshot");
}

static unsigned region_hash(int x0,int y0,int x1,int y1)
{
    unsigned hash = 2166136261u;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            hash = (hash ^ screen[y * AQUARIUM_W + x]) * 16777619u;
    return hash;
}

static unsigned region_luma(int x0,int y0,int x1,int y1)
{
    unsigned sum = 0;
    unsigned count = (unsigned)((x1 - x0) * (y1 - y0));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint16_t c = screen[y * AQUARIUM_W + x];
            unsigned r = (c >> 11) * 255u / 31u;
            unsigned g = ((c >> 5) & 63u) * 255u / 63u;
            unsigned b = (c & 31u) * 255u / 31u;
            sum += (r * 30u + g * 59u + b * 11u) / 100u;
        }
    }
    return count ? sum / count : 0u;
}

static int golden_pixels(int x0,int y0,int x1,int y1)
{
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint16_t c = screen[y*AQUARIUM_W+x];
            int red = c >> 11, green = (c >> 5) & 63, blue = c & 31;
            count += red>16 && green>16 && blue<red-2;
        }
    }
    return count;
}

static void check_painted_motion(lv_display_t *display,bool record)
{
    require(aquarium_create(lv_screen_active())!=NULL,"recreate aquarium for motion preview");
    lv_refr_now(display);
    if(record) aquarium_test_stock(8,6,515,232);
    const unsigned water = region_hash(680,6,980,35);
    const unsigned leaves = region_hash(13,12,89,39);
    /* Solo places the open sand between the banks. */
    const unsigned sand = region_hash(756,379,825,396);
    uint16_t open_water[28][35];
    for (int y = 0; y < 28; ++y)
        memcpy(open_water[y],screen + (233+y)*AQUARIUM_W + 1150,sizeof(open_water[y]));
    char name[40];
    const bool record_benthic = record && getenv("AQUARIUM_RECORD_BENTHIC");
    const bool record_plants = record && getenv("AQUARIUM_RECORD_PLANTS");
    const unsigned roots = region_hash(24,389,84,400);
    /* The foreground stem must stay fixed while the surface ripples. */
    const unsigned stem = region_hash(19,188,35,203);
    int frames = record_plants ? 270 : record_benthic ? 210 : (record ? 150 : 15);
    for (int i = 0; i < frames; ++i) {
        if (record) {
            if (!record_benthic && !record_plants && i==12)
                require(aquarium_tap_creature(530,232),"puffer tap for video");
            snprintf(name,sizeof(name),record_plants ? "aquarium-plants-%03d.ppm" : "aquarium-motion-%03d.ppm",i);
            save(display,name);
        }
        aquarium_step(33);
    }
    lv_refr_now(display);
    if (!record) {
        require(water != region_hash(680,6,980,35),"moving waterline");
        require(leaves == region_hash(13,12,89,39),"foreground leaves stay anchored");
        require(roots == region_hash(24,389,84,400),"anchored plant roots");
        require(stem == region_hash(19,188,35,203),"stable lotus stem");
        require(sand != region_hash(756,379,825,396),"moving sand light");
        int changed = 0;
        for (int y = 0; y < 28; ++y)
            for (int x = 0; x < 35; ++x)
                changed += open_water[y][x] != screen[(233+y)*AQUARIUM_W + 1150+x];
        /* Foreground bubbles can cross the sample, but the water stays still. */
        require(changed < 100,"untouched open water");
    }
    aquarium_destroy();
}

static void tap(lv_indev_t *indev,int x,int y)
{
    input(indev,x,y,LV_INDEV_STATE_PRESSED);
    input(indev,x,y,LV_INDEV_STATE_RELEASED);
}

static void swipe(lv_indev_t *indev,int x,int y,int end_x,int end_y)
{
    input(indev,x,y,LV_INDEV_STATE_PRESSED);
    input(indev,(x+end_x)/2,(y+end_y)/2,LV_INDEV_STATE_PRESSED);
    input(indev,end_x,end_y,LV_INDEV_STATE_RELEASED);
}

static void advance_drawer(unsigned ms)
{
    lv_tick_inc(ms);
    lv_anim_refr_now();
    lv_obj_update_layout(lv_screen_active());
}

static int count_kind(int kind)
{
    int total=0;
    for(int i=0;i<AQUARIUM_DUAL_FISH;++i) total+=aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL)==kind;
    return total;
}

static void check_drawer(lv_display_t *display)
{
    lv_obj_t *tank=aquarium_create(lv_screen_active());
    require(tank!=NULL,"create drawer preview");
    lv_obj_t *drawer=lv_obj_get_child(tank,1);
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    require(lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN),"drawer starts fully offscreen");
    tap(indev,8,400);
    advance_drawer(220);
    require(lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN),"there is no tap-to-open edge handle");
    swipe(indev,8,175,100,175);
    advance_drawer(80);
    require(lv_obj_get_x(drawer)==24 && lv_obj_get_width(drawer)>0 && lv_obj_get_width(drawer)<356,
            "Desk wipe reveals fixed cards from the left");
    advance_drawer(210);
    require(!lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN) && lv_obj_get_width(drawer)==356,"left edge opens top-left menu");
    save(display,"aquarium-menu-left.ppm");
    require(aquarium_brightness()==100,"default maximum brightness");
    tap(indev,182,402);
    require(aquarium_brightness()>=50 && aquarium_brightness()<=58,"tap slider at midpoint");
    save(display,"aquarium-menu-light.ppm");
    input(indev,182,402,LV_INDEV_STATE_PRESSED);
    input(indev,60,402,LV_INDEV_STATE_PRESSED);
    input(indev,60,402,LV_INDEV_STATE_RELEASED);
    advance_drawer(220);
    require(aquarium_brightness()==10 && !lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN),
            "left drag dims without closing drawer");
    save(display,"aquarium-menu-dim.ppm");
    tap(indev,278,402);
    require(aquarium_brightness()==100,"slider maximum");
    int pellets,ripples;
    aquarium_get_stats(NULL,&pellets,NULL,&ripples);
    require(!pellets && !ripples,"edge gesture does not feed or scare");
    tap(indev,146,302);
    require(aquarium_is_muted(),"drawer sound control");
    tap(indev,146,302);
    require(!aquarium_is_muted(),"drawer sound restored");
    tap(indev,146,253);
    require(aquarium_theme()==AQUARIUM_THEME_SUNSET,"drawer theme control");
    unsigned actions=0;
    for(unsigned i=0;i<lv_obj_get_child_count(drawer);++i)
        actions+=lv_obj_has_flag(lv_obj_get_child(drawer,i),LV_OBJ_FLAG_CLICKABLE);
    require(actions==9,"three summons, five settings and close without a feed button");
    for(int i=0;i<3;++i) {
        lv_obj_t *card=lv_obj_get_child(drawer,i);
        lv_obj_t *previous=i ? lv_obj_get_child(drawer,i-1) : NULL;
        if(previous) require(lv_obj_get_x(card)>lv_obj_get_x(previous)+lv_obj_get_width(previous),
                             "summon hit areas do not overlap");
        for(unsigned j=0;j<lv_obj_get_child_count(card);++j) {
            lv_obj_t *item=lv_obj_get_child(card,j);
            require(lv_obj_get_x(item)>=0 && lv_obj_get_x(item)+lv_obj_get_width(item)<=lv_obj_get_width(card),
                    "summon caption and icon fit within card");
        }
        require(lv_obj_get_y(card)==lv_obj_get_y(lv_obj_get_child(drawer,0)) &&
                lv_obj_get_width(card)>=100 && lv_obj_get_height(card)>=90,"summons share one row");
    }
    swipe(indev,146,97,4,97);
    advance_drawer(220);
    require(lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN),"left swipe closes drawer");
    swipe(indev,8,175,100,175);
    advance_drawer(260);
    tap(indev,720,410);
    advance_drawer(220);
    require(lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN),"outside tap closes drawer");
    aquarium_get_stats(NULL,&pellets,NULL,&ripples);
    require(!pellets && !ripples,"dismissing drawer does not feed fish");
    swipe(indev,8,175,100,175);
    advance_drawer(260);
    tap(indev,347,44);
    advance_drawer(55);
    int width=lv_obj_get_width(drawer);
    swipe(indev,8,175,100,175);
    advance_drawer(75);
    require(lv_obj_get_width(drawer)>width && lv_obj_get_width(drawer)<356,"reverse mid-wipe");
    advance_drawer(210);
    require(lv_obj_get_width(drawer)==356,"reopened without stale hide callback");
    tap(indev,347,44);
    advance_drawer(70);
    require(lv_obj_get_width(drawer)>0 && lv_obj_get_width(drawer)<356,"close wipes back");
    input(indev,720,410,LV_INDEV_STATE_PRESSED);
    advance_drawer(180);
    input(indev,720,410,LV_INDEV_STATE_RELEASED);
    aquarium_get_stats(NULL,&pellets,NULL,&ripples);
    require(!pellets && !ripples && lv_obj_has_flag(drawer,LV_OBJ_FLAG_HIDDEN),"no tap through closing wipe");
    tap(indev,720,410);
    aquarium_get_stats(NULL,&pellets,NULL,&ripples);
    require(pellets>=6 && ripples==1,"water tap feeds after dismissal");
    lv_indev_delete(indev);
    aquarium_destroy();
    puts("PASS: swipe-only left menu, feed, theme, sound and dismissal");
}

static void check_species_menu(lv_display_t *display)
{
    vm_enabled=true;
    memset(vm_size,0,sizeof(vm_size));
    lv_obj_t *tank=aquarium_create(lv_screen_active());
    require(tank!=NULL,"create species manager preview");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    swipe(indev,640,5,640,100);
    advance_drawer(220);
    lv_obj_t *menu=lv_obj_get_child(tank,-1);
    require(!lv_obj_has_flag(menu,LV_OBJ_FLAG_HIDDEN),"top edge opens the species menu");
    lv_obj_t *list=lv_obj_get_child(menu,2);
    require(lv_obj_get_child_count(list)==AQUARIUM_SPECIES_COUNT &&
            lv_obj_get_y(lv_obj_get_child(list,0))==lv_obj_get_y(lv_obj_get_child(list,1)) &&
            lv_obj_get_y(lv_obj_get_child(list,2))>lv_obj_get_y(lv_obj_get_child(list,1)),
            "all species are in two columns");
    for(int i=0;i<5;++i) aquarium_step(33);
    save(display,"aquarium-menu-species.ppm");
    for(int row=0;row<10;++row)
        require(!lv_obj_has_flag(lv_obj_get_child(lv_obj_get_child(list,row),0),LV_OBJ_FLAG_HIDDEN),
                "first ten thumbnails visible after five ticks");
    tap(indev,598,100);
    require(count_kind(0)==2 && count_kind(1)==1,"increment left species only");
    int neon,zebra;
    require(aquarium_school_stats(&neon,&zebra)==10 && neon==1 && zebra==1,"manual counts disable companion schools");
    tap(indev,1090,100);
    require(count_kind(0)==2 && count_kind(1)==0,"decrement right species to zero");
    tap(indev,1090,100);
    require(count_kind(1)==0,"zero is the lower limit");
    tap(indev,1200,100);
    require(count_kind(1)==1,"zero-count species can be added again");
    swipe(indev,225,320,225,120);
    require(lv_obj_get_scroll_y(list)>0,"ordinary swipe scrolls the species catalogue");
    lv_obj_scroll_to_y(list,1000,LV_ANIM_OFF);
    for(int i=0;i<6;++i) aquarium_step(33);
    require(!lv_obj_has_flag(lv_obj_get_child(lv_obj_get_child(list,-1),0),LV_OBJ_FLAG_HIDDEN),
            "last thumbnail loaded after scroll");
    lv_refr_now(display);
    lv_obj_t *last=lv_obj_get_child(list,-1);
    lv_obj_t *last_plus=lv_obj_get_child(last,-1);
    lv_area_t rect;
    lv_obj_get_coords(last_plus,&rect);
    require(rect.y1>=70 && rect.y2<370,"last species is reachable");
    tap(indev,(rect.x1+rect.x2)/2,(rect.y1+rect.y2)/2);
    require(count_kind(29)==2,"add the last species");
    tap(indev,1140,430);
    advance_drawer(220);
    require(lv_obj_has_flag(menu,LV_OBJ_FLAG_HIDDEN),"tap outside closes the species list");
    for(int i=0;i<28;++i) aquarium_step(66);
    require(aquarium_create(lv_screen_active())!=NULL && count_kind(0)==2 && count_kind(1)==1 &&
            count_kind(29)==2,"quantities survive loading the A/B record");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_link_test_set_catalogue(true);
    aquarium_step(33);
    for(int kind=0;kind<AQUARIUM_SPECIES_ID_LIMIT;kind++)
        require(count_kind(kind)==(kind!=AQUARIUM_RETIRED_EEL_ID),"catalogue overrides solo duplicates");
    aquarium_sync_event_t remove={1,AQUARIUM_EVT_QUANTITY,29,AQUARIUM_RIGHT_VIEW_X,0};
    uint8_t buf[AQUARIUM_LINK_PACKET_MAX];
    size_t len=aquarium_link_encode_event(&remove,buf,sizeof(buf));
    require(len && aquarium_link_test_inject_event_packet(buf,len),"edit catalogue on follower");
    for(int i=0;i<35;i++) aquarium_step(66);
    require(!count_kind(29),"explicit removal applies to this session");
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    require(count_kind(0)==2 && count_kind(29)==2,"restore custom solo after disconnect");
    require(aquarium_create(lv_screen_active()) && count_kind(0)==2 && count_kind(29)==2,
            "saving while linked does not replace custom solo profile");
    lv_indev_delete(indev);
    aquarium_destroy();
    vm_enabled=false;
    memset(vm_size,0,sizeof(vm_size));
    puts("PASS: two-column species menu, independent quantities, scrolling and saved roster");
}

static void record_drawer(lv_display_t *display)
{
    require(aquarium_create(lv_screen_active())!=NULL,"create drawer footage");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    for (int i=0;i<165;++i) {
        if (i==24) swipe(indev,8,175,97,175);
        if (i==71) tap(indev,90,121);
        if (i==138) swipe(indev,8,175,97,175);
        if (i==158) tap(indev,675,325);
        advance_drawer(33);
        aquarium_step(33);
        char name[36];
        snprintf(name,sizeof(name),"aquarium-drawer-%03d.ppm",i);
        save(display,name);
    }
    lv_indev_delete(indev);
    aquarium_destroy();
}

/* Drive the real mailbox in both directions with concurrent slider edits. */
static void check_slider_collision(void)
{
    uint8_t packets[2][64];
    size_t n[2];
    const int roles[]={AQUARIUM_ROLE_LEFT_ID,AQUARIUM_ROLE_RIGHT_ID};
    vm_enabled=false;
    for(int pass=0;pass<2;pass++) for(int side=0;side<2;side++) {
        aquarium_link_test_reset();
        require(aquarium_create(lv_screen_active())!=NULL,"slider collision tank");
        aquarium_set_role(roles[side]);
        aquarium_link_test_set_connected(true);
        aquarium_step(33);
        aquarium_set_brightness(side ? 90 : 30);
        if(!pass) {
            n[side]=aquarium_link_test_pop_tx_event_packet(packets[side],64);
            require(n[side]>0,"manual light packet");
        } else {
            require(aquarium_link_test_inject_event_packet(packets[1-side],n[1-side]),"crossed slider");
            aquarium_step(33);
            require(aquarium_brightness()==30,"equal-time sliders converge on left edit");
        }
        aquarium_destroy();
    }
    aquarium_link_test_reset();
    puts("PASS: concurrent manual brightness converges");
}

static void check_brightness(void)
{
    vm_enabled=true;
    memset(vm_size,0,sizeof(vm_size));
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"brightness profile");
    aquarium_set_brightness(43);
    aquarium_set_brightness(0);
    aquarium_set_brightness(101);
    for(int i=0;i<30;++i) aquarium_step(66);
    require(aquarium_create(lv_screen_active()) && aquarium_brightness()==43 && !aquarium_is_muted(),
            "remember brightness separately from mute");
    uint8_t packet[64],reply[64];
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    require(!aquarium_link_test_pop_tx_event_packet(packet,sizeof(packet)),"no brightness broadcast on connect");
    aquarium_set_brightness(99);
    aquarium_set_brightness(100);
    size_t n=aquarium_link_test_pop_tx_event_packet(packet,sizeof(packet));
    aquarium_sync_event_t e;
    require(n && aquarium_link_decode_event(packet,n,&e) && e.kind==AQUARIUM_EVT_BRIGHTNESS &&
            e.arg==100 && !aquarium_link_test_pop_tx_event_packet(reply,sizeof(reply)),"send latest left slider value");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_set_brightness(43);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    require(aquarium_brightness()==43,"link keeps local setting");
    require(aquarium_link_test_inject_event_packet(packet,n) && !aquarium_link_test_inject_event_packet(packet,n),
            "right accepts left slider once");
    aquarium_step(33);
    require(aquarium_brightness()==100 && !aquarium_link_test_pop_tx_event_packet(reply,sizeof(reply)),
            "apply left slider without echo");
    aquarium_set_brightness(74);
    size_t m=aquarium_link_test_pop_tx_event_packet(reply,sizeof(reply));
    require(m && aquarium_link_decode_event(reply,m,&e) && e.kind==AQUARIUM_EVT_BRIGHTNESS && e.arg==74,
            "right slider sends target to left");
    require(!aquarium_link_test_inject_event_packet(packet,n),"ignore duplicate after local edit");
    for(int i=0;i<30;++i) aquarium_step(66);
    require(aquarium_brightness()==74,"no periodic master override");
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_set_brightness(100);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    require(aquarium_brightness()==100 && !aquarium_link_test_pop_tx_event_packet(packet,sizeof(packet)),
            "reconnect preserves local brightness without replay");
    require(aquarium_link_test_inject_event_packet(reply,m),"left accepts right slider");
    aquarium_step(33);
    require(aquarium_brightness()==74 && !aquarium_link_test_pop_tx_event_packet(packet,sizeof(packet)),
            "apply right slider without echo");
    for(int i=0;i<30;++i) aquarium_step(66);
    require(aquarium_create(lv_screen_active()) && aquarium_brightness()==74,"remember paired manual adjustment");
    aquarium_destroy();
    aquarium_link_test_reset();
    vm_enabled=false;
    memset(vm_size,0,sizeof(vm_size));
    puts("PASS: manual brightness, two-way sync, reconnect and retention");
}

/* Select a live viewport for geometry tests. Choosing a radio role alone
 * must leave both panels on their combined single-tank scene. */
static void connect_wing(int side)
{
    aquarium_set_role(side);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    require(aquarium_is_linked(),"connect preview wing");
}

static void check_dual_light(void)
{
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create dual light test");
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    aquarium_set_scene(AQUARIUM_SCENE_WRECK);
    aquarium_set_theme(AQUARIUM_THEME_DAY);
    uint32_t solo=aquarium_edge_rgb();
    connect_wing(AQUARIUM_ROLE_LEFT_ID);
    uint32_t left=aquarium_edge_rgb();
    require(solo && left && left!=solo,"switch from combined wreck to left panorama");
    aquarium_set_theme(AQUARIUM_THEME_SUNSET);
    uint32_t sunset=aquarium_edge_rgb();
    aquarium_set_theme(AQUARIUM_THEME_NIGHT);
    aquarium_set_theme(AQUARIUM_THEME_SUNSET);
    require(sunset!=left && sunset==aquarium_edge_rgb(),"theme reuse matches fresh grade");
    aquarium_set_theme(AQUARIUM_THEME_DAY);
    require(aquarium_edge_rgb()==left,"day grade not cumulative");
    connect_wing(AQUARIUM_ROLE_RIGHT_ID);
    uint32_t right=aquarium_edge_rgb();
    printf("wreck inner edge solo=%06x left=%06x right=%06x\n",solo,left,right);
    for(int shift=0;shift<24;shift+=8) {
        int a=(left>>shift)&255,b=(right>>shift)&255;
        require(abs(a-b)<=10,"wreck join within ten RGB levels");
    }
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    require(aquarium_edge_rgb()==solo,"solo palette restored");
    aquarium_destroy();
    aquarium_link_test_reset();
    puts("PASS: dual lighting, wreck edge and reversible theme grading");
}

static void check_motion_timing(void)
{
    const int intervals[]={16,33,50,66};
    int min_x=1280,max_x=0;
    vm_enabled=false;
    for(unsigned t=0;t<sizeof(intervals)/sizeof(intervals[0]);t++) {
        aquarium_link_test_reset();
        require(aquarium_create(lv_screen_active())!=NULL,"scare timing tank");
        aquarium_test_place_fish(0,600,200,1);
        aquarium_scare_at(500,200);
        for(int ms=0;ms<660;ms+=intervals[t])
            aquarium_step(LV_MIN(660-ms,intervals[t]));
        int x=0;
        aquarium_test_fish(0,&x,NULL,NULL,NULL,NULL);
        if(x<min_x) min_x=x;
        if(x>max_x) max_x=x;
        aquarium_destroy();
    }
    require(min_x>690 && max_x-min_x<=3,"elapsed-time burst travel");
    require(aquarium_create(lv_screen_active())!=NULL,"feeding pause tank");
    for(int i=1;i<AQUARIUM_SOLO_FISH;i++) aquarium_test_place_fish(i,1150,280,1);
    aquarium_test_place_fish(0,350,200,1);
    aquarium_feed_at(370,200);
    int eaten=0;
    for(int i=0;i<12;i++) aquarium_step(50);
    aquarium_get_stats(NULL,NULL,&eaten,NULL);
    require(eaten==1,"one fish cannot swallow the entire portion at once");
    aquarium_destroy();
    puts("PASS: consistent scare travel at four frame rates and a pause between bites");
}

static void check_schools(void)
{
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create school preview");
    int neon,zebra;
    for(int scene=0;scene<AQUARIUM_SCENE_COUNT;++scene) {
        aquarium_set_scene(scene);
        require(aquarium_school_stats(&neon,&zebra)==15 && neon==5 && zebra==3,"school sizes in each solo scene");
    }
    aquarium_set_scene(AQUARIUM_SCENE_JADE);
    aquarium_test_place_fish(2,600,130,1);
    require(aquarium_tap_creature(542,109),"tap offset schoolmate");
    bool reacting=false;
    aquarium_test_fish(2,NULL,NULL,NULL,NULL,&reacting);
    require(reacting,"schoolmate forwards tap to its own leader");
    for(int t=0;t<750;++t) {
        aquarium_step(66);
        require(aquarium_school_stats(&neon,&zebra)==15 && neon==5 && zebra==3,"rotation keeps both schools");
    }
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_link_test_set_catalogue(true);
    aquarium_step(33);
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_test_place_fish(2,(AQUARIUM_W+AQUARIUM_RIGHT_VIEW_X)/2,130,1);
    aquarium_step(33);
    size_t n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    int x[10],y[10],phase[10],kind[10];
    bool left=false,right=false;
    for(int j=0;j<10;++j) {
        kind[j]=aquarium_test_schoolmate(j,&x[j],&y[j],&phase[j]);
        require(kind[j]==(j<6 ? 2 : 15),"all schoolmates present");
        if(kind[j]==2) {
            left|=x[j]<AQUARIUM_W;
            right|=x[j]>=AQUARIUM_RIGHT_VIEW_X;
        }
    }
    require(left && right,"school spans the bezel with its leader in the gap");
    aquarium_destroy();
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create school mirror");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    require(n && aquarium_link_test_inject_state_packet(packet,n),"mirror school snapshot");
    aquarium_step(33);
    for(int j=0;j<10;++j) {
        int sx,sy,sp;
        require(aquarium_test_schoolmate(j,&sx,&sy,&sp)==kind[j] &&
                sx==x[j] && sy==y[j] && sp==phase[j],"both wings agree on position and phase after late join");
    }
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    require(aquarium_school_stats(&neon,&zebra)==15 && neon==5 && zebra==3,"right restores local schools");
    aquarium_destroy();
    puts("PASS: seven scenes, school touch, sustained rotation, seam positions and late join");
}

static void check_dual_catalogue(void)
{
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX], full[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t s,mirror;
    const uint32_t all=((1u<<AQUARIUM_SPECIES_ID_LIMIT)-1u) & ~(1u<<AQUARIUM_RETIRED_EEL_ID);
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create catalogue master");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    const uint32_t solo=aquarium_species_mask();
    aquarium_link_test_set_connected(true);
    aquarium_link_test_set_catalogue(true);
    aquarium_step(33);
    size_t n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(n && aquarium_link_decode_state(packet,n,&s) && s.catalogue &&
            s.fish_count==AQUARIUM_SPECIES_COUNT && aquarium_species_mask()==all,"all species at link");
    int right=0;
    for(int i=0;i<s.fish_count;++i) {
        int x=s.fish[i].x16/16;
        require(x>=0 && (x<AQUARIUM_W || x>=AQUARIUM_RIGHT_VIEW_X) && x<AQUARIUM_WORLD_W,"spawn in visible pane");
        right+=x>=AQUARIUM_RIGHT_VIEW_X;
    }
    int neon,zebra;
    require(aquarium_school_stats(&neon,&zebra)==39 && neon==7 && zebra==5,"two full schools without extra packet slots");
    require(right==14,"15 left and 14 right initially");
    s.eaten_mask=1u<<28;
    s.shark_eaten=1;
    s.bone=(aquarium_sync_bone_t){100,220,30,1};
    s.food_count=AQUARIUM_SYNC_FOOD_MAX;
    s.ripple_count=AQUARIUM_SYNC_RIPPLE_MAX;
    size_t max=aquarium_link_encode_state(&s,full,sizeof(full));
    require(max && aquarium_link_decode_state(full,max,&mirror) &&
            mirror.eaten_mask==s.eaten_mask && mirror.bone.age==30,"full datagram and high capture bit");
    require(s.poses && mirror.poses && max==787,"full pose datagram fits original envelope");
    aquarium_sync_state_t chase=s;
    chase.hunt=true;
    chase.school_caught=(1u<<11)|1u;
    chase.shark_yaw=365;
    chase.shark_depth=80;
    size_t extended=aquarium_link_encode_state(&chase,full,sizeof(full));
    require(extended==max+5 && aquarium_link_decode_state(full,extended,&mirror) &&
            mirror.hunt && mirror.school_caught==chase.school_caught && mirror.shark_yaw==365 &&
            mirror.shark_depth==80 && !aquarium_link_decode_state(full,extended-1,&mirror),
            "extended hunt fits with full food, ripples, school members and bone");
    aquarium_sync_state_t chorus=chase;
    chorus.diver=(aquarium_sync_diver_t){.state=DAVE_STATE_PATROL,.frame=31,.x=654,.y=226};
    chorus.mermaid=(aquarium_sync_mermaid_t){.x=1900,.y=196,.dir=-1,.phase=12004,.song_ms=1411,.dancers=4};
    size_t chorus_size=aquarium_link_encode_state(&chorus,full,sizeof(full));
    require(chorus_size==extended+42 && aquarium_link_decode_state(full,chorus_size,&mirror) &&
            mirror.mermaid.dir==-1 && mirror.mermaid.x==1900 && mirror.mermaid.song_ms==1411 &&
            mirror.diver.state==DAVE_STATE_PATROL && !aquarium_link_decode_state(full,chorus_size-1,&mirror),
            "full mermaid, diver, shark, food, school and bone datagram");
    chorus.mermaid.song_ms=MERMAID_SONG_MS+1;
    require(!aquarium_link_encode_state(&chorus,full,sizeof(full)),"reject invalid song duration");
    chase.school_caught=1u<<12;
    require(!aquarium_link_encode_state(&chase,full,sizeof(full)),"reject invalid school member");
    chase.school_caught=0; chase.shark_yaw=1024;
    require(!aquarium_link_encode_state(&chase,full,sizeof(full)),"reject invalid shark angle");
    aquarium_sync_state_t compact=s;
    compact.fish[0].yaw=1023; compact.fish[0].pitch=-96; compact.fish[0].roll=108;
    compact.fish[0].depth=-88; compact.fish[0].turning=true;
    compact.fish[0].vx=-256; compact.fish[0].vy=256;
    compact.fish[0].reaction=3600; compact.fish[0].bond=65535;
    require(aquarium_link_encode_state(&compact,full,sizeof(full))==max &&
            aquarium_link_decode_state(full,max,&mirror) && mirror.fish[0].yaw==1023 &&
            mirror.fish[0].pitch==-96 && mirror.fish[0].roll==108 && mirror.fish[0].turning &&
            mirror.fish[0].depth==-88 && mirror.fish[0].vx==-256 && mirror.fish[0].vy==256 &&
            mirror.fish[0].reaction==3600 && mirror.fish[0].bond==65535,"signed pose fields");
    compact.poses=false;
    require(aquarium_link_encode_state(&compact,full,sizeof(full))==max &&
            aquarium_link_decode_state(full,max,&mirror) && !mirror.poses && mirror.catalogue &&
            mirror.fish[0].vx==-256 && mirror.fish[0].reaction==3600,"legacy catalogue");
    aquarium_sync_state_t tagged=s;
    for(unsigned tag=0;tag<=AQUARIUM_SCENE_COUNT;++tag) {
        tagged.scene_tag=tag;
        for(unsigned light=0;light<AQUARIUM_THEME_COUNT;++light) {
            tagged.theme=light;
            require(aquarium_link_encode_state(&tagged,full,sizeof(full))==max &&
                    aquarium_link_decode_state(full,max,&mirror) &&
                    mirror.scene_tag==tag && mirror.theme==light,"round trip scene and light in full catalogue packet");
        }
    }
    tagged.scene_tag=AQUARIUM_SCENE_COUNT+1;
    require(!aquarium_link_encode_state(&tagged,full,sizeof(full)),"reject unknown scene tag");
    require(!aquarium_link_encode_state(&s,full,max-1),"reject short buffer");
    s.eaten_mask=1u<<29;
    require(!aquarium_link_encode_state(&s,full,sizeof(full)),"reject missing fish bit");
    aquarium_set_scene(AQUARIUM_SCENE_WRECK);
    for(int i=0;i<600;++i) aquarium_step(33);
    require(aquarium_species_mask()==all,"scene and rotation retain every kind");
    aquarium_set_scene(AQUARIUM_SCENE_JADE);
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    require(aquarium_species_mask()==solo,"restore solo after catalogue");
    require(aquarium_school_stats(&neon,&zebra)==15 && neon==5 && zebra==3,"restore solo schools");
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    aquarium_link_test_set_catalogue(true);
    aquarium_step(33);
    require(aquarium_species_mask()==all,"late capability upgrades without reconnect");
    aquarium_destroy();
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create catalogue follower");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    require(aquarium_link_test_inject_state_packet(packet,n),"receive catalogue snapshot");
    aquarium_step(33);
    require(aquarium_species_mask()==all,"right shares all 29 kinds");
    require(aquarium_school_stats(&neon,&zebra)==39 && neon==7 && zebra==5,"right rebuilds both schools from packet");
    /* Drop two frames, then join an ongoing reaction. No local tap or prior yaw. */
    compact.poses=true;
    compact.seq+=3;
    compact.fish[0].x16=(AQUARIUM_RIGHT_VIEW_X+500)*16;
    compact.fish[0].yaw=248; compact.fish[0].pitch=65;
    compact.fish[0].roll=-84; compact.fish[0].depth=-37;
    require(aquarium_link_encode_state(&compact,full,sizeof(full))==max &&
            aquarium_link_test_inject_state_packet(full,max),"receive pose after packet gap");
    aquarium_step(50);
    int yaw,pitch,roll,z;
    aquarium_test_pose(0,&yaw,&pitch,&roll,&z);
    require(yaw==248 && pitch==65 && roll==-84 && z==-37,"follower renders received 3D pose");
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    require(aquarium_species_mask()==solo,"right restores standalone fish");
    aquarium_destroy();
    puts("PASS: all 29 linked species, full datagram, scene change and disconnect");
}

static void check_dual_roster(lv_display_t *display)
{
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX], gesture[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t world;
    aquarium_sync_event_t e={1,AQUARIUM_EVT_QUANTITY,AQUARIUM_MORE_FISH,AQUARIUM_RIGHT_VIEW_X,0};
    require(aquarium_create(lv_screen_active())!=NULL,"create left for quantity sync");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    size_t n=aquarium_link_encode_event(&e,gesture,sizeof(gesture));
    require(n && aquarium_link_test_inject_event_packet(gesture,n) &&
            !aquarium_link_test_inject_event_packet(gesture,n),"right-side quantity request is deduplicated");
    aquarium_step(33);
    size_t snapshot=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(aquarium_link_decode_state(packet,snapshot,&world) && world.roster &&
            world.fish_count==AQUARIUM_MAX_FISH && world.fish[15].kind==0 &&
            world.fish[15].individual>=AQUARIUM_INDIVIDUAL_COUNT && count_kind(0)==2,
            "new duplicate has a separate identity in a variable-count snapshot");
    ++e.seq;
    n=aquarium_link_encode_event(&e,gesture,sizeof(gesture));
    require(aquarium_link_test_inject_event_packet(gesture,n),"receive request at capacity");
    aquarium_step(33);
    require(count_kind(0)==2,"filling the tank disables further additions");
    aquarium_destroy();

    require(aquarium_create(lv_screen_active())!=NULL,"create right for quantity sync");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    require(aquarium_link_test_inject_state_packet(packet,snapshot),"right receives modified roster");
    aquarium_step(33);
    require(count_kind(0)==2,"right displays shared quantities");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    swipe(indev,640,5,640,100);
    advance_drawer(220);
    tap(indev,483,100);
    n=aquarium_link_test_pop_tx_event_packet(gesture,sizeof(gesture));
    require(aquarium_link_decode_event(gesture,n,&e) && e.kind==AQUARIUM_EVT_QUANTITY &&
            e.arg==0 && count_kind(0)==2,"right menu sends decrement without changing local profile");
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    require(count_kind(0)==1,"right restores its solo roster on disconnect");
    lv_indev_delete(indev);
    aquarium_destroy();
    puts("PASS: shared quantity command, duplicate identity, capacity and solo restore");
}

static void check_catalogue(lv_display_t *display)
{
    if(getenv("AQUARIUM_ALLOW_FISH_FALLBACK")) return;
    require(aquarium_create(lv_screen_active())!=NULL,"create catalogue preview");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    const bool record=getenv("AQUARIUM_RECORD_SPECIES")!=NULL;
    const uint32_t all=((1u<<AQUARIUM_SPECIES_ID_LIMIT)-1)&~(1u<<AQUARIUM_RETIRED_EEL_ID);
    uint32_t seen=0;
    int frame=0;
    /* Occluded centers are not tappable. Allow another rotation through the roster. */
    for(int step=0;step<12800 && seen!=all;++step) {
        aquarium_step(66);
        uint32_t active=0;
        for(int slot=0;slot<AQUARIUM_SOLO_FISH;++slot) {
            int x,y,id,bond;
            int kind=aquarium_test_fish(slot,&x,&y,&id,&bond,NULL);
            require((unsigned)kind<AQUARIUM_SPECIES_ID_LIMIT && kind!=AQUARIUM_RETIRED_EEL_ID &&
                    !(active&(1u<<id)),"unique fish in normal roster, excluding the retired fish");
            active|=1u<<id;
            if((seen&(1u<<kind)) || x<170 || x>AQUARIUM_W-170) continue;
            bool isolated=true;
            for(int other=0;other<AQUARIUM_SOLO_FISH;++other) {
                int ox,oy;
                aquarium_test_fish(other,&ox,&oy,NULL,NULL,NULL);
                if(other!=slot && abs(x-ox)<90 && abs(y-oy)<70) isolated=false;
            }
            if(!isolated || aquarium_test_center_hidden(slot)) continue;
            bool film=record && (kind==7 || kind==9 || kind==22 || kind==28);
            char name[60];
            if(film) {
                snprintf(name,sizeof(name),"aquarium-species-%04d.ppm",frame++);
                save(display,name);
            }
            tap(indev,x,y);
            int after;
            bool reacting,visible;
            const char *caption;
            aquarium_test_fish(slot,NULL,NULL,NULL,&after,&reacting);
            aquarium_get_v2_stats(NULL,NULL,NULL,&visible,&caption);
            require(reacting && after==bond+1 && !visible && !caption,"each species reacts and raises its own bond without a caption");
            if(film) {
                for(int i=0;i<83;++i) {
                    aquarium_step(33);
                    snprintf(name,sizeof(name),"aquarium-species-%04d.ppm",frame++);
                    save(display,name);
                }
                aquarium_test_fish(slot,NULL,NULL,NULL,NULL,&reacting);
                require(!reacting,"touched pose returns to swimming");
            }
            seen|=1u<<kind;
            break;
        }
    }
    if(seen!=all) fprintf(stderr,"Missing species mask: %08x\n",(unsigned)(all&~seen));
    require(seen==all,"all remaining species rotate in and react to real LVGL taps");
    lv_indev_delete(indev);
    aquarium_destroy();
    printf("PASS: all %d species rotate into the 9-fish roster and react to LVGL touch\n",AQUARIUM_SPECIES_COUNT);
}

static void check_profile(void)
{
    vm_enabled=true;
    uint32_t old[]={0x41513033u,32,6,14,AQUARIUM_THEME_SUNSET,0,AQUARIUM_ROLE_SOLO,0};
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<7;++i) for(unsigned j=0;j<4;++j)
        hash=(hash^((old[i]>>(j*8))&255u))*16777619u;
    old[7]=hash;
    aquarium_test_vm_write(32,old,sizeof(old));
    require(aquarium_create(lv_screen_active())!=NULL,"load legacy profile");
    int fed,bond,other;
    aquarium_get_stats(NULL,NULL,&fed,NULL);
    aquarium_test_fish(8,NULL,NULL,NULL,&bond,NULL);
    require(fed==6 && !bond && aquarium_theme()==AQUARIUM_THEME_SUNSET,"legacy profile keeps progress and initializes new bonds");
    require(aquarium_tap_creature(1041,209) && aquarium_tap_creature(1041,209),"repeat sunfish touch");
    aquarium_test_fish(8,NULL,NULL,NULL,&bond,NULL);
    aquarium_test_fish(0,NULL,NULL,NULL,&other,NULL);
    require(bond==2 && !other,"repeat taps increment only the tapped fish");
    for(int i=0;i<28;++i) aquarium_step(66);
    require(vm_size[0]==sizeof(old) && vm_size[1]==sizeof(vm[1]),"new bond array commits to the other A/B slot");
    require(aquarium_create(lv_screen_active())!=NULL,"simulate power cycle");
    aquarium_test_fish(8,NULL,NULL,NULL,&bond,NULL);
    require(bond==2,"restore per-fish bond from latest A/B record");
    /* The old last deleted scene (12), first retained (13), and last
     * retained (19) must not invalidate the rest of the V6 record. */
    const unsigned tags[]={12,13,19};
    for(unsigned i=0;i<sizeof(tags)/sizeof(tags[0]);i++) {
        unsigned tag=tags[i];
        vm[1][5]=73u<<8;
        vm[1][39]=(vm[1][39]&~0x2f00u)|((tag&15u)<<8)|((tag&16u)<<9);
        hash=2166136261u;
        for(unsigned w=0;w<40;w++) for(unsigned j=0;j<4;j++)
            hash=(hash^((vm[1][w]>>(j*8))&255u))*16777619u;
        vm[1][40]=hash;
        require(aquarium_create(lv_screen_active()) && aquarium_brightness()==73 &&
                aquarium_scene()==(tag==19 ? AQUARIUM_SCENE_STAR_SAND : AQUARIUM_SCENE_JADE),
                "retired and retained scene IDs preserve user brightness");
    }
    vm[1][23]^=1;
    require(aquarium_create(lv_screen_active())!=NULL,"restore from intact profile on corrupt record");
    aquarium_test_fish(8,NULL,NULL,NULL,&bond,NULL);
    aquarium_get_stats(NULL,NULL,&fed,NULL);
    require(!bond && fed==6,"corrupt latest record falls back to the legacy profile");
    aquarium_destroy();
    vm_enabled=false;
    puts("PASS: old A/B profile migration, independent bond reload and corruption recovery");
}

static void check_dual_tank(lv_display_t *display)
{
    uint8_t initial[6],retry[6];
    require(aquarium_link_test_hellos(false,false,initial)==6 && initial[2]>initial[0] && initial[0]>initial[5] &&
            initial[1]<initial[3] && initial[3]<initial[4] && initial[4]<initial[5],"advertise catalogue before legacy probes");
    require(aquarium_link_test_hellos(true,false,retry)==6 && !memcmp(initial,retry,sizeof(initial)),
            "a legacy snapshot does not end roster negotiation");
    require(aquarium_link_test_hellos(true,true,retry)==3 && !memcmp(initial,retry,3),
            "retry catalogue alongside universal keepalive");
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create dual aquarium");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    swipe(indev,8,175,97,175); advance_drawer(260);
    tap(indev,146,351); require(aquarium_role()==AQUARIUM_ROLE_LEFT_ID,"select left from drawer");
    tap(indev,146,351); require(aquarium_role()==AQUARIUM_ROLE_RIGHT_ID,"select right from drawer");
    tap(indev,146,351); require(aquarium_role()==AQUARIUM_ROLE_SOLO_ID,"return to solo from drawer");
    lv_indev_delete(indev);
    aquarium_destroy();

    uint8_t packet[AQUARIUM_LINK_PACKET_MAX],event_packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t s;
    int fish,pellets;
    require(aquarium_create(lv_screen_active())!=NULL,"create left tank");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    aquarium_get_stats(&fish,NULL,NULL,NULL);
    require(aquarium_is_linked() && fish==15,"left tank extends to 15 fish");
    size_t n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(n && aquarium_link_decode_state(packet,n,&s) && s.fish[14].x16>1340*16,"world includes right viewport");
    require(!aquarium_link_decode_state(packet,n-1,&s),"reject truncated snapshot");
    packet[n-1]^=1;
    require(!aquarium_link_decode_state(packet,n,&s),"reject damaged snapshot");
    packet[n-1]^=1;
    lv_refr_now(display);
    uint16_t left_color=screen[220*AQUARIUM_W+702];
    aquarium_sync_event_t e={1,AQUARIUM_EVT_FEED,0,1970,68};
    size_t input_len=aquarium_link_encode_event(&e,event_packet,sizeof(event_packet));
    require(input_len && aquarium_link_test_inject_event_packet(event_packet,input_len),"receive valid right feed");
    require(!aquarium_link_test_inject_event_packet(event_packet,input_len),"deduplicate feed");
    aquarium_step(33);
    aquarium_get_stats(NULL,&pellets,NULL,NULL); require(pellets==6,"left executes remote feed once");
    size_t updated=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(updated && aquarium_link_decode_state(packet,updated,&s) && s.food[0].x16>1340*16,"food spawns in right world");
    const int touched=AQUARIUM_SOLO_FISH;
    const aquarium_sync_fish_t target=s.fish[touched];
    e=(aquarium_sync_event_t){2,AQUARIUM_EVT_TAP,target.individual+1,target.x16/16+75,target.y16/16};
    input_len=aquarium_link_encode_event(&e,event_packet,sizeof(event_packet));
    require(input_len && aquarium_link_test_inject_event_packet(event_packet,input_len) &&
            !aquarium_link_test_inject_event_packet(event_packet,input_len),"deduplicate the tracked fish tap");
    aquarium_step(33);
    updated=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(updated && aquarium_link_decode_state(packet,updated,&s) && s.species &&
            s.fish[touched].reaction && s.fish[touched].bond==1 && !s.fish[touched+1].bond,
            "tap follows the same fish even after it leaves the sampled point");
    aquarium_sync_state_t legacy=s;
    legacy.species=legacy.roster=false;
    size_t legacy_size=aquarium_link_encode_state(&legacy,packet,sizeof(packet));
    require(legacy_size && aquarium_link_decode_state(packet,legacy_size,&legacy) && !legacy.species &&
            legacy.fish[touched].kind<7 && !legacy.fish[touched].bond,"older dual-tank firmware receives a compatible snapshot");
    aquarium_link_test_set_connected(false);
    aquarium_step(33); aquarium_get_stats(&fish,NULL,NULL,NULL);
    require(!aquarium_is_linked() && fish==9,"left falls back to solo");
    aquarium_destroy();

    require(aquarium_create(lv_screen_active())!=NULL,"create right tank");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_set_theme(AQUARIUM_THEME_SUNSET);
    aquarium_feed_at(238,191);
    int local_fed=0,local_affinity=0;
    for(int i=0;i<300 && !local_fed;++i) {
        aquarium_step(33);
        aquarium_get_stats(NULL,NULL,&local_fed,NULL);
    }
    aquarium_get_v2_stats(NULL,&local_affinity,NULL,NULL,NULL);
    require(local_fed>0 && local_affinity>0,"right tank has local progress before pairing");
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    lv_refr_now(display);
    if(aquarium_fish_art_ready()) {
        require(left_color!=screen[220*AQUARIUM_W+(AQUARIUM_W-1-702)],
                "right tank loads asymmetric panoramic right-wing rather than mirror clone");
    }
    s.fish[0].x16=(AQUARIUM_RIGHT_VIEW_X+4)*16;
    s.fish[0].y16=131*16;
    size_t edge_len=aquarium_link_encode_state(&s,packet,sizeof(packet));
    require(edge_len && aquarium_link_test_inject_state_packet(packet,edge_len),"right receives world snapshot");
    aquarium_step(33);
    lv_refr_now(display);
    unsigned edge_with_fish=region_hash(0,112,25,150);
    s.fish[0].x16=1050*16;
    edge_len=aquarium_link_encode_state(&s,packet,sizeof(packet));
    require(aquarium_link_test_inject_state_packet(packet,edge_len),"move edge fish out of viewport");
    aquarium_step(33); lv_refr_now(display);
    require(edge_with_fish!=region_hash(0,112,25,150),"right viewport draws clipped fish");
    require(aquarium_tap_creature(s.fish[touched].x16/16-AQUARIUM_RIGHT_VIEW_X,s.fish[touched].y16/16),
            "right tank can tap a new species");
    input_len=aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet));
    require(aquarium_link_decode_event(event_packet,input_len,&e) && e.kind==AQUARIUM_EVT_TAP &&
            e.arg==target.individual+1,"right event carries the stable individual identity");
    s.fish[touched].bond=2;
    ++s.fish[touched].touch_seq;
    edge_len=aquarium_link_encode_state(&s,packet,sizeof(packet));
    require(aquarium_link_test_inject_state_packet(packet,edge_len),"mirror receives the second tap");
    aquarium_step(0);
    bool fish_caption;
    const char *fish_text;
    aquarium_get_v2_stats(NULL,NULL,NULL,&fish_caption,&fish_text);
    int mirrored_bond;
    bool mirrored_reaction;
    aquarium_test_fish(touched,NULL,NULL,NULL,&mirrored_bond,&mirrored_reaction);
    require(mirrored_bond==2 && mirrored_reaction && !fish_caption && !fish_text,
            "right tank mirrors the updated bond and reaction without a caption");
    aquarium_feed_at(215,68);
    input_len=aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet));
    require(aquarium_link_decode_event(event_packet,input_len,&e) && e.kind==AQUARIUM_EVT_FEED && e.world_x==1555,
            "right feed converts screen X to world X");
    indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    input(indev,520,200,LV_INDEV_STATE_PRESSED);
    lv_tick_inc(210);
    input(indev,520,200,LV_INDEV_STATE_PRESSED);
    /* Let the queued lure-on leave before release, mimicking a worker that
     * sent the request but hasn't received a reply from the left tank. */
    input_len=aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet));
    require(aquarium_link_decode_event(event_packet,input_len,&e) && e.kind==AQUARIUM_EVT_LURE && e.arg==1,
            "right long press starts lure before a reply");
    input(indev,520,200,LV_INDEV_STATE_RELEASED);
    input_len=aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet));
    require(aquarium_link_decode_event(event_packet,input_len,&e) && e.kind==AQUARIUM_EVT_LURE && e.arg==0 &&
            !aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet)),"right long press releases lure without feeding");

    s.luring=1; s.lure_x=400; s.lure_y=200;
    s.fed=42; s.affinity=77; s.theme=AQUARIUM_THEME_NIGHT;
    s.clam_ms=450;
    edge_len=aquarium_link_encode_state(&s,packet,sizeof(packet));
    require(aquarium_link_test_inject_state_packet(packet,edge_len),"receive left lure and profile snapshot");
    aquarium_step(0); lv_refr_now(display);
    tap(indev,215,68);
    input_len=aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet));
    require(aquarium_link_decode_event(event_packet,input_len,&e) && e.kind==AQUARIUM_EVT_FEED && e.world_x==1555 &&
            !aquarium_link_test_pop_tx_event_packet(event_packet,sizeof(event_packet)),"left lure does not swallow right tap");
    lv_indev_delete(indev);

    require(aquarium_theme()==AQUARIUM_THEME_NIGHT,"linked right displays master theme");
    aquarium_toggle_mute();
    unsigned pf,pa,pt; bool muted; int stored_role;
    aquarium_test_persisted_state(&pf,&pa,&pt,&muted,&stored_role);
    require(pf==(unsigned)local_fed && pa==(unsigned)local_affinity && pt==AQUARIUM_THEME_SUNSET && muted && stored_role==AQUARIUM_ROLE_RIGHT_ID,
            "linked mute persists right progress rather than master's profile");

    require(aquarium_test_count_bubbles(814,16)==0,"right clam has not bubbled early");
    aquarium_step(40); lv_refr_now(display);
    require(aquarium_test_count_bubbles(814,16)==3 && aquarium_test_count_bubbles(465,16)==0,
            "linked right prediction emits at the mirrored clam");
    require(aquarium_link_test_inject_state_packet(packet,edge_len),"receive delayed clam phase correction");
    aquarium_step(0); aquarium_step(40);
    require(aquarium_test_count_bubbles(814,16)==3,"phase correction does not duplicate a clam pulse");

    int old_slot=AQUARIUM_LEGACY_DUAL_FISH-1;
    s.fish[old_slot].kind=s.fish[old_slot].individual=AQUARIUM_RETIRED_EEL_ID;
    edge_len=aquarium_link_encode_state(&s,packet,sizeof(packet));
    require(aquarium_link_test_inject_state_packet(packet,edge_len),"accept pre-removal firmware snapshot");
    aquarium_step(0);
    int old_id;
    int displayed=aquarium_test_fish(old_slot,NULL,NULL,&old_id,NULL,NULL);
    require(displayed!=AQUARIUM_RETIRED_EEL_ID && old_id==AQUARIUM_RETIRED_EEL_ID,
            "older linked tank cannot cause the retired fish to be drawn");

    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    int restored_fed,restored_affinity;
    aquarium_get_stats(&fish,NULL,&restored_fed,NULL);
    aquarium_get_v2_stats(NULL,&restored_affinity,NULL,NULL,NULL);
    require(!aquarium_is_linked() && fish==9,"right falls back to solo");
    require(restored_fed==local_fed && restored_affinity==local_affinity && aquarium_theme()==AQUARIUM_THEME_SUNSET &&
            aquarium_is_muted(),"disconnect restores right profile and preserves right mute");
    for(int i=0;i<120 && !aquarium_test_count_bubbles(465,16);++i) aquarium_step(66);
    lv_refr_now(display);
    require(aquarium_test_count_bubbles(465,16)==3 && aquarium_test_count_bubbles(814,16)==0,
            "disconnected right clam returns to the solo position");
    puts("PASS: right local gestures, saved profile and mirrored clam bubbles");
    aquarium_destroy();
    puts("PASS: dual roles, legacy snapshots, clipped fish, remote feed, tracked reactions and fallback");
}

static void check_biomimicry_and_crossing(void)
{
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t state;
    require(aquarium_create(lv_screen_active())!=NULL,"create linked motion preview");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    unsigned seq=0;
    for(int i=0;i<5;++i) {
        int kind=aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL);
        require(kind>=0,"initial slot available for roster fixture");
        aquarium_sync_event_t e={++seq,AQUARIUM_EVT_QUANTITY,kind,AQUARIUM_RIGHT_VIEW_X,0};
        size_t n=aquarium_link_encode_event(&e,packet,sizeof(packet));
        require(n && aquarium_link_test_inject_event_packet(packet,n),"make room for motion fixture");
    }
    aquarium_step(33);
    const int kinds[]={12,16,21,15,15};
    for(unsigned i=0;i<sizeof(kinds)/sizeof(kinds[0]);++i) {
        aquarium_sync_event_t e={++seq,AQUARIUM_EVT_QUANTITY,AQUARIUM_MORE_FISH|kinds[i],AQUARIUM_RIGHT_VIEW_X,0};
        size_t n=aquarium_link_encode_event(&e,packet,sizeof(packet));
        require(n && aquarium_link_test_inject_event_packet(packet,n),"queue test roster additions");
    }
    aquarium_step(33);
    require(count_kind(12)>=1 && count_kind(16)>=1 && count_kind(21)>=1 && count_kind(15)>=2,"test roster contains all motion species");
    int danios[2],num_danios=0;
    for(int i=0;i<AQUARIUM_MAX_FISH && num_danios<2;++i)
        if(aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL)==15) danios[num_danios++]=i;
    require(num_danios==2,"find two danios for schooling fixture");
    aquarium_test_place_fish(danios[0],320,130,1);
    aquarium_test_place_fish(danios[1],520,135,1);
    bool rest[3]={0}, school=false;
    for(int i=0;i<900;++i) {
        aquarium_step(33);
        size_t n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
        require(aquarium_link_decode_state(packet,n,&state),"decode live motion snapshot");
        int pair[2],p=0;
        for(int j=0;j<state.fish_count;++j) {
            const aquarium_sync_fish_t *f=&state.fish[j];
            for(int k=0;k<3;++k) if(f->kind==kinds[k] && abs(f->vx)<=2) rest[k]=true;
            if(f->kind==15 && p<2) pair[p++]=j;
        }
        if(p==2) {
            const aquarium_sync_fish_t *a=&state.fish[pair[0]],*b=&state.fish[pair[1]];
            int gap=abs(a->x16-b->x16)+abs(a->y16-b->y16);
            if(gap>=30*16 && gap<=150*16 && a->dir==b->dir && abs(a->vx-b->vx)<=16) school=true;
        }
    }
    require(rest[0],"seahorse can hover");
    require(rest[1],"mudskipper can rest");
    require(rest[2],"sole can rest on seabed");
    require(school,"nearby danios swim together");
    aquarium_destroy();

    for(int dir=-1;dir<=1;dir+=2) {
        require(aquarium_create(lv_screen_active())!=NULL,"create shark crossing preview");
        aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
        aquarium_link_test_set_connected(true);
        aquarium_step(33);
        if(dir>0) aquarium_trigger_shark();
        else {
            aquarium_sync_event_t e={1,AQUARIUM_EVT_SHARK,0,AQUARIUM_RIGHT_VIEW_X,185};
            size_t n=aquarium_link_encode_event(&e,packet,sizeof(packet));
            require(n && aquarium_link_test_inject_event_packet(packet,n),"right launches a crossing hunt");
        }
        bool entered=false,crossed=false,exited=false;
        for(int i=0;i<1600;++i) {
            aquarium_step(33);
            int eaten,alive;
            aquarium_get_shark_stats(NULL,&eaten,&alive);
            require(eaten<=6 && alive>=5,"linked hunt respects population limits");
            size_t n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
            require(aquarium_link_decode_state(packet,n,&state),"decode crossing snapshot");
            if(state.shark_flags&1) {
                if(!entered) require(dir>0 ? state.shark_x<0 : state.shark_x>AQUARIUM_WORLD_W,"shark starts outside the initiating screen");
                entered=true;
                crossed|=dir>0 ? state.shark_x>=AQUARIUM_RIGHT_VIEW_X+160 : state.shark_x<=AQUARIUM_W-160;
                exited|=dir>0 ? state.shark_x>AQUARIUM_WORLD_W : state.shark_x<0;
            } else if(entered) break;
        }
        require(entered && crossed && exited && !aquarium_shark_active(),"shark crosses and exits via the opposite edge");
        aquarium_destroy();
    }
    puts("PASS: species rest, schooling and bidirectional shark crossing");
}

static void check_shark_hunt(void)
{
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create school hunt");
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    aquarium_set_scene(AQUARIUM_SCENE_JADE);
    for(int i=0;i<50;++i) aquarium_step(24);
    int neon,zebra;
    int initial=aquarium_school_stats(&neon,&zebra);
    require(initial==15 && neon==5 && zebra==3,"school hunt starts with both schools");
    aquarium_trigger_shark();
    bool windup=false,dash=false,single=false;
    int prev=0;
    for(int i=0;i<1500;++i) {
        aquarium_step(24);
        int caught=0, live=aquarium_school_stats(&neon,&zebra);
        aquarium_get_shark_stats(NULL,&caught,NULL);
        if(aquarium_shark_active()) {
            windup|=!strcmp(aquarium_shark_state(),"windup");
            dash|=!strcmp(aquarium_shark_state(),"dash");
            require(initial-live==caught && caught-prev<=1,"one visible fish per catch");
            single|=neon==4 || zebra==2;
        } else if(live==initial) break;
        prev=caught;
    }
    require(windup && dash && single && !aquarium_shark_active() &&
            aquarium_school_stats(&neon,&zebra)==initial,"independent loss and rejoin after the chase");
    aquarium_trigger_shark();
    for(int i=0;i<600 && strcmp(aquarium_shark_state(),"windup");++i) aquarium_step(24);
    require(!strcmp(aquarium_shark_state(),"windup"),"shark telegraphs a charge");
    int x,y,caught;
    aquarium_test_shark_position(&x,&y);
    require(aquarium_tap_creature(x,y) && !strcmp(aquarium_shark_state(),"dodge"),
            "tap cancels the charge");
    aquarium_get_shark_stats(NULL,&prev,NULL);
    for(int i=0;i<40;++i) aquarium_step(24);
    aquarium_get_shark_stats(NULL,&caught,NULL);
    require(caught==prev,"no bite while dodging");
    for(int i=0;i<14;++i) aquarium_step(24);
    aquarium_feed_at(650,190);
    require(!strcmp(aquarium_shark_state(),"bait"),"food diverts shark");
    for(int i=0;i<75;++i) aquarium_step(24);
    aquarium_get_shark_stats(NULL,&caught,NULL);
    require(caught==prev,"no bites during diversion");
    aquarium_trigger_shark();
    require(!strcmp(aquarium_shark_state(),"leaving"),"manual dismissal still works");
    aquarium_destroy();
    puts("PASS: shark telegraph, individual school captures, regroup, diversion and feeding");
}

static void check_shark_top_edge(lv_display_t *display)
{
    require(aquarium_create(lv_screen_active())!=NULL,"create top-edge shark preview");
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    require(aquarium_test_shark_width()==332,"test the painted shark with the lower mouth anchor");
    aquarium_trigger_shark();
    int eaten=0,alive=0;
    bool bone=false;
    for(int step=0;step<500 && !bone;++step) {
        /* Pin prey before each hunt step; otherwise they can dive into reach. */
        for(int i=0;i<AQUARIUM_SOLO_FISH;++i)
            aquarium_test_place_fish(i,220+i*100,74,1);
        aquarium_step(33);
        lv_refr_now(display);
        aquarium_get_shark_stats(NULL,&eaten,&alive);
        require(alive>=3 && eaten<=4,"top-edge hunt respects solo population limits");
        int bx,by;
        bone=aquarium_test_shark_bone(&bx,&by)>0;
    }
    require(eaten>=1 && bone,"painted shark can bite pinned top-edge prey and drop a bone");
    aquarium_destroy();
    puts("PASS: shark bites prey pinned at the top edge");
}

static void check_tyndall_rays(lv_display_t *display)
{
    if (getenv("AQUARIUM_SAVE_TYNDALL")) {
        require(aquarium_create(lv_screen_active())!=NULL,"create aquarium for Tyndall snapshots");
        aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
        save(display,"aquarium-tyndall-day-t0.ppm");
        for (int i=0;i<90;++i) aquarium_step(33);
        save(display,"aquarium-tyndall-day-t3.ppm");
        aquarium_cycle_theme();
        aquarium_step(33);
        save(display,"aquarium-tyndall-sunset.ppm");
        aquarium_cycle_theme();
        aquarium_step(33);
        save(display,"aquarium-tyndall-night.ppm");
        aquarium_destroy();
    }

    require(aquarium_create(lv_screen_active())!=NULL,"create aquarium for Tyndall regression");
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    for (int i=0;i<AQUARIUM_SOLO_FISH;++i) aquarium_test_place_fish(i,100+i*110,360,1);
    aquarium_step(33);
    lv_refr_now(display);
    const unsigned h1_0 = region_hash(340,70,445,185);
    const unsigned h2_0 = region_hash(550,70,660,200);
    const unsigned l1_0 = region_luma(340,70,445,185);
    uint16_t gap0[28][35];
    for (int y=0;y<28;++y)
        memcpy(gap0[y],screen+(233+y)*AQUARIUM_W+800,sizeof(gap0[y]));

    for (int step=0;step<72;++step) {
        for (int i=0;i<AQUARIUM_SOLO_FISH;++i) aquarium_test_place_fish(i,100+i*110,360,1);
        aquarium_step(33);
    }
    lv_refr_now(display);
    const unsigned h1_1 = region_hash(340,70,445,185);
    const unsigned h2_1 = region_hash(550,70,660,200);
    const unsigned l1_1 = region_luma(340,70,445,185);
    require(h1_1 != h1_0 && h2_1 != h2_0,"Tyndall ray corridors animate over time");
    require(l1_1 > 40u && l1_1 < 220u,"Tyndall ray luminance stays balanced without blowout");
    int gap_changed = 0;
    for (int y=0;y<28;++y)
        for (int x=0;x<35;++x)
            gap_changed += gap0[y][x] != screen[(233+y)*AQUARIUM_W+800+x];
    require(gap_changed < 100,"dark open-water gap stays clean between rays");

    for (int step=0;step<110;++step) {
        for (int i=0;i<AQUARIUM_SOLO_FISH;++i) aquarium_test_place_fish(i,100+i*110,360,1);
        aquarium_step(33);
    }
    lv_refr_now(display);
    const unsigned l1_2 = region_luma(340,70,445,185);
    require(l1_2 > 40u && l1_2 < 220u,"Tyndall rays restore cleanly without frame accumulation");

    aquarium_cycle_theme();
    aquarium_cycle_theme();
    require(aquarium_theme()==AQUARIUM_THEME_NIGHT,"switch to night theme for Tyndall check");
    for (int i=0;i<AQUARIUM_SOLO_FISH;++i) aquarium_test_place_fish(i,100+i*110,360,1);
    aquarium_step(33);
    lv_refr_now(display);
    const unsigned l_night = region_luma(340,70,445,185);
    require(l_night < l1_0,"night Tyndall shafts stay softer than daylight");

    aquarium_cycle_theme();
    require(aquarium_theme()==AQUARIUM_THEME_DAY,"cycle back to daylight for mirrored Tyndall check");
    connect_wing(AQUARIUM_ROLE_RIGHT);
    for (int i=0;i<AQUARIUM_SOLO_FISH;++i) aquarium_test_place_fish(i,AQUARIUM_RIGHT_VIEW_X+100+i*110,360,1);
    aquarium_step(33);
    lv_refr_now(display);
    const unsigned mr0 = region_hash(AQUARIUM_W-660,70,AQUARIUM_W-550,200);
    for (int step=0;step<72;++step) {
        for (int i=0;i<AQUARIUM_SOLO_FISH;++i) aquarium_test_place_fish(i,AQUARIUM_RIGHT_VIEW_X+100+i*110,360,1);
        aquarium_step(33);
    }
    lv_refr_now(display);
    const unsigned mr1 = region_hash(AQUARIUM_W-660,70,AQUARIUM_W-550,200);
    require(mr1 != mr0,"mirrored right-tank Tyndall corridor animates");

    aquarium_destroy();
    puts("PASS: dynamic Tyndall rays animate across themes and mirrored tank");
}

static void check_species_motion_and_shark(lv_display_t *display)
{
    bool speeds[45]={0};
    int distinct=0, profiles=0, speed, low, high, slow;
    for(int kind=0;kind<AQUARIUM_SPECIES_ID_LIMIT;++kind) {
        if(kind==AQUARIUM_RETIRED_EEL_ID) continue;
        aquarium_test_swim_profile(kind,&speed,&low,&high);
        require(speed>=9 && speed<=44 && low<high,"valid species swim profile");
        distinct+=!speeds[speed]; speeds[speed]=true; ++profiles;
    }
    aquarium_test_swim_profile(12,&slow,&low,&high);
    aquarium_test_swim_profile(28,&speed,&low,&high);
    require(profiles==29 && distinct>=10 && speed>2*slow && high<240,"flying fish cruises fast near the surface");
    aquarium_test_swim_profile(21,&speed,&low,&high);
    require(low>280,"sole prefers the seabed");

    lv_obj_t *shark_tank=aquarium_create(lv_screen_active());
    require(shark_tank!=NULL,"create solo shark preview");
    require(aquarium_test_shark_width()==332,"the large shark atlas loads at native width");
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    aquarium_test_place_fish(1,920,180,-1);
    aquarium_test_stock(8,6,515,232);
    int bonded_id=-1, bond=0;
    require(aquarium_tap_creature(515,232),"bond with puffer before hunt");
    for(int i=0;i<9;++i) {
        int id,b;
        aquarium_test_fish(i,NULL,NULL,&id,&b,NULL);
        if(b>0) { bonded_id=id; bond=b; break; }
    }
    require(bond>0,"record a nonzero bond before hunt");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    swipe(indev,8,175,100,175);
    advance_drawer(260);
    tap(indev,202,121);
    require(aquarium_shark_active(),"shark starts from the left drawer");
    advance_drawer(220);
    require(lv_obj_has_flag(lv_obj_get_child(shark_tank,1),LV_OBJ_FLAG_HIDDEN),"shark closes drawer");
    int eaten=0,alive=0,origin_y=0,recorded_frames=0;
    bool open=false,dropped=false,fall_saved=false,faded=false,expired=false;
    const bool film=getenv("AQUARIUM_RECORD_SHARK")!=NULL;
    for(int i=0;i<1950;++i) {
        aquarium_step(16);
        int jaw=aquarium_test_shark_jaw(), x, y;
        unsigned opacity=aquarium_test_shark_bone(&x,&y);
        int previous_eaten=eaten;
        aquarium_get_shark_stats(NULL,&eaten,&alive);
        require(alive>=3 && eaten<=4,"solo hunt respects fish limits");
        if(!open && jaw>=24 && !eaten) {
            save(display,"aquarium-shark.ppm");
            open=true;
        }
        if(eaten>previous_eaten) require(!opacity,"bone waits for the shark to close its mouth");
        if(!dropped && opacity==32) {
            require(jaw<8,"bone appears after the mouth has closed");
            origin_y=y;
            dropped=true;
        }
        if(dropped && !fall_saved && opacity==32 && y>=origin_y+32) {
            save(display,"aquarium-shark-bone.ppm");
            fall_saved=true;
        }
        if(dropped && !faded && opacity>0 && opacity<=12) {
            require(y>origin_y+35,"bone sinks toward the sand as it fades");
            save(display,"aquarium-shark-bone-fade.ppm");
            faded=true;
        }
        if(film && !expired && (jaw || recorded_frames) && i%2==0) {
            char name[48];
            snprintf(name,sizeof(name),"aquarium-shark-scene-%03d.ppm",recorded_frames++);
            save(display,name);
        }
        if(faded && !expired && !opacity) {
            save(display,"aquarium-shark-bone-gone.ppm");
            expired=true;
        }
        if(expired && !aquarium_shark_active() && alive==9) break;
    }
    require(open && eaten>=1,"shark opens its jaw and catches prey");
    require(dropped && fall_saved && faded && expired,"bone appears once, sinks and disappears");
    require(!aquarium_shark_active() && alive==9,"shark leaves and eaten fish return");
    bool bond_retained=false;
    for(int i=0;i<9;++i) {
        int id,b;
        aquarium_test_fish(i,NULL,NULL,&id,&b,NULL);
        if(id==bonded_id) bond_retained=b==bond;
    }
    require(bond_retained,"hunt preserves fish bonds");
    lv_indev_delete(indev);
    aquarium_destroy();

    uint8_t event[AQUARIUM_LINK_PACKET_MAX],packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t world;
    aquarium_sync_event_t request;
    require(aquarium_create(lv_screen_active())!=NULL,"create right shark sender");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    aquarium_trigger_shark();
    size_t n=aquarium_link_test_pop_tx_event_packet(event,sizeof(event));
    require(aquarium_link_decode_event(event,n,&request) && request.kind==AQUARIUM_EVT_SHARK &&
            !aquarium_shark_active(),"right requests shark without running its own hunt");
    aquarium_destroy();

    require(aquarium_create(lv_screen_active())!=NULL,"create left shark authority");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    require(aquarium_link_test_inject_event_packet(event,n),"left receives right shark request");
    aquarium_step(33);
    n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(aquarium_shark_active() && aquarium_link_decode_state(packet,n,&world) &&
            world.roster && world.shark_flags&1,"left launches and publishes a roster shark snapshot");
    aquarium_destroy();

    world.shark_flags=1|(5<<3); world.shark_x=1600; world.shark_y=220;
    world.shark_eaten=1; world.eaten_mask=1u<<2;
    for(int i=0;i<world.fish_count;++i) world.fish[i].x16=300*16;
    world.fish[2].x16=(AQUARIUM_RIGHT_VIEW_X+400)*16; world.fish[2].y16=220*16;
    world.bone=(aquarium_sync_bone_t){.x=AQUARIUM_RIGHT_VIEW_X+340,.y=220,.age=405,.dir=-1};
    n=aquarium_link_encode_state(&world,packet,sizeof(packet));
    aquarium_sync_state_t decoded;
    require(n && !aquarium_link_decode_state(packet,n-1,&decoded) &&
            aquarium_link_decode_state(packet,n,&decoded) && decoded.bone.age==405 && decoded.bone.dir==-1,
            "bone extension round trips and rejects truncation");
    aquarium_sync_state_t legacy=world;
    legacy.roster=false;
    uint8_t legacy_packet[AQUARIUM_LINK_PACKET_MAX];
    size_t legacy_n=aquarium_link_encode_state(&legacy,legacy_packet,sizeof(legacy_packet));
    require(legacy_n && aquarium_link_decode_state(legacy_packet,legacy_n,&decoded) &&
            !decoded.bone.age && decoded.shark_eaten==1,"older peers still receive their original shark packet");
    legacy=world;
    legacy.bone.dir=0;
    require(!aquarium_link_encode_state(&legacy,legacy_packet,sizeof(legacy_packet)),
            "invalid bone direction is rejected");
    require(aquarium_create(lv_screen_active())!=NULL,"create right shark follower");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    require(n && aquarium_link_test_inject_state_packet(packet,n),"right receives roster shark snapshot");
    aquarium_step(0);
    aquarium_get_shark_stats(NULL,&eaten,&alive);
    require(aquarium_shark_active() && aquarium_test_shark_jaw()==5 && eaten==1 && alive==world.fish_count-1,
            "right mirrors shark pose and hides eaten fish");
    require(!aquarium_tap_creature(400,220),"right cannot tap the hidden prey");
    require(aquarium_tap_creature(260,220),"right taps shark in its own viewport");
    aquarium_sync_event_t distract;
    size_t evlen=aquarium_link_test_pop_tx_event_packet(event,sizeof(event));
    require(evlen && aquarium_link_decode_event(event,evlen,&distract) &&
            distract.kind==AQUARIUM_EVT_SHARK_TAP && distract.world_x==1600,
            "right diversion uses world coordinates");
    int mirrored_x,mirrored_y,next_x,next_y;
    require(aquarium_test_shark_bone(&mirrored_x,&mirrored_y)==32 && mirrored_x>=AQUARIUM_RIGHT_VIEW_X,
            "right displays the synchronized bone in world coordinates");
    aquarium_step(66);
    require(aquarium_test_shark_bone(&next_x,&next_y)==32 && next_y>mirrored_y,
            "right predicts the fall between packets");
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    aquarium_get_shark_stats(NULL,NULL,&alive);
    require(!aquarium_shark_active() && !aquarium_test_shark_bone(&next_x,&next_y) && alive==9,
            "unlink clears the hunt and bone, and restores solo fish");
    aquarium_destroy();
    puts("PASS: species swim profiles, shark lifecycle, bonds and dual-tank hunt sync");
}

static void render_turntable3d(lv_display_t *display)
{
    require(aquarium_create(lv_screen_active()) != NULL, "create aquarium for 3d turntable");
    require(aquarium_3d_ready(), "3d fish engine ready");
    for (int i = 0; i < 120; ++i) aquarium_step(33);
    save(display, "aquarium-3d-live.ppm");

    /* Load clean painted water backdrop for a 4x8 360-degree turntable showcase. */
    FILE *fp = fopen("aq_day.rgb565", "rb");
    require(fp != NULL, "open aq_day.rgb565 for turntable");
    require(fread(screen, 1, sizeof(screen), fp) == sizeof(screen), "read aq_day.rgb565");
    fclose(fp);

    static const int kinds[4] = { 0, 7, 8, 4 };
    static const int scales[4] = { 46, 44, 45, 42 };
    for (int row = 0; row < 4; ++row) {
        int cy = 62 + row * 108;
        for (int col = 0; col < 8; ++col) {
            int cx = 84 + col * 158;
            int yaw = col * 128;
            aquarium_3d_params_t p = {
                .x = cx, .y = cy, .z = (col % 2 == 0) ? -10 : 12,
                .yaw = yaw, .pitch = (col & 1) ? 28 : 0, .roll = (col == 2 || col == 6) ? 24 : 0,
                .scale = scales[row], .kind = kinds[row],
                .phase = (unsigned)(col * 28), .wag_amp = 4,
                .wave_mode = 0, .swell = 0, .energy = 0, .theme = 0
            };
            aquarium_3d_draw_fish(screen, AQUARIUM_W, AQUARIUM_H, &p);
        }
    }
    fp = fopen("aquarium-3d-turntable.ppm", "wb");
    require(fp != NULL, "open turntable ppm");
    fprintf(fp, "P6\n%d %d\n255\n", AQUARIUM_W, AQUARIUM_H);
    unsigned char rowbuf[AQUARIUM_W * 3];
    for (int y = 0; y < AQUARIUM_H; ++y) {
        for (int x = 0; x < AQUARIUM_W; ++x) {
            uint16_t c = screen[y * AQUARIUM_W + x];
            rowbuf[x * 3] = (unsigned char)((c >> 11) * 255 / 31);
            rowbuf[x * 3 + 1] = (unsigned char)(((c >> 5) & 63) * 255 / 63);
            rowbuf[x * 3 + 2] = (unsigned char)((c & 31) * 255 / 31);
        }
        require(fwrite(rowbuf, 1, sizeof(rowbuf), fp) == sizeof(rowbuf), "write turntable row");
    }
    require(fclose(fp) == 0, "close turntable ppm");
    aquarium_destroy();
    puts("PASS: rendered aquarium-3d-turntable.ppm and aquarium-3d-live.ppm");
}

static void check_3d_cave_scenes(lv_display_t *display)
{
    const char *dump_dir = getenv("AQUARIUM_DUMP_SCENES");
    vm_enabled=true;
    memset(vm,0,sizeof(vm));
    memset(vm_size,0,sizeof(vm_size));
    lv_obj_t *tank=aquarium_create(lv_screen_active());
    require(tank!=NULL,"create 3D cave scenes test");
    require(aquarium_scene()==AQUARIUM_SCENE_JADE,"host starts in Jade Pond");

    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    swipe(indev,8,175,100,175);
    advance_drawer(260);
    lv_refr_now(display);
    tap(indev,146,204);
    require(aquarium_scene()==AQUARIUM_SCENE_WRECK,"drawer switches Jade Pond -> Sunken Ship");
    if (dump_dir) {
        char path[512];
        snprintf(path,sizeof(path),"%s/scene1_drawer.ppm",dump_dir);
        aquarium_step(33);
        save(display,path);
    }
    tap(indev,146,204);
    require(aquarium_scene()==AQUARIUM_SCENE_GOLDEN_KELP,"drawer switches Sunken Ship -> Golden Kelp");
    for (int expected=AQUARIUM_SCENE_RUINS; expected<AQUARIUM_SCENE_COUNT; ++expected) {
        tap(indev,146,204);
        require(aquarium_scene()==expected,"drawer steps through all scenes");
        lv_obj_update_layout(tank);
        lv_obj_t *row=lv_obj_get_child(lv_obj_get_child(tank,1),3);
        lv_obj_t *name=lv_obj_get_child(row,-1);
        lv_obj_t *title=lv_obj_get_child(row,0);
        require(lv_obj_get_x(name)>lv_obj_get_x(title)+lv_obj_get_width(title) &&
                lv_obj_get_x(name)+lv_obj_get_width(name)<=lv_obj_get_width(row),
                "scene name clears icon and fits drawer");
        if(expected==AQUARIUM_SCENE_SEA_FAN) save(display,"aquarium-sea-fan.ppm");
    }
    tap(indev,146,204);
    require(aquarium_scene()==AQUARIUM_SCENE_JADE,"drawer wraps last scene -> Jade Pond");

    /* Close drawer and verify all 3D cave scenes simulate smoothly across themes, habitat roster & right-wing panorama */
    swipe(indev,146,160,4,160);
    advance_drawer(220);
    for (int sc=AQUARIUM_SCENE_JADE; sc<AQUARIUM_SCENE_COUNT; ++sc) {
        aquarium_set_scene(sc);
        require(aquarium_scene()==sc,"set 3D cave scene");
        unsigned s_sd=0, s_tot=0, s_layers=0;
        const char *s_font=NULL;
        aquarium_get_asset_summary(&s_sd,&s_tot,&s_font,&s_layers);
        require(s_layers==2u,"each 3D scene loads 2-layer AQSC v2 depth mask");
        /* Advance ~1.6s so seeded fish emerge partway through the cave arch/porthole */
        for (int f=0; f<48; ++f) {
            aquarium_step(33);
            if (dump_dir && sc==AQUARIUM_SCENE_WRECK && (f==8 || f==28 || f==47)) {
                char path[512];
                snprintf(path,sizeof(path),"%s/scene1_t%03d.ppm",dump_dir,f);
                save(display,path);
            }
        }
        if (dump_dir && sc==AQUARIUM_SCENE_WRECK) {
            for (int f=48; f<180; ++f) {
                aquarium_step(33);
                if (f==78 || f==118 || f==165) {
                    char path[512];
                    snprintf(path,sizeof(path),"%s/scene1_t%03d.ppm",dump_dir,f);
                    save(display,path);
                }
            }
        }
        if (dump_dir) {
            char path[512];
            snprintf(path,sizeof(path),"%s/scene%ds_live.ppm",dump_dir,sc);
            save(display,path);
            connect_wing(AQUARIUM_ROLE_LEFT_ID);
            snprintf(path,sizeof(path),"%s/scene%d_live.ppm",dump_dir,sc);
            save(display,path);
            /* Also capture the asymmetric panoramic RIGHT-WING view for dual-screen preview! */
            connect_wing(AQUARIUM_ROLE_RIGHT_ID);
            snprintf(path,sizeof(path),"%s/scene%dr_live.ppm",dump_dir,sc);
            save(display,path);
            aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
            aquarium_step(33);
        }
        aquarium_set_theme(AQUARIUM_THEME_SUNSET);
        aquarium_step(33);
        if (dump_dir && (sc==AQUARIUM_SCENE_SEA_FAN || sc==AQUARIUM_SCENE_ICE_BAY || sc==AQUARIUM_SCENE_STAR_SAND)) {
            char path[512];
            snprintf(path,sizeof(path),"%s/scene%d_sunset.ppm",dump_dir,sc);
            save(display,path);
        }
        aquarium_set_theme(AQUARIUM_THEME_NIGHT);
        aquarium_step(33);
        if (dump_dir && (sc==AQUARIUM_SCENE_SEA_FAN || sc==AQUARIUM_SCENE_ICE_BAY || sc==AQUARIUM_SCENE_STAR_SAND)) {
            char path[512];
            snprintf(path,sizeof(path),"%s/scene%d_night.ppm",dump_dir,sc);
            save(display,path);
        }
        aquarium_set_theme(AQUARIUM_THEME_DAY);
    }

    /* Verify scene persistence across destroy & reload (including last scene) */
    aquarium_set_scene(AQUARIUM_SCENE_STAR_SAND);
    for (int f=0; f<60; ++f) aquarium_step(33);
    /* Verify right-wing panoramic view differs genuinely from left view (not identical) */
    connect_wing(AQUARIUM_ROLE_LEFT_ID);
    lv_refr_now(display);
    unsigned left_hash = region_hash(120, 120, 420, 340);
    connect_wing(AQUARIUM_ROLE_RIGHT_ID);
    lv_refr_now(display);
    unsigned right_hash = region_hash(120, 120, 420, 340);
    require(left_hash != right_hash, "right screen loads asymmetric panoramic right-wing scene");
    aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
    lv_indev_delete(indev);
    aquarium_destroy();

    require(aquarium_create(lv_screen_active())!=NULL,"reload after saving 3D scene");
    require(aquarium_scene()==AQUARIUM_SCENE_STAR_SAND,"persisted last 3D scene restored after reboot");
    aquarium_destroy();
    /* Tags 16..19 used to overwrite the saved diver flag. */
    for(int sc=AQUARIUM_SCENE_JADE;sc<AQUARIUM_SCENE_COUNT;++sc) {
        require(aquarium_create(lv_screen_active())!=NULL,"create extended scene");
        aquarium_set_scene(sc);
        for(int f=0;f<60;++f) aquarium_step(33);
        aquarium_destroy();
        require(aquarium_create(lv_screen_active()) && aquarium_scene()==sc &&
                !aquarium_dave_enabled(),"new scene persists independently of diver flag");
        aquarium_destroy();
    }
    vm_enabled=false;
    memset(vm,0,sizeof(vm));
    memset(vm_size,0,sizeof(vm_size));
    puts("PASS: 3D cave scenes, foreground arch occlusion, drawer switcher and persistence");
}

static void check_atlas_cache(void)
{
    /* Exercise the largest blocks together, after cycling through the catalogue.
     * Keep all 16 species visible even when the shark is present. */
    static const int roster[] = {26,11,0,28,9,4,5,1,27,14,3,22,25,23,17,18};
    _Static_assert(sizeof(roster)/sizeof(roster[0]) == AQUARIUM_MAX_FISH, "full roster");
    require(aquarium_3d_init(), "init atlas cache");
    if (aquarium_3d_atlas_species() != AQUARIUM_SPECIES_COUNT || !aquarium_3d_has_shark()) {
        aquarium_3d_destroy();
        puts("SKIP: full cache test requires all fish and shark artwork");
        return;
    }
    aquarium_3d_params_t p = {.x=640, .y=220, .scale=42};
    size_t bytes = 0;
    unsigned warm_reads = 0;
    uint8_t cold[64*42*4], partial[64*42*4], warm[64*42*4];
    require(aquarium_3d_render_thumb_argb8888(0,cold,64,42),"cold thumbnail");
    aquarium_3d_prefetch(0);
    require(aquarium_3d_cache_stats(&bytes)==0 && bytes>4096,"prefetch only starts a block");
    require(aquarium_3d_render_thumb_argb8888(0,partial,64,42) && !memcmp(cold,partial,sizeof(cold)),
            "thumbnail does not sample an incomplete frame");
    p.kind=0;
    require(aquarium_3d_draw_fish(screen,AQUARIUM_W,AQUARIUM_H,&p).drawn &&
            aquarium_3d_cache_stats(&bytes)==1,"early draw completes pending read");
    require(aquarium_3d_render_thumb_argb8888(0,warm,64,42) && !memcmp(cold,warm,sizeof(cold)),
            "completed cache preserves source pixels");
    for(int i=0;i<128;++i) aquarium_3d_prefetch(1);
    require(aquarium_3d_cache_stats(&bytes)==2,"prefetch completes next fish once");
    aquarium_3d_prefetch(2);
    aquarium_3d_destroy();
    require(aquarium_3d_cache_stats(&bytes)==0 && !bytes && aquarium_3d_init(),
            "partial read cancelled on reload");
    puts("PASS: incremental atlas loading, thumbnail isolation and early draw");
    for (int kind=0; kind<AQUARIUM_SPECIES_ID_LIMIT; ++kind) {
        if (kind == AQUARIUM_RETIRED_EEL_ID) continue;
        p.kind = kind;
        require(aquarium_3d_draw_fish(screen,AQUARIUM_W,AQUARIUM_H,&p).drawn, "warm species");
    }
    for (int frame=0; frame<=300; ++frame) {
        for (int i=0; i<AQUARIUM_MAX_FISH; ++i) {
            p.kind = roster[(i+frame)%AQUARIUM_MAX_FISH];
            p.yaw = (frame*7+i*64)&1023;
            p.pitch = frame%101-50;
            p.phase = frame&255;
            require(aquarium_3d_draw_fish(screen,AQUARIUM_W,AQUARIUM_H,&p).drawn, "full tank fish");
        }
        require(aquarium_3d_draw_shark(screen,AQUARIUM_W,AQUARIUM_H,640,220,0,
                                       frame*3,0,332,frame,0).drawn, "full tank shark");
        unsigned reads = aquarium_3d_cache_stats(&bytes);
        if (!frame) warm_reads = reads;
        require(reads == warm_reads, "no re-reads after warming full tank and shark");
        require(bytes > 0 && bytes <= 2560u*1024u, "bounded atlas cache");
    }
    uint32_t full=(1u<<AQUARIUM_SPECIES_ID_LIMIT)-1u;
    full=(full & ~(1u<<AQUARIUM_RETIRED_EEL_ID)) | (1u<<AQUARIUM_3D_SHARK_SLOT);
    aquarium_3d_visible_species(full);
    for(int frame=0;frame<40;++frame) {
        for(int kind=0;kind<AQUARIUM_SPECIES_ID_LIMIT;++kind) {
            if(kind==AQUARIUM_RETIRED_EEL_ID) continue;
            p.kind=kind;
            require(aquarium_3d_draw_fish(screen,AQUARIUM_W,AQUARIUM_H,&p).drawn,"crowded pane");
        }
        require(aquarium_3d_draw_shark(screen,AQUARIUM_W,AQUARIUM_H,640,220,0,
                                       frame*3,0,332,frame,0).drawn,"crowded shark");
        unsigned reads=aquarium_3d_cache_stats(&bytes);
        if(!frame) warm_reads=reads;
        require(reads==warm_reads && bytes<=3584u*1024u,"crowded pane keeps all visible atlases");
    }
    aquarium_3d_visible_species(0);
    aquarium_3d_cache_stats(&bytes);
    require(bytes<=2560u*1024u,"release temporary atlas capacity");
    puts("PASS: 29 species plus shark together, no re-reads after warmup");
    aquarium_3d_destroy();
    require(aquarium_3d_cache_stats(&bytes)==0 && bytes==0, "release cache on shutdown");
    puts("PASS: 16 species plus shark, 300 frames without atlas re-reads");
}

/* Setting any environment variable may invalidate earlier getenv pointers. */
static char *copy_setting(const char *name)
{
    const char *value = getenv(name);
    if (!value) return NULL;
    char *copy = malloc(strlen(value) + 1);
    require(copy != NULL, "save preview environment");
    return strcpy(copy, value);
}

static void check_sd_asset_layout(lv_display_t *display)
{
    char *orig_asset_dir = copy_setting("COVERDESK_ASSET_DIR");
    char *orig_sd_dir = copy_setting("COVERDESK_SD_DIR");
    char *sd_dir = copy_setting("AQUARIUM_TEST_SD_DIR");
    if (sd_dir && sd_dir[0]) {
        setenv("COVERDESK_SD_DIR", sd_dir, 1);
        setenv("COVERDESK_ASSET_DIR", "/nonexistent_aquarium_flash_dir", 1);
        vm_enabled = false;
        lv_obj_t *tank = aquarium_create(lv_screen_active());
        require(tank != NULL, "create tank from SD 8.3 asset layout");
        require(aquarium_font_bytes()>2u*1024*1024,"load full MiSans rather than the flash subset");
        aquarium_toggle_mermaid();
        aquarium_step(33);
        setenv("COVERDESK_SD_DIR","/nonexistent_aquarium_sd_dir",1);
        require(!aquarium_reload_assets(),"missing card rejects live reload");
        unsigned retained=0,total_retained=0;
        aquarium_get_asset_summary(&retained,&total_retained,NULL,NULL);
        require(retained==9 && retained==total_retained && aquarium_mermaid_active() &&
                aquarium_mermaid_pose()>=0,"reload failure preserves all assets and active visit");
        setenv("COVERDESK_SD_DIR",sd_dir,1);
        aquarium_toggle_mermaid();
        for(int i=0;i<30;i++) aquarium_step(33);
        lv_obj_t *heading=lv_obj_get_child(lv_obj_get_child(lv_obj_get_child(tank,1),0),0);
        const lv_font_t *tf=lv_obj_get_style_text_font(heading,LV_PART_MAIN);
        lv_font_glyph_dsc_t glyph={0};
        require(lv_font_get_glyph_dsc(tf,&glyph,0x9f99,0) && !glyph.is_placeholder &&
                glyph.box_w && glyph.box_h,"full TF font includes characters outside the UI subset");
        for (int sc = AQUARIUM_SCENE_JADE; sc < AQUARIUM_SCENE_COUNT; ++sc) {
            aquarium_set_scene(sc);
            aquarium_step(33);
            unsigned sc_sd = 0, sc_tot = 0, sc_layers = 0;
            const char *sc_font = NULL;
            aquarium_get_asset_summary(&sc_sd, &sc_tot, &sc_font, &sc_layers);
            require(sc_sd == sc_tot && sc_tot == 9u && !strcmp(sc_font,"sd"), "all 9 art slots load from SD for every 3D scene");
            require(sc_layers == 2u, "every 3D scene loaded from SD preserves 2-layer depth");
        }
        connect_wing(AQUARIUM_ROLE_RIGHT_ID);
        for(int sc=0;sc<AQUARIUM_SCENE_COUNT;++sc) {
            aquarium_set_scene(sc);
            aquarium_step(33);
            bool wing=false;
            unsigned sd=0,total=0,layers=0;
            aquarium_get_asset_summary(&sd,&total,NULL,&layers);
            int offset=0; aquarium_link_snapshot(&offset,&wing);
            require(wing && sd==9 && total==9 && layers==2,"every right wing loads its SD depth layers");
        }
        aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
        lv_refr_now(display);
        require(aquarium_fish_art_ready() && aquarium_benthic_art_ready() && aquarium_3d_atlas_species() >= 7,
                "fish, benthic and 2.5D atlas load from SD 8.3 layout");
        lv_indev_t *input=lv_indev_create();
        lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(input,read_pointer);
        for(int n=0;n<3;++n) {
            swipe(input,640,5,640,100);
            advance_drawer(n ? 220 : 75);
            require(lv_obj_get_child_count(tank)==5,"reopen species menu after live reload");
            aquarium_step(33);
            if(n==2) { tap(input,800,425); advance_drawer(65); }
            require(aquarium_reload_assets(),"reload while species menu moves or is open");
            require(lv_obj_get_child_count(tank)==4,"reload removes species menu");
            lv_refr_now(display);
        }
        lv_indev_delete(input);
        aquarium_destroy();
        unsetenv("COVERDESK_SD_DIR");
        puts("PASS: SD 8.3 asset layout & live reload");
    }

    /* Missing SD/asset fallback must stay stable without crashing */
    unsetenv("COVERDESK_SD_DIR");
    setenv("COVERDESK_ASSET_DIR", "/nonexistent_aquarium_empty_dir", 1);
    vm_enabled = false;
    lv_obj_t *empty_tank = aquarium_create(lv_screen_active());
    require(empty_tank != NULL, "missing SD assets falls back gracefully");
    aquarium_step(33);
    lv_refr_now(display);
    unsigned sd_art2 = 99, total_art2 = 0, layers2 = 99;
    const char *font_src2 = NULL;
    aquarium_get_asset_summary(&sd_art2, &total_art2, &font_src2, &layers2);
    require(sd_art2 == 0u && !aquarium_fish_art_ready() && aquarium_3d_atlas_species() == 0,
            "empty asset dir reports 0 SD assets cleanly");
    require(!aquarium_reload_assets(),"failed reload reports missing assets");
    if(sd_dir && *sd_dir) {
        setenv("COVERDESK_SD_DIR",sd_dir,1);
        require(aquarium_reload_assets(),"hot insertion recovers SD assets and font");
        aquarium_get_asset_summary(&sd_art2,&total_art2,&font_src2,&layers2);
        require(sd_art2==9 && !strcmp(font_src2,"sd") &&
                !strcmp(lv_label_get_text(lv_obj_get_child(lv_obj_get_child(lv_obj_get_child(empty_tank,1),0),0)),"美人鱼"),
                "reloaded drawer uses MiSans and Chinese text");
        lv_refr_now(display);
        unsetenv("COVERDESK_SD_DIR");
    }
    aquarium_destroy();

    if (orig_asset_dir) setenv("COVERDESK_ASSET_DIR", orig_asset_dir, 1);
    else unsetenv("COVERDESK_ASSET_DIR");
    if (orig_sd_dir) setenv("COVERDESK_SD_DIR", orig_sd_dir, 1);
    else unsetenv("COVERDESK_SD_DIR");
    free(orig_asset_dir);
    free(orig_sd_dir);
    free(sd_dir);
    puts("PASS: missing SD assets graceful fallback");
}

static void check_jade_occlusion(void)
{
    static const struct { int x, y, z; bool hidden; } cases[] = {
        {248, 59, -22, false}, {248, 59, 24, true}, {248, 59, 58, true},
        {116, 195, 24, true}, {146, 195, 24, false}, /* near stem and open water */
        {395, 100, 24, false}, {395, 100, 58, true}, /* second pad */
        {285, 190, 24, false}, {285, 190, 58, true}, /* its stem */
        {516, 142, 58, false}                        /* light shaft beside the roots */
    };
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create jade pond");
    connect_wing(AQUARIUM_ROLE_LEFT_ID);
    aquarium_set_scene(AQUARIUM_SCENE_JADE);
    for(int i=1;i<AQUARIUM_MAX_FISH;i++)
        if(aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL)>=0)
            aquarium_test_place_fish(i,1050,250,1);
    /* The previous mask switched depths in the middle of this leaf. */
    for(int x=190;x<=310;x++) {
        aquarium_test_place_fish(0,x,55,1);
        aquarium_test_set_depth(0,24);
        require(aquarium_test_center_hidden(0),"continuous jade pad across x=248");
    }
    for(size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        aquarium_test_place_fish(0,cases[i].x,cases[i].y,1);
        aquarium_test_set_depth(0,cases[i].z);
        require(aquarium_test_center_hidden(0)==cases[i].hidden,"jade leaf and stem depth");
        require(aquarium_tap_creature(cases[i].x,cases[i].y)==!cases[i].hidden,
                "jade tap agrees with occlusion");
    }
    aquarium_destroy();
    puts("PASS: jade leaf continuity, depth and tap visibility");
}

typedef struct { int x,y; } depth_point_t;

static void check_depth_points(const depth_point_t points[3],int offset)
{
    static const int depth[]={-22,24,58};
    for(int i=1;i<AQUARIUM_MAX_FISH;i++)
        if(aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL)>=0)
            aquarium_test_place_fish(i,offset+640,105,1);
    for(int layer=0;layer<3;layer++) {
        int x=points[layer].x-offset, y=points[layer].y;
        for(int z=0;z<3;z++) {
            bool hidden=layer+z>=3;
            aquarium_test_place_fish(0,offset+x,y,1);
            aquarium_test_set_depth(0,depth[z]);
            bool occluded=aquarium_test_center_hidden(0);
            bool tapped=aquarium_tap_creature(x,y);
            if(occluded!=hidden || tapped==hidden)
                fprintf(stderr,"scene=%d role=%d x=%d y=%d z=%d hidden=%d tap=%d\n",
                        aquarium_scene(),aquarium_role(),x,y,depth[z],occluded,tapped);
            require(occluded==hidden && tapped!=hidden,"scene visibility and tap");
        }
    }
}

static void check_solo_occlusion(void)
{
    /* Openings, midground and foreground on both banks of the single screen. */
    static const depth_point_t points[][2][3]={
        {{{640,225},{196,185},{27,190}},{{665,240},{1167,39},{1140,373}}},
        {{{332,288},{225,304},{32,382}},{{1149,216},{1186,430},{1045,304}}},
        {{{328,192},{175,332},{270,93}},{{982,372},{864,414},{1034,272}}},
        {{{66,340},{212,200},{300,365}},{{932,200},{850,345},{1083,395}}},
        {{{262,385},{225,310},{49,342}},{{912,291},{1101,372},{1180,302}}},
        {{{323,245},{182,184},{68,370}},{{1147,127},{1200,122},{1166,390}}},
        {{{332,360},{350,312},{182,174}},{{944,250},{999,382},{1151,353}}}
    };
    _Static_assert(sizeof(points)/sizeof(points[0])==AQUARIUM_SCENE_COUNT,"all solo scenes");
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create solo tank");
    for(int k=0;k<AQUARIUM_SCENE_COUNT;k++) {
        aquarium_set_scene(k);
        uint32_t solo=aquarium_edge_rgb();
        aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
        require(solo && solo==aquarium_edge_rgb(),"combined left while waiting for peer");
        aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
        require(aquarium_edge_rgb()==solo,"combined right while waiting for peer");
        aquarium_set_role(AQUARIUM_ROLE_SOLO_ID);
        aquarium_step(33);
        require(aquarium_edge_rgb()==solo && aquarium_scene()==k,"restore combined view");
        for(int side=0;side<2;side++)check_depth_points(points[k][side],0);
    }
    aquarium_destroy();
    puts("PASS: 7 solo role round trips and 126 visibility and tap checks");
}

static void check_panorama_occlusion(void)
{
    /* One sample per plane per wing. Coordinates are in the 2620 px panorama.
     * Each triple is open water, midground and foreground, in that order. */
    static const depth_point_t points[][2][3] = {
        {{{414,288},{304,304},{105,382}},{{2462,216},{2500,430},{2356,304}}}, /* wreck */
        {{{375,192},{206,332},{311,93}},{{2261,372},{2135,414},{2316,272}}}, /* kelp */
        {{{82,340},{240,200},{336,365}},{{2200,200},{2178,378},{2374,395}}}, /* ruins */
        {{{334,385},{292,310},{92,342}},{{2198,293},{2400,372},{2485,302}}}, /* reef */
        {{{389,245},{239,184},{117,370}},{{2449,127},{2508,122},{2470,390}}}, /* ice */
        {{{347,360},{365,312},{194,174}},{{2267,250},{2323,382},{2478,353}}} /* night */
    };
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create depth test tank");
    for(int side=0;side<2;side++) {
        connect_wing(side ? AQUARIUM_ROLE_RIGHT_ID : AQUARIUM_ROLE_LEFT_ID);
        for(size_t k=0;k<sizeof(points)/sizeof(points[0]);k++) {
            aquarium_set_scene((int)k+AQUARIUM_SCENE_WRECK);
            aquarium_step(33);
            check_depth_points(points[k][side],side ? AQUARIUM_RIGHT_VIEW_X : 0);
        }
    }
    aquarium_destroy();
    puts("PASS: 108 visibility and tap checks across six panoramas and both wings");
}

static void check_auto_solo(void)
{
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX];
    for(int k=0;k<AQUARIUM_SCENE_COUNT;++k) {
        aquarium_link_test_reset();
        require(aquarium_create(lv_screen_active())!=NULL,"auto solo");
        aquarium_set_scene(k);
        uint32_t solo=aquarium_edge_rgb();
        size_t n=0;
        for(int side=AQUARIUM_ROLE_LEFT_ID;side<=AQUARIUM_ROLE_RIGHT_ID;++side) {
            bool right=side==AQUARIUM_ROLE_RIGHT_ID;
            aquarium_set_role(side);
            uint32_t paired=0;
            for(int pass=0;pass<2;++pass) {
                int count,offset;
                bool wing;
                aquarium_link_test_set_connected(true);
                aquarium_link_test_set_catalogue(true);
                if(right) require(aquarium_link_test_inject_state_packet(packet,n),"reconnect snapshot");
                aquarium_step(50);
                if(!right) {
                    n=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
                    require(n>0,"transmit after pairing");
                }
                aquarium_get_stats(&count,NULL,NULL,NULL);
                require(aquarium_link_snapshot(&offset,&wing) && wing==right &&
                        offset==(right ? AQUARIUM_RIGHT_VIEW_X : 0) &&
                        count==AQUARIUM_SPECIES_COUNT,"paired wing, offset and catalogue");
                if(!pass) paired=aquarium_edge_rgb();
                require(paired && paired!=solo && aquarium_edge_rgb()==paired,"restore panorama on reconnect");
                aquarium_link_test_set_connected(false);
                aquarium_step(50);
                aquarium_get_stats(&count,NULL,NULL,NULL);
                require(!aquarium_link_snapshot(&offset,&wing) && !offset && !wing &&
                        !aquarium_is_linked() && aquarium_role()==side && aquarium_scene()==k &&
                        count==AQUARIUM_SOLO_FISH && aquarium_edge_rgb()==solo,
                        "link loss restores combined scene without forgetting side");
            }
        }
        aquarium_destroy();
    }
    vm_enabled=true;
    for(int side=AQUARIUM_ROLE_LEFT_ID;side<=AQUARIUM_ROLE_RIGHT_ID;++side) {
        memset(vm_size,0,sizeof(vm_size));
        aquarium_link_test_reset();
        require(aquarium_create(lv_screen_active())!=NULL,"save paired role");
        aquarium_set_scene(AQUARIUM_SCENE_WRECK);
        uint32_t solo=aquarium_edge_rgb();
        aquarium_set_role(side);
        for(int i=0;i<32;i++) aquarium_step(66);
        aquarium_destroy();
        aquarium_link_test_reset();
        require(aquarium_create(lv_screen_active()) && aquarium_role()==side &&
                !aquarium_is_linked() && aquarium_edge_rgb()==solo,"offline boot with paired role");
        aquarium_destroy();
    }
    vm_enabled=false;
    puts("PASS: 7 scenes, both roles, repeat disconnect and reconnect, offline boot");
}

static void check_local_scene_and_taps(void)
{
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create wreck tank");
    aquarium_set_scene(AQUARIUM_SCENE_WRECK);
    aquarium_test_place_fish(0,305,330,1);
    aquarium_test_set_depth(0,120);
    require(aquarium_test_center_hidden(0) && !aquarium_tap_creature(305,330),"tap cannot pass through wreck");
    aquarium_test_set_depth(0,0);
    require(aquarium_tap_creature(305,330),"same tap reaches a foreground fish");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_step(33);
    size_t len=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(len>0,"capture wreck scene");
    int offset;
    bool wing;
    uint32_t seq=aquarium_link_snapshot(&offset,&wing);
    require(seq && !offset && !wing,"left publishes from the left edge");
    aquarium_destroy();
    vm_enabled=true;
    memset(vm_size,0,sizeof(vm_size));
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"create right tank");
    aquarium_set_scene(AQUARIUM_SCENE_SEA_FAN);
    int kinds[AQUARIUM_SOLO_FISH];
    for(int i=0;i<AQUARIUM_SOLO_FISH;++i) kinds[i]=aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL);
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    for(int i=0;i<30;++i) aquarium_step(66);
    aquarium_link_test_set_connected(true);
    require(aquarium_link_test_inject_state_packet(packet,len),"apply linked scene");
    aquarium_step(33);
    require(aquarium_scene()==AQUARIUM_SCENE_WRECK,"right displays left scene");
    require(aquarium_link_snapshot(&offset,&wing)==seq &&
            offset==AQUARIUM_RIGHT_VIEW_X && wing,"right applies snapshot using panoramic asset");
    aquarium_toggle_dave();
    require(!aquarium_dave_enabled(),"right cannot start an unsimulated hunt");
    aquarium_toggle_mute();
    for(int i=0;i<30;++i) aquarium_step(66);
    aquarium_link_test_set_connected(false);
    aquarium_step(33);
    require(aquarium_scene()==AQUARIUM_SCENE_SEA_FAN,"disconnect restores scene");
    require(!aquarium_link_snapshot(&offset,&wing) && !offset,"disconnect clears world offset and sequence");
    require(aquarium_create(lv_screen_active()) && aquarium_scene()==AQUARIUM_SCENE_SEA_FAN &&
            aquarium_is_muted(),"local scene and mute survive a linked save");
    for(int i=0;i<AQUARIUM_SOLO_FISH;++i)
        require(kinds[i]==aquarium_test_fish(i,NULL,NULL,NULL,NULL,NULL),"restore habitat roster");
    aquarium_destroy();
    vm_enabled=false;
    memset(vm_size,0,sizeof(vm_size));
    puts("PASS: wreck tap depth, linked controls and local habitat persistence");
}

static void check_mermaid_link(void)
{
    vm_enabled=false;
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"left mermaid tank");
    aquarium_set_scene(0);
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_link_test_set_catalogue(true);
    aquarium_step(50);
    aquarium_toggle_mermaid();
    int x,y;
    unsigned song,dancers;
    bool tapped=false;
    int danced=0;
    for(int i=0;i<1100;i++) {
        aquarium_step(24);
        aquarium_mermaid_stats(&x,&y,&song,&dancers);
        if(!tapped && x>=1307 && x<1315) {
            require(aquarium_tap_creature(1276,y),"tap trailing tail at bezel");
            tapped=true;
        } else if(tapped && aquarium_mermaid_pose()>=6) {
            require(x<=AQUARIUM_W-115,"waist and dance stay clear of bezel");
            danced++;
        } else if(danced) break;
    }
    require(tapped && danced>=195,"complete dance on touched screen");
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t world;
    size_t bytes=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(bytes && aquarium_link_decode_state(packet,bytes,&world),"capture mermaid state");
    aquarium_destroy();
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"right mermaid tank");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_link_test_set_catalogue(true);
    for(int i=0;i<2;i++) {
        world.mermaid=(aquarium_sync_mermaid_t){.x=AQUARIUM_RIGHT_VIEW_X+320+6*i,.y=180,
                                               .dir=1,.phase=1000+33*i};
        world.seq++;
        bytes=aquarium_link_encode_state(&world,packet,sizeof(packet));
        require(bytes && aquarium_link_test_inject_state_packet(packet,bytes),"remote swimmer");
        aquarium_step(33);
    }
    aquarium_mermaid_stats(&x,&y,&song,&dancers);
    int start=x,pose=aquarium_mermaid_pose();
    for(int i=0;i<10;i++) aquarium_step(24);
    aquarium_mermaid_stats(&x,&y,&song,&dancers);
    require(x>start && x<start+90 && pose!=aquarium_mermaid_pose(),"short loss keeps swimming");
    for(int i=0;i<11;i++) aquarium_step(24);
    require(!aquarium_mermaid_active(),"long loss clears stale mermaid");
    aquarium_destroy();
    aquarium_link_test_reset();
    puts("PASS: bezel dance, short packet loss and expiry");
}

static void check_mermaid(lv_display_t *display)
{
    aquarium_link_test_reset();
    vm_enabled=false;
    lv_obj_t *tank=aquarium_create(lv_screen_active());
    require(tank!=NULL,"mermaid preview");
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    lv_refr_now(display);
    swipe(indev,8,170,95,170);
    advance_drawer(260);
    tap(indev,90,121);
    advance_drawer(220);
    require(lv_obj_has_flag(lv_obj_get_child(tank,1),LV_OBJ_FLAG_HIDDEN),"mermaid closes drawer");
    require(aquarium_mermaid_active(),"summon mermaid from drawer");
    int x,y;
    unsigned song,dancers,peak=0,seen=0;
    for(int i=0;i<260;i++) {
        aquarium_step(24);
        int pose=aquarium_mermaid_pose();
        require(pose>=0 && pose<18,"valid mermaid pose");
        seen|=1u<<pose;
        aquarium_mermaid_stats(&x,&y,&song,&dancers);
        if(dancers>peak) peak=dancers;
    }
    require(seen==0x3ffffu,"six swim frames and twelve dance frames");
    require(peak && song && x>300,"song attracts fish after entry");
    tap(indev,x,y);
    aquarium_mermaid_stats(&x,&y,&song,&dancers);
    require(song>5700,"tap mermaid to sing again");
    tap(indev,940,55);
    require(aquarium_mermaid_pose()<6,"guidance resumes swimming");
    for(int i=0;i<160;i++) aquarium_step(24);
    aquarium_mermaid_stats(&x,&y,&song,&dancers);
    require(x>900,"surface touch guides the mermaid");
    aquarium_toggle_mermaid();
    for(int i=0;i<110;i++) aquarium_step(24);
    require(!aquarium_mermaid_active(),"goodbye ends the visit");
    aquarium_toggle_mermaid();
    for(int i=0;i<1000;i++) aquarium_step(51);
    require(!aquarium_mermaid_active(),"automatic departure");
    lv_indev_delete(indev);
    aquarium_destroy();
    puts("PASS: mermaid summon, song, school dance, touch guidance, goodbye and expiry");
}

static void check_diver_moves(void)
{
    const dave_state_t moves[]={DAVE_STATE_BUBBLE,DAVE_STATE_DASH,DAVE_STATE_STEALTH,DAVE_STATE_BUBBLE};
    dave_shark_view_t shark={0};
    dave_step_out_t out;
    for(unsigned k=0;k<4;++k) {
        dave_fish_view_t fish={.kind=2,.size=k==2?27:20,.cave_idx=-1,
                               .x16=(k==1?1080:500)*16,.y16=190*16,.alerted=k==2};
        aquarium_dave_reset(true,0);
        int entered=-1, start_x=0;
        for(int i=0;i<350;++i) {
            aquarium_dave_step(24,AQUARIUM_W,AQUARIUM_H,&fish,1,NULL,0,&shark,99,&out);
            aquarium_sync_diver_t p;
            aquarium_dave_snapshot(&p);
            if(p.state==moves[k]) {
                if(entered<0) { entered=i; start_x=p.x; }
                require(!out.caught_mask && p.target==1,"no premature catch");
                if(k!=1) require(!out.dave_threat_active,"quiet approach");
                if(k==3 && p.elapsed>=500) fish.bubble_blocked=true;
            } else if(entered>=0) {
                if(k==0) require((i-entered)*24>=1480 && out.caught_mask==1 &&
                                aquarium_dave_round_count()==1,"one catch on bubble release");
                else require(!out.caught_mask && !aquarium_dave_round_count(),"no phantom catch");
                if(k==1) require(p.x>start_x+180 && p.x<1080,"dash toward target");
                if(k==2) require((i-entered)*24>=1650 && out.dave_threat_active,"return from stealth");
                if(k==3) require(fish.bubble_blocked && (i-entered)*24<600,"cancel at cover");
                break;
            }
        }
        require(entered>=0 && aquarium_dave_get_state()!=moves[k],"enter and finish move");
    }
    require(!aquarium_dave_bubble_lift(310) && aquarium_dave_bubble_lift(1360)==DAVE_BUBBLE_LIFT,
            "bubble rise endpoints");
    aquarium_dave_reset(false,0);
    puts("PASS: diver bubble capture and cancellation, dash travel and stealth recovery");
}

static void check_diver_cave(void)
{
    /* The only fish is inside the second cave. The diver should wait at
     * that exit and resume only once the fish is out in open water. */
    const dave_portal_view_t caves[2]={{960,200,900,200},{270,200,320,200}};
    dave_fish_view_t fish={.kind=2,.size=20,.cave_idx=1,.x16=320*16,.y16=200*16};
    dave_shark_view_t shark={0};
    dave_step_out_t out;
    aquarium_dave_reset(true,0);
    bool watched=false;
    for(int i=0;i<240;i++) {
        aquarium_dave_step(24,AQUARIUM_W,AQUARIUM_H,&fish,1,caves,2,&shark,99,&out);
        require(!out.caught_mask && aquarium_dave_get_state()!=11 &&
                aquarium_dave_get_tool()<DAVE_TOOL_COUNT,"no forced lure or hidden catch");
        if(aquarium_dave_get_state()==DAVE_STATE_CAVE_WATCH) {
            watched=true;
            break;
        }
    }
    require(watched,"wait outside occupied cave");
    fish.cave_idx=-1;
    aquarium_dave_step(24,AQUARIUM_W,AQUARIUM_H,&fish,1,caves,2,&shark,99,&out);
    require(aquarium_dave_get_state()==DAVE_STATE_AIM && aquarium_dave_get_tool()==DAVE_TOOL_NET,
            "resume net action at the correct cave exit");
    aquarium_dave_reset(false,0);
    puts("PASS: diver waits at occupied cave and resumes after emergence");
}

static void check_diver_link(void)
{
    uint8_t packet[AQUARIUM_LINK_PACKET_MAX];
    aquarium_sync_state_t world;
    vm_enabled=false;
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"left diver tank");
    aquarium_set_role(AQUARIUM_ROLE_LEFT_ID);
    aquarium_link_test_set_connected(true);
    aquarium_link_test_set_catalogue(true);
    aquarium_step(50);
    aquarium_set_dave(true);
    aquarium_step(50);
    size_t len=aquarium_link_test_pop_tx_state_packet(packet,sizeof(packet));
    require(len && aquarium_link_decode_state(packet,len,&world) &&
            world.diver.state==DAVE_STATE_DIVE_IN,"master publishes diver entry");
    require(!aquarium_link_decode_state(packet,len-1,&world),"reject truncated diver");
    require(aquarium_link_decode_state(packet,len,&world),"decode complete pose");
    world.diver.tool=4;
    require(!aquarium_link_encode_state(&world,packet,sizeof(packet)),"never publish retired skill");
    world.diver.tool=DAVE_TOOL_NET;
    world.diver.state=11;
    require(!aquarium_link_encode_state(&world,packet,sizeof(packet)),"never publish retired action");
    world.diver.state=DAVE_STATE_NET_FLY;
    world.diver.frame=65;
    require(!aquarium_link_encode_state(&world,packet,sizeof(packet)),"reject invalid pose");
    world.diver=(aquarium_sync_diver_t){.state=DAVE_STATE_NET_FLY,.frame=34,
        .tool=DAVE_TOOL_NET,.x=AQUARIUM_RIGHT_VIEW_X+200,.y=160,
        .px=AQUARIUM_RIGHT_VIEW_X+350,.py=190,.radius=56,.target=39};
    world.hunt=true;
    world.school_caught=1u<<11;
    for(int move=DAVE_STATE_BUBBLE;move<=DAVE_STATE_STEALTH;++move) {
        aquarium_sync_state_t copy;
        world.diver.state=move;
        world.diver.elapsed=312;
        size_t size=aquarium_link_encode_state(&world,packet,sizeof(packet));
        require(size && aquarium_link_decode_state(packet,size,&copy) && copy.diver.state==move &&
                copy.diver.target==39 && copy.diver.elapsed==312,"synchronized move and target");
    }
    world.diver.state=DAVE_STATE_NET_FLY;
    world.diver.elapsed=0;
    len=aquarium_link_encode_state(&world,packet,sizeof(packet));
    require(len && aquarium_link_decode_state(packet,len,&world) && world.diver.target==39 &&
            world.diver.radius==56 && world.school_caught==(1u<<11),"net and last member round trip");
    aquarium_destroy();
    aquarium_link_test_reset();
    require(aquarium_create(lv_screen_active())!=NULL,"right diver tank");
    aquarium_set_role(AQUARIUM_ROLE_RIGHT_ID);
    aquarium_link_test_set_connected(true);
    require(aquarium_link_test_inject_state_packet(packet,len),"right receives net");
    aquarium_step(33);
    int neon,zebra;
    require(aquarium_dave_visible() && !aquarium_dave_enabled() && !aquarium_dave_caught() &&
            aquarium_school_stats(&neon,&zebra)==38,"peer is visual only and hides one fish");
    for(int i=0;i<16;++i) aquarium_step(33);
    require(!aquarium_dave_visible(),"expire stale peer animation");
    aquarium_destroy();
    aquarium_link_test_reset();
    puts("PASS: dual diver entry, net, school member, invalid packets and timeout");
}

static void check_dave_theater(lv_display_t *display)
{
    vm_enabled = true;
    memset(vm_size, 0, sizeof(vm_size));
    lv_obj_t *tank = aquarium_create(lv_screen_active());
    require(tank != NULL, "create tank for Diver Dave test");
    aquarium_set_scene(AQUARIUM_SCENE_SEA_FAN);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_pointer);
    lv_refr_now(display);

    require(!aquarium_dave_enabled(), "Dave starts off by default");
    swipe(indev, 8, 175, 100, 175);
    advance_drawer(260);
    tap(indev, 314, 121);
    require(aquarium_dave_enabled() && !aquarium_dave_challenge(), "short tap starts a leisure dive");
    int neon,zebra;
    advance_drawer(220);
    require(lv_obj_has_flag(lv_obj_get_child(tank,1),LV_OBJ_FLAG_HIDDEN),"Dave closes drawer");
    int initial=aquarium_school_stats(&neon,&zebra);
    for(int i=0;i<1668 && aquarium_dave_enabled();++i) aquarium_step(33);
    unsigned short_count=aquarium_dave_round_count();
    require(!aquarium_dave_enabled() && short_count>0 && short_count<=4, "short dive respects time and catch limits");
    require(initial-aquarium_school_stats(&neon,&zebra)==(int)short_count, "catch exactly one per member");
    for(int i=0;i<360;++i) aquarium_step(33);
    require(aquarium_school_stats(&neon,&zebra)==initial,"leisure dive recovery");
    swipe(indev,8,175,100,175);
    advance_drawer(260);
    input(indev,314,121,LV_INDEV_STATE_PRESSED);
    lv_tick_inc(700);
    input(indev,314,121,LV_INDEV_STATE_RELEASED);
    require(aquarium_dave_enabled() && aquarium_dave_challenge(), "long press starts a challenge");
    advance_drawer(220);
    require(lv_obj_has_flag(lv_obj_get_child(tank,1),LV_OBJ_FLAG_HIDDEN),"challenge closes drawer");

    /* Simulate ~5 seconds first, test order-tap and mid-hunt active persistence */
    bool animated = aquarium_dave_pose_count()==65;
    unsigned dive_frames = 0;
    for (int i = 0; i < 160; ++i) {
        aquarium_step(33);
        if (animated && aquarium_dave_get_state()==DAVE_STATE_DIVE_IN) {
            unsigned pose = aquarium_dave_frame();
            require(pose>=14 && pose<20, "dedicated entry frames");
            dive_frames |= 1u << (pose-14);
        }
    }
    if (animated) require(dive_frames==63, "complete six-frame entry");
    for (int i = 0; i < AQUARIUM_MAX_FISH; ++i) {
        int fx = 0, fy = 0;
        if (aquarium_test_fish(i, &fx, &fy, NULL, NULL, NULL) >= 0 && fx > 80 && fx < AQUARIUM_W - 80) {
            tap(indev, fx, fy);
            break;
        }
    }
    lv_indev_delete(indev);
    require(aquarium_dave_enabled(), "Dave is still actively hunting mid-dive");
    aquarium_destroy();
    tank = aquarium_create(lv_screen_active());
    require(tank != NULL, "recreate tank to verify Dave persistence");
    aquarium_set_scene(AQUARIUM_SCENE_SEA_FAN);
    require(aquarium_dave_enabled() && aquarium_dave_challenge(), "Dave active state persists across reboot");

    /* Now let Dave autonomously hunt until EVERY fish on screen is caught, then disappear! */
    unsigned baseline=aquarium_dave_caught();
    int alive_at_finish = -1;
    int finish_step = -1;
    for (int i = 0; i < 10000; ++i) {
        aquarium_step(33);
        if (!aquarium_dave_enabled()) {
            alive_at_finish=aquarium_school_stats(&neon,&zebra);
            finish_step = i;
            break;
        }
    }
    require(finish_step >= 0, "Dave finishes hunting and auto-deactivates once all fish are caught");
    require(alive_at_finish == 0, "no fish respawn mid-hunt: tank is cleared to 0 alive fish when Dave finishes");

    unsigned caught = 0, misses = 0;
    uint32_t tools_mask = 0;
    aquarium_dave_stats(&caught, &misses, &tools_mask);
    require((tools_mask & ~0x0fu)==0,"only four active diver skills");
    int tools_count = 0;
    for (int t = 0; t < 8; ++t) if (tools_mask & (1u << t)) ++tools_count;
    require(caught-baseline == (unsigned)initial, "all individuals caught exactly once");
    require(misses >= 1u, "fish actively dodge or escape so catch rate is not 100%");
    require(tools_count >= 3, "Diver Dave dynamically switches across at least 3 distinct tools");

    /* Let Dave surface out and completely disappear */
    unsigned rise_frames = 0;
    for (int i = 0; i < 120; ++i) {
        if (animated && aquarium_dave_get_state()==DAVE_STATE_SURFACE_OUT) {
            unsigned pose = aquarium_dave_frame();
            require(pose>=20 && pose<26, "dedicated exit frames");
            rise_frames |= 1u << (pose-20);
        }
        aquarium_step(33);
    }
    if (animated) require(rise_frames==63, "complete six-frame ascent");
    require(!aquarium_dave_visible(), "Dave surfaces out and disappears completely after clearing all fish");

    /* After Dave disappears, fish smoothly re-emerge from 3D caves */
    for (int i = 0; i < 480; ++i) aquarium_step(33);
    int respawned_alive = 0;
    respawned_alive=aquarium_school_stats(&neon,&zebra);
    require(respawned_alive == initial, "all fish repopulate from 3D caves after Dave leaves");

    /* Verify finished state & total catch count survive reboot */
    aquarium_destroy();
    tank = aquarium_create(lv_screen_active());
    require(tank != NULL, "recreate tank after Dave finished");
    require(!aquarium_dave_enabled(), "Dave stays off after reboot once dive is finished");
    require(aquarium_dave_caught() == caught, "Dave catch count persists across reboot");
    printf("PASS: Diver Dave clear-all-fish & disappear caught=%u misses=%u tools=0x%x(%d) finish_s=%.1f respawned=%d\n",
           caught, misses, (unsigned)tools_mask, tools_count, finish_step * 0.033, respawned_alive);

    aquarium_destroy();
    vm_enabled = false;
    puts("PASS: Diver Dave drawer toggle, clear-all-fish auto-exit, cave respawn & persistence");
}

int main(int argc, char **argv)
{
    lv_init();
    lv_display_t *display=lv_display_create(AQUARIUM_W,AQUARIUM_H);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display,draw,NULL,sizeof(draw),LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display,flush);
    if (argc > 1 && strcmp(argv[1], "--turntable3d") == 0) {
        render_turntable3d(display);
        lv_display_delete(display);
        return 0;
    }
    const bool fallback=getenv("AQUARIUM_EXPECT_FALLBACK")!=NULL;
    lv_obj_t *tank=aquarium_create(lv_screen_active());
    require(tank!=NULL,"create aquarium");
    lv_obj_t *hud=lv_obj_get_child(tank,1);
    lv_obj_t *first_label=lv_obj_get_child(lv_obj_get_child(hud,0),0);
    require(strcmp(lv_label_get_text(first_label),fallback ? "Mermaid" : "美人鱼")==0,"font selection");
    int fish,pellets,fed,ripples;
    aquarium_get_stats(&fish,&pellets,&fed,&ripples);
    int quiet_pct, ambient_peak, sfx_peak;
    aquarium_sound_pcm_check(&quiet_pct,&ambient_peak,&sfx_peak);
    require(quiet_pct>=85 && ambient_peak>=1000 && ambient_peak<=4000 && sfx_peak>=6000 && sfx_peak<=22000,"PCM silent floor and safe peaks");
    printf("PASS: PCM silence %d%%, ambient peak %d, SFX peak %d\n",quiet_pct,ambient_peak,sfx_peak);
    int level, affinity;
    bool puffed, visible;
    const char *text;
    uint32_t sfx[AQUARIUM_SFX_COUNT];
    aquarium_get_v2_stats(&level,&affinity,&puffed,&visible,NULL);
    require(fish==9 && !pellets && !fed && !ripples && level==1 && !affinity && !aquarium_is_muted(),"initial state");
    if (!getenv("AQUARIUM_ALLOW_FISH_FALLBACK"))
        require(aquarium_fish_art_ready()!=fallback,"painted fish assets or procedural fallback");
    const bool benthic_fallback = fallback || getenv("AQUARIUM_EXPECT_BENTHIC_FALLBACK");
    require(aquarium_benthic_art_ready()!=benthic_fallback,"painted crab and clam assets or procedural fallback");
    if (fallback) {
        aquarium_destroy();
        check_drawer(display);
        lv_display_delete(display);
        puts("PASS: English fallback without MiSans");
        return 0;
    }
    lv_indev_t *indev=lv_indev_create();
    lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev,read_pointer);
    save(display,"aquarium-day.ppm");
    /* The pond now opens with a sunfish. Stock a puffer for inflation tests. */
    aquarium_test_place_fish(1,920,180,-1);
    aquarium_test_stock(8,6,515,232);
    lv_refr_now(display);
    if(aquarium_benthic_art_ready()) {
        tap(indev,890,365);
        aquarium_get_v2_stats(NULL,NULL,NULL,&visible,&text);
        aquarium_get_stats(NULL,&pellets,NULL,NULL);
        require(visible && text && strstr(text,"红蟹") && !pellets,"painted crab upper shell hitbox");
        tap(indev,515,232);
        aquarium_get_v2_stats(NULL,NULL,&puffed,&visible,&text);
        require(puffed && !visible && !text,"fish tap also dismisses an existing crab caption");
        require(aquarium_create(lv_screen_active())!=NULL,"reset simulation after crab test");
        lv_refr_now(display);
    }
    aquarium_test_place_fish(1,920,180,-1);
    aquarium_test_stock(8,6,515,232);
    lv_refr_now(display);
    int relaxed_pixels = golden_pixels(451,178,590,286);
    input(indev,515,232,LV_INDEV_STATE_PRESSED);
    input(indev,515,232,LV_INDEV_STATE_RELEASED);
    for(int i=0;i<8;++i) aquarium_step(33);
    aquarium_get_v2_stats(NULL,&affinity,&puffed,&visible,&text);
    aquarium_sound_get_counts(sfx);
    require(puffed && !visible && !text && affinity==1 && sfx[AQUARIUM_SFX_PUFFER]==1,"tap puffer to inflate and play sound without a caption");
    save(display,"aquarium-puffer.ppm");
    if (aquarium_fish_art_ready()) {
        require(relaxed_pixels>300 && golden_pixels(451,178,590,286)>2*relaxed_pixels,
                "inflated sprite expands the painted puffer silhouette");
    }
    uint16_t daylight=screen[220*AQUARIUM_W+1220];
    input(indev,640,76,LV_INDEV_STATE_PRESSED);
    input(indev,640,76,LV_INDEV_STATE_RELEASED);
    aquarium_get_stats(NULL,&pellets,NULL,&ripples);
    require(pellets==6 && ripples==1,"feeding spawns pellets and a ripple");
    for (int i=0;i<40;++i) aquarium_step(33);
    aquarium_get_stats(NULL,&pellets,&fed,NULL);
    aquarium_sound_get_counts(sfx);
    require(fed>0 && pellets<6 && sfx[AQUARIUM_SFX_SPLASH]==1 && sfx[AQUARIUM_SFX_BUBBLE]>0,"fish approach and eat pellets with sound");
    printf("PASS: %d pellets eaten\n",fed);
    save(display,"aquarium-fed.ppm");
    aquarium_cycle_theme();
    aquarium_scare_at(640,230);
    for (int i=0;i<8;++i) aquarium_step(33);
    aquarium_get_stats(NULL,NULL,NULL,&ripples);
    require(aquarium_theme()==AQUARIUM_THEME_SUNSET && ripples>0,"sunset and shockwave");
    save(display,"aquarium-sunset.ppm");
    uint16_t sunset=screen[220*AQUARIUM_W+1220];
    aquarium_cycle_theme();
    require(aquarium_theme()==AQUARIUM_THEME_NIGHT,"night theme");
    save(display,"aquarium-night.ppm");
    require(daylight!=sunset && sunset!=screen[220*AQUARIUM_W+1220],"distinct backdrop palettes");
    int previous_bond;
    aquarium_get_v2_stats(NULL,&previous_bond,NULL,NULL,NULL);
    input(indev,109,85,LV_INDEV_STATE_PRESSED);
    for(int i=0;i<7;++i) input(indev,109+i*2,85,LV_INDEV_STATE_PRESSED);
    for(int i=0;i<40;++i) aquarium_step(33);
    input(indev,127,85,LV_INDEV_STATE_RELEASED);
    aquarium_get_v2_stats(NULL,&affinity,NULL,NULL,NULL);
    require(affinity>previous_bond,"hold and slow drag increases affinity");
    aquarium_sound_get_counts(sfx);
    require(sfx[AQUARIUM_SFX_SCARE]==1,"lure does not startle");
    for (int i=0;i<32;++i) aquarium_step(33);
    lv_refr_now(display);
    const int tap_y=65,candidates[]={109,320,640,960,1140};
    int tap_x=-1;
    for(unsigned k=0;k<sizeof(candidates)/sizeof(candidates[0]);++k) {
        bool clear=true;
        for(int i=0;i<AQUARIUM_MAX_FISH;++i) {
            int x,y;
            if(aquarium_test_fish(i,&x,&y,NULL,NULL,NULL)>=0 && abs(x-candidates[k])+abs(y-tap_y)<120) clear=false;
        }
        if(clear) { tap_x=candidates[k]; break; }
    }
    require(tap_x>=0,"locate empty water away from the lured fish");
    tap(indev,tap_x,tap_y);
    aquarium_get_stats(NULL,&pellets,NULL,&ripples);
    require(pellets>=6 && ripples==1,"touch tap action");
    tap(indev,tap_x,tap_y);
    aquarium_get_stats(NULL,NULL,NULL,&ripples);
    require(ripples==2,"touch double tap action");
    input(indev,510,224,LV_INDEV_STATE_PRESSED);
    input(indev,610,224,LV_INDEV_STATE_PRESSED);
    input(indev,610,224,LV_INDEV_STATE_RELEASED);
    aquarium_get_stats(NULL,NULL,NULL,&ripples);
    require(ripples==3,"touch swipe action");
    aquarium_sound_get_counts(sfx);
    require(sfx[AQUARIUM_SFX_SCARE]==3,"double tap and swipe trigger scare audio");
    aquarium_toggle_mute();
    require(aquarium_is_muted(),"mute state");
    aquarium_sound_play(AQUARIUM_SFX_SCARE);
    aquarium_sound_get_counts(sfx);
    require(sfx[AQUARIUM_SFX_SCARE]==3,"mute suppresses audio");
    aquarium_toggle_mute();
    require(!aquarium_is_muted(),"unmute state");
    lv_indev_delete(indev);
    aquarium_destroy();
    aquarium_get_stats(&fish,NULL,NULL,NULL);
    require(!fish,"destroy aquarium");
    check_drawer(display);
    check_species_menu(display);
    check_slider_collision();
    check_brightness();
    check_dual_light();
    check_motion_timing();
    check_schools();
    check_dual_catalogue();
    check_dual_roster(display);
    check_dual_tank(display);
    check_species_motion_and_shark(display);
    check_shark_top_edge(display);
    check_shark_hunt();
    check_tyndall_rays(display);
    check_biomimicry_and_crossing();
    check_catalogue(display);
    check_profile();
    check_3d_cave_scenes(display);
    check_atlas_cache();
    check_sd_asset_layout(display);
    check_jade_occlusion();
    check_solo_occlusion();
    check_panorama_occlusion();
    check_auto_solo();
    check_local_scene_and_taps();
    check_diver_moves();
    check_diver_cave();
    check_diver_link();
    check_dave_theater(display);
    check_mermaid_link();
    check_mermaid(display);
    if (getenv("AQUARIUM_RECORD_DRAWER")) record_drawer(display);
    if (getenv("AQUARIUM_CHECK_MOTION")) {
        check_painted_motion(display,false);
        puts("PASS: waterline and sand light move, pond leaves and open water stay stable");
    }
    if (getenv("AQUARIUM_RECORD_MOTION") || getenv("AQUARIUM_RECORD_BENTHIC") || getenv("AQUARIUM_RECORD_PLANTS"))
        check_painted_motion(display,true);
    lv_display_delete(display);
    puts("PASS: touch, animation and three palettes");
    return 0;
}
