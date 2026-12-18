/**
 * @file descriptor.c
 * @brief overwrite usb device descriptor
 * @version 1.00
 * @date 2019-05-06
 */

#include "usb/device/usb_stack.h"
#include "usb/device/descriptor.h"
#include "usb/device/uac_audio.h"

#include "app_config.h"

#define LOG_TAG_CONST       USB
#define LOG_TAG             "[USB]"
#define LOG_ERROR_ENABLE
#define LOG_DEBUG_ENABLE
#define LOG_INFO_ENABLE
/* #define LOG_DUMP_ENABLE */
#define LOG_CLI_ENABLE
#include "debug.h"

#if TCFG_USB_SLAVE_ENABLE

#if CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
#define USB_SUBSCREEN_XFZ_VENDOR_STR_INDEX 4
#define USB_SUBSCREEN_XFZ_VENDOR_STR       "esp32p4udisp0_R1280x452_Ejpg6_Fps50_Bl2000000"
static u8 xfz_vendor_string_desc[128];
static u8 xfz_vendor_string_req_count;
static u8 xfz_device_desc_req_count;
static u8 xfz_product_string_req_count;
static u8 xfz_serial_string_req_count;
#elif defined(CONFIG_USB_MAC_DISPLAY_ENABLE) && CONFIG_USB_MAC_DISPLAY_ENABLE
#define USB_MAC_DISPLAY_IFACE_STR_INDEX    4
#define USB_MAC_DISPLAY_IFACE_STR          "SilaMacDisplayV1_1280x452"
static u8 mac_display_iface_str_desc[128];
#endif

static const u8 sDeviceDescriptor[] = { //<Device Descriptor
    USB_DT_DEVICE_SIZE,      // bLength: Size of descriptor
    USB_DT_DEVICE,       // bDescriptorType: Device
#if defined(FUSB_MODE) && FUSB_MODE
    0x10, 0x01,     // bcdUSB: USB 1.1
#elif defined(FUSB_MODE) && (FUSB_MODE ==0 )
    0x00, 0x02,     // bcdUSB: USB 2.0
#else
#error "USB_SPEED_MODE not defined"
#endif
    0x00,       // bDeviceClass: none
    0x00,       // bDeviceSubClass: none
    0x00,       // bDeviceProtocol: none
    EP0_SETUP_LEN,//EP0_LEN,      // bMaxPacketSize0: 8/64 bytes
    0x54, 0x36, // idVendor: 0x3654 - Zhuhai Jieli Technology
    0x56, 0x77,     // idProduct: chip id
    0x00, 0x01,     // bcdDevice: version 1.0
    0x01,       // iManufacturer: Index to string descriptor that contains the string <Your Name> in Unicode
    0x02,       // iProduct: Index to string descriptor that contains the string <Your Product Name> in Unicode
    0x03,       // iSerialNumber: none
    0x01        // bNumConfigurations: 1
};

static void usb_copy_ascii_string_desc(u8 *ptr, const char *text)
{
    u8 i;
    u8 len = strlen(text);

    if (len > 62) {
        len = 62;
    }

    ptr[0] = 2 + len * 2;
    ptr[1] = USB_DT_STRING;
    for (i = 0; i < len; i++) {
        ptr[2 + i * 2] = text[i];
        ptr[3 + i * 2] = 0x00;
    }
}

static const u8 LANGUAGE_STR[] = {
    0x04, 0x03, 0x09, 0x04
};

static const u8 product_string[] = {
    42,
    0x03,
    'U', 0x00,
    'S', 0x00,
    'B', 0x00,
    ' ', 0x00,
    'C', 0x00,
    'o', 0x00,
    'm', 0x00,
    'p', 0x00,
    'o', 0x00,
    's', 0x00,
    'i', 0x00,
    't', 0x00,
    'e', 0x00,
    ' ', 0x00,
    'D', 0x00,
    'e', 0x00,
    'v', 0x00,
    'i', 0x00,
    'c', 0x00,
    'e', 0x00,
};

static const u8 MANUFACTURE_STR[] = {
    34,         //该描述符的长度为34字节
    0x03,       //字符串描述符的类型编码为0x03
    0x4a, 0x00, //J
    0x69, 0x00, //i
    0x65, 0x00, //e
    0x6c, 0x00, //l
    0x69, 0x00, //i
    0x20, 0x00, //
    0x54, 0x00, //T
    0x65, 0x00, //e
    0x63, 0x00, //c
    0x68, 0x00, //h
    0x6e, 0x00, //n
    0x6f, 0x00, //o
    0x6c, 0x00, //l
    0x6f, 0x00, //o
    0x67, 0x00, //g
    0x79, 0x00, //y
};

