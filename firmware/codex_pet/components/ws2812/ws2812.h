/**
 * @file ws2812.h
 * @brief WS2812 RGB LED 组件 - JieLi AC7923AF
 *
 * 驱动方式：片内 LEDC1 硬件控制器，DMA 发送，无 CPU 持续占用
 * 当前板级连接：PD8，具体时序参数在 board_ac7923af.h 中配置
 * 数据格式：每颗 LED 3 字节，GRB 顺序，高位先发
 */

#ifndef WS2812_H
#define WS2812_H

#include "generic/typedef.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 WS2812，打开 LEDC1 设备
 * @return 0: 成功  -1: 失败
 */
int ws2812_init(void);

/**
 * @brief 设置单颗 LED 颜色，写入缓冲区但不立即刷新
 * @param idx  LED 索引，范围为 0 ~ WS2812_LED_NUM - 1
 * @param r    红色分量，范围 0 ~ 255
 * @param g    绿色分量，范围 0 ~ 255
 * @param b    蓝色分量，范围 0 ~ 255
 */
void ws2812_set_color(int idx, u8 r, u8 g, u8 b);

/**
 * @brief 将缓冲区数据同步推送到灯珠
 */
void ws2812_show(void);

/**
 * @brief 关闭所有灯珠
 */
void ws2812_clear(void);

/**
 * @brief 暂停 / 恢复 WS2812 输出
 */
void ws2812_pause(void);
void ws2812_resume(void);

/**
 * @brief 启动默认颜色循环测试任务
 */
int ws2812_start_test_task(void);

/**
 * @brief 兼容旧工程入口，内部转调 ws2812_start_test_task()
 */
int c_main_ws2812(void);

#ifdef __cplusplus
}
#endif

#endif /* WS2812_H */
