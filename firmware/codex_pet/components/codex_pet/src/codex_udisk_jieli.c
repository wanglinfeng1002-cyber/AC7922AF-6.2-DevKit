/* SPDX-License-Identifier: Apache-2.0
 *
 * 💽 Codex Pet 驱动 U 盘 - 杰理 AC7923A 适配版
 *
 * 源工程 (ESP32-P4) 用 TinyUSB MSC 把一个 4 MB FAT 分区 (assets) 暴露成
 * "Sila USB 工具盘": Mac 上位机源码与安装脚本、Windows 副屏签名驱动、说明文件。
 * 杰理这边 SDK 的 MSD 层 (apps/common/usb/device/msd.c) 只认块设备接口, 所以:
 *   - 构建期 tools/build-udisk.py 把 host/udisk 打成只读 FAT12 镜像
 *     assets/udisk/udisk.img, 随 -res cfg 进固件资源区, 路径见 UDISK_IMAGE_PATH;
 *   - 本文件把 只读磁盘镜像包装成块设备 "codex_udisk", 由 task_pc.c 注册为
 *     MSD 的唯一 LUN, 读请求走 fseek/fread (资源区可能加密, 不能直接读 Flash);
 *   - 镜像只读: ioctl 报告写保护, MSD 在 MODE SENSE 里置 WP 位, 主机会把卷挂成
 *     只读, 不会像 ESP32 的可写 FAT 那样每次插入都被系统写入。
 * 文件句柄在首次打开后常驻: MSD 每次 SCSI 命令前都会 dev_open/IOCTL_GET_STATUS,
 * 反复 fopen 会拖慢枚举。
 */
#include "app_config.h"

#if defined(CONFIG_USB_CODEX_PET_ENABLE) && CONFIG_USB_CODEX_PET_ENABLE && TCFG_USB_SLAVE_MSD_ENABLE

#include "system/includes.h"
#include "device/device.h"
#include "fs/fs.h"

#define UDISK_IMAGE_PATH "mnt/sdfile/res/cfg/udisk.img"
#define UDISK_BLOCK_SIZE 512u
/* 开机后预留 6 秒给已安装的上位机自动连入；若 6 秒内上位机已通信则永不启用驱动 U 盘 */
#define UDISK_HOST_GRACE_MS 6000u

extern u32 timer_get_ms(void);

static struct device s_udisk_dev;
static FILE *s_image;
static u32 s_block_count;
static OS_MUTEX s_udisk_mutex;
static bool s_udisk_mutex_ready;
#if   defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
void codex_udisk_set_host_installed(bool installed) { (void)installed; }
#else
static volatile bool s_host_installed;
static bool s_last_exposed;

void codex_udisk_set_host_installed(bool installed)
{
    if (s_host_installed != installed) {
        s_host_installed = installed;
        printf("[udisk] 上位机状态变更: installed=%d -> %s驱动 U 盘\n",
               installed ? 1 : 0, installed ? "隐藏/卸载" : "允许暴露");
    }
}

#endif

static bool udisk_should_expose(void)
{
#if   defined(CONFIG_AQUARIUM) || defined(CONFIG_PVZ)
    return false;
#else
    if (s_host_installed) {
        if (s_last_exposed) {
            s_last_exposed = false;
            printf("[udisk] 检测到上位机已运行，已隐藏驱动 U 盘\n");
        }
        return false;
    }
    if (timer_get_ms() < UDISK_HOST_GRACE_MS) {
        return false;
    }
    if (!s_last_exposed) {
        s_last_exposed = true;
        printf("[udisk] 超过 %u 秒未检测到上位机，自动启用驱动 U 盘\n",
               (unsigned)(UDISK_HOST_GRACE_MS / 1000u));
    }
    return true;
#endif
}

static void udisk_lock(void)
{
    /* 互斥量正常由设备表初始化 (udisk_init) 创建; 这里只是没走到 init 时的兜底。 */
    if (!s_udisk_mutex_ready) {
        if (os_mutex_create(&s_udisk_mutex) == 0) s_udisk_mutex_ready = true;
    }
    if (s_udisk_mutex_ready) os_mutex_pend(&s_udisk_mutex, 0);
}

static void udisk_unlock(void)
{
    if (s_udisk_mutex_ready) os_mutex_post(&s_udisk_mutex);
}