static const u8 sConfigDescriptor[] = {	//<Config Descriptor
//ConfiguraTIon
    USB_DT_CONFIG_SIZE,    //bLength
    USB_DT_CONFIG,    //DescriptorType : ConfigDescriptor
    0, 0, //TotalLength
    0,//bNumInterfaces: 在set_descriptor函数里面计算
    0x01,    //bConfigurationValue - ID of this configuration
    0x00,    //Unused
#if USB_ROOT2 || USB_SUSPEND_RESUME
    0xA0,    //Attributes:Bus Power remotewakeup
#else
    0x80,    //Attributes:Bus Power
#endif
    50,     //MaxPower * 2ma
};

static const u8 serial_string[] = {
    0x22, 0x03, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00, 0x36, 0x00, 0x46, 0x00, 0x36, 0x00,
    0x34, 0x00, 0x30, 0x00, 0x39, 0x00, 0x36, 0x00, 0x42, 0x00, 0x32, 0x00, 0x32, 0x00, 0x45, 0x00,
    0x37, 0x00
};

void get_device_descriptor(u8 *ptr, const usb_dev usb_id)
{
    memcpy(ptr, sDeviceDescriptor, USB_DT_DEVICE_SIZE);
#if CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
    ptr[4] = USB_CLASS_VENDOR_SPEC;
    ptr[5] = 0x00;
    ptr[6] = 0x00;
    ptr[8] = 0x3a;
    ptr[9] = 0x30;
    ptr[10] = 0x87;
    ptr[11] = 0x29;
    ptr[12] = 0x06;
    ptr[13] = 0x01;
    if (xfz_device_desc_req_count < 4) {
        printf("USB副屏：返回设备描述符 VID_303A PID_2987 bcdDevice=0106\n");
        xfz_device_desc_req_count++;
    }
#elif defined(CONFIG_USB_MAC_DISPLAY_ENABLE) && CONFIG_USB_MAC_DISPLAY_ENABLE
    ptr[4]  = 0xEF;                   /* bDeviceClass = Misc (IAD composite) */
    ptr[5]  = 0x02;                   /* bDeviceSubClass = Common */
    ptr[6]  = 0x01;                   /* bDeviceProtocol = IAD */
    ptr[8]  = 0x54; ptr[9]  = 0x36;   /* idVendor LE: 0x3654 (JieLi) */
    ptr[10] = 0x44; ptr[11] = 0x4D;   /* idProduct LE: 0x4D44 ("MD" Mac Display) */
    ptr[12] = 0x00; ptr[13] = 0x01;   /* bcdDevice 1.0 */
#elif defined(CONFIG_USB_CODEX_PET_ENABLE) && CONFIG_USB_CODEX_PET_ENABLE
    /* 🤖 Codex Pet 伪装为 ESP32-P4 Codex CDC: VID=0x303A PID=0x4001 (匹配 codex_tail.py)
     *    + Misc/Common/IAD (= 0xEF/0x02/0x01) 让 Windows 自动加载 usbser.sys 注册 COM 口 */
    ptr[4]  = 0xEF;                   /* bDeviceClass = USB_CLASS_MISC */
    ptr[5]  = 0x02;                   /* bDeviceSubClass = MISC_SUBCLASS_COMMON */
    ptr[6]  = 0x01;                   /* bDeviceProtocol = MISC_PROTOCOL_IAD */
    ptr[8]  = 0x3A; ptr[9]  = 0x30;   /* idVendor LE: 0x303A (Espressif) */
    ptr[10] = 0x01; ptr[11] = 0x40;   /* idProduct LE: 0x4001 (Codex Pet) */
    ptr[12] = 0x00; ptr[13] = 0x01;   /* bcdDevice 1.0 */
    static u8 codex_desc_req_count;
    if (codex_desc_req_count < 4) {
        printf("Codex Pet USB: VID_303A PID_4001 class=EF/02/01 (CDC IAD)\n");
        codex_desc_req_count++;
    }
#endif
    //以下为解决win7同一个ID的设备不加载驱动问题
}

void get_language_str(u8 *ptr)
{
    memcpy(ptr, LANGUAGE_STR, LANGUAGE_STR[0]);
}

void get_manufacture_str(u8 *ptr)
{
#if CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
    usb_copy_ascii_string_desc(ptr, "xfz1986_cn");
#elif defined(CONFIG_USB_MAC_DISPLAY_ENABLE) && CONFIG_USB_MAC_DISPLAY_ENABLE
    usb_copy_ascii_string_desc(ptr, "Sila");
#elif defined(CONFIG_USB_CODEX_PET_ENABLE) && CONFIG_USB_CODEX_PET_ENABLE
    usb_copy_ascii_string_desc(ptr, "sila");
#else
    memcpy(ptr, MANUFACTURE_STR, MANUFACTURE_STR[0]);
#endif
}

