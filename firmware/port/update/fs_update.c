#include "system/includes.h"
#include "app_config.h"
#include "update/update.h"
#include "fs/fs.h"
#include "update/update_loader_download.h"
#include "syscfg/syscfg_id.h"

#ifndef CONFIG_DOUBLE_BANK_ENABLE
//设备版本号长度
#define VERSION_LEN 32
/* 设备当前版本号 */
static char g_currentVersion[VERSION_LEN] = "1.0.0";
#define CFG_UPDATE_VERSION_INFO CFG_USER_DEFINE_BEGIN
#endif

//========================sd卡/u盘文件系统升级例子================================

struct fs_update {
    void *fd;
    const char *update_path;
};
static struct fs_update fs_update = {0};
#define __this 		(&fs_update)

static u16 fs_open(void)
{
    if (!__this->update_path) {
        printf("file path err \n\n");
        return false;
    }
    if (__this->fd) {
        return true;
    }
    __this->fd = fopen(__this->update_path, "r");
    if (!__this->fd) {
        printf("file open err \n\n");
        return false;
    }
    return true;
}

static u16 fs_read(void *fp, u8 *buff, u16 len)
{
    if (!__this->fd) {
        return (u16) - 1;
    }
    int ret = fread(buff, 1, len, __this->fd);
    if (ret != len) {
        return -1;
    }
    return len;
}
static int fs_seek(void *fp, u8 type, u32 offset)
{
    if (!__this->fd) {
        return (int) - 1;
    }
    return fseek(__this->fd, offset, type);
}
static u16 fs_stop(update_err_t err)
{
    if (__this->fd) {
        fclose(__this->fd);
        __this->fd = NULL;
    }

    return true;
}

#ifndef CONFIG_DOUBLE_BANK_ENABLE
//获取ufw中version.ver文件中的版本信息，最大长度为32Byte
static int version_compare(void *version, u32 len)
{
#if defined(CONFIG_CHIPMOE_WEB_UPDATE)
    return 0; /* Browser checks the exact running build after reconnect. */
#endif
    if (version && len) {

        int ret;
        if (update_success_boot_check() == true) {

            //检测UPDATA_PARM参数，已经升级成功，则保存version.ver的版本号
            ret = syscfg_write(CFG_UPDATE_VERSION_INFO, (u8 *)version, VERSION_LEN);
            if (ret < 0) {
                printf("renew_fw_version err!/n");
            }
            return -1;
        }

#if defined(CONFIG_HL_SD_ONLY_FS_UPDATE) && CONFIG_HL_SD_ONLY_FS_UPDATE
        /* 本项目 OTA 由服务器按 version_code 决定是否下发,设备端收到即一律执行升级。
         * 单备份"同版本跳过"比对的是 ufw 内 version.ver(与 APP 显示的 CONFIG_HL_FW_VERSION_NAME 无关),
         * 一旦 version.ver 不随版本变化,就会出现:APP 下发正常、设备下载完成,但升级被静默丢弃,
         * 不刷写也不重启 → 表现为"下发后熄屏不重启"。故此处直接放行,不做同版本跳过。 */
        (void)ret;
        printf("[hl_ota] sd-only update: skip same-version check, proceed upgrade\n");
        return 0;
#endif

        //获取当前vm中的版本
        ret = syscfg_read(CFG_UPDATE_VERSION_INFO, (u8 *)g_currentVersion, VERSION_LEN);
        if (ret < 0) {
            //读取版本失败，使用默认版本号
            ret = syscfg_write(CFG_UPDATE_VERSION_INFO, (u8 *)g_currentVersion, VERSION_LEN);
            if (ret < 0) {
                printf("write version error!");
            } else {
                printf("No version number, initial version number(%s)\n", g_currentVersion);
            }
        } else {
            puts("\n*************************************************\n");
            printf("        *Current Firmware Version (%s)*        \n", g_currentVersion);
            puts("\n*************************************************\n");
        }

        if (strlen(g_currentVersion) == strlen(version) &&
            memcmp(g_currentVersion, version, strlen(version)) == 0) {

            printf("same version, not need to be upgraded\n");
            return -1;
        }

        printf("Start upgrade, latest version: %s, current version: %s\n", version, g_currentVersion);
    }

    //获取不到verison.ver 或version.ver 内容为空
    return 0;

    //当返回非0时，会退出升级
    /* return -1; */
}
#endif

static const update_op_api_t fs_update_opt = {
    .f_open = fs_open,
    .f_read = fs_read,
    .f_seek = fs_seek,
    .f_stop = fs_stop,
#ifndef CONFIG_DOUBLE_BANK_ENABLE
    .version_cmp = version_compare,
#endif
};

