#ifndef DEVKIT_AQUARIUM_UI_H
#define DEVKIT_AQUARIUM_UI_H

#include "lvgl.h"

enum { AQUARIUM_W = 1280, AQUARIUM_H = 452, AQUARIUM_THEME_DAY = 0,
       AQUARIUM_THEME_SUNSET, AQUARIUM_THEME_NIGHT };
enum { AQUARIUM_THEME_COUNT = 3, AQUARIUM_FONT_MAX_BYTES = 12 * 1024 * 1024 };
unsigned aquarium_font_bytes(void);
/* Keep the existing SD filenames and saved profile IDs when retiring scenes 0..11. */
enum { AQUARIUM_SCENE_FILE_BASE = 12 };
enum {
    AQUARIUM_SCENE_JADE,
    AQUARIUM_SCENE_WRECK,
    AQUARIUM_SCENE_GOLDEN_KELP,
    AQUARIUM_SCENE_RUINS,
    AQUARIUM_SCENE_SEA_FAN,
    AQUARIUM_SCENE_ICE_BAY,
    AQUARIUM_SCENE_STAR_SAND,
    AQUARIUM_SCENE_COUNT
};
/* Species IDs also index persistent bonds and must survive catalogue edits. */
enum {
    AQUARIUM_RETIRED_EEL_ID = 20, AQUARIUM_SPECIES_ID_LIMIT = 30,
    AQUARIUM_SPECIES_COUNT = AQUARIUM_SPECIES_ID_LIMIT-1, AQUARIUM_INDIVIDUAL_COUNT = 32
};

void aquarium_start(void);
lv_obj_t *aquarium_create(lv_obj_t *parent);
void aquarium_destroy(void);
void aquarium_step(uint32_t dt_ms);
enum { AQUARIUM_ROLE_SOLO_ID, AQUARIUM_ROLE_LEFT_ID, AQUARIUM_ROLE_RIGHT_ID };
int aquarium_role(void);
uint32_t aquarium_species_mask(void);
uint32_t aquarium_edge_rgb(void);
enum { AQUARIUM_MIN_BRIGHTNESS = 10, AQUARIUM_MAX_BRIGHTNESS = 100 };
int aquarium_brightness(void);
void aquarium_set_brightness(int percent);
void aquarium_set_role(int role);
void aquarium_cycle_role(void);
void aquarium_trigger_shark(void);
void aquarium_toggle_mermaid(void);
bool aquarium_mermaid_active(void);
int aquarium_mermaid_pose(void); /* -1 absent, 0..5 swimming, 6..17 ballet */
void aquarium_mermaid_stats(int *x,int *y,unsigned *song_ms,unsigned *dancers);
bool aquarium_shark_active(void);
const char *aquarium_shark_state(void);
void aquarium_get_shark_stats(bool *active,int *eaten_count,int *alive_fish);
bool aquarium_is_linked(void);
/* Last published/applied world sequence. Zero until the first snapshot. */
uint32_t aquarium_link_snapshot(int *offset, bool *right_wing);
#ifndef CONFIG_AQUARIUM
void aquarium_test_persisted_state(unsigned *fed,unsigned *affinity,unsigned *theme,bool *muted,int *role);
int aquarium_test_count_bubbles(int screen_x,int radius);
void aquarium_test_swim_profile(int kind,int *speed,int *low,int *high);
int aquarium_test_shark_jaw(void);
void aquarium_test_shark_position(int *x,int *y);
int aquarium_test_shark_width(void);
unsigned aquarium_test_shark_bone(int *x,int *y);
bool aquarium_test_center_hidden(int slot);
void aquarium_test_set_depth(int slot,int z);
void aquarium_test_pose(int slot,int *yaw,int *pitch,int *roll,int *depth);
int aquarium_test_schoolmate(int index,int *x,int *y,int *phase);
void aquarium_test_stock(int slot,int kind,int x,int y);
void aquarium_test_place_fish(int slot,int x,int y,int dir);
int aquarium_test_fish(int slot,int *x,int *y,int *id,int *bond,bool *reacting);
#endif
void aquarium_feed_at(int x, int y);
void aquarium_scare_at(int x, int y);
void aquarium_set_theme(int theme);
void aquarium_cycle_theme(void);
int aquarium_theme(void);
void aquarium_set_scene(int scene);
void aquarium_cycle_scene(void);
int aquarium_scene(void);
void aquarium_set_dave(bool enabled);
void aquarium_toggle_dave(void);
bool aquarium_dave_enabled(void);
bool aquarium_dave_visible(void);
unsigned aquarium_dave_caught(void);
void aquarium_dave_stats(unsigned *caught, unsigned *misses, uint32_t *tools_used_mask);
bool aquarium_fish_art_ready(void);
bool aquarium_benthic_art_ready(void);
/* Live swimmers include procedural schoolmates. Stats count managed fish. */
int aquarium_school_stats(int *neon,int *zebra);
void aquarium_get_stats(int *fish_count, int *pellet_count, int *fed_total, int *ripple_count);
const char *aquarium_sd_short_name(const char *file);
uint8_t *aquarium_load_asset_bytes(const char *file, size_t max_bytes, size_t *out_len, bool *from_sd);
bool aquarium_read_asset_slice(const char *file, uint32_t offset, void *out, size_t len, bool *from_sd);
bool aquarium_reload_assets(void);
void aquarium_get_asset_summary(unsigned *sd_art, unsigned *total_art, const char **font_src, unsigned *layers);
#ifdef CONFIG_AQUARIUM
bool aquarium_recover_install(const char *root);
void aquarium_usb_start(void);
bool aquarium_usb_busy(void);
#endif

bool aquarium_is_muted(void);
void aquarium_set_muted(bool muted);
void aquarium_toggle_mute(void);
bool aquarium_tap_creature(int x, int y);
void aquarium_set_lure(int x, int y, bool active);
void aquarium_get_v2_stats(int *growth_level, int *affinity, bool *puffer_puffed, bool *bubble_visible, const char **bubble_text);

#endif
