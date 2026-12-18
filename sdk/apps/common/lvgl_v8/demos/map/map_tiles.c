#include "lv_conf.h"
#if LV_USE_DEMO_MAP
#include "map_tiles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "lv_mem.h"
#include "map_route.h"
bool fr = 1;
static const char *TAG = "map_tiles";
void *lv_mem_calloc(size_t num, size_t size)
{
    size_t total = num * size;

    void *ptr = lv_mem_alloc(total);
    if (ptr == NULL) {
        return NULL;
    }

    memset(ptr, 0, total);

    return ptr;
}
char *lv_strdup(const char *s)
{
    if (s == NULL) {
        return NULL;
    }

    size_t len = strlen(s) + 1;
    char *p = lv_mem_alloc(len);
    if (p) {
        memcpy(p, s, len);
    }
    return p;
}
// Internal structure for map tiles instance
struct map_tiles_t {
    // Configuration
    char *base_path;
    char *tile_folders[MAP_TILES_MAX_TYPES];
    int tile_type_count;
    int current_tile_type;
    int grid_cols;
    int grid_rows;
    int tile_count;
    int zoom;
    bool use_spiram;
    bool initialized;

    // Tile management
    int tile_x;
    int tile_y;
    int marker_offset_x;
    int marker_offset_y;
    bool tile_loading_error;
};

map_tiles_handle_t map_tiles_init(const map_tiles_config_t *config)
{
    if (!config || !config->base_path || config->tile_type_count <= 0 ||
        config->tile_type_count > MAP_TILES_MAX_TYPES ||
        config->default_tile_type < 0 || config->default_tile_type >= config->tile_type_count) {
        return NULL;
    }

    // Validate grid size - use defaults if not specified or invalid
    int grid_cols = config->grid_cols;
    int grid_rows = config->grid_rows;

    if (grid_cols <= 0 || grid_cols > MAP_TILES_MAX_GRID_COLS) {
        grid_cols = MAP_TILES_DEFAULT_GRID_COLS;
    }

    if (grid_rows <= 0 || grid_rows > MAP_TILES_MAX_GRID_ROWS) {
        grid_rows = MAP_TILES_DEFAULT_GRID_ROWS;
    }

    int tile_count = grid_cols * grid_rows;

    // Validate that all tile folders are provided
    for (int i = 0; i < config->tile_type_count; i++) {
        if (!config->tile_folders[i]) {
            return NULL;
        }
    }

    map_tiles_handle_t handle = (map_tiles_handle_t)lv_mem_calloc(1, sizeof(struct map_tiles_t));
    if (!handle) {
        return NULL;
    }

    // Copy base path
    handle->base_path = lv_strdup(config->base_path);
    if (!handle->base_path) {
        lv_mem_free(handle);
        return NULL;
    }

    // Copy tile folder names
    handle->tile_type_count = config->tile_type_count;
    for (int i = 0; i < config->tile_type_count; i++) {
        handle->tile_folders[i] = lv_strdup(config->tile_folders[i]);
        if (!handle->tile_folders[i]) {
            for (int j = 0; j < i; j++) {
                lv_mem_free(handle->tile_folders[j]);
            }
            lv_mem_free(handle->base_path);
            lv_mem_free(handle);
            return NULL;
        }
    }

    handle->zoom = config->default_zoom;
    handle->use_spiram = config->use_spiram;
    handle->current_tile_type = config->default_tile_type;
    handle->grid_cols = grid_cols;
    handle->grid_rows = grid_rows;
    handle->tile_count = tile_count;
    handle->initialized = true;
    handle->tile_loading_error = false;

    return handle;
}

void map_tiles_set_zoom(map_tiles_handle_t handle, int zoom_level)
{
    if (!handle || !handle->initialized) {
        return;
    }

    handle->zoom = zoom_level;
}

int map_tiles_get_zoom(map_tiles_handle_t handle)
{
    if (!handle || !handle->initialized) {
        return 0;
    }

    return handle->zoom;
}

