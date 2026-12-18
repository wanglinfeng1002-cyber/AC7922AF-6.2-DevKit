#ifndef DEVKIT_AQUARIUM_LINK_H
#define DEVKIT_AQUARIUM_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "aquarium.h"

enum {
    AQUARIUM_BEZEL_PX = 60, AQUARIUM_RIGHT_VIEW_X = AQUARIUM_W + AQUARIUM_BEZEL_PX,
    AQUARIUM_WORLD_W = AQUARIUM_RIGHT_VIEW_X + AQUARIUM_W,
    AQUARIUM_MAX_FISH = 16, AQUARIUM_SOLO_FISH = 9, AQUARIUM_LEGACY_DUAL_FISH = 15,
    AQUARIUM_DUAL_FISH = AQUARIUM_SPECIES_COUNT,
    AQUARIUM_SYNC_FOOD_MAX = 24, AQUARIUM_SYNC_RIPPLE_MAX = 8,
    AQUARIUM_LINK_TIMEOUT_MS = 2500, AQUARIUM_LINK_PACKET_MAX = 840,
    AQUARIUM_BONE_MS = 1180, AQUARIUM_SYNC_EDGE_PAD = 128, AQUARIUM_SYNC_MAX_REACTION = 3600,
    AQUARIUM_BOND_SLOTS = AQUARIUM_INDIVIDUAL_COUNT+AQUARIUM_MAX_FISH,
    AQUARIUM_TAP_CRAB = AQUARIUM_INDIVIDUAL_COUNT+1, AQUARIUM_MORE_FISH = 128
};
typedef enum { AQUARIUM_ROLE_SOLO, AQUARIUM_ROLE_LEFT, AQUARIUM_ROLE_RIGHT,
               AQUARIUM_ROLE_COUNT } aquarium_role_t;
enum { AQUARIUM_EVT_FEED = 1, AQUARIUM_EVT_SCARE, AQUARIUM_EVT_TAP,
       AQUARIUM_EVT_LURE, AQUARIUM_EVT_THEME, AQUARIUM_EVT_SHARK, AQUARIUM_EVT_QUANTITY,
       AQUARIUM_EVT_SCENE, AQUARIUM_EVT_BRIGHTNESS, AQUARIUM_EVT_SHARK_TAP, AQUARIUM_EVT_MERMAID };
enum { MERMAID_CALL, MERMAID_SING, MERMAID_GUIDE, MERMAID_LEAVE, MERMAID_SONG_MS=6000 };
typedef struct {
    int16_t x,y;
    uint16_t phase,song_ms;
    int8_t dir;  /* zero when absent */
    uint8_t dancers;
} aquarium_sync_mermaid_t;
typedef struct {
    int32_t x16;
    int16_t y16, vx, vy;
    uint8_t size, kind;
    int8_t dir;
    uint8_t phase;
    uint16_t bond, reaction;
    uint8_t individual, touch_seq;
    uint16_t yaw;
    int8_t pitch, roll, depth;
    bool turning;
} aquarium_sync_fish_t;
typedef struct { uint16_t x16; int16_t y16; uint16_t age; } aquarium_sync_food_t;
typedef struct { uint16_t x; int16_t y; uint16_t age; uint8_t scare; } aquarium_sync_ripple_t;
typedef struct { int16_t x,y; uint16_t age; int8_t dir; } aquarium_sync_bone_t;
/* Optional, visual only. Never feed remote positions back into local AI. */
typedef struct {
    int16_t x, y, px, py, ix, iy;
    uint16_t elapsed, phase, impact_ms, captured;
    uint8_t state, tool, frame, flags, radius, target, effect, badge;
} aquarium_sync_diver_t;
typedef struct {
    uint32_t seq, clock_ms, fed, affinity;
    uint8_t theme, scene_tag, fish_count, food_count, ripple_count, luring, sfx_seq, sfx_id;
    int16_t lure_x, lure_y;
    uint16_t crab_x16;
    int8_t crab_dir;
    uint16_t puff_ms, clam_ms;
    bool species, roster, catalogue, poses;
    uint32_t eaten_mask;
    uint8_t shark_flags, shark_phase, shark_eaten;
    int16_t shark_x, shark_y, shark_vx, shark_vy;
    /* Optional hunt extension. School slots 0..6 are neon, 7..11 zebra. */
    bool hunt;
    uint16_t school_caught, shark_yaw;
    uint8_t shark_depth;
    aquarium_sync_bone_t bone;
    aquarium_sync_diver_t diver;
    aquarium_sync_mermaid_t mermaid;
    aquarium_sync_fish_t fish[AQUARIUM_DUAL_FISH];
    aquarium_sync_food_t food[AQUARIUM_SYNC_FOOD_MAX];
    aquarium_sync_ripple_t ripples[AQUARIUM_SYNC_RIPPLE_MAX];
} aquarium_sync_state_t;
typedef struct { uint32_t seq; uint8_t kind, arg; uint16_t world_x; int16_t y; } aquarium_sync_event_t;

void aquarium_link_init(aquarium_role_t role);
void aquarium_link_shutdown(void);
void aquarium_link_set_role(aquarium_role_t role);
aquarium_role_t aquarium_link_role(void);
bool aquarium_link_is_connected(void);
bool aquarium_link_has_species(void);
bool aquarium_link_has_roster(void);
bool aquarium_link_has_catalogue(void);
bool aquarium_link_has_hunt(void);
bool aquarium_link_has_diver(void);
void aquarium_link_publish_state(const aquarium_sync_state_t *state);
bool aquarium_link_take_state(aquarium_sync_state_t *out);
void aquarium_link_send_event(uint8_t kind, uint8_t arg, uint16_t world_x, int16_t y);
bool aquarium_link_pop_event(aquarium_sync_event_t *out);
size_t aquarium_link_encode_state(const aquarium_sync_state_t *s, uint8_t *buf, size_t cap);
bool aquarium_link_decode_state(const uint8_t *buf, size_t len, aquarium_sync_state_t *out);
size_t aquarium_link_encode_event(const aquarium_sync_event_t *e, uint8_t *buf, size_t cap);
bool aquarium_link_decode_event(const uint8_t *buf, size_t len, aquarium_sync_event_t *out);
#ifndef CONFIG_AQUARIUM
size_t aquarium_link_test_hellos(bool have_peer,bool have_roster,uint8_t out[6]);
void aquarium_link_test_reset(void);
void aquarium_link_test_set_connected(bool connected);
void aquarium_link_test_set_catalogue(bool enabled);
bool aquarium_link_test_inject_state_packet(const uint8_t *buf, size_t len);
bool aquarium_link_test_inject_event_packet(const uint8_t *buf, size_t len);
size_t aquarium_link_test_pop_tx_state_packet(uint8_t *buf, size_t cap);
size_t aquarium_link_test_pop_tx_event_packet(uint8_t *buf, size_t cap);
#endif
#endif
