#include "aquarium_link.h"
#include "aquarium_dave.h"
#include "aquarium_sound.h"
#include <string.h>

#ifdef CONFIG_AQUARIUM
#include "os/os_api.h"
#include "system/timer.h"
#include "wifi/wifi_connect.h"
#include "lwip.h"
#include "lwip/sockets.h"
#endif

enum { HELLO = 1, STATE, EVENT, HELLO_SPECIES, STATE_SPECIES, STATE_SHARK,
       HELLO_ROSTER, STATE_ROSTER, STATE_ROSTER_SHARK, HELLO_BONE, STATE_ROSTER_BONE,
       HELLO_ALL, STATE_ALL, STATE_ALL_SHARK, STATE_ALL_BONE,
       HELLO_POSE, STATE_POSE, STATE_POSE_SHARK, STATE_POSE_BONE, HELLO_HUNT, STATE_HUNT, STATE_HUNT_BONE, HELLO_DIVER, HELLO_MERMAID, WITH_MERMAID = 64, WITH_DIVER = 128 };
enum { HEADER = 5, CHECK = 4, STATE_BASE = 34,
       FISH_BYTES = 12, FISH_SPECIES_BYTES = 18, FOOD_BYTES = 6, RIPPLE_BYTES = 7, EVENT_BYTES = 10, SHARK_BYTES = 13, BONE_BYTES = 7, HUNT_BYTES = 5, DIVER_BYTES = 32, MERMAID_BYTES = 10 };
_Static_assert(AQUARIUM_DUAL_FISH < 32, "capture mask fits");
_Static_assert(HEADER+STATE_BASE+FISH_SPECIES_BYTES*AQUARIUM_DUAL_FISH+
               FOOD_BYTES*AQUARIUM_SYNC_FOOD_MAX+RIPPLE_BYTES*AQUARIUM_SYNC_RIPPLE_MAX+CHECK+SHARK_BYTES+2+BONE_BYTES+HUNT_BYTES+DIVER_BYTES+MERMAID_BYTES
               <= AQUARIUM_LINK_PACKET_MAX,"datagram fits");
/* Connection and full fish identity are separate milestones. */
static size_t select_hellos(bool have_peer,bool have_roster,uint8_t out[6])
{
    /* Advertise first, and retry even if a legacy reply arrived first. */
    out[0]=HELLO_ALL; out[1]=HELLO;
    out[2]=HELLO_POSE;
    if(have_peer && have_roster) return 3;
    out[3]=HELLO_SPECIES; out[4]=HELLO_ROSTER; out[5]=HELLO_BONE;
    return 6;
}
static void put8(uint8_t **p, uint8_t v) { *(*p)++=v; }
static void put16(uint8_t **p, uint16_t v) { put8(p,v); put8(p,v>>8); }
static void put32(uint8_t **p, uint32_t v) { put16(p,v); put16(p,v>>16); }
static uint8_t get8(const uint8_t **p) { return *(*p)++; }
static uint16_t get16(const uint8_t **p) { uint16_t v=get8(p); return v|((uint16_t)get8(p)<<8); }
static uint32_t get32(const uint8_t **p) { uint32_t v=get16(p); return v|((uint32_t)get16(p)<<16); }
static uint32_t hash(const uint8_t *p, size_t len)
{
    uint32_t h=2166136261u;
    while(len--) h=(h^*p++)*16777619u;
    return h;
}
static uint8_t *begin(uint8_t *buf, uint8_t type)
{
    memcpy(buf,"AQL1",4);
    buf[4]=type;
    return buf+HEADER;
}
static void finish(uint8_t *buf,uint8_t *end) { put32(&end,hash(buf,(size_t)(end-buf))); }
static bool valid_packet(const uint8_t *buf,size_t len,uint8_t type)
{
    if (!buf || len<HEADER+CHECK || len>AQUARIUM_LINK_PACKET_MAX || memcmp(buf,"AQL1",4) || buf[4]!=type) return false;
    const uint8_t *tail=buf+len-CHECK;
    return get32(&tail)==hash(buf,len-CHECK);
}
static bool has_bone(const aquarium_sync_state_t *s)
{
    return s->species && s->roster && s->bone.age;
}
static bool has_shark(const aquarium_sync_state_t *s)
{
    return s->species && ((s->shark_flags&1u) || s->eaten_mask || (s->hunt && s->school_caught) || has_bone(s));
}
static bool valid_bone(const aquarium_sync_bone_t *bone)
{
    return bone->age>0 && bone->age<AQUARIUM_BONE_MS &&
           (unsigned)bone->x<AQUARIUM_WORLD_W && (unsigned)bone->y<AQUARIUM_H &&
           (bone->dir==1 || bone->dir==-1);
}
static bool valid_shark(const aquarium_sync_state_t *s)
{
    return (!s->hunt || (s->poses && s->school_caught<4096 && s->shark_yaw<=1023 && s->shark_depth<=100)) &&
           !(s->eaten_mask>>s->fish_count) && s->shark_eaten<=(s->catalogue ? AQUARIUM_DUAL_FISH : AQUARIUM_MAX_FISH) &&
           s->shark_x>=-256 && s->shark_x<=AQUARIUM_WORLD_W+256 &&
           s->shark_y>=0 && s->shark_y<=AQUARIUM_H &&
           s->shark_vx>=-256 && s->shark_vx<=256 && s->shark_vy>=-256 && s->shark_vy<=256;
}
static size_t shark_bytes(const aquarium_sync_state_t *s)
{
    return SHARK_BYTES+(s->catalogue ? 2u : 0u)+(s->hunt ? HUNT_BYTES : 0u);
}
static size_t state_size(const aquarium_sync_state_t *s)
{
    if((s->poses && !s->catalogue) || (s->catalogue && !(s->species && s->roster)) ||
       s->fish_count>(s->catalogue ? AQUARIUM_DUAL_FISH : AQUARIUM_MAX_FISH) || s->food_count>AQUARIUM_SYNC_FOOD_MAX ||
       s->ripple_count>AQUARIUM_SYNC_RIPPLE_MAX || s->theme>=AQUARIUM_THEME_COUNT ||
       s->scene_tag>AQUARIUM_SCENE_COUNT ||
       s->luring>1 || s->sfx_id>=AQUARIUM_SFX_COUNT || s->fed>1000000u || s->affinity>1000000u ||
       s->crab_x16>=AQUARIUM_WORLD_W*16 || (s->crab_dir!=1 && s->crab_dir!=-1) ||
       s->puff_ms>3600 || s->clam_ms>6500 ||
       (s->luring && ((unsigned)s->lure_x>=AQUARIUM_WORLD_W || (unsigned)s->lure_y>=AQUARIUM_H))) return 0;
    return HEADER+CHECK+STATE_BASE+s->fish_count*(s->species ? FISH_SPECIES_BYTES : FISH_BYTES)+
           s->food_count*FOOD_BYTES+s->ripple_count*RIPPLE_BYTES+
           (has_shark(s) ? shark_bytes(s) : 0)+(has_bone(s) ? BONE_BYTES : 0);
}
/* Negotiated 18-byte records. Preserve position, velocity, yaw and identity
 * exactly. The six free bits in Y and metadata carry roll in 4-unit steps. */