bool map_tiles_set_tile_type(map_tiles_handle_t handle, int tile_type)
{
    if (!handle || !handle->initialized) {
        return false;
    }

    if (tile_type < 0 || tile_type >= handle->tile_type_count) {
        return false;
    }

    handle->current_tile_type = tile_type;
    return true;
}

int map_tiles_get_tile_type(map_tiles_handle_t handle)
{
    if (!handle || !handle->initialized) {
        return -1;
    }

    return handle->current_tile_type;
}

int map_tiles_get_tile_type_count(map_tiles_handle_t handle)
{
    if (!handle || !handle->initialized) {
        return 0;
    }

    return handle->tile_type_count;
}

const char *map_tiles_get_tile_type_folder(map_tiles_handle_t handle, int tile_type)
{
    if (!handle || !handle->initialized) {
        return NULL;
    }

    if (tile_type < 0 || tile_type >= handle->tile_type_count) {
        return NULL;
    }

    return handle->tile_folders[tile_type];
}

bool map_tiles_get_tile_path(map_tiles_handle_t handle, int tile_x, int tile_y,
                             char *path_buf, size_t buf_size)
{
    if (!handle || !handle->initialized || !path_buf || buf_size == 0) {
        return false;
    }

    const char *folder = handle->tile_folders[handle->current_tile_type];
    snprintf(path_buf, buf_size, "%s/%s/%d/%d/%d.zip",
             handle->base_path, folder, handle->zoom, tile_x, tile_y);
    return true;
}

void map_tiles_gps_to_tile_xy(map_tiles_handle_t handle, double lat, double lon, double *x, double *y)
{
    if (!handle || !handle->initialized) {
        return;
    }

    if (!x || !y) {
        return;
    }

    double lat_rad = lat * M_PI / 180.0;
    int n = 1 << handle->zoom;
    *x = (lon + 180.0) / 360.0 * n;
    *y = (1.0 - log(tan(lat_rad) + 1.0 / cos(lat_rad)) / M_PI) / 2.0 * n;
}

void map_tiles_tile_xy_to_gps(map_tiles_handle_t handle, double x, double y, double *lat, double *lon)
{
    if (!handle || !handle->initialized) {
        return;
    }

    if (!lat || !lon) {
        return;
    }

    int n = 1 << handle->zoom;
    *lon = x / n * 360.0 - 180.0;
    double lat_rad = atan(sinh(M_PI * (1 - 2 * y / n)));
    *lat = lat_rad * 180.0 / M_PI;
}

void map_tiles_get_center_gps(map_tiles_handle_t handle, double *lat, double *lon)
{
    if (!handle || !handle->initialized) {
        return;
    }

    if (!lat || !lon) {
        return;
    }

    double center_x = handle->tile_x + handle->grid_cols / 2.0;
    double center_y = handle->tile_y + handle->grid_rows / 2.0;

    map_tiles_tile_xy_to_gps(handle, center_x, center_y, lat, lon);
}

void map_tiles_set_center_from_gps(map_tiles_handle_t handle, double lat, double lon)
{
    if (!handle || !handle->initialized) {
        return;
    }

    double x, y;
    map_tiles_gps_to_tile_xy(handle, lat, lon, &x, &y);

    handle->tile_x = (int)x - handle->grid_cols / 2;
    handle->tile_y = (int)y - handle->grid_rows / 2;

    handle->marker_offset_x = (int)((x - (int)x) * MAP_TILES_TILE_SIZE);
    handle->marker_offset_y = (int)((y - (int)y) * MAP_TILES_TILE_SIZE);
}