static int fs_update_set_file_path(const char *update_path)
{
    void *fd;
    fd = fopen(update_path, "r");
    if (!fd) {
        printf("update file open err ");
        return false;
    }
    fclose(fd);
    __this->update_path = update_path;
    return true;
}

#ifndef CONFIG_DOUBLE_BANK_ENABLE
static void fs_update_fill_file_patch(UPDATA_PARM *p)
{
    extern const char updata_file_name[];
    const char *file_patch = updata_file_name;
    u32 patch_len;

    memset(p->file_patch, 0, sizeof(p->file_patch));
    patch_len = strlen(file_patch);
    if (patch_len >= sizeof(p->file_patch)) {
        patch_len = sizeof(p->file_patch) - 1;
    }
    memcpy(p->file_patch, file_patch, patch_len);

#if defined(CONFIG_HL_SD_ONLY_FS_UPDATE) && CONFIG_HL_SD_ONLY_FS_UPDATE
    printf("[hl_ota] sd-only uboot file:%s\n", (char *)p->file_patch);
#endif
}

//单备份升级
static void fs_update_param_private_handle(UPDATA_PARM *p)
{
    u16 up_type = p->parm_type;

    if ((up_type == SD0_UPDATA) || (up_type == SD1_UPDATA)) {
        UPDATA_SD sd = {0};
#if TCFG_SD0_ENABLE
        sd.control_type = SD_CONTROLLER_0;
        sd.control_io = (TCFG_SD0_PORTS_GROUP == 'A') ? SD0_IO_A : ((TCFG_SD0_PORTS_GROUP == 'B') ? SD0_IO_B : ((TCFG_SD0_PORTS_GROUP == 'C') ? SD0_IO_C : SD0_IO_D));
#elif TCFG_SD1_ENABLE
        sd.control_type = SD_CONTROLLER_1;
        sd.control_io = (TCFG_SD1_PORTS_GROUP == 'A') ? SD1_IO_A : SD1_IO_B;
#endif
        sd.power = 0;//是否启用SDPG电源引脚，1则开启SDPG电源
        memcpy((void *)p->parm_priv, (void *)&sd, sizeof(UPDATA_SD));
    } else if (up_type == USB_UPDATA) {
        //
    }
    fs_update_fill_file_patch(p);
}
#endif

/* 构造ota loader使用的usb结构体参数 */
#if !defined(CONFIG_HL_SD_ONLY_FS_UPDATE) || !CONFIG_HL_SD_ONLY_FS_UPDATE
struct dev_loader_param_t {
    u32 usb_id;
    u32 dma_tx_addr;
    u32 dma_rx_addr;
    u32 epin;
    u32 epin_max_packetsize;
    u32 epout;
    u32 epout_max_packetsize;
};

struct loader_param_t {
    struct dev_loader_param_t dev0;
    /* struct dev_loader_param_t dev1; */
};

extern u8 *cdc_get_ep_in_addr(u8 usb_id);
extern u8 *cdc_get_ep_out_addr(u8 usb_id);

static void ota_loader_jump(void *priv)
{
    /* demo构造cdc设备参数 */
    /*,如果用户有其他类型设备或需要传给ota loader的变量,可以继续修改loader_param_t结构体*/
    struct loader_param_t loader_param = {0};
    loader_param.dev0.usb_id = 1;
    loader_param.dev0.dma_rx_addr = (u32)cdc_get_ep_out_addr(loader_param.dev0.usb_id);
    loader_param.dev0.dma_tx_addr = (u32)cdc_get_ep_in_addr(loader_param.dev0.usb_id);
    loader_param.dev0.epin = CDC_DATA_EP_IN;
    loader_param.dev0.epin_max_packetsize = MAXP_SIZE_CDC_BULKIN_FS;
    loader_param.dev0.epout = CDC_DATA_EP_OUT;
    loader_param.dev0.epout_max_packetsize = MAXP_SIZE_CDC_BULKOUT_FS;

    /* ota loader升级检测并跳转 */
    u8 jl_check_upgrade(void *update_parm, void *arg);
    jl_check_upgrade(UPDATA_FLAG_ADDR, (void *)&loader_param);
}
#endif

