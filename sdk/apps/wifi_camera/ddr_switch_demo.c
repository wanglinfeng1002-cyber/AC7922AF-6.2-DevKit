#include "app_config.h"

#include "event/device_event.h"

#ifdef CONFIG_EXT_MEMORY_POWEROFF_ENABLE

/*
 * 动态开关DDR示例: 长按MENU键在运行态/卸载态间切换
 * 卸载: 退模式 -> 关WiFi网络 -> 关音频 -> 关UI触摸 -> 卸载SD/设备 -> DDR hibernate
 * 恢复: DDR退出hibernate -> 重载data/清bss -> 重建设备/SD -> 音频/UI/WiFi重建
 * 约束见 cpu/wl83/liba/redirect/README.md:
 * 1.下电期间存活的任务栈/变量必须在内部RAM(stack_in_ram=1 / sec(.volatile_ram))
 * 2.下电期间禁止访问sdram数据(重定向库变量、.app.data段、ext堆)
 * 3.重新上电不重跑initcall, 外设靠devices_reinit()重建
 */

#include "system/includes.h"
#include "app_msg.h"
#include "action.h"
#include "event/key_event.h"
#include "asm/cache.h"
#include "asm/dma.h"
#include "device/device.h"

extern u32 bss_size;
extern u32 bss_begin;
extern u32 data_vma;
extern u32 data_lma;
extern u32 data_size;
extern const int LZ4_DATA_CODE_ENABLE;

void ddr_exit_hibernate(void);
void ddr_enter_hibernate(void);
void app_load_data(void);
int lvgl_main_task_init(void);
int lvgl_main_task_uninit(void);
void wifi_module_unload(void);
void wifi_module_load(void);
void cpu_enter_hold_critical(void (*cb)(void *), void *priv, int unmark_suspend);
void cpu_exit_hold_critical(void);

//状态与信号量跨DDR开关存活, 必须在内部RAM
static u8 sec(.volatile_ram) ddr_off_flag = 0;
static u8 sec(.volatile_ram) ddr_switch_busy = 0;
static OS_SEM sec(.volatile_ram) ddr_switch_sem;

int ddr_switch_is_busy(void)
{
    return ddr_switch_busy;
}

int ddr_memory_is_off(void)
{
    return ddr_off_flag;
}

//同步卸载SD: 须在UI/TP全部退出后调用(文件已随持有者正常fclose, unmount才能完整释放);
//dev_manager条目在内部RAM不随下电复位, 须对称删除, 否则恢复重挂报dev online aready
static void ddr_sd_unmount(void)
{
    int dev_manager_del(const char *logo);
#if TCFG_SD0_ENABLE
    unmount("storage/sd0");
    dev_manager_del("sd0");
#endif
#if TCFG_SD1_ENABLE
    unmount("storage/sd1");
    dev_manager_del("sd1");
#endif
}

//恢复侧重发SD插卡事件, 由app_core走正常挂载链重建挂载与dev_manager
static void ddr_sd_remount(void)
{
    struct device_event sd_in_event = {0};
    sd_in_event.event = DEVICE_EVENT_IN;
    sd_in_event.arg = (void *)"sd0";
    device_event_notify(DEVICE_EVENT_FROM_SD, &sd_in_event);
}

static void camera_unload_to_ext_memory(void)
{
    //1.退出当前运行模式
    struct intent it;
    struct application *app = get_current_app();
    if (app) {
        init_intent(&it);
        it.action = ACTION_BACK;
        start_app(&it);
    }

    //2.关闭网络服务和WiFi
    wifi_module_unload();

    //3.杀TCB在sdram ext堆上的常驻服务任务(下电后调度器遍历到必异常)
    void net_video_server_unload(void);
    net_video_server_unload();

    //4.卸载音频框架(先等残留音频流线程自然退出)
    for (int i = 0; i < 50 && os_task_get_handle("jlstream_0"); i++) {
        os_time_dly(2);
    }
    void audio_uninit(void);
    audio_uninit();

    //5.释放isp场景配置缓冲(在内部堆, 指针在sdram, 不释放则每循环泄漏)
    void user_isp_cfg_mem_release(void);
    user_isp_cfg_mem_release();

    //6.关闭UI任务和触摸
    lvgl_main_task_uninit();
#if TCFG_TP_DRIVER_ENABLE
    int tp_deinit(void);
    tp_deinit();
#endif

    //7.同步卸载SD文件系统
    ddr_sd_unmount();

    //8.确保LCD已停止扫描(幂等双保险, 防控制器带sdram显存地址进下电)
    int fb_lcd_device_close(u8 id);
    fb_lcd_device_close(0);

    //9.卸载设备中间层
    devices_uninit();

    //10.杀TCB在ext堆上的thread_fork常驻任务(ext堆不被恢复流程覆盖, 漏杀则唤醒后tick遍历垃圾TCB死机)
    task_kill("fs_update_start");
    task_kill("async_lcd_task0");   //重建标志在DDR bss, 唤醒清零后自动懒重建

    os_time_dly(10);

    //11.照妖镜: 打印存活任务与TCB地址, 带ZOMBIE标记的任务必须在上面卸载/杀掉
    {
        int os_get_user_tcb_info(os_user_tcb_info_t *buf, int cnt);
        int cnt = os_tasks_num_query();
        os_user_tcb_info_t *info = zalloc(cnt * sizeof(os_user_tcb_info_t));
        if (info) {
            cnt = os_get_user_tcb_info(info, cnt);
            printf("[TCB_DUMP] %d tasks alive before hibernate:\n", cnt);
            for (int i = 0; i < cnt; i++) {
                u32 h = (u32)os_task_get_handle(info[i].tcb_name);
                printf("[TCB_DUMP] %-20s tcb=0x%x dly=%d st=0x%x%s\n",
                       info[i].tcb_name, h, info[i].dly_ticks, info[i].status,
                       (h >= 0x18000000) ? "  <== DDR/ext heap ZOMBIE!!" : "");
            }
            free(info);
        }
    }

    //12.回写并无效化DCache后, 在双核hold临界区内执行DMC下电序列
    DcuFlushinvAll();
    DcuWaitIdle();
    ddr_off_flag = 1;
    cpu_enter_hold_critical(NULL, NULL, 0);
    ddr_enter_hibernate();
    cpu_exit_hold_critical();

    printf("[DDR_SWITCH] ddr power off done\n");
}