_Static_assert(AQUARIUM_H*16<=8192 && AQUARIUM_BOND_SLOTS<=64 &&
               AQUARIUM_SPECIES_ID_LIMIT<=32 && AQUARIUM_SYNC_MAX_REACTION<4096,"pose fields");
static bool put_pose(uint8_t **p,const aquarium_sync_fish_t *f,int x)
{
    if((unsigned)x>(AQUARIUM_WORLD_W+2*AQUARIUM_SYNC_EDGE_PAD)*16 ||
       (unsigned)f->y16>=AQUARIUM_H*16 || f->vx < -256 || f->vx>256 ||
       f->vy < -256 || f->vy>256 || f->yaw>1023 || (f->dir!=1 && f->dir!=-1) ||
       f->size<8 || f->size>48 || f->kind>=AQUARIUM_SPECIES_ID_LIMIT ||
       f->individual>=AQUARIUM_BOND_SLOTS || f->reaction>AQUARIUM_SYNC_MAX_REACTION) return false;
    unsigned bank=(unsigned)(f->roll/4+32);
    uint32_t motion=(unsigned)(f->vx+256) | ((unsigned)(f->vy+256)<<10) |
                    ((uint32_t)f->yaw<<20) | ((uint32_t)(f->dir<0)<<30) | ((uint32_t)f->turning<<31);
    uint32_t meta=f->size | (f->kind<<6) | (f->individual<<11) |
                  ((uint32_t)f->reaction<<17) | ((bank>>3)<<29);
    put16(p,x); put16(p,f->y16 | ((bank&7u)<<13));
    put32(p,motion); put32(p,meta);
    put8(p,f->phase); put8(p,f->depth); put8(p,f->pitch);
    put8(p,f->touch_seq); put16(p,f->bond);
    return true;
}

static void get_pose(const uint8_t **p,aquarium_sync_fish_t *f)
{
    f->x16=get16(p);
    unsigned y=get16(p);
    uint32_t motion=get32(p),meta=get32(p);
    f->y16=y&8191u;
    f->vx=(int)(motion&1023u)-256;
    f->vy=(int)((motion>>10)&1023u)-256;
    f->yaw=(motion>>20)&1023u;
    f->dir=(motion&(1u<<30)) ? -1 : 1;
    f->turning=motion>>31;
    f->size=meta&63u; f->kind=(meta>>6)&31u; f->individual=(meta>>11)&63u;
    f->reaction=(meta>>17)&4095u;
    f->roll=((int)((y>>13)|((meta>>29)<<3))-32)*4;
    f->phase=get8(p); f->depth=(int8_t)get8(p); f->pitch=(int8_t)get8(p);
    f->touch_seq=get8(p); f->bond=get16(p);
}

static bool valid_diver(const aquarium_sync_diver_t *d)
{
    return d->state > DAVE_STATE_OFF && d->state <= DAVE_STATE_STEALTH &&
           (d->state<DAVE_STATE_BUBBLE || d->target>0) &&
           d->state != 11 && d->tool < DAVE_TOOL_COUNT && d->frame < 65 &&
           d->radius <= 84 && d->impact_ms <= 600 && d->effect <= DAVE_TOOL_COUNT &&
           d->target <= AQUARIUM_DUAL_FISH+10 && d->x >= 0 && d->x <= AQUARIUM_WORLD_W &&
           d->y >= -160 && d->y <= AQUARIUM_H && d->px >= -512 &&
           d->px <= AQUARIUM_WORLD_W+512 && d->py >= -512 && d->py <= AQUARIUM_H+512 &&
           d->ix >= -256 && d->ix <= AQUARIUM_WORLD_W+256 && d->iy >= -256 && d->iy <= AQUARIUM_H+256;
}

/* Serialize explicitly: identical wire layout on the host and both boards. */
static void put_diver(uint8_t **p, const aquarium_sync_diver_t *d)
{
    put16(p,d->x); put16(p,d->y); put16(p,d->px); put16(p,d->py);
    put32(p,0); /* Reserved coordinates in the original 32-byte layout. */
    put16(p,d->ix); put16(p,d->iy);
    put16(p,d->elapsed); put16(p,d->phase); put16(p,d->impact_ms); put16(p,d->captured);
    /* Legacy wings can still draw the same frame during pursuit.
     * Use the high flag bits to restore the exact move on current wings. */
    unsigned move=d->state>=DAVE_STATE_BUBBLE ? d->state-DAVE_STATE_SURFACE_OUT : 0;
    put8(p,move ? DAVE_STATE_STALK : d->state); put8(p,d->tool); put8(p,d->frame);
    put8(p,(d->flags&31u)|(move<<5));
    put8(p,d->radius); put8(p,d->target); put8(p,d->effect); put8(p,d->badge);
}