bool map_tiles_is_gps_within_tiles(map_tiles_handle_t handle, double lat, double lon)
{
    if (!handle || !handle->initialized) {
        return false;
    }

    double x, y;
    map_tiles_gps_to_tile_xy(handle, lat, lon, &x, &y);

    int gps_tile_x = (int)x;
    int gps_tile_y = (int)y;

    bool within_x = (gps_tile_x >= handle->tile_x && gps_tile_x < handle->tile_x + handle->grid_cols);
    bool within_y = (gps_tile_y >= handle->tile_y && gps_tile_y < handle->tile_y + handle->grid_rows);

    return within_x && within_y;
}

void map_tiles_get_position(map_tiles_handle_t handle, int *tile_x, int *tile_y)
{
    if (!handle || !handle->initialized) {
        return;
    }

    if (tile_x) {
        *tile_x = handle->tile_x;
    }
    if (tile_y) {
        *tile_y = handle->tile_y;
    }
}

void map_tiles_set_position(map_tiles_handle_t handle, int tile_x, int tile_y)
{
    if (!handle || !handle->initialized) {
        return;
    }

    handle->tile_x = tile_x;
    handle->tile_y = tile_y;
}

void map_tiles_get_marker_offset(map_tiles_handle_t handle, int *offset_x, int *offset_y)
{
    if (!handle || !handle->initialized) {
        return;
    }

    if (offset_x) {
        *offset_x = handle->marker_offset_x;
    }
    if (offset_y) {
        *offset_y = handle->marker_offset_y;
    }
}

void map_tiles_set_marker_offset(map_tiles_handle_t handle, int offset_x, int offset_y)
{
    if (!handle || !handle->initialized) {
        return;
    }

    handle->marker_offset_x = offset_x;
    handle->marker_offset_y = offset_y;
}

void map_tiles_set_loading_error(map_tiles_handle_t handle, bool error)
{
    if (!handle || !handle->initialized) {
        return;
    }

    handle->tile_loading_error = error;
}

bool map_tiles_has_loading_error(map_tiles_handle_t handle)
{
    if (!handle || !handle->initialized) {
        return true;
    }

    return handle->tile_loading_error;
}

void map_tiles_cleanup(map_tiles_handle_t handle)
{
    if (!handle) {
        return;
    }

    if (handle->initialized) {
        handle->initialized = false;
    }

    if (handle->base_path) {
        lv_mem_free(handle->base_path);
    }
    for (int i = 0; i < handle->tile_type_count; i++) {
        if (handle->tile_folders[i]) {
            lv_mem_free(handle->tile_folders[i]);
        }
    }
    lv_mem_free(handle);
}

void map_tiles_get_grid_size(map_tiles_handle_t handle, int *cols, int *rows)
{
    if (!handle || !handle->initialized || !cols || !rows) {
        if (cols) {
            *cols = 0;
        }
        if (rows) {
            *rows = 0;
        }
        return;
    }

    *cols = handle->grid_cols;
    *rows = handle->grid_rows;
}

int map_tiles_get_tile_count(map_tiles_handle_t handle)
{
    if (!handle || !handle->initialized) {
        return 0;
    }

    return handle->tile_count;
}

int lt = 5;
int wt = 5;
lv_obj_t *canvas2590;
lv_obj_t *img[25];
map_tiles_handle_t map = NULL;
double center_lat = 38.0626;
double center_lon = -122.2211;
lv_point_t last_point;
double start_lat;
double start_lon;

void map_zoom_minus_show1(lv_event_t *e)
{
    map_zoom_minus_show();
}
void map_zoom_plus_show1(lv_event_t *e)
{
    map_zoom_plus_show();
}

typedef struct {
    lv_obj_t *obj;
    int tile_x;
    int tile_y;
    bool used;
} tile_node_t;
tile_node_t node[25];
int start_touch_x;
int start_touch_y;
int cam_x = 0;
int cam_y = 0;
int cam_x_start;
int cam_y_start;
int tx, ty;
int center_offsetx;
int center_offsety;

/* 导航输入面板 */
static lv_obj_t *nav_panel = NULL;
static lv_obj_t *ta_start_lat, *ta_start_lon;
static lv_obj_t *ta_end_lat, *ta_end_lon;
static lv_obj_t *kb = NULL;

