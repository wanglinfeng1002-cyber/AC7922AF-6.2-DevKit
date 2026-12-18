/* 与 aquarium_ui.c 共用内部状态，保持单一编译单元。 */
static void predict_world(int dt)
{
    clock_ms+=(unsigned)dt;
    if(shark.active) {
        shark.x+=shark.vx*dt/33;
        shark.y+=shark.vy*dt/33;
        shark.phase=(shark.phase+(36+abs(shark.vx)*3/5)*dt/360)&255;
    }
    for(int i=0;i<fish_count;++i) {
        fish_t *f=&fish[i];
        if(f->eaten_ms) continue;
        if(!remote_poses) advance_turn(f,dt);
        f->x=clamp(f->x+f->vx*dt/33,-EXIT_X*16,(AQUARIUM_WORLD_W+EXIT_X)*16);
        f->y=clamp(f->y+f->vy*dt/33,74*16,(H-72)*16);
        bool flee=shark.active && !shark.exiting &&
                  abs(f->x-shark.x)+abs(f->y-shark.y)<340*16;
        f->phase=(f->phase+(80+abs(f->vx)*3+(flee ? 60 : 0))*dt/350)&255;
        f->reaction=LV_MAX(0,f->reaction-dt);
    }
    int previous_clam=clam_ms;
    clam_ms=(clam_ms+dt)%CLAM_CYCLE_MS;
    if(slave_sfx_seen) poll_clam_bubbles(previous_clam,false);
    for(int i=0;i<FOOD_N;++i) if(food[i].age) {
        food[i].age=LV_MAX(0,food[i].age-dt); food[i].y+=food[i].speed*dt/33;
    }
    for(int i=0;i<RIPPLE_N;++i) ripples[i].age=LV_MAX(0,ripples[i].age-dt);
    step_eco_fx(dt);
    for(int i=0;i<BUBBLE_N;++i) if(bubbles[i].age) {
        particle_t *b=&bubbles[i];
        b->y-=b->speed*dt/33;
        b->x+=wave(clock_ms/16+i*21)*dt/2800;
        if(i>=AMBIENT_N) b->age=LV_MAX(0,b->age-dt);
        if(b->y<46*16) {
            if(i>=AMBIENT_N) b->age=0;
            else b->y=seabed(view_x()+b->x/16)*16;
        }
    }
}

static void remote_tap(const aquarium_sync_event_t *e)
{
    if(!e->arg || e->arg==AQUARIUM_TAP_CRAB) {
        int id=creature_at(e->world_x,e->y);
        if(!e->arg || id==CRAB_ID) tap_creature(id);
        return;
    }
    for(int i=0;i<active_fish_n();++i) {
        const fish_t *f=&fish[i];
        if(f->eaten_ms) continue;
        int target=f->individual+1+(f->individual>=AQUARIUM_INDIVIDUAL_COUNT);
        if(target!=e->arg) continue;
        if(aquarium_dave_is_active() && !hunting_fish()) {
            int count=place_schoolmates(), best=140, pick=-1;
            for(int j=0;j<count;++j) {
                if((j<fish_count ? j : school_owner[j-fish_count])!=i || !reachable_prey(j)) continue;
                const fish_t *m=swimmer(j);
                int d=abs(m->x/16-e->world_x)+abs(m->y/16-e->y);
                if(d<best) { best=d; pick=j; }
            }
            if(pick>=0) aquarium_dave_order_fish(pick);
            return;
        }
        if(abs(f->x/16-e->world_x)<175 && abs(f->y/16-e->y)<126) tap_creature(i);
        return;
    }
}