static void fs_update_state_cbk(int type, u32 state, void *priv)
{
    update_ret_code_t *ret_code = (update_ret_code_t *)priv;
    switch (state) {
    case UPDATE_CH_EXIT:
        if ((0 == ret_code->stu) && (0 == ret_code->err_code)) {
            UPDATA_PARM *update_ram = UPDATA_FLAG_ADDR;
            if (support_dual_bank_less_en) {
                printf(">>>>>>>>>>>>>>>>>>less update ok , cpu reset ...\n");
                system_soft_reset();   /* 原代码漏掉复位:打印"cpu reset"却不重启,升级永不生效 */
            } else if (support_dual_bank_update_en) {
                memset(update_ram, 0, 32);
                memset(update_ram, 0, sizeof(UPDATA_PARM));
                update_ram->magic = type;
                update_result_set(UPDATA_SUCC);
                printf(">>>>>>>>>>>>>>>>>>update ok , cpu reset ...\n");
                system_soft_reset();
            } else {
#ifndef CONFIG_DOUBLE_BANK_ENABLE
                //单备份
                memset(update_ram, 0, 32);
                update_mode_api_v2(type, fs_update_param_private_handle, NULL);
#endif
#if !defined(CONFIG_HL_SD_ONLY_FS_UPDATE) || !CONFIG_HL_SD_ONLY_FS_UPDATE
                if (type == USB_HID_UPDATA) {
                    printf(">>>>>>>>>>>>>>>>>> jump ota loader!\n");
#if TCFG_USB_SLAVE_CDC_ENABLE
                    os_task_create_affinity_core(ota_loader_jump, NULL, 26, 1024, 0, "ota_loader_jump", 0);
#endif
                } else {
                    printf(">>>>>>>>>>>>>>>>>> cpu reset , uboot todo update ...\n");
                    system_soft_reset();
                }
#else
                printf(">>>>>>>>>>>>>>>>>> cpu reset , uboot todo sd update ...\n");
                system_soft_reset();
#endif
            }
        } else {
            update_result_set(UPDATA_DEV_ERR);
#ifdef CONFIG_CHIPMOE_WEB_UPDATE
            extern void chipmoe_web_install_failed(void);
            chipmoe_web_install_failed();
#endif
            printf("\nupdate err : %d!!! \n", ret_code->err_code);
        }
        break;
    }
}

#ifdef CONFIG_DOUBLE_BANK_ENABLE
static void get_update_percent_info(update_percent_info *info)
{
    printf("update >>> %d%%\n", info->percent);
}
#endif

//sd卡/u盘文件系统升级例子
int fs_update_check(const char *path)
{
    printf("\n>>>>>>>>>>>>check update_path: %s\n", path);
    if (fs_update_set_file_path(path) == false) {
        return -1;
    }
    update_mode_info_t info = {
#if defined(CONFIG_HL_SD_ONLY_FS_UPDATE) && CONFIG_HL_SD_ONLY_FS_UPDATE
#if TCFG_SD0_ENABLE
        .type = SD0_UPDATA,
#elif TCFG_SD1_ENABLE
        .type = SD1_UPDATA,
#endif
#elif !defined TEE_ENABLE || !TEE_ENABLE
#if TCFG_UDISK_ENABLE
        .type = USB_UPDATA,
#else
#if TCFG_SD0_ENABLE
        .type = SD0_UPDATA,
#elif TCFG_SD1_ENABLE
        .type = SD1_UPDATA,
#endif
#endif
#else
        .type = USB_HID_UPDATA,
#endif
        .state_cbk = fs_update_state_cbk,
        .p_op_api = &fs_update_opt,
        .task_en = 0,
    };

#ifdef CONFIG_DOUBLE_BANK_ENABLE
    register_update_percent_info_callback_handle(get_update_percent_info);
#endif

    app_active_update_task_init(&info);

    return 0;
}
//========================sd卡/u盘文件系统升级例子================================

int update_test(void)
{
#if !defined(CONFIG_HL_SD_ONLY_FS_UPDATE) && TCFG_UDISK_ENABLE
    const char *path = CONFIG_UDISK_ROOT_PATH\
                       CONFIG_UPGRADE_FILE_NAME;
#else
    const char *path = CONFIG_UPGRADE_PATH;
#endif
    return fs_update_check(path);
}

extern int storage_device_ready(void);
static void fs_update_start(void *priv)
{
    while (!storage_device_ready()) {//等待文件系统挂载完成
        os_time_dly(30);
    }

    printf(">>>SD card is ready <<<");

    update_test();
}

void fs_update_task(void)
{
    if (thread_fork("fs_update_start", 10, 512, 0, NULL, fs_update_start, NULL) != OS_NO_ERR) {
        printf("thread fork fail\n");
    }
}