static void get_diver(const uint8_t **p, aquarium_sync_diver_t *d)
{
    d->x=get16(p); d->y=get16(p); d->px=get16(p); d->py=get16(p);
    (void)get32(p);
    d->ix=get16(p); d->iy=get16(p);
    d->elapsed=get16(p); d->phase=get16(p); d->impact_ms=get16(p); d->captured=get16(p);
    d->state=get8(p); d->tool=get8(p); d->frame=get8(p); d->flags=get8(p);
    d->radius=get8(p); d->target=get8(p); d->effect=get8(p); d->badge=get8(p);
}

static bool valid_mermaid(const aquarium_sync_mermaid_t *m)
{
    return (m->dir==1 || m->dir==-1) && m->x>=-160 && m->x<=AQUARIUM_WORLD_W+160 &&
           m->y>=0 && m->y<AQUARIUM_H && m->song_ms<=MERMAID_SONG_MS && m->dancers<=AQUARIUM_DUAL_FISH;
}
size_t aquarium_link_encode_state(const aquarium_sync_state_t *s,uint8_t *buf,size_t cap)
{
    if(!s || !buf) return 0;
    size_t n=state_size(s);
    if(!n) return 0;
    if(s->diver.state) {
        if(!s->poses || !valid_diver(&s->diver)) return 0;
        n+=DIVER_BYTES;
    }
    if(s->mermaid.dir) {
        if(!s->poses || !valid_mermaid(&s->mermaid)) return 0;
        n+=MERMAID_BYTES;
    }
    if(n>cap) return 0;
    bool shark=has_shark(s);
    bool bone=has_bone(s);
    if((shark && !valid_shark(s)) || (bone && !valid_bone(&s->bone))) return 0;
    uint8_t type=shark && s->hunt ? (bone ? STATE_HUNT_BONE : STATE_HUNT) :
                 s->poses ? (bone ? STATE_POSE_BONE : shark ? STATE_POSE_SHARK : STATE_POSE) :
                 s->catalogue ? (bone ? STATE_ALL_BONE : shark ? STATE_ALL_SHARK : STATE_ALL) :
                 bone ? STATE_ROSTER_BONE : s->roster ? (shark ? STATE_ROSTER_SHARK : STATE_ROSTER) :
                 shark ? STATE_SHARK : s->species ? STATE_SPECIES : STATE;
    if(s->diver.state) type|=WITH_DIVER;
    if(s->mermaid.dir) type|=WITH_MERMAID;
    uint8_t *p=begin(buf,type);
    put32(&p,s->seq); put32(&p,s->clock_ms); put32(&p,s->fed); put32(&p,s->affinity);
    /* Tags 0..15 keep the old packet layout. Theme only needs bits 0..2. */
    _Static_assert(AQUARIUM_THEME_COUNT<=8 && AQUARIUM_SCENE_COUNT<=31,"scene packet capacity");
    put8(&p,(uint8_t)(s->theme|((s->scene_tag&15u)<<4)|((s->scene_tag&16u)>>1)));
    put8(&p,s->fish_count); put8(&p,s->food_count); put8(&p,s->ripple_count);
    put8(&p,s->luring); put8(&p,s->sfx_seq); put8(&p,s->sfx_id);
    put16(&p,s->lure_x); put16(&p,s->lure_y); put16(&p,s->crab_x16); put8(&p,s->crab_dir);
    put16(&p,s->puff_ms); put16(&p,s->clam_ms);
    for(unsigned i=0;i<s->fish_count;++i) {
        const aquarium_sync_fish_t *f=&s->fish[i];
        int x=f->x16, kind=f->kind;
        if(s->species) x+=AQUARIUM_SYNC_EDGE_PAD*16;
        else {
            if(x<0) x=0;
            if(x>=AQUARIUM_WORLD_W*16) x=AQUARIUM_WORLD_W*16-1;
            if(kind>=7) kind%=6;
        }
        if(s->poses) {
            if(!put_pose(&p,f,x)) return 0;
            continue;
        }
        put16(&p,x); put16(&p,f->y16); put16(&p,f->vx); put16(&p,f->vy);
        put8(&p,f->size); put8(&p,kind); put8(&p,f->dir); put8(&p,f->phase);
        if(s->species) {
            put16(&p,f->bond); put16(&p,f->reaction);
            put8(&p,f->individual); put8(&p,f->touch_seq);
        }
    }
    for(unsigned i=0;i<s->food_count;++i) {
        put16(&p,s->food[i].x16); put16(&p,s->food[i].y16); put16(&p,s->food[i].age);
    }
    for(unsigned i=0;i<s->ripple_count;++i) {
        put16(&p,s->ripples[i].x); put16(&p,s->ripples[i].y); put16(&p,s->ripples[i].age); put8(&p,s->ripples[i].scare);
    }
    if(shark) {
        if(s->catalogue) put32(&p,s->eaten_mask);
        else put16(&p,s->eaten_mask);
        put8(&p,s->shark_flags); put8(&p,s->shark_phase);
        put16(&p,s->shark_x); put16(&p,s->shark_y); put16(&p,s->shark_vx); put16(&p,s->shark_vy);
        put8(&p,s->shark_eaten);
        if(s->hunt) {
            put16(&p,s->school_caught); put16(&p,s->shark_yaw); put8(&p,s->shark_depth);
        }
    }
    if(bone) {
        put16(&p,s->bone.x); put16(&p,s->bone.y);
        put16(&p,s->bone.age); put8(&p,s->bone.dir);
    }
    if(s->diver.state) put_diver(&p,&s->diver);
    if(s->mermaid.dir) {
        const aquarium_sync_mermaid_t *m=&s->mermaid;
        put16(&p,m->x); put16(&p,m->y); put16(&p,m->phase); put16(&p,m->song_ms);
        put8(&p,m->dir); put8(&p,m->dancers);
    }
    finish(buf,p);
    return n;
}
bool aquarium_link_decode_state(const uint8_t *buf,size_t len,aquarium_sync_state_t *s)
{
    if (!s || !buf || len<HEADER+CHECK+STATE_BASE) return false;
    const bool diver=(buf[4]&WITH_DIVER)!=0;
    const bool mermaid=(buf[4]&WITH_MERMAID)!=0;
    const uint8_t type=buf[4]&~(WITH_DIVER|WITH_MERMAID);
    const bool hunt=type==STATE_HUNT || type==STATE_HUNT_BONE;
    const bool poses=hunt || type==STATE_POSE || type==STATE_POSE_SHARK || type==STATE_POSE_BONE;
    if(!poses && type!=STATE && type!=STATE_SPECIES && type!=STATE_SHARK &&
       type!=STATE_ROSTER && type!=STATE_ROSTER_SHARK && type!=STATE_ROSTER_BONE &&
       type!=STATE_ALL && type!=STATE_ALL_SHARK && type!=STATE_ALL_BONE) return false;
    if(((diver || mermaid) && !poses) || !valid_packet(buf,len,buf[4])) return false;
    const bool catalogue=poses || type==STATE_ALL || type==STATE_ALL_SHARK || type==STATE_ALL_BONE;
    const bool bone=type==STATE_HUNT_BONE || type==STATE_POSE_BONE || type==STATE_ROSTER_BONE || type==STATE_ALL_BONE;
    const bool shark=hunt || type==STATE_POSE_SHARK || type==STATE_ALL_SHARK || type==STATE_SHARK || type==STATE_ROSTER_SHARK || bone;
    const bool roster=catalogue || type==STATE_ROSTER || type==STATE_ROSTER_SHARK || bone;
    const bool species=type!=STATE;
    const uint8_t *p=buf+HEADER;
    memset(s,0,sizeof(*s));
    s->species=species;
    s->roster=roster;
    s->catalogue=catalogue; s->poses=poses; s->hunt=hunt;
    s->seq=get32(&p); s->clock_ms=get32(&p); s->fed=get32(&p); s->affinity=get32(&p);
    uint8_t tb=get8(&p);
    s->theme=tb&7u; s->scene_tag=(tb>>4)|((tb&8u)<<1);
    s->fish_count=get8(&p); s->food_count=get8(&p); s->ripple_count=get8(&p);
    s->luring=get8(&p); s->sfx_seq=get8(&p); s->sfx_id=get8(&p);
    s->lure_x=(int16_t)get16(&p); s->lure_y=(int16_t)get16(&p); s->crab_x16=get16(&p); s->crab_dir=(int8_t)get8(&p);
    s->puff_ms=get16(&p); s->clam_ms=get16(&p);
    size_t base=state_size(s);
    if(!base || base+(shark ? shark_bytes(s) : 0)+(bone ? BONE_BYTES : 0)+(diver ? DIVER_BYTES : 0)+(mermaid ? MERMAID_BYTES : 0)!=len) return false;
    uint64_t ids=0;
    for(unsigned i=0;i<s->fish_count;++i) {
        aquarium_sync_fish_t *f=&s->fish[i];
        if(poses) get_pose(&p,f);
        else {
            f->x16=get16(&p); f->y16=(int16_t)get16(&p); f->vx=(int16_t)get16(&p); f->vy=(int16_t)get16(&p);
            f->size=get8(&p); f->kind=get8(&p); f->dir=(int8_t)get8(&p); f->phase=get8(&p);
        }
        if((unsigned)f->y16>=AQUARIUM_H*16 || f->size<8 || f->size>48 ||
           (f->dir!=-1 && f->dir!=1) || f->vx<-256 || f->vx>256 || f->vy<-256 || f->vy>256) return false;
        if(species) {
            if(f->x16>(AQUARIUM_WORLD_W+2*AQUARIUM_SYNC_EDGE_PAD)*16) return false;
            f->x16-=AQUARIUM_SYNC_EDGE_PAD*16;
            if(!poses) {
                f->bond=get16(&p); f->reaction=get16(&p);
                f->individual=get8(&p); f->touch_seq=get8(&p);
            }
            if(f->individual>=(roster ? AQUARIUM_BOND_SLOTS : AQUARIUM_INDIVIDUAL_COUNT) ||
               f->kind>=AQUARIUM_SPECIES_ID_LIMIT ||
               (f->individual<AQUARIUM_INDIVIDUAL_COUNT &&
                f->kind!=(f->individual>=AQUARIUM_SPECIES_ID_LIMIT ? 2 : f->individual)) ||
               f->reaction>AQUARIUM_SYNC_MAX_REACTION || (ids&(UINT64_C(1)<<f->individual))) return false;
            ids|=UINT64_C(1)<<f->individual;
        } else {
            if(f->x16>=AQUARIUM_WORLD_W*16 || f->kind>6) return false;
            f->individual=i;
            if(f->kind==6) f->reaction=s->puff_ms;
        }
    }
    for(unsigned i=0;i<s->food_count;++i) {
        aquarium_sync_food_t *f=&s->food[i];
        f->x16=get16(&p); f->y16=(int16_t)get16(&p); f->age=get16(&p);
        if(f->x16>=AQUARIUM_WORLD_W*16 || (unsigned)f->y16>=AQUARIUM_H*16 || f->age>8500u) return false;
    }
    for(unsigned i=0;i<s->ripple_count;++i) {
        aquarium_sync_ripple_t *r=&s->ripples[i];
        r->x=get16(&p); r->y=(int16_t)get16(&p); r->age=get16(&p); r->scare=get8(&p);
        if(r->x>=AQUARIUM_WORLD_W || (unsigned)r->y>=AQUARIUM_H || r->age>660u || r->scare>1) return false;
    }
    if(shark) {
        s->eaten_mask=s->catalogue ? get32(&p) : get16(&p); s->shark_flags=get8(&p); s->shark_phase=get8(&p);
        s->shark_x=(int16_t)get16(&p); s->shark_y=(int16_t)get16(&p);
        s->shark_vx=(int16_t)get16(&p); s->shark_vy=(int16_t)get16(&p);
        s->shark_eaten=get8(&p);
        if(hunt) {
            s->school_caught=get16(&p); s->shark_yaw=get16(&p); s->shark_depth=get8(&p);
        }
        if(!valid_shark(s)) return false;
    }
    if(bone) {
        s->bone.x=(int16_t)get16(&p); s->bone.y=(int16_t)get16(&p);
        s->bone.age=get16(&p); s->bone.dir=(int8_t)get8(&p);
        if(!valid_bone(&s->bone)) return false;
    }
    if(diver) {
        get_diver(&p,&s->diver);
        /* A previous master can still send the retired action. Keep the
         * rest of the world in sync and show an idle diver for that pose. */
        aquarium_sync_diver_t *d=&s->diver;
        unsigned move=d->flags>>5;
        if(move && (move>3 || d->state!=DAVE_STATE_STALK)) return false;
        if(move) d->state=DAVE_STATE_SURFACE_OUT+move;
        d->flags &= 29u;
        if(d->tool==4 || d->state==11) {
            d->tool=DAVE_TOOL_HARPOON; d->state=DAVE_STATE_PATROL;
            d->frame=31; d->badge=0;
        }
        if(!valid_diver(d)) return false;
    }
    if(mermaid) {
        aquarium_sync_mermaid_t *m=&s->mermaid;
        m->x=get16(&p); m->y=get16(&p); m->phase=get16(&p); m->song_ms=get16(&p);
        m->dir=(int8_t)get8(&p); m->dancers=get8(&p);
        if(!valid_mermaid(m)) return false;
    }
    return !shark || has_shark(s);
}
static bool valid_event(const aquarium_sync_event_t *e)
{
    return e->kind>=AQUARIUM_EVT_FEED && e->kind<=AQUARIUM_EVT_MERMAID &&
           e->world_x<AQUARIUM_WORLD_W && (unsigned)e->y<AQUARIUM_H &&
           (e->kind==AQUARIUM_EVT_BRIGHTNESS ? e->arg>=AQUARIUM_MIN_BRIGHTNESS && e->arg<=AQUARIUM_MAX_BRIGHTNESS :
            e->kind==AQUARIUM_EVT_MERMAID ? e->arg<=MERMAID_LEAVE :
            e->kind==AQUARIUM_EVT_LURE ? e->arg<=1 :
            e->kind==AQUARIUM_EVT_TAP ? e->arg<=AQUARIUM_BOND_SLOTS+1 :
            e->kind==AQUARIUM_EVT_QUANTITY ? (e->arg&127)<AQUARIUM_SPECIES_ID_LIMIT :
            e->kind==AQUARIUM_EVT_SCENE ? e->arg<=AQUARIUM_SCENE_COUNT : e->arg==0);
}
size_t aquarium_link_encode_event(const aquarium_sync_event_t *e,uint8_t *buf,size_t cap)
{
    const size_t n=HEADER+EVENT_BYTES+CHECK;
    if(!e || !buf || cap<n || !valid_event(e)) return 0;
    uint8_t *p=begin(buf,EVENT);
    put32(&p,e->seq); put8(&p,e->kind); put8(&p,e->arg); put16(&p,e->world_x); put16(&p,e->y);
    finish(buf,p);
    return n;
}
bool aquarium_link_decode_event(const uint8_t *buf,size_t len,aquarium_sync_event_t *e)
{
    if(!e || len!=HEADER+EVENT_BYTES+CHECK || !valid_packet(buf,len,EVENT)) return false;
    const uint8_t *p=buf+HEADER;
    e->seq=get32(&p); e->kind=get8(&p); e->arg=get8(&p); e->world_x=get16(&p); e->y=(int16_t)get16(&p);
    return valid_event(e);
}