tile_node_t *find_node(int tx, int ty)
{
    for (int i = 0; i < 25; i++) {
        if (node[i].tile_x == tx && node[i].tile_y == ty) {
            return &node[i];
        }
    }
    return NULL;
}
tile_node_t *find_unused()
{
    for (int i = 0; i < 25; i++) {
        if (node[i].used == false) {
            return &node[i];
        }
    }
    return NULL;
}
void map_update_view()
{
    int tile_size = 256;
    tile_node_t *p;
    int start_tile_x = (int)floor((double) - cam_x / tile_size);
    int start_tile_y = (int)floor((double) - cam_y / tile_size);
    int offset_x = cam_x - (-start_tile_x) * tile_size;
    int offset_y = cam_y - (-start_tile_y) * tile_size;
    for (int i = 0; i < lt * wt; i++) {
        node[i].used = false;
    }
    for (int y = 0; y < lt; y++) {
        for (int x = 0; x < wt; x++) {
            int tile_x = tx + start_tile_x + x;
            int tile_y = ty + start_tile_y + y;
            p = find_node(tile_x, tile_y);
            if (p != NULL) {
                p->used = true;
                lv_obj_set_pos(p->obj, x * tile_size + offset_x, y * tile_size + offset_y);
            }
        }
    }
    for (int y = 0; y < lt; y++) {
        for (int x = 0; x < wt; x++) {
            int tile_x = tx + start_tile_x + x;
            int tile_y = ty + start_tile_y + y;
            p = find_node(tile_x, tile_y);
            if (p == NULL) {
                p = find_unused();
                p->tile_x = tile_x;
                p->tile_y = tile_y;
                p->used = true;
                char path[256];
                map_tiles_get_tile_path(map, tile_x, tile_y, path, sizeof(path));
                lv_img_set_src(p->obj, path);
                lv_obj_set_pos(p->obj, x * tile_size + offset_x, y * tile_size + offset_y);
            }
        }
    }
    map_route_update();
}
void map_touch_begin(int x, int y)
{
    start_touch_x = x;
    start_touch_y = y;

    cam_x_start = cam_x;
    cam_y_start = cam_y;
}
void map_touch_update(int x, int y)
{
    int dx = x - start_touch_x;
    int dy = y - start_touch_y;

    cam_x = cam_x_start + dx;
    cam_y = cam_y_start + dy;

    map_update_view();
}
static void touch_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t point;
    lv_indev_get_point(lv_indev_get_act(), &point);
    switch (code) {
    case LV_EVENT_PRESSED:
        map_touch_begin(point.x, point.y);
        break;
    case LV_EVENT_PRESSING:
        map_touch_update(point.x, point.y);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        break;
    }
}

/********************************************************
 * 导航面板 — 按钮回调
 ********************************************************/
static void nav_panel_show_cb(lv_event_t *e)
{
    if (nav_panel) {
        lv_obj_clear_flag(nav_panel, LV_OBJ_FLAG_HIDDEN);
        /* 移到最顶层 */
        lv_obj_move_foreground(nav_panel);
    }
}

/* 导航输入面板消息标签 */
static lv_obj_t *nav_msg = NULL;

static void nav_panel_hide_cb(lv_event_t *e)
{
    if (nav_panel) {
        lv_obj_add_flag(nav_panel, LV_OBJ_FLAG_HIDDEN);
    }
    if (kb) {
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
    }
    if (nav_msg) {
        lv_label_set_text(nav_msg, "");
    }
}