/* 镜像文件由资源打包决定, 只在第一次需要时打开一次。 */
static bool udisk_ensure_open(void)
{
    if (s_image) return true;
    FILE *image = fopen(UDISK_IMAGE_PATH, "r");
    if (!image) {
        printf("[udisk] 资源区没有 %s，U 盘按无介质应答\n", UDISK_IMAGE_PATH);
        return false;
    }
    u32 size = flen(image);
    if (size < UDISK_BLOCK_SIZE || (size % UDISK_BLOCK_SIZE) != 0) {
        printf("[udisk] 镜像大小 %u 不是 512 字节整数倍，忽略\n", (unsigned)size);
        fclose(image);
        return false;
    }
    s_image = image;
    s_block_count = size / UDISK_BLOCK_SIZE;
    printf("[udisk] 驱动 U 盘就绪：%u 块 × %u 字节，只读\n",
           (unsigned)s_block_count, (unsigned)UDISK_BLOCK_SIZE);
    return true;
}

static bool udisk_online(const struct dev_node *node)
{
    (void)node;
    if (!udisk_should_expose()) return false;
    udisk_lock();
    bool ok = udisk_ensure_open();
    udisk_unlock();
    return ok;
}

static int udisk_init(const struct dev_node *node, void *arg)
{
    (void)node;
    (void)arg;
    if (!s_udisk_mutex_ready && os_mutex_create(&s_udisk_mutex) == 0) {
        s_udisk_mutex_ready = true;
    }
    return 0;
}

static int udisk_open(const char *name, struct device **device, void *arg)
{
    (void)name;
    (void)arg;
    udisk_lock();
    bool ok = udisk_ensure_open();
    udisk_unlock();
    if (!ok) return -1;
    *device = &s_udisk_dev;
    return 0;
}

static int udisk_close(struct device *device)
{
    (void)device;
    return 0;
}

/* MSD 语义: len/offset 都以块为单位, 成功返回读到的块数。 */
static int udisk_read(struct device *device, void *buf, u32 len, u32 offset)
{
    (void)device;
    if (!buf || !len) return 0;
    udisk_lock();
    int blocks = 0;
    if (udisk_ensure_open() && offset < s_block_count && len <= s_block_count - offset) {
        u32 bytes = len * UDISK_BLOCK_SIZE;
        /* 杰理 fread 返回读到的字节数, 参数按 SDK 惯例写成 (buf, 长度, 1, 文件)。 */
        if (fseek(s_image, offset * UDISK_BLOCK_SIZE, SEEK_SET) == 0 &&
            (u32)fread(buf, bytes, 1, s_image) == bytes) {
            blocks = (int)len;
        } else {
            printf("[udisk] 读镜像失败：lba=%u len=%u\n", (unsigned)offset, (unsigned)len);
        }
    }
    udisk_unlock();
    return blocks;
}

/* 只读介质: 正常情况下主机看到 WP 位后不会下发写命令, 这里是兜底。 */
static int udisk_write(struct device *device, void *buf, u32 len, u32 offset)
{
    (void)device;
    (void)buf;
    (void)len;
    (void)offset;
    return 0;
}

static int udisk_ioctl(struct device *device, u32 cmd, u32 arg)
{
    (void)device;
    switch (cmd) {
    case IOCTL_GET_STATUS:
        if (!udisk_should_expose()) {
            *((int *)arg) = 0;
        } else {
            udisk_lock();
            *((int *)arg) = udisk_ensure_open() ? 1 : 0;
            udisk_unlock();
        }
        break;
    case IOCTL_GET_ID:
        *((int *)arg) = 0;
        break;
    case IOCTL_GET_BLOCK_SIZE:
    case IOCTL_GET_SECTOR_SIZE:
        *((int *)arg) = (int)UDISK_BLOCK_SIZE;
        break;
    case IOCTL_GET_CAPACITY:      /* msd.c 按块数理解: 最后一个 LBA = 容量 - 1 */
    case IOCTL_GET_BLOCK_NUMBER:
        udisk_lock();
        udisk_ensure_open();
        udisk_unlock();
        *((int *)arg) = (int)s_block_count;
        break;
    case IOCTL_CHECK_WRITE_PROTECT:
    case IOCTL_GET_WRITE_PROTECT_VALUE:
        *((int *)arg) = 1;
        break;
    case IOCTL_SET_WRITE_PROTECT:
        return -1;
    default:
        /* 电源/缓存类命令对只读镜像没有意义, 按成功应答。 */
        break;
    }
    return 0;
}

const struct device_operations codex_udisk_dev_ops = {
    .online = udisk_online,
    .init   = udisk_init,
    .open   = udisk_open,
    .read   = udisk_read,
    .write  = udisk_write,
    .ioctl  = udisk_ioctl,
    .close  = udisk_close,
};

#endif /* CONFIG_USB_CODEX_PET_ENABLE && TCFG_USB_SLAVE_MSD_ENABLE */