/* The UI never calls Wi-Fi or sockets; the mailbox lock only protects copies. */
enum { EVENT_QUEUE = 12 };
typedef struct { aquarium_sync_event_t items[EVENT_QUEUE]; unsigned first, count; } event_queue_t;
static struct {
    aquarium_role_t role;
    unsigned generation;
    bool connected, rx_fresh, have_tx, have_event_seq, peer_species, peer_roster, peer_bone, peer_catalogue, peer_poses, peer_hunt, peer_diver, peer_mermaid;
    uint32_t event_seq, last_event_seq, local_light_seq;
    bool local_light;
    aquarium_sync_state_t rx, tx;
    event_queue_t rx_events, tx_events;
} link;
#ifdef CONFIG_AQUARIUM
static OS_MUTEX link_mutex;
static bool worker_started, mutex_ready;
static void lock(void) { if(mutex_ready) os_mutex_pend(&link_mutex,0); }
static void unlock(void) { if(mutex_ready) os_mutex_post(&link_mutex); }
#else
static void lock(void) {}
static void unlock(void) {}
#endif
static bool push(event_queue_t *q,aquarium_sync_event_t e)
{
    if((e.kind==AQUARIUM_EVT_LURE || e.kind==AQUARIUM_EVT_BRIGHTNESS) && q->count) {
        unsigned i=(q->first+q->count-1)%EVENT_QUEUE;
        if(q->items[i].kind==e.kind) { q->items[i]=e; return true; }
    }
    if(q->count==EVENT_QUEUE) return false;
    q->items[(q->first+q->count++)%EVENT_QUEUE]=e;
    return true;
}
static bool pop(event_queue_t *q,aquarium_sync_event_t *e)
{
    if(!q->count) return false;
    *e=q->items[q->first];
    q->first=(q->first+1)%EVENT_QUEUE;
    --q->count;
    return true;
}
static void set_connected(bool connected)
{
    if(link.connected==connected) return;
    link.connected=connected;
    if(!connected) {
        link.peer_species=link.peer_roster=link.peer_bone=link.peer_catalogue=link.peer_poses=link.peer_hunt=link.peer_diver=link.peer_mermaid=false;
        link.rx_fresh=link.have_tx=link.have_event_seq=false;
        link.local_light=false;
        link.rx_events.count=link.tx_events.count=0;
    }
}
static bool accept_event(aquarium_sync_event_t e)
{
    /* Only a manual slider event can travel from left to right. */
    if(link.role==AQUARIUM_ROLE_RIGHT && (e.kind!=AQUARIUM_EVT_BRIGHTNESS || e.world_x!=0)) return false;
    if((link.role==AQUARIUM_ROLE_LEFT && e.world_x<AQUARIUM_RIGHT_VIEW_X) ||
       (link.have_event_seq && (int32_t)(e.seq-link.last_event_seq)<=0) ||
       !push(&link.rx_events,e)) return false;
    /* Lamport time. A slider change made after receiving a peer event
     * always wins over it, even if the UI has not drained the queue yet. */
    if((int32_t)(e.seq-link.event_seq)>0) link.event_seq=e.seq;
    link.last_event_seq=e.seq;
    link.have_event_seq=true;
    return true;
}
aquarium_role_t aquarium_link_role(void)
{
    lock(); aquarium_role_t role=link.role; unlock(); return role;
}
bool aquarium_link_is_connected(void)
{
    lock(); bool connected=link.connected; unlock(); return connected;
}
bool aquarium_link_has_species(void)
{
    lock(); bool supported=link.connected && link.peer_species; unlock(); return supported;
}
bool aquarium_link_has_roster(void)
{
    lock(); bool supported=link.connected && link.peer_roster; unlock(); return supported;
}
bool aquarium_link_has_diver(void)
{
    lock(); bool supported=link.connected && link.peer_diver; unlock(); return supported;
}
bool aquarium_link_has_hunt(void)
{
    lock(); bool supported=link.connected && link.peer_hunt; unlock(); return supported;
}
bool aquarium_link_has_catalogue(void)
{
    lock(); bool supported=link.connected && link.peer_catalogue; unlock(); return supported;
}
void aquarium_link_publish_state(const aquarium_sync_state_t *s)
{
    lock();
    if(link.role==AQUARIUM_ROLE_LEFT && link.connected) {
        link.tx=*s;
        link.tx.poses=s->catalogue && link.peer_poses;
        link.tx.hunt=link.tx.poses && link.peer_hunt;
        if(!link.peer_diver || !link.tx.poses) link.tx.diver.state=0;
        if(!link.peer_mermaid || !link.tx.poses) link.tx.mermaid.dir=0;
        link.have_tx=true;
    }
    unlock();
}
bool aquarium_link_take_state(aquarium_sync_state_t *out)
{
    lock();
    bool fresh=link.role==AQUARIUM_ROLE_RIGHT && link.connected && link.rx_fresh;
    if(fresh) { *out=link.rx; link.rx_fresh=false; }
    unlock(); return fresh;
}
void aquarium_link_send_event(uint8_t kind,uint8_t arg,uint16_t x,int16_t y)
{
    lock();
    aquarium_sync_event_t e={++link.event_seq,kind,arg,x,y};
    if(kind==AQUARIUM_EVT_BRIGHTNESS) e.y=1; /* ordered slider, legacy peers use 0 */
    if(link.connected && (link.role==AQUARIUM_ROLE_RIGHT || kind==AQUARIUM_EVT_BRIGHTNESS) &&
       valid_event(&e) && push(&link.tx_events,e) && kind==AQUARIUM_EVT_BRIGHTNESS) {
        link.local_light=true;
        link.local_light_seq=e.seq;
    }
    unlock();
}
bool aquarium_link_pop_event(aquarium_sync_event_t *out)
{
    lock();
    while(link.connected && pop(&link.rx_events,out)) {
        if(out->kind==AQUARIUM_EVT_BRIGHTNESS && out->y==1 && link.local_light) {
            int32_t delta=(int32_t)(out->seq-link.local_light_seq);
            /* Concurrent edits converge on the left value at equal time. */
            if(delta<0 || (delta==0 && link.role==AQUARIUM_ROLE_LEFT)) continue;
        }
        unlock();
        return true;
    }
    unlock();
    return false;
}

