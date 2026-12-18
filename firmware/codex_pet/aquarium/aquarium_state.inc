/* 与 aquarium_ui.c 共用内部状态，保持单一编译单元。 */
static void local_profile(unsigned *out_fed,unsigned *out_affinity,unsigned *out_theme,bool *out_muted,int *out_role)
{
    *out_fed=saved_local_valid ? saved_fed : fed;
    *out_affinity=saved_local_valid ? saved_affinity : affinity;
    *out_theme=saved_local_valid ? saved_theme : theme;
    *out_muted=aquarium_sound_is_muted();
    *out_role=role;
}

#ifndef CONFIG_AQUARIUM
enum { CFG_AQUARIUM_STATE_A=32, CFG_AQUARIUM_STATE_B=33 };
extern int aquarium_test_vm_read(uint16_t key,void *data,uint16_t size);
extern int aquarium_test_vm_write(uint16_t key,const void *data,uint16_t size);
#define syscfg_read aquarium_test_vm_read
#define syscfg_write aquarium_test_vm_write
#endif
static const uint16_t state_keys[]={CFG_AQUARIUM_STATE_A,CFG_AQUARIUM_STATE_B};
enum {
    PROFILE_V4_WORDS = 8+AQUARIUM_INDIVIDUAL_COUNT/2,
    PROFILE_EXTRA = 7+AQUARIUM_BOND_SLOTS/2,
    PROFILE_ROSTER = PROFILE_EXTRA+AQUARIUM_MAX_FISH/4,
    PROFILE_COUNT = PROFILE_ROSTER+AQUARIUM_MAX_FISH/4,
    PROFILE_WORDS = PROFILE_COUNT+2, AUTO_ROSTER = 255
};
static uint32_t state_seq, state_first, state_last;
static bool state_dirty;
static int state_slot;
static uint32_t state_hash(const uint32_t *record,unsigned words)
{
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<words;++i) for(unsigned j=0;j<4;++j)
        hash=(hash^((record[i]>>(j*8))&255u))*16777619u;
    return hash;
}
static uint8_t profile_byte(const uint32_t *record,unsigned index)
{
    return record[index/4]>>((index%4)*8);
}

/* V5/V6: bits 8..11 are the original scene tag, bit 12 belongs to Dave.
 * Use spare bit 13 for tags 16..31, retaining all older records verbatim. */
