/* 与 aquarium_ui.c 共用内部状态，保持单一编译单元。 */
static void touch(lv_event_t *event)
{
#ifdef CONFIG_AQUARIUM
    if (aquarium_usb_busy()) return;
#endif
    lv_event_code_t code=lv_event_get_code(event);
    if (code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING && code!=LV_EVENT_RELEASED && code!=LV_EVENT_PRESS_LOST) return;
    lv_indev_t *indev=lv_event_get_indev(event);
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev,&point);
    uint32_t now=lv_tick_get();
    if(code==LV_EVENT_PRESSED) {
        pressed=point; press_time=now; dragged=touch_luring=false; pressing=true;
        start_edge=(point.x<MENU_EDGE ? EDGE_LEFT : 0) | (point.y<MENU_EDGE ? EDGE_TOP : 0);
        /* Keep a tap that starts during the wipe from feeding on release. */
        if(drawer_open || drawer_offset) start_edge|=EDGE_DRAWER;
    } else if(code==LV_EVENT_PRESS_LOST) {
        pressing=tap_valid=false; start_edge=0;
        if(touch_luring) { touch_luring=false; aquarium_set_lure(0,0,false); }
    } else if(pressing) {
        int dx=point.x-pressed.x, dy=point.y-pressed.y, distance=abs(dx)+abs(dy);
        unsigned elapsed=now-press_time;
        if(start_edge) {
            if (code==LV_EVENT_RELEASED) {
                pressing=tap_valid=false;
                int edge=start_edge;
                start_edge=0;
                if((edge&EDGE_TOP) && dy>=MENU_SWIPE && dy>abs(dx)) species_set(true);
                else if((edge&EDGE_LEFT) && dx>=MENU_SWIPE && dx>abs(dy)) {
                    species_set(false);
                    drawer_set(true);
                }
                else if(distance<=14 && managing_fish) species_set(false);
                else if((edge&EDGE_DRAWER) && (distance<=14 || (dx<=-MENU_SWIPE && -dx>abs(dy))))
                    drawer_set(false);
            }
            return;
        }
        if(managing_fish || species_offset) {
            if(code==LV_EVENT_RELEASED) {
                pressing=false;
                if(distance<=14) species_set(false);
            }
            return;
        }
        if(!dragged && !touch_luring && distance>56 && elapsed<200) {
            aquarium_scare_at(point.x,point.y);
            dragged=true; tap_valid=false;
        } else if(!dragged && (elapsed>=180 || touch_luring)) {
            touch_luring=true;
            if(code!=LV_EVENT_RELEASED) aquarium_set_lure(point.x,point.y,true);
            tap_valid=false;
        }
        if(code==LV_EVENT_RELEASED) {
            const bool gesture=dragged || touch_luring;
            pressing=false;
            if(touch_luring) { touch_luring=false; aquarium_set_lure(0,0,false); }
            if(gesture) return;
            if(aquarium_tap_creature(point.x,point.y)) { tap_valid=false; return; }
            if(tap_valid && now-tap_time<=320u && abs(point.x-last_tap.x)+abs(point.y-last_tap.y)<84) {
                aquarium_scare_at(point.x,point.y); tap_valid=false;
            } else {
                aquarium_feed_at(point.x,point.y);
                tap_valid=true; tap_time=now; last_tap=point;
            }
        }
    }
}

static void drawer_touch(lv_event_t *event)
{
#ifdef CONFIG_AQUARIUM
    if (aquarium_usb_busy()) return;
#endif
    lv_event_code_t code=lv_event_get_code(event);
    if (code!=LV_EVENT_PRESSED && code!=LV_EVENT_RELEASED) return;
    lv_indev_t *indev=lv_event_get_indev(event);
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev,&point);
    if (code==LV_EVENT_PRESSED) {
        drawer_press_ms=lv_tick_get();
        drawer_down=point;
        return;
    }
    uintptr_t input=(uintptr_t)lv_event_get_user_data(event);
    int dx=point.x-drawer_down.x, dy=point.y-drawer_down.y;
    if (drawer_open && dx<=-MENU_SWIPE && -dx>abs(dy)) { drawer_set(false); return; }
    if (abs(dx)+abs(dy)>14) return;
    if (!drawer_open) return;
    if (lv_obj_has_state(lv_event_get_current_target_obj(event), LV_STATE_DISABLED)) return;
    if (input==DRAWER_CLOSE || input==DRAWER_MERMAID || input==DRAWER_SHARK || input==DRAWER_DAVE)
        drawer_set(false);
    if (input==DRAWER_SOUND) aquarium_toggle_mute();
    else if (input==DRAWER_THEME) aquarium_cycle_theme();
    else if (input==DRAWER_LINK) aquarium_cycle_role();
    else if (input==DRAWER_MERMAID) {
        bool calling=!mermaid.dir;
        aquarium_toggle_mermaid();
        if(calling && !mermaid_art_data) toast_show(font ? "请检查 TF 卡美人鱼素材" : "Check mermaid.bin on SD",2400);
        else if(calling) toast_show(font ? "点美人鱼共舞 · 点水面引路" : "Tap her to dance or tap the surface to guide",2800);
    }
    else if (input==DRAWER_SHARK) aquarium_trigger_shark();
    else if (input==DRAWER_SCENE) aquarium_cycle_scene();
    else if (input==DRAWER_DAVE) {
        if(!aquarium_dave_enabled()) aquarium_dave_set_challenge(lv_tick_elaps(drawer_press_ms)>=650);
        aquarium_toggle_dave();
    }
}
