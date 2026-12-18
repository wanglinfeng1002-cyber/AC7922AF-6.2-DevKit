/* AQMB is a fixed 12 x 144 x 192 sheet. Each row stores the horizontal
 * start, pixel count, and tightly packed little-endian RGB565 + A32. */
enum { BALLET_FRAMES=12, BALLET_W=144, BALLET_H=192, BALLET_SPIN_MS=1600 };
static uint8_t *ballet;
static const uint8_t *ballet_frames[BALLET_FRAMES];

static uint8_t *read_ballet(const uint8_t **frames)
{
    size_t n=0;
    bool sd=false;
    asset_from_sd[ASSET_SLOT_DANCE]=false;
    uint8_t *sheet=aquarium_load_asset_bytes("aq_dance.bin",480*1024,&n,&sd);
    if(!sheet) return NULL;
    if(n<4 || memcmp(sheet,"AQMB",4)) goto invalid;
    size_t at=4;
    for(int frame_id=0;frame_id<BALLET_FRAMES;frame_id++) {
        frames[frame_id]=sheet+at;
        for(int row=0;row<BALLET_H;row++) {
            if(n-at<2) goto invalid;
            unsigned x=sheet[at++], count=sheet[at++];
            if(x+count>BALLET_W || 3*count>n-at) goto invalid;
            at+=3*count;
        }
    }
    if(at!=n) goto invalid;
    asset_from_sd[ASSET_SLOT_DANCE]=sd;
    return sheet;
invalid:
    free(sheet);
    return NULL;
}

static void load_ballet(void)
{
    free(ballet);
    ballet=read_ballet(ballet_frames);
}

static const uint8_t waist[BALLET_FRAMES]={90,80,74,79,79,70,70,72,79,75,72,86};

static void draw_ballet(int x,int y,int dir,unsigned pose)
{
    /* Register the waist across the changing poses, including the two
     * profile frames on the way into the back view. */
    if(pose==4 || pose==5) dir=-dir;
    const uint8_t *p=ballet_frames[pose];
    for(int v=0;v<BALLET_H;v++) {
        int first=*p++, count=*p++;
        int py=y-86+v, px=x+(first-waist[pose])*dir;
        for(int i=0;i<count;i++,px+=dir,p+=3) {
            if(p[2]) dot(px,py,(uint16_t)(p[0]|p[1]<<8),LV_MIN(32u,(unsigned)p[2]));
        }
    }
}

/* Shared pose for both wings. Only the authority advances the visit and
 * steers fish. A song affects swim goals, never a fish's saved position. */
static aquarium_sync_mermaid_t mermaid;
static struct {
    int x16, goal, next_ms, song_in, time_left, remote_age;
    bool leaving, approach;
    int peer_x, peer_phase, peer_vx, peer_x16;
} visit;

static void refresh_mermaid(void)
{
    if(mermaid_label)
        lv_label_set_text(mermaid_label,font ? (mermaid.dir ? "告别" : "召唤") :
                                              (mermaid.dir ? "Leave" : "Call"));
}

static void reset_mermaid(void)
{
    mermaid=(aquarium_sync_mermaid_t){0};
    memset(&visit,0,sizeof(visit));
    refresh_mermaid();
}

bool aquarium_mermaid_active(void) { return root && mermaid.dir; }

void aquarium_mermaid_stats(int *x,int *y,unsigned *song_ms,unsigned *dancers)
{
    *x=mermaid.x; *y=mermaid.y;
    *song_ms=mermaid.song_ms; *dancers=mermaid.dancers;
}

static void mermaid_song(void)
{
    mermaid.song_ms=MERMAID_SONG_MS;
    visit.song_in=11000;
    visit.next_ms=MERMAID_SONG_MS+220;
    /* The remote wing plays its own cue from the pose transition. */
    aquarium_sound_play(AQUARIUM_SFX_SONG);
}

