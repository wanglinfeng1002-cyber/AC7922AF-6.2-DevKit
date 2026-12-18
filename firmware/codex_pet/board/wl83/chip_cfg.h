#ifndef CONFIG_CHIP_CFG_H
#define CONFIG_CHIP_CFG_H

#if defined CONFIG_BOARD_AC7923AF
#define __FLASH_SIZE__    (16 * 1024 * 1024)
#define __SDRAM_SIZE__    (16 * 1024 * 1024)
#define __EXTERN_FLASH_SIZE_MB__  16
#define __EXTERN_FLASH_SIZE__     (__EXTERN_FLASH_SIZE_MB__ * 1024 * 1024)
#endif

#endif