static unsigned profile_scene_tag(uint32_t meta)
{
    return ((meta>>8)&15u) | ((meta>>9)&16u);
}
static bool valid_roster_record(const uint32_t *v)
{
    unsigned count=v[PROFILE_COUNT]&0xFFu;
    if(profile_scene_tag(v[PROFILE_COUNT])>AQUARIUM_SCENE_FILE_BASE+AQUARIUM_SCENE_COUNT) return false;
    if(count==AUTO_ROSTER) return true;
    if(count>AQUARIUM_MAX_FISH) return false;
    uint64_t ids=0;
    for(unsigned i=0;i<count;++i) {
        unsigned id=profile_byte(v+PROFILE_ROSTER,i);
        if(id>=AQUARIUM_BOND_SLOTS || id==AQUARIUM_RETIRED_EEL_ID || (ids&(UINT64_C(1)<<id))) return false;
        if(id>=AQUARIUM_INDIVIDUAL_COUNT) {
            unsigned kind=profile_byte(v+PROFILE_EXTRA,id-AQUARIUM_INDIVIDUAL_COUNT);
            if(kind>=AQUARIUM_SPECIES_ID_LIMIT || kind==AQUARIUM_RETIRED_EEL_ID) return false;
        }
        ids|=UINT64_C(1)<<id;
    }
    return true;
}
static bool state_read(int slot,uint32_t *v)
{
    int n=syscfg_read(state_keys[slot],v,PROFILE_WORDS*sizeof(*v));
    if (n!=7*sizeof(*v) && n!=8*sizeof(*v) && n!=PROFILE_V4_WORDS*sizeof(*v) &&
        n!=PROFILE_WORDS*sizeof(*v)) return false;
    if (v[2]>1000000u || v[3]>1000000u || v[4]>=AQUARIUM_THEME_COUNT) return false;
    /* V6 keeps the A/B record size. Word 5 holds mute in bit 0, duty in bits 8..15. */
    if(v[0]==0x41513036u) {
        if(n!=PROFILE_WORDS*sizeof(*v) || (v[5]&0xfeu) ||
           (v[5]>>8)<AQUARIUM_MIN_BRIGHTNESS || (v[5]>>8)>AQUARIUM_MAX_BRIGHTNESS) return false;
    } else if(v[5]>1) return false;
    if (n==7*sizeof(*v)) {
        if(v[0]!=0x41513032u || v[6]!=state_hash(v,6)) return false;
        v[6]=AQUARIUM_ROLE_SOLO;
        return true;
    }
    if(v[6]>=AQUARIUM_ROLE_COUNT) return false;
    if(n==8*sizeof(*v)) return v[0]==0x41513033u && v[7]==state_hash(v,7);
    if(n==PROFILE_V4_WORDS*sizeof(*v))
        return v[0]==0x41513034u && v[PROFILE_V4_WORDS-1]==state_hash(v,PROFILE_V4_WORDS-1);
    return (v[0]==0x41513035u || v[0]==0x41513036u) && v[PROFILE_WORDS-1]==state_hash(v,PROFILE_WORDS-1) && valid_roster_record(v);
}
static bool state_load(void)
{
    uint32_t a[PROFILE_WORDS],b[PROFILE_WORDS];
    bool have_a=state_read(0,a),have_b=state_read(1,b);
    state_dirty=false; state_seq=0; state_slot=-1;
    if(!have_a && !have_b) return false;
    state_slot=have_b && (!have_a || (int32_t)(b[1]-a[1])>0);
    const uint32_t *v=state_slot ? b : a;
    state_seq=v[1]; fed=v[2]; affinity=v[3]; theme=v[4]; role=(aquarium_role_t)v[6];
    bool has_roster=v[0]==0x41513035u || v[0]==0x41513036u;
    if(v[0]==0x41513036u) brightness=v[5]>>8;
    if(v[0]==0x41513034u || has_roster) {
        unsigned count=has_roster ? AQUARIUM_BOND_SLOTS : AQUARIUM_INDIVIDUAL_COUNT;
        for(unsigned i=0;i<count;++i) fish_bonds[i]=(uint16_t)(v[7+i/2]>>((i%2)*16));
    }
    if(has_roster) {
        saved_roster_count=(int)(v[PROFILE_COUNT]&0xFFu);
        unsigned stag=profile_scene_tag(v[PROFILE_COUNT]);
        if(stag>=1u) {
            scene=stag>AQUARIUM_SCENE_FILE_BASE ? stag-AQUARIUM_SCENE_FILE_BASE-1u : AQUARIUM_SCENE_JADE;
            scene_saved_explicit=true;
        }
        saved_dave_challenge=(v[PROFILE_COUNT]&(1u<<14))!=0;
        saved_dave_active=((v[PROFILE_COUNT]>>12)&1u)!=0;
        saved_dave_caught=(unsigned)(v[PROFILE_COUNT]>>16);
        for(unsigned i=0;i<AQUARIUM_MAX_FISH;++i) {
            extra_kind[i]=profile_byte(v+PROFILE_EXTRA,i);
            saved_roster[i]=profile_byte(v+PROFILE_ROSTER,i);
        }
    }
    return (v[5]&1u)!=0;
}
static void state_change(void)
{
    if(!state_dirty) state_first=clock_ms;
    state_last=clock_ms; state_dirty=true;
}
static void state_poll(void)
{
    if(!state_dirty || (clock_ms-state_last<1500 && clock_ms-state_first<6000)) return;
    int slot=state_slot==0 ? 1 : 0;
    unsigned local_fed,local_affinity,local_theme;
    bool muted;
    int local_role;
    local_profile(&local_fed,&local_affinity,&local_theme,&muted,&local_role);
    uint32_t v[PROFILE_WORDS]={0x41513036u,state_seq+1,local_fed,local_affinity,local_theme,
                               (uint32_t)muted|((uint32_t)brightness<<8),local_role};
    uint32_t check[PROFILE_WORDS];
    for(unsigned i=0;i<AQUARIUM_BOND_SLOTS;++i)
        v[7+i/2]|=(uint32_t)fish_bonds[i]<<((i%2)*16);
    for(unsigned i=0;i<AQUARIUM_MAX_FISH;++i) {
        v[PROFILE_EXTRA+i/4]|=(uint32_t)extra_kind[i]<<((i%4)*8);
        v[PROFILE_ROSTER+i/4]|=(uint32_t)saved_roster[i]<<((i%4)*8);
    }
    unsigned stag=scene_saved_explicit ? (saved_local_valid ? saved_scene : scene)+AQUARIUM_SCENE_FILE_BASE+1u : 0u;
    v[PROFILE_COUNT]=((uint32_t)saved_roster_count&0xFFu)|
                     ((stag&15u)<<8)|((stag&16u)<<9)|
                     ((aquarium_dave_is_active() ? 1u : 0u)<<12)|
                     ((aquarium_dave_challenge() ? 1u : 0u)<<14)|
                     ((uint32_t)LV_MIN(aquarium_dave_get_caught(),0xFFFFu)<<16);
    v[PROFILE_WORDS-1]=state_hash(v,PROFILE_WORDS-1);
    if(syscfg_write(state_keys[slot],v,sizeof(v))==sizeof(v) && state_read(slot,check) && !memcmp(v,check,sizeof(v))) {
        state_slot=slot; state_seq=v[1]; state_dirty=false;
    } else state_first=state_last=clock_ms;
}
#ifndef CONFIG_AQUARIUM
void aquarium_test_persisted_state(unsigned *f,unsigned *a,unsigned *t,bool *muted,int *r)
{
    local_profile(f,a,t,muted,r);
}
#endif