static void camera_load_to_ext_memory(void)
{
    printf("[DDR_SWITCH] bss_size:%x bss_addr:%x data_lma:%x data_vma:%x data_size:%d\n",
           (u32)&bss_size, (u32)&bss_begin, (u32)&data_lma, (u32)&data_vma, (u32)&data_size);

    //1.hold临界区内重开DDR并就地恢复data/bss: 恢复完成前不可放开调度(tick会遍历到sdram
    //垃圾数据死机); 临界区内只能用轮询式dma_startup_*与纯CPU解压, dma_*_sync会死锁
    void dma_startup_memcopy(void *src, void *dst, u32 len);
    void dma_startup_memset(void *dst, u8 byte, u32 len);
    cpu_enter_hold_critical(NULL, NULL, 0);
    ddr_exit_hibernate();
    if (LZ4_DATA_CODE_ENABLE) {
        app_load_data();
    } else {
        DcuFlushinvAll();
        dma_startup_memcopy(&data_lma, NO_CACHE_ADDR(&data_vma), (u32)&data_size);
    }
    dma_startup_memset(NO_CACHE_ADDR(&bss_begin), 0, (u32)&bss_size);
    cpu_exit_hold_critical();
    ddr_off_flag = 0;

    //2.重建设备中间层与SD挂载
    devices_reinit();
    ddr_sd_remount();
    //重建SD升级检测任务(与unload的task_kill对称; 有卡且无升级文件时其自会退出)
    void fs_update_task(void);
    fs_update_task();

    //3.重建音频框架(initcall不重跑, 手动调用)
    int audio_init(void);
    audio_init();

    //4.重建net_video_server(在wifi/ctp生产者起来之前)
    void net_video_server_load(void);
    net_video_server_load();

    //5.重开触摸和UI(UI起来后由录像页面动作重新拉起录像模式)
#if TCFG_TP_DRIVER_ENABLE
    int tp_init(void);
    tp_init();
#endif
    lvgl_main_task_init();

    //6.重开WiFi和网络服务
    wifi_module_load();

    printf("[DDR_SWITCH] ddr power on done\n");
}

//常驻执行任务(栈在内部RAM): 不能一次性fork, DDR关闭后任务退出会触发sdram资源回收
static void ddr_switch_task(void *p)
{
    while (1) {
        os_sem_pend(&ddr_switch_sem, 0);

        if (ddr_off_flag) {
            camera_load_to_ext_memory();
        } else {
            camera_unload_to_ext_memory();
        }
        ddr_switch_busy = 0;
    }
}

//按键触发入口(app_core上下文): 只post信号量, 重活交给常驻任务
void ddr_switch_trigger(void)
{
    if (ddr_switch_busy) {
        printf("[DDR_SWITCH] busy, ignore\n");
        return;
    }
    ddr_switch_busy = 1;
    printf("[DDR_SWITCH] trigger: %s\n", ddr_off_flag ? "power on" : "power off");

    os_sem_post(&ddr_switch_sem);
}

//开机创建常驻任务(app_main调用)
void ddr_switch_task_init(void)
{
    os_sem_create(&ddr_switch_sem, 0);
    thread_fork("ddr_switch", 12, 1024, 0, NULL, ddr_switch_task, NULL);
}

#endif //CONFIG_EXT_MEMORY_POWEROFF_ENABLE
