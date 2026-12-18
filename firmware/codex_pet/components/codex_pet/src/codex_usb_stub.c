/* SPDX-License-Identifier: Apache-2.0
 * 🔧 USB PRINTER 弱实现 stub
 *
 * 杰理 SDK 库 clock.c 内部强引用 printer_write_data, 即使 PRINTER_CLASS 未启用.
 * 当我们 USB_DEVICE_CLASS_CONFIG = CDC_CLASS 时, printer.c 整个被 #if 0 包住,
 * 这些符号 undefined 会导致链接失败.
 *
 * 提供 weak stub 让链接通过 (实际 PRINTER 不会被注册, 函数永远不会被调).
 * 如果未来启用 PRINTER_CLASS, printer.c 中的 strong 定义会覆盖这些 weak 实现.
 */

#include <stdint.h>

typedef unsigned char u8;
typedef unsigned int  u32;

/* usb_dev = u32 (usb_stack.h) */
typedef u32 usb_dev;

__attribute__((weak))
u32 printer_write_data(const usb_dev usb_id, u8 *buf, u32 len)
{
    (void)usb_id; (void)buf; (void)len;
    return 0;
}

__attribute__((weak))
u32 printer_read_data(const usb_dev usb_id, u8 *buf, u32 len)
{
    (void)usb_id; (void)buf; (void)len;
    return 0;
}