#ifdef CONFIG_AQUARIUM
enum { LINK_PORT=45201, RX_TIMEOUT=20, RETRY_MS=6000 };
static char ssid[]="AquariumTank", password[]="12345678";
static struct lan_setting ap_lan={
    .WIRELESS_IP_ADDR0=192,.WIRELESS_IP_ADDR1=168,.WIRELESS_IP_ADDR2=4,.WIRELESS_IP_ADDR3=1,
    .WIRELESS_NETMASK0=255,.WIRELESS_NETMASK1=255,.WIRELESS_NETMASK2=255,
    .WIRELESS_GATEWAY0=192,.WIRELESS_GATEWAY1=168,.WIRELESS_GATEWAY2=4,.WIRELESS_GATEWAY3=1,
    .SERVER_IPADDR1=192,.SERVER_IPADDR2=168,.SERVER_IPADDR3=4,.SERVER_IPADDR4=1,
    .CLIENT_IPADDR1=192,.CLIENT_IPADDR2=168,.CLIENT_IPADDR3=4,.CLIENT_IPADDR4=2,
    .SUB_NET_MASK1=255,.SUB_NET_MASK2=255,.SUB_NET_MASK3=255
};
static aquarium_role_t radio_role;
static bool radio_ready, config_failed;

static int wifi_event(void *context,enum WIFI_EVENT event)
{
    (void)context;
    lock(); aquarium_role_t role=radio_role; unlock();
    if(event==WIFI_EVENT_MODULE_INIT && role!=AQUARIUM_ROLE_SOLO) {
        struct wifi_store_info profile={0};
        profile.mode=role==AQUARIUM_ROLE_LEFT ? AP_MODE : STA_MODE;
        int index=profile.mode-STA_MODE;
        memcpy(profile.ssid[index],ssid,sizeof(ssid));
        memcpy(profile.pwd[index],password,sizeof(password));
        if(role==AQUARIUM_ROLE_LEFT) net_set_lan_info(&ap_lan);
        else { wifi_set_sta_connect_best_ssid(0); wifi_set_sta_connect_timeout(5); wifi_set_connect_sta_block(0); }
        bool failed=wifi_set_default_mode(&profile,1,0)!=0;
        lock(); config_failed=failed; unlock();
    } else {
        lock();
        if((role==AQUARIUM_ROLE_LEFT && event==WIFI_EVENT_AP_START) ||
           (role==AQUARIUM_ROLE_RIGHT && event==WIFI_EVENT_STA_NETWORK_STACK_DHCP_SUCC)) radio_ready=true;
        if(event==WIFI_EVENT_AP_STOP || event==WIFI_EVENT_MODULE_STOP || event==WIFI_EVENT_MODULE_START_ERR ||
           event==WIFI_EVENT_STA_DISCONNECT || event==WIFI_EVENT_STA_STOP ||
           event==WIFI_EVENT_STA_CONNECT_TIMEOUT_NOT_FOUND_SSID || event==WIFI_EVENT_STA_CONNECT_ASSOCIAT_FAIL) radio_ready=false;
        unlock();
    }
    return 0;
}
static bool same_peer(const struct sockaddr_in *a,const struct sockaddr_in *b)
{
    return a->sin_addr.s_addr==b->sin_addr.s_addr && a->sin_port==b->sin_port;
}
static int open_udp(bool master)
{
    int fd=lwip_socket(AF_INET,SOCK_DGRAM,0), timeout=RX_TIMEOUT;
    if(fd<0) return -1;
    struct sockaddr_in local={0};
    local.sin_family=AF_INET;
    local.sin_port=htons(LINK_PORT);
    local.sin_addr.s_addr=inet_addr("192.168.4.1");
    if(lwip_setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))<0 ||
       (master && lwip_bind(fd,(struct sockaddr *)&local,sizeof(local))<0)) {
        lwip_close(fd); return -1;
    }
    return fd;
}
static void send_packet(int fd,const struct sockaddr_in *peer,const uint8_t *buf,size_t len)
{
    if(len) lwip_sendto(fd,buf,len,0,(const struct sockaddr *)peer,sizeof(*peer));
}