/* 验证坐标字符串: 数字/负号/小数点, 不允许 . 开头 */
static bool is_valid_coord(const char *s)
{
    if (!s || !*s) {
        return false;
    }
    /* 首字符必须是数字或负号, 不能是小数点 */
    if (*s != '-' && (*s < '0' || *s > '9')) {
        return false;
    }
    int dots = 0;
    bool has_digit = (*s >= '0' && *s <= '9');
    for (const char *p = s + 1; *p; p++) {
        if (*p >= '0' && *p <= '9') {
            has_digit = true;
            continue;
        }
        if (*p == '.') {
            if (++dots > 1) {
                return false;
            }
            continue;
        }
        return false;
    }
    return has_digit;
}

static void nav_start_cb(lv_event_t *e)
{
    const char *s1 = lv_textarea_get_text(ta_start_lat);
    const char *s2 = lv_textarea_get_text(ta_start_lon);
    const char *s3 = lv_textarea_get_text(ta_end_lat);
    const char *s4 = lv_textarea_get_text(ta_end_lon);

    /* 输入校验 */
    if (!is_valid_coord(s1) || !is_valid_coord(s2) ||
        !is_valid_coord(s3) || !is_valid_coord(s4)) {
        if (nav_msg) {
            lv_label_set_text(nav_msg, "Invalid input! Only: 0-9 . -");
        }
        return;
    }

    double slat = atof(s1);
    double slon = atof(s2);
    double elat = atof(s3);
    double elon = atof(s4);

    /* 范围校验: lat[-90, 90], lon[-180, 180] */
    if (slat < -90.0 || slat > 90.0 || elat < -90.0 || elat > 90.0) {
        if (nav_msg) {
            lv_label_set_text(nav_msg, "Latitude must be -90 ~ 90!");
        }
        return;
    }
    if (slon < -180.0 || slon > 180.0 || elon < -180.0 || elon > 180.0) {
        if (nav_msg) {
            lv_label_set_text(nav_msg, "Longitude must be -180 ~ 180!");
        }
        return;
    }

    printf("nav input: %.6f,%.6f -> %.6f,%.6f\n", slat, slon, elat, elon);

    /* 清除旧路线 */
    map_route_clear();

    /* 隐藏键盘, 面板保持显示直到导航完成 */
    if (kb) {
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
    }
    if (nav_msg) {
        lv_label_set_text(nav_msg, "Calculating...");
    }

    /* 强制刷新 UI 让提示文字先显示 */
    lv_refr_now(NULL);

    /* 开始新导航 */
    if (!map_route_navigation(slat, slon, elat, elon)) {
        if (nav_msg) {
            if (map_route_is_timeout()) {
                lv_label_set_text(nav_msg, "Timeout! Route too long.");
            } else {
                lv_label_set_text(nav_msg, "Route failed! No path found.");
            }
        }
        return;
    }

    /* 导航成功 → 隐藏面板 */
    if (nav_panel) {
        lv_obj_add_flag(nav_panel, LV_OBJ_FLAG_HIDDEN);
    }
    if (nav_msg) {
        lv_label_set_text(nav_msg, "");
    }
}

/* 点击 textarea 时弹出键盘 */
static void ta_kb_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *ta = lv_event_get_target(e);

    if (code == LV_EVENT_CLICKED) {
        if (kb) {
            lv_keyboard_set_textarea(kb, ta);
            lv_obj_clear_flag(kb, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(kb);
        }
    }
}

/* 键盘 ✓ 或点击外部时隐藏键盘 */
static void kb_ready_cb(lv_event_t *e)
{
    if (kb) {
        lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
    }
}

/* 辅助: 创建无滚动条的单行 textarea */
#define ROW_H 42