void get_iserialnumber_str(u8 *ptr)
{
#if CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
    usb_copy_ascii_string_desc(ptr, "axs15260-1280x452-fps40-20260723a");
    if (xfz_serial_string_req_count < 4) {
        printf("USB副屏：返回序列号 axs15260-1280x452-fps40-20260723a\n");
        xfz_serial_string_req_count++;
    }
#else
#if USB_ROOT2
    memcpy(ptr, serial_string, serial_string[0]);
#else
    extern __attribute__((weak)) u8 *get_norflash_uuid(u8 id);
    u8 flash_id[16] = {0};
    int i;
    u8 bcd;
    if (get_norflash_uuid && get_norflash_uuid(0)) {
        ptr[0] = 0x22;
        ptr[1] = 0x03;
        memset(&ptr[2], 0, 0x20);
        memcpy(flash_id, get_norflash_uuid(0), 16);
        //take 8 bytes from flash uuid
        for (i = 0; i < 8; i++) {
            bcd = flash_id[i] >> 4;
            if (bcd > 9) {
                bcd = bcd - 0xa + 'A';
            } else {
                bcd = bcd + '0';
            }
            ptr[2 + i * 4] = bcd;
            bcd = flash_id[i] & 0xf;
            if (bcd > 9) {
                bcd = bcd - 0xa + 'A';
            } else {
                bcd = bcd + '0';
            }
            ptr[2 + i * 4 + 2] = bcd;
        }
    } else {
        memcpy(ptr, serial_string, serial_string[0]);
    }
#endif
#endif
}

#if USB_ROOT2
static const u8 ee_string[] = {0x12, 0x03, 0x4D, 0x00, 0x53, 0x00, 0x46, 0x00, 0x54,
                               0x00, 0x31, 0x00, 0x30, 0x00, 0x30, 0x00, 0x90, 0x00
                              };
void get_string_ee(u8 *ptr)
{
    memcpy(ptr, ee_string, ee_string[0]);
}
#endif

void get_product_str(u8 *ptr)
{
#if CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
    usb_copy_ascii_string_desc(ptr, USB_SUBSCREEN_XFZ_VENDOR_STR);
    if (xfz_product_string_req_count < 4) {
        printf("USB副屏：返回产品字符串 %s\n", USB_SUBSCREEN_XFZ_VENDOR_STR);
        xfz_product_string_req_count++;
    }
#elif defined(CONFIG_USB_MAC_DISPLAY_ENABLE) && CONFIG_USB_MAC_DISPLAY_ENABLE
    usb_copy_ascii_string_desc(ptr, "Sila Mac Display 1280x452");
#elif defined(CONFIG_USB_CODEX_PET_ENABLE) && CONFIG_USB_CODEX_PET_ENABLE
    usb_copy_ascii_string_desc(ptr, "Codex Pet CDC + Driver Disk");
#else
    memcpy(ptr, product_string, product_string[0]);
#endif
}

const u8 *usb_get_config_desc(void)
{
    return sConfigDescriptor;
}

const u8 *usb_get_string_desc(u32 id)
{
#if CONFIG_USB_SUBSCREEN_XFZ1986_ENABLE
    if (id == USB_SUBSCREEN_XFZ_VENDOR_STR_INDEX) {
        usb_copy_ascii_string_desc(xfz_vendor_string_desc, USB_SUBSCREEN_XFZ_VENDOR_STR);
        if (xfz_vendor_string_req_count < 4) {
            printf("USB副屏：返回 xfz1986 vendor 字符串 %s\n", USB_SUBSCREEN_XFZ_VENDOR_STR);
            xfz_vendor_string_req_count++;
        }
        return xfz_vendor_string_desc;
    }
#elif defined(CONFIG_USB_MAC_DISPLAY_ENABLE) && CONFIG_USB_MAC_DISPLAY_ENABLE
    if (id == USB_MAC_DISPLAY_IFACE_STR_INDEX) {
        usb_copy_ascii_string_desc(mac_display_iface_str_desc, USB_MAC_DISPLAY_IFACE_STR);
        return mac_display_iface_str_desc;
    }
#endif
#if TCFG_USB_SLAVE_AUDIO_ENABLE
    const u8 *pstr = uac_get_string(id);
    if (pstr != NULL) {
        return pstr;
    }
#endif
    return NULL;
}

#endif