static void fit_legacy_roster(aquarium_sync_state_t *s)
{
    if(s->roster) return;
    /* Older mirrors expect fifteen slots. Pad empty slots with small fish in the bezel gap. */
    if(s->fish_count!=AQUARIUM_LEGACY_DUAL_FISH) s->species=false;
    for(unsigned i=0;i<s->fish_count;++i)
        if(s->fish[i].individual>=AQUARIUM_INDIVIDUAL_COUNT) s->species=false;
    for(unsigned i=s->fish_count;i<AQUARIUM_LEGACY_DUAL_FISH;++i)
        s->fish[i]=(aquarium_sync_fish_t){.x16=(AQUARIUM_W+AQUARIUM_BEZEL_PX/2)*16,
                                       .y16=80*16,.kind=2,.size=8,.dir=1};
    s->fish_count=AQUARIUM_LEGACY_DUAL_FISH;
}
static void link_worker_task(void *unused)
{
    (void)unused;
    aquarium_sync_state_t state;
    uint8_t buf[AQUARIUM_LINK_PACKET_MAX+1];
    int fd=-1;
    unsigned generation=0;
    uint32_t last_peer=0, last_send=0, retry=0, last_state_seq=0;
    bool have_peer=false, have_state_seq=false, have_roster=false;
    struct sockaddr_in peer={0}, master={0};
    master.sin_family=AF_INET; master.sin_port=htons(LINK_PORT); master.sin_addr.s_addr=inet_addr("192.168.4.1");
    for(;;) {
        uint32_t now=sys_timer_get_ms();
        lock();
        aquarium_role_t role=link.role;
        unsigned wanted=link.generation;
        bool ready=radio_ready && !config_failed;
        unlock();
        if(wanted!=generation) {
            if(fd>=0) { lwip_close(fd); fd=-1; }
            if(wifi_is_on()) wifi_off();
            for(unsigned i=0;i<100 && wifi_is_on();++i) os_time_dly(1);
            if(wifi_is_on()) { os_time_dly(10); continue; }
            generation=wanted;
            have_peer=have_state_seq=have_roster=false;
            lock(); radio_role=role; radio_ready=config_failed=false; unlock();
            printf("[AquariumLink] role=%d\n",(int)role);
            if(role!=AQUARIUM_ROLE_SOLO) {
                wifi_set_event_callback(wifi_event);
                wifi_on();
            }
            retry=sys_timer_get_ms();
            continue;
        }
        if(role==AQUARIUM_ROLE_SOLO) { os_time_dly(10); continue; }
        bool left=role==AQUARIUM_ROLE_LEFT;
        if(!ready) {
            if(fd>=0) { lwip_close(fd); fd=-1; }
            if(now-retry>=RETRY_MS) {
                retry=now;
                if(!wifi_is_on()) wifi_on();
                else if(!left) wifi_enter_sta_mode(ssid,password);
            }
        } else if(fd<0) {
            fd=open_udp(left);
            if(fd>=0) {
                printf("[AquariumLink] %s\n",left ? "AP ready 192.168.4.1:45201" : "STA connected");
                last_send=now-250u;
            }
        }
        if(have_peer && now-last_peer>AQUARIUM_LINK_TIMEOUT_MS) {
            have_peer=have_state_seq=have_roster=false;
            lock(); if(link.generation==generation) set_connected(false); unlock();
            printf("[AquariumLink] %s timeout\n",left ? "peer" : "master");
        }
        if(fd<0) { os_time_dly(2); continue; }
        if(left && have_peer && now-last_send>=33u) {
            lock();
            bool available=link.generation==generation && link.have_tx;
            if(available) {
                state=link.tx; state.species=link.peer_species; state.roster=link.peer_roster;
                if(!link.peer_bone) state.bone.age=0;
            }
            unlock();
            if(available) {
                fit_legacy_roster(&state);
                send_packet(fd,&peer,buf,aquarium_link_encode_state(&state,buf,sizeof(buf)));
            }
            last_send=now;
        } else if(!left) {
            if(now-last_send>=(have_peer ? 500u : 250u)) {
                /* Keep sending all old hellos so older masters still pair. */
                finish(buf,begin(buf,HELLO_MERMAID));
                send_packet(fd,&master,buf,HEADER+CHECK);
                finish(buf,begin(buf,HELLO_DIVER));
                send_packet(fd,&master,buf,HEADER+CHECK);
                finish(buf,begin(buf,HELLO_HUNT));
                send_packet(fd,&master,buf,HEADER+CHECK);
                uint8_t kinds[6];
                size_t count=select_hellos(have_peer,have_roster,kinds);
                for(size_t i=0;i<count;++i) {
                    finish(buf,begin(buf,kinds[i]));
                    send_packet(fd,&master,buf,HEADER+CHECK);
                }
                last_send=now;
            }
        }
        const struct sockaddr_in *partner=left ? &peer : &master;
        if(have_peer) {
            for(unsigned i=0;i<EVENT_QUEUE;++i) {
                aquarium_sync_event_t e;
                lock(); bool pending=link.generation==generation && pop(&link.tx_events,&e); unlock();
                if(!pending) break;
                size_t n=aquarium_link_encode_event(&e,buf,sizeof(buf));
                send_packet(fd,partner,buf,n);
                if(e.kind!=AQUARIUM_EVT_LURE || !e.arg) send_packet(fd,partner,buf,n);
            }
        }
        struct sockaddr_in src={0};
        socklen_t from=sizeof(src);
        int n=lwip_recvfrom(fd,buf,sizeof(buf),0,(struct sockaddr *)&src,&from);
        if(n<=0 || from!=sizeof(src)) continue;
        now=sys_timer_get_ms();
        if(n==HEADER+EVENT_BYTES+CHECK && have_peer && same_peer(partner,&src)) {
            aquarium_sync_event_t e;
            if(aquarium_link_decode_event(buf,(size_t)n,&e)) {
                lock();
                if(link.generation==generation && accept_event(e) && left) last_peer=now;
                unlock();
            }
            continue;
        }
        if(left) {
            if(have_peer && !same_peer(&peer,&src)) continue;
            bool mermaid=n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_MERMAID);
            bool diver=mermaid || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_DIVER));
            bool hunt=diver || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_HUNT));
            bool poses=hunt || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_POSE));
            bool catalogue=poses || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_ALL));
            bool bone=catalogue || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_BONE));
            bool roster=bone || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_ROSTER));
            bool extended=roster || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO_SPECIES));
            if(extended || (n==HEADER+CHECK && valid_packet(buf,(size_t)n,HELLO))) {
                bool new_peer=!have_peer;
                peer=src; have_peer=true; last_peer=now;
                lock();
                if(link.generation==generation) {
                    link.peer_species|=extended;
                    link.peer_roster|=roster;
                    link.peer_bone|=bone;
                    link.peer_catalogue|=catalogue;
                    link.peer_poses|=poses;
                    link.peer_hunt|=hunt;
                    link.peer_diver|=diver;
                    link.peer_mermaid|=mermaid;
                    set_connected(true);
                }
                unlock();
                if(new_peer) printf("[AquariumLink] peer linked\n");
            }
        } else if(same_peer(&master,&src) && aquarium_link_decode_state(buf,(size_t)n,&state) &&
                  (state.roster || state.fish_count==AQUARIUM_LEGACY_DUAL_FISH) &&
                  (!have_state_seq || (int32_t)(state.seq-last_state_seq)>0)) {
            if(!have_peer || (!have_roster && state.roster))
                printf("[AquariumLink] peer linked species=%d roster=%d\n",state.species,state.roster);
            have_roster=state.roster;
            have_peer=have_state_seq=true; last_state_seq=state.seq; last_peer=now;
            lock();
            if(link.generation==generation) {
                link.rx=state; link.rx_fresh=true; link.peer_species=state.species;
                link.peer_roster=state.roster; set_connected(true);
            }
            unlock();
        }
    }
}
#endif