static lv_obj_t *nav_ta_create(lv_obj_t *parent)
{
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(ta, true);
    lv_obj_set_scrollbar_mode(ta, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(ta, 180, ROW_H);
    lv_obj_add_event_cb(ta, ta_kb_event_cb, LV_EVENT_CLICKED, NULL);
    return ta;
}

void map_init()
{
    canvas2590 = lv_obj_create(lv_scr_act());
    lv_obj_clear_flag(canvas2590, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(lv_scr_act(), LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(canvas2590, 800, 480);
    lv_obj_set_pos(canvas2590, 0, 0);
    lv_obj_t *btn0 = lv_btn_create(lv_scr_act());
    lv_obj_set_style_border_width(btn0, 0, 0);
    lv_obj_set_style_shadow_width(btn0, 0, 0);
    lv_obj_set_size(btn0, 50, 50);
    lv_obj_set_pos(btn0, 810, 490);
    lv_obj_t *btn = lv_btn_create(lv_scr_act());
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_size(btn, 50, 50);
    lv_obj_set_pos(btn, 740, 420);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, "-");
    lv_obj_center(label);
    lv_obj_add_event_cb(btn, map_zoom_minus_show1, LV_EVENT_CLICKED, NULL);
    lv_obj_t *btn1 = lv_btn_create(lv_scr_act());
    lv_obj_set_style_border_width(btn1, 0, 0);
    lv_obj_set_style_shadow_width(btn1, 0, 0);
    lv_obj_set_size(btn1, 50, 50);
    lv_obj_set_pos(btn1, 740, 360);
    lv_obj_t *label1 = lv_label_create(btn1);
    lv_label_set_text(label1, "+");
    lv_obj_center(label1);
    lv_obj_add_event_cb(btn1, map_zoom_plus_show1, LV_EVENT_CLICKED, NULL);

    /* 导航按钮 (在 + - 上面) */
    lv_obj_t *btn_nav = lv_btn_create(lv_scr_act());
    lv_obj_set_style_border_width(btn_nav, 0, 0);
    lv_obj_set_style_shadow_width(btn_nav, 0, 0);
    lv_obj_set_size(btn_nav, 50, 50);
    lv_obj_set_pos(btn_nav, 740, 300);
    lv_obj_t *label_nav = lv_label_create(btn_nav);
    lv_label_set_text(label_nav, "N");
    lv_obj_center(label_nav);
    lv_obj_add_event_cb(btn_nav, nav_panel_show_cb, LV_EVENT_CLICKED, NULL);

    map_tiles_config_t cfg = {
        .base_path = "storage/sd0/C",
        .tile_folders = { "jlzip" },
        .tile_type_count = 1,
        .grid_cols = wt,
        .grid_rows = lt,
        .default_zoom = 10,
        .use_spiram = false,
        .default_tile_type = 0,
    };
    map = map_tiles_init(&cfg);
    lv_obj_add_event_cb(canvas2590, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(canvas2590, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(canvas2590, touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(canvas2590, touch_cb, LV_EVENT_PRESS_LOST, NULL);

    lv_obj_set_style_pad_all(canvas2590, 0, 0);
    lv_obj_set_style_border_width(canvas2590, 0, 0);
    lv_obj_set_style_radius(canvas2590, 0, 0);
    lv_obj_set_style_shadow_width(canvas2590, 0, 0);
    lv_obj_set_style_bg_opa(canvas2590, LV_OPA_TRANSP, 0);
    for (int i = 0; i < lt * wt; i++) {
        img[i] = lv_img_create(canvas2590);
        node[i].obj = img[i];
        node[i].used = true;
    }

    /* ===== 导航输入面板 (初始隐藏) ===== */
    nav_panel = lv_obj_create(lv_scr_act());
    lv_obj_set_size(nav_panel, 420, 380);
    lv_obj_set_pos(nav_panel, 10, 50);
    lv_obj_add_flag(nav_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_pad_all(nav_panel, 15, 0);
    lv_obj_clear_flag(nav_panel, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题 */
    lv_obj_t *nav_title = lv_label_create(nav_panel);
    lv_label_set_text(nav_title, "Navigation");
    lv_obj_set_style_text_font(nav_title, &lv_font_montserrat_16, 0);
    lv_obj_align(nav_title, LV_ALIGN_TOP_MID, 0, 5);

#define LABEL_W   95
#define ROW_GAP   25    /* 行间距 */
#define FIRST_Y   50    /* 第一行 y 偏移 */

    /* 起点纬度 */
    lv_obj_t *lb_slat = lv_label_create(nav_panel);
    lv_label_set_text(lb_slat, "Start Lat:");
    lv_obj_set_width(lb_slat, LABEL_W);
    lv_obj_set_style_text_align(lb_slat, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(lb_slat, LV_ALIGN_TOP_LEFT, 5, FIRST_Y);
    ta_start_lat = nav_ta_create(nav_panel);
    lv_obj_align_to(ta_start_lat, lb_slat, LV_ALIGN_OUT_RIGHT_MID, 5, 0);
    lv_textarea_set_text(ta_start_lat, "");

    /* 起点经度 */
    lv_obj_t *lb_slon = lv_label_create(nav_panel);
    lv_label_set_text(lb_slon, "Start Lon:");
    lv_obj_set_width(lb_slon, LABEL_W);
    lv_obj_set_style_text_align(lb_slon, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align_to(lb_slon, lb_slat, LV_ALIGN_OUT_BOTTOM_LEFT, 0, ROW_GAP);
    ta_start_lon = nav_ta_create(nav_panel);
    lv_obj_align_to(ta_start_lon, lb_slon, LV_ALIGN_OUT_RIGHT_MID, 5, 0);
    lv_textarea_set_text(ta_start_lon, "");

    /* 终点纬度 */
    lv_obj_t *lb_elat = lv_label_create(nav_panel);
    lv_label_set_text(lb_elat, "End Lat:");
    lv_obj_set_width(lb_elat, LABEL_W);
    lv_obj_set_style_text_align(lb_elat, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align_to(lb_elat, lb_slon, LV_ALIGN_OUT_BOTTOM_LEFT, 0, ROW_GAP);
    ta_end_lat = nav_ta_create(nav_panel);
    lv_obj_align_to(ta_end_lat, lb_elat, LV_ALIGN_OUT_RIGHT_MID, 5, 0);
    lv_textarea_set_text(ta_end_lat, "");

    /* 终点经度 */
    lv_obj_t *lb_elon = lv_label_create(nav_panel);
    lv_label_set_text(lb_elon, "End Lon:");
    lv_obj_set_width(lb_elon, LABEL_W);
    lv_obj_set_style_text_align(lb_elon, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align_to(lb_elon, lb_elat, LV_ALIGN_OUT_BOTTOM_LEFT, 0, ROW_GAP);
    ta_end_lon = nav_ta_create(nav_panel);
    lv_obj_align_to(ta_end_lon, lb_elon, LV_ALIGN_OUT_RIGHT_MID, 5, 0);
    lv_textarea_set_text(ta_end_lon, "");

#undef LABEL_W
#undef ROW_GAP
#undef FIRST_Y

    /* 消息标签 (初始空, 不占空间) */
    nav_msg = lv_label_create(nav_panel);
    lv_obj_set_style_text_color(nav_msg, lv_color_hex(0xff4444), 0);
    lv_label_set_text(nav_msg, "");
    lv_obj_align(nav_msg, LV_ALIGN_CENTER, 0, 70);

    /* 开始导航按钮 */
    lv_obj_t *btn_start = lv_btn_create(nav_panel);
    lv_obj_set_size(btn_start, 140, 44);
    lv_obj_align(btn_start, LV_ALIGN_BOTTOM_LEFT, 15, -20);
    lv_obj_t *lb_start = lv_label_create(btn_start);
    lv_label_set_text(lb_start, "Start");
    lv_obj_center(lb_start);
    lv_obj_add_event_cb(btn_start, nav_start_cb, LV_EVENT_CLICKED, NULL);

    /* 取消按钮 */
    lv_obj_t *btn_cancel = lv_btn_create(nav_panel);
    lv_obj_set_size(btn_cancel, 140, 44);
    lv_obj_align(btn_cancel, LV_ALIGN_BOTTOM_RIGHT, -15, -20);
    lv_obj_t *lb_cancel = lv_label_create(btn_cancel);
    lv_label_set_text(lb_cancel, "Cancel");
    lv_obj_center(lb_cancel);
    lv_obj_add_event_cb(btn_cancel, nav_panel_hide_cb, LV_EVENT_CLICKED, NULL);

    /* 数字键盘 (底部, 初始隐藏) */
    kb = lv_keyboard_create(lv_scr_act());
    lv_obj_set_size(kb, 440, 180);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    lv_obj_add_event_cb(kb, kb_ready_cb, LV_EVENT_READY, NULL);
    lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
}
int zoom0;
void map_show(double center_lat, double center_lon, int zoom)
{
    zoom0 = zoom;
    lv_obj_set_pos(canvas2590, 0, 0);
    map_tiles_set_zoom(map, zoom);
    map_tiles_set_center_from_gps(map, center_lat, center_lon);
    map_tiles_get_position(map, &tx, &ty);
    int offset_x, offset_y;
    map_tiles_get_marker_offset(map, &offset_x, &offset_y);
    int index = 0;
    for (int y = 0; y < lt; y++) {
        for (int x = 0; x < wt; x++) {
            node[index].tile_x = tx + x;
            node[index].tile_y = ty + y;
            char path[256];
            map_tiles_get_tile_path(map, node[index].tile_x, node[index].tile_y,
                                    path, sizeof(path));
            lv_img_set_src(node[index].obj, path);
            index++;
        }
    }
    index = 0;
    center_offsetx = -112 - offset_x;
    center_offsety = -272 - offset_y;
    for (int y = 0; y < lt; y++) {
        for (int x = 0; x < wt; x++) {
            lv_obj_set_pos(node[index].obj, x * 256 + center_offsetx, y * 256 + center_offsety);
            index++;
        }
    }
    cam_x = center_offsetx;
    cam_y = center_offsety;
    printf("offset_x : %d,offset_y : %d\n", offset_x, offset_y);
    if (fr) {
        map_route_load("storage/sd0/C/graph_tiles");
        map_route_init(canvas2590);
        fr = 0;
    } else {
        map_route_update();
    }
}
void map_zoom_plus_show()
{
    if (zoom0 + 1 > 16) {
        return;
    }
    map_get_screen_center(&center_lat, &center_lon);
    map_show(center_lat, center_lon, zoom0 + 1);
}
void map_zoom_minus_show()
{
    if (zoom0 - 1 < 8) {
        return;
    }
    map_get_screen_center(&center_lat, &center_lon);
    map_show(center_lat, center_lon, zoom0 - 1);
}
void map_get_screen_center(double *lat, double *lon)
{
    int start_tile_x = (int)floor((double) - cam_x / 256);
    int start_tile_y = (int)floor((double) - cam_y / 256);
    int offset_x = cam_x - (-start_tile_x) * 256;
    int offset_y = cam_y - (-start_tile_y) * 256;
    double tile_x = tx + start_tile_x + (400.0 - offset_x) / 256.0;
    double tile_y = ty + start_tile_y + (240.0 - offset_y) / 256.0;
    map_tiles_tile_xy_to_gps(map, tile_x, tile_y, lat, lon);
}
bool map_tiles_gps_to_screen(double lat, double lon, int *x, int *y)
{
    if (!map || !x || !y) {
        return false;
    }
    double tile_x;
    double tile_y;
    map_tiles_gps_to_tile_xy(map, lat, lon, &tile_x, &tile_y);
    // 当前地图左上角全球坐标
    double origin_x = tx * 256;
    double origin_y = ty * 256;
    double world_x = tile_x * 256;
    double world_y = tile_y * 256;
    int screen_x = (int)(world_x - origin_x + cam_x);
    int screen_y = (int)(world_y - origin_y + cam_y);
    *x = screen_x;
    *y = screen_y;
    return true;
}
#endif