static void mermaid_action(unsigned action,int x)
{
    if(!root) return;
    if(following()) {
        aquarium_link_send_event(AQUARIUM_EVT_MERMAID,action,x,0);
        return;
    }
    if(action==MERMAID_CALL && !mermaid.dir && mermaid_art_data) {
        int side=x>=AQUARIUM_RIGHT_VIEW_X ? -1 : 1;
        mermaid=(aquarium_sync_mermaid_t){.dir=side,.x=side>0 ? -105 : world_w()+105,.y=177};
        visit.x16=mermaid.x*16;
        visit.goal=side>0 ? 430 : world_w()-430;
        visit.time_left=45000;
        visit.next_ms=8400;
        visit.song_in=2400;
        refresh_mermaid();
    } else if(mermaid.dir && !visit.leaving) {
        if(action==MERMAID_SING && mermaid.song_ms<MERMAID_SONG_MS-750) {
            /* A tail can still be tapped while the waist crosses the bezel. */
            int bank=x>=AQUARIUM_RIGHT_VIEW_X ? AQUARIUM_RIGHT_VIEW_X : 0;
            visit.goal=bank+clamp(mermaid.x-bank,126,W-126);
            visit.approach=visit.goal!=mermaid.x;
            if(visit.approach) {
                mermaid.song_ms=0;
                visit.song_in=0;
                visit.next_ms=10000;
            } else mermaid_song();
        } else if(action==MERMAID_GUIDE) {
            int bank=x>=AQUARIUM_RIGHT_VIEW_X ? AQUARIUM_RIGHT_VIEW_X : 0;
            visit.goal=bank+clamp(x-bank,126,W-126);
            mermaid.song_ms=0;
            visit.approach=false;
            visit.song_in=1800;
            visit.next_ms=10000;
        } else if(action==MERMAID_LEAVE) {
            visit.leaving=true;
            mermaid.song_ms=0;
            visit.goal=mermaid.x<world_w()/2 ? -142 : world_w()+142;
        }
    }
}

void aquarium_toggle_mermaid(void)
{
    mermaid_action(mermaid.dir ? MERMAID_LEAVE : MERMAID_CALL,view_x());
}

static int mermaid_height(unsigned phase)
{
    return 183+wave(phase/33)*47/256+wave(phase/7)*7/256;
}

/* Interpolate the display only. Never trigger a song or steer fish on the peer. */
static void receive_mermaid(aquarium_sync_mermaid_t next,bool snap)
{
    if(!mermaid_art_data) next=(aquarium_sync_mermaid_t){0};
    int elapsed=(uint16_t)(next.phase-visit.peer_phase);
    bool tracking=!snap && next.dir && next.dir==mermaid.dir && elapsed>0 && elapsed<=480;
    visit.peer_vx=tracking ? clamp((next.x-visit.peer_x)*1000/elapsed,-350,350) : 0;
    visit.peer_phase=next.phase;
    visit.peer_x=next.x;
    visit.peer_x16=next.x*16;
    if(tracking && abs(mermaid.x-next.x)<48)
        visit.peer_x16+=(mermaid.x-next.x)*4;
    next.x=visit.peer_x16/16;
    mermaid=next;
    visit.remote_age=0;
}

static void predict_mermaid(int dt)
{
    if(!mermaid.dir) return;
    visit.remote_age+=dt;
    if(visit.remote_age>480) { reset_mermaid(); return; }
    mermaid.phase+=dt;
    mermaid.y=mermaid_height(mermaid.phase);
    mermaid.song_ms=LV_MAX(0,(int)mermaid.song_ms-dt);
    if(visit.remote_age<=240) {
        visit.peer_x16+=visit.peer_vx*16*dt/1000;
        mermaid.x=visit.peer_x16/16;
    }
}