void aquarium_link_set_role(aquarium_role_t role)
{
    if((unsigned)role>=AQUARIUM_ROLE_COUNT) return;
#ifdef CONFIG_AQUARIUM
    if(role!=AQUARIUM_ROLE_SOLO && !mutex_ready) {
        if(os_mutex_create(&link_mutex)!=0) return;
        mutex_ready=true;
    }
#endif
    lock();
    if(link.role!=role) {
        set_connected(false);
        ++link.generation;
        link.role=role;
    }
    unlock();
#ifdef CONFIG_AQUARIUM
    if(role!=AQUARIUM_ROLE_SOLO && !worker_started) {
        if(thread_fork("aquarium_link",12,2048,0,NULL,link_worker_task,NULL)==0) worker_started=true;
        else printf("[AquariumLink] cannot start worker\n");
    }
#endif
}
void aquarium_link_init(aquarium_role_t role) { aquarium_link_set_role(role); }
void aquarium_link_shutdown(void) { aquarium_link_set_role(AQUARIUM_ROLE_SOLO); }
#ifndef CONFIG_AQUARIUM
size_t aquarium_link_test_hellos(bool have_peer,bool have_roster,uint8_t out[6])
{
    return select_hellos(have_peer,have_roster,out);
}
void aquarium_link_test_reset(void) { memset(&link,0,sizeof(link)); }
void aquarium_link_test_set_catalogue(bool enabled) { link.peer_catalogue=link.peer_poses=link.peer_hunt=link.peer_diver=link.peer_mermaid=enabled; }
void aquarium_link_test_set_connected(bool connected)
{
    set_connected(connected && link.role!=AQUARIUM_ROLE_SOLO);
    link.peer_species=link.peer_roster=link.connected;
}
bool aquarium_link_test_inject_state_packet(const uint8_t *buf,size_t len)
{
    aquarium_sync_state_t s;
    if(!link.connected || link.role!=AQUARIUM_ROLE_RIGHT || !aquarium_link_decode_state(buf,len,&s) ||
       (!s.roster && s.fish_count!=AQUARIUM_LEGACY_DUAL_FISH)) return false;
    link.rx=s; link.rx_fresh=true; link.peer_species=s.species; link.peer_roster=s.roster; return true;
}
bool aquarium_link_test_inject_event_packet(const uint8_t *buf,size_t len)
{
    aquarium_sync_event_t e;
    return link.connected && aquarium_link_decode_event(buf,len,&e) && accept_event(e);
}
size_t aquarium_link_test_pop_tx_state_packet(uint8_t *buf,size_t cap)
{
    if(!link.have_tx) return 0;
    size_t n=aquarium_link_encode_state(&link.tx,buf,cap);
    if(n) link.have_tx=false;
    return n;
}
size_t aquarium_link_test_pop_tx_event_packet(uint8_t *buf,size_t cap)
{
    aquarium_sync_event_t e;
    return pop(&link.tx_events,&e) ? aquarium_link_encode_event(&e,buf,cap) : 0;
}
#endif
