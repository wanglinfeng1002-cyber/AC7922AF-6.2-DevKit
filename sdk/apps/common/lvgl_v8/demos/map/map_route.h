#ifndef MAP_ROUTE_H
#define MAP_ROUTE_H

#include "lvgl.h"
#include "graph_tile.h"
#include <stdint.h>
#include <stdbool.h>

/*
 * A*节点唯一编号
 * 因为现在不是一个graph.bin
 * 一个节点由：tile_x, tile_y, node_id 三部分组成
 */
typedef struct {
    int16_t tile_x;
    int16_t tile_y;
    uint32_t node_id;
} graph_node_id_t;

/*
 * 初始化道路数据
 * path: 例如 storage/sd0/C/graph_tiles
 */
bool map_route_load(const char *path);

/*
 * 释放道路缓存
 */
void map_route_free(void);

/*
 * 初始化路线显示
 * parent: LVGL地图对象
 */
void map_route_init(lv_obj_t *parent);

/*
 * 导航计算
 * 输入: 起点GPS, 终点GPS
 */
bool map_route_navigation(double start_lat, double start_lon,
                          double end_lat, double end_lon);

/*
 * 清除当前路线 (释放显示资源, 重置数据)
 */
void map_route_clear(void);

/*
 * 上次导航是否超时
 */
bool map_route_is_timeout(void);

/*
 * 地图移动/缩放后更新路线显示
 */
void map_route_update(void);

/*
 * 查找最近道路节点
 * 返回: tile坐标 + node编号
 */
bool map_route_find_nearest(double lat, double lon, graph_node_id_t *result);

#endif