static void step_mermaid(int dt)
{
    if(!mermaid.dir) return;
    mermaid.phase+=dt;
    mermaid.dancers=0;
    mermaid.song_ms=LV_MAX(0,(int)mermaid.song_ms-dt);
    if(!visit.leaving && (visit.time_left-=dt)<=0) mermaid_action(MERMAID_LEAVE,0);
    if(!visit.leaving) {
        if((visit.song_in-=dt)<=0 && abs(visit.goal-mermaid.x)<(visit.approach ? 3 : 36)) {
            visit.approach=false;
            mermaid_song();
        }
        if((visit.next_ms-=dt)<=0) {
            visit.goal=mermaid.x<world_w()/2 ? world_w()-385 : 385;
            visit.next_ms=linked ? 12200 : 7800;
        }
    }
    int dx=visit.goal*16-visit.x16;
    if(abs(dx)>16) mermaid.dir=dx>0 ? 1 : -1;
    int speed=visit.leaving ? 350 : clamp(abs(dx)/6,26,224);
    int delta=LV_MIN(abs(dx),(speed*16*dt+500)/1000);
    visit.x16+=dx>0 ? delta : -delta;
    mermaid.x=visit.x16/16;
    mermaid.y=mermaid_height(mermaid.phase);
    if(visit.leaving && abs(dx)<=delta) reset_mermaid();
}

/* Orbit a point ahead of the singer. Slot offsets keep the leaders apart;
 * the small school members continue to follow their own leader. */
static void mermaid_dance(fish_t *f,int slot,int *tx,int *ty)
{
    if(f->size>24 || f->cave_idx>=0 || f->reaction || f->entering || f->sleep_ms ||
       f->shock_ms || f->alert_ms || f->spin_rem || f->eaten_ms || f->pause_ms) return;
    int x=mermaid.x, y=mermaid.y;
    if(abs(x-f->x/16)+abs(y-f->y/16)>590) return;
    unsigned angle=mermaid.phase/23+slot*97u;
    int dx=clamp(x+wave(angle+64)*(190+slot%3*32)/256,74,world_w()-74)-f->x/16;
    int dy=clamp(y+wave(angle)*(95+slot%2*25)/256,87,H-100)-f->y/16;
    if(!f->turn_ms && dx*f->dir < -40) start_turn(f,-f->dir);
    *tx=clamp(dx/2,-74,74);
    *ty=clamp(dy/2,-40,40);
    ++mermaid.dancers;
}

static void mermaid_spark(int x,int y,int radius,unsigned alpha)
{
    for(int i=1-radius;i<radius;i++) {
        unsigned a=(radius-abs(i))*alpha/radius;
        dot(x+i,y,rgb(0xfff5a7),a);
        dot(x,y+i,rgb(0xfffedd),a);
    }
}

int aquarium_mermaid_pose(void)
{
    if(!mermaid.dir || !mermaid_art_data) return -1;
    int elapsed=MERMAID_SONG_MS-mermaid.song_ms;
    /* Three full spins between the 600 ms approach and departure. */
    if(ballet && elapsed>=600 && mermaid.song_ms>600)
        return 6+((elapsed-600)*BALLET_FRAMES/BALLET_SPIN_MS)%BALLET_FRAMES;
    return (mermaid.phase/92)%6;
}

/* Use the same mirrored waist, sway and row spans as the renderer. */
static bool mermaid_hit(int x,int y)
{
    int pose=aquarium_mermaid_pose();
    if(pose<0) return false;
    int dx=(x-mermaid.x)*mermaid.dir,dy=y-mermaid.y;
    if(abs(dx)>172 || abs(dy)>125) return false;
    if(pose<6) {
        const sprite_art_t *art=&mermaid_art[pose];
        int u=dx+art->anchor_x, v=dy+art->anchor_y;
        for(int row=LV_MAX(0,v-6);row<=LV_MIN(art->height-1,v+6);row++)
            for(int col=LV_MAX(0,u-6);col<=LV_MIN(art->width-1,u+6);col++)
                if(art->pixels[(row*art->width+col)*3+2]>=8) return true;
        return false;
    }
    pose-=6;
    int angle=(MERMAID_SONG_MS-mermaid.song_ms-600)*256/BALLET_SPIN_MS;
    dx-=wave(angle)*14/256;
    int u=waist[pose]+((pose==4 || pose==5) ? -dx : dx);
    int v=dy+86-wave(angle*2)*8/256;
    const uint8_t *p=ballet_frames[pose];
    for(int row=0;row<BALLET_H && row<=v+8;row++) {
        int first=*p++,count=*p++;
        if(row>=v-8) for(int i=LV_MAX(0,u-first-8);i<count && i<=u-first+8;i++)
            if(p[i*3+2]>=8) return true;
        p+=3*count;
    }
    return false;
}

static void draw_mermaid(int offset)
{
    int x=mermaid.x-offset, y=mermaid.y, d=mermaid.dir;
    if(!mermaid_art_data || x<-164 || x>=W+164) return;
    int beat=mermaid.phase/6;
    int song=mermaid.song_ms;
    int pose=aquarium_mermaid_pose();
    int elapsed=MERMAID_SONG_MS-song;
    int angle=(elapsed-600)*256/BALLET_SPIN_MS;
    bool dancing=pose>=6;
    if(dancing) {
        int sway=wave(angle)*14/256, rise=wave(angle*2)*8/256;
        draw_ballet(x+d*sway,y+rise,d,pose-6);
    } else {
        const sprite_art_t *art=&mermaid_art[pose];
        draw_sprite(art,x,y,d,art->width,art->height,0,0,0,0);
    }
    int hand=x+d*(dancing ? wave(angle+64)*86/256 : 51);
    int palm=y+(dancing ? wave(angle)*57/256 : -21);
    if(song) {
        int a=clamp(LV_MIN(elapsed,song)/8,0,32);
        int py=palm-14+wave(beat)*2/256;
        solid(hand,py,15,15,0x85fff0,a/5);
        ellipse(hand,py,8,8,rgb(0x35cdbd),rgb(0xfffbd4),a);
        mermaid_spark(hand-2,py-3,6,a);
        for(int k=0;k<3;k++) {
            int age=elapsed-k*530;
            if(age<0) continue;
            age%=1590;
            int u=x+d*(63+age/31)+wave(beat/2+k*71)*5/256;
            int v=y-39-age/26;
            unsigned op=LV_MIN(a,LV_MIN(age,1590-age)/8);
            uint32_t note=k==1 ? 0x9ffff5 : 0xffeb90;
            solid(u,v,4,3,note,op);
            line(u+3,v,u+3,v-11,1,note,op);
            line(u+3,v-11,u+8,v-8,1,note,op);
        }
        for(int i=0;i<12;i++) {
            int p=elapsed/10+i*73;
            mermaid_spark(x+wave(p+64)*105/256,y+wave(p)*65/256,3+(i%5),a);
        }
    }
    rect_t area;
    if(dancing) {
        area=(rect_t){x-130,y-116,x+130,y+116};
    } else {
        /* draw_sprite already tracks the actual mirrored swimming rectangle. */
        const sprite_art_t *a=&mermaid_art[pose];
        int left=x-(d>0 ? a->anchor_x : a->width-1-a->anchor_x);
        area=(rect_t){left,y-a->anchor_y,left+a->width-1,y-a->anchor_y+a->height-1};
        if(song) {
            area.x0=LV_MIN(area.x0,x-130); area.x1=LV_MAX(area.x1,x+130);
            area.y0=LV_MIN(area.y0,y-122); area.y1=LV_MAX(area.y1,y+75);
        }
    }
    if(song) mark(area.x0,area.y0,area.x1,area.y1);
    composite_scene_fg(area,scene_has_mid ? 2u : 1u);
}
