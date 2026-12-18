/**
 * @file nandflash_ftl_fs_demo.c
 * @brief nandflash_sfc分区设备接入JLFAT文件系统 demo例程
 *
 * @note 程序依赖ftl.a库，需要将该库加入编译
 *
 * @date 2026-07-17
 */
#include "app_config.h"
#include "fs/fs.h"
#include "ftl_api.h"
#include "device/device.h"

#if (defined TCFG_NANDFLASH_DEV_ENABLE && TCFG_NANDFLASH_DEV_ENABLE)

/*
例程的板级配置参考：
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~ app_config.h ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// spi接口配置
#define TCFG_SPI1_ENABLE                    1
#define TCFG_SPI1_CS_IO                     IO_PORTA_04
#define TCFG_SPI1_CLK_IO                    IO_PORTA_09
#define TCFG_SPI1_DO_IO                     IO_PORTA_10
#define TCFG_SPI1_DI_IO                     IO_PORTA_05
#define TCFG_SPI1_D2_IO                     IO_PORTA_06
#define TCFG_SPI1_D3_IO                     IO_PORTA_08
#define TCFG_SPI1_BAUDRATE                  1000000
#define TCFG_SPI1_HD_LEVEL                  0
#define TCFG_SPI1_MODE                      SPI_QUAD_MODE
#define TCFG_SPI1_ATTR                      SPI_SCLK_L_UPL_SMPH
#define TCFG_SPI1_ROLE                      SPI_MODE_MASTER


//NANDFLASH配置
#if (defined TCFG_NANDFLASH_DEV_ENABLE && TCFG_NANDFLASH_DEV_ENABLE)
//电源配置
#define TCFG_NANDFLASH_POWER_IO             IO_PORTC_11 // 外置flash电源脚
#define TCFG_NANDFLASH_POWERON_LEVEL        1 // 0-低电平时供电,1-高电平时供电

#define TCFG_FLASH_DEV_FLASH_READ_WIDTH     SPI_QUAD_MODE

// NANDFLASH驱动配置
#define TCFG_NANDFLASH_HEX_ID				0xc891 // flash ID, 十六进制值的字符串形式
#define TCFG_NANDFLASH_PLANE_NUMBER		    1
#define TCFG_NANDFLASH_ECC_MASK				0x30
#define TCFG_NANDFLASH_ECC_ERR				0x20
#define TCFG_NANDFLASH_PLANE_SEL			0
#define TCFG_NANDFLASH_WRITE_ENABLE_POS		0
#define TCFG_NANDFLASH_QUAD_MODE_DUM_NUM	1
#define TCFG_NANDFLASH_QUAD_MODE_QE			1
#define TCFG_NANDFLASH_BLOCK_NUMBER		    1024
#define TCFG_NANDFLASH_CAPACITY				(128 * 1024 * 1024)	// flash 总实际容量
#define TCFG_NANDFLASH_PAGE_NUM				64
#define TCFG_NANDFLASH_PAGE_SIZE			2048
#define TCFG_NANDFLASH_OOB_SIZE				64
#define TCFG_NANDFLASH_OOB_USER_OFFSET_0	0
#define TCFG_NANDFLASH_OOB_USER_OFFSET_1    0
#define TCFG_NANDFLASH_OOB_USER_SIZE_0		64
#define TCFG_NANDFLASH_OOB_USER_SIZE_1		0
#define TCFG_NANDFLASH_MAX_ERASE_CNT		100000	// 最大擦写次数，一般默认10万次
#endif


// ~~~~~~~~~~~~~~~~~~~~~~~~~~~ board_xxx.c ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
#if TCFG_SPI1_ENABLE
SPI1_PLATFORM_DATA_BEGIN(spi1_data)
    .io = {
        .cs_pin             = TCFG_SPI1_CS_IO,
        .di_pin             = TCFG_SPI1_DI_IO,
        .do_pin             = TCFG_SPI1_DO_IO,
        .clk_pin            = TCFG_SPI1_CLK_IO,
        .d2_pin             = TCFG_SPI1_D2_IO,
        .d3_pin             = TCFG_SPI1_D3_IO,
    },
    .clk                    = TCFG_SPI1_BAUDRATE,
    .mode                   = TCFG_SPI1_MODE,
    .priority               = 6,
    .cpu_id                 = 1,
    .hd_level               = TCFG_SPI1_HD_LEVEL,
    .attr                   = TCFG_SPI1_ATTR,
    .role                   = TCFG_SPI1_ROLE,
SPI1_PLATFORM_DATA_END()
#endif // TCFG_SPI1_ENABLE


#if TCFG_NANDFLASH_DEV_ENABLE
#include "nandflash.h"
#include "asm/sfc_norflash_api.h"
// nandflash驱动配置
NANDFLASH_DEV_PLATFORM_DATA_BEGIN(nandflash_dev_data) = {
    .start_addr     = 0,
    .size           = TCFG_NANDFLASH_CAPACITY,
    .spi_port       = "spi1",
    .power_io       = TCFG_NANDFLASH_POWER_IO,
NANDFLASH_DEV_PLATFORM_DATA_END()

extern const struct device_operations nandflash_ftl_ops;
extern const struct device_operations nandflash_sfc_ftl_ops;

NORFLASH_SFC_DEV_PLATFORM_DATA_BEGIN(nandflash_sfc_data)
    .start_addr = 0,
    .size = 240 * 1024 * 1024,
NORFLASH_SFC_DEV_PLATFORM_DATA_END()
#endif


REGISTER_DEVICES(device_table) = {
    // ...
#if TCFG_SPI1_ENABLE
    { "spi1", &spi_dev_ops, (void *)&spi1_data},
#endif

#if TCFG_NANDFLASH_DEV_ENABLE
    {"nand_flash", &nandflash_dev_ops, (void *)&nandflash_dev_data},
    {"nandflash_ftl", &nandflash_ftl_ops, (void *)"nand_flash"},
    {"nandflash_sfc", &nandflash_sfc_ftl_ops, (void *)&nandflash_sfc_data},
#endif
    // ...
};
*/


#define FILE_SYSTEM_NAME "jlfat"

#define DEMO_DEV_NAME    "nandflash_sfc"
#define DEMO_MOUNT_PATH  "mnt/nandflash_ftl"

/* 开启后，挂载成功时会运行随机文本文件读写压力测试 */
// #define NANDFLASH_FS_STRESS_TEST

#ifdef NANDFLASH_FS_STRESS_TEST
#define STRESS_FILE_COUNT   10
#define STRESS_LINE_SIZE    64      /* bytes per line */
#define STRESS_MAX_LINES    160     /* max file size = 64 * 160 = 10KB per file */

static u32 stress_seed;

static u32 stress_rand(void)
{
    stress_seed = 6364136223846793005ULL * stress_seed + 1;
    return stress_seed;
}

static void stress_srand(u32 seed)
{
    stress_seed = seed;
}

/* printable chars: a-z A-Z 0-9 space */
static char stress_rand_char(void)
{
    static const char table[] =
        "abcdefghijklmnopqrstuvwxyz"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "0123456789 ";
    return table[stress_rand() % (sizeof(table) - 1)];
}

/**
 * Random text file write/read/verify stress test
 */
static int stress_file_rw_test(void)
{
    char wbuf[STRESS_LINE_SIZE + 2];  /* +2 for \r\n */
    char rbuf[STRESS_LINE_SIZE + 2];
    char fname[64];
    int pass = 0, fail = 0;

    printf("[STRESS] writing %d random text files...\n", STRESS_FILE_COUNT);

    for (int f = 0; f < STRESS_FILE_COUNT; f++) {
        u32 seed = 0xDEAD0001 + f;
        u32 lines;

        /* determine line count from per-file seed (consume 1 rand) */
        stress_srand(seed);
        lines = (stress_rand() % STRESS_MAX_LINES) + 1;

        snprintf(fname, sizeof(fname), DEMO_MOUNT_PATH"/C/stress_%d.txt", f);

        FILE *fp = fopen(fname, "w+");
        if (!fp) {
            printf("[STRESS] OPEN FAIL: %s\n", fname);
            fail++;
            continue;
        }

        /* write: re-seed, skip lines rand, then generate data */
        stress_srand(seed);
        stress_rand(); /* skip: consumed by lines determination */
        for (u32 l = 0; l < lines; l++) {
            for (int i = 0; i < STRESS_LINE_SIZE; i++) {
                wbuf[i] = stress_rand_char();
            }
            wbuf[STRESS_LINE_SIZE] = '\r';
            wbuf[STRESS_LINE_SIZE + 1] = '\n';
            int wlen = fwrite(wbuf, 1, STRESS_LINE_SIZE + 2, fp);
            if (wlen != STRESS_LINE_SIZE + 2) {
                printf("[STRESS] WRITE FAIL: %s line=%d\n", fname, l);
                fail++;
                goto __next;
            }
        }
        fclose(fp);

        /* reopen and verify: same seed, same skip, same data */
        fp = fopen(fname, "r");
        if (!fp) {
            printf("[STRESS] REOPEN FAIL: %s\n", fname);
            fail++;
            continue;
        }

        stress_srand(seed);
        stress_rand(); /* skip: consumed by lines determination */
        for (u32 l = 0; l < lines; l++) {
            for (int i = 0; i < STRESS_LINE_SIZE; i++) {
                wbuf[i] = stress_rand_char();
            }
            wbuf[STRESS_LINE_SIZE] = '\r';
            wbuf[STRESS_LINE_SIZE + 1] = '\n';
            memset(rbuf, 0, sizeof(rbuf));
            int rlen = fread(rbuf, 1, STRESS_LINE_SIZE + 2, fp);
            if (rlen != STRESS_LINE_SIZE + 2 || memcmp(wbuf, rbuf, STRESS_LINE_SIZE + 2) != 0) {
                printf("[STRESS] VERIFY FAIL: %s line=%d rlen=%d\n", fname, l, rlen);
                fail++;
                fclose(fp);
                goto __next;
            }
            printf("[STRESS] VERIFY PASS: %s line=%d rlen=%d\n", fname, l, rlen);
        }
        fclose(fp);
        pass++;

__next:
        continue;
    }

    printf("[STRESS] result: pass=%d fail=%d\n", pass, fail);
    return (fail == 0) ? 0 : -1;
}
#endif /* NANDFLASH_FS_STRESS_TEST */

void nandflash_ftl_fs_demo(void)
{
    FILE *fp;
    u8 buf[] = "nandflash ftl wr test";
    int fmt_err;

    printf("\n========================================\n");
    printf("nandflash_sfc + JLFAT filesystem demo\n");
    printf("========================================\n\n");

    /* init FTL first */
    struct device *ftl_dev = dev_open("nandflash_ftl", NULL);
    if (!ftl_dev) {
        printf("FTL init failed!\n");
        return;
    }
    printf("FTL init ok, capacity=%dKB\n", ftl_get_capacity());

    /* format via nandflash_sfc partition device */
    fmt_err = f_format(DEMO_DEV_NAME, FILE_SYSTEM_NAME, 32 * 1024);
    printf("f_format(%s, %s) = %d\n", DEMO_DEV_NAME, FILE_SYSTEM_NAME, fmt_err);

    if (fmt_err != 0) {
        printf("format failed, abort\n");
        return;
    }

    /* let delayed writes flush before mount */
    mdelay(50);

    /* mount and test */
    if (mount(DEMO_DEV_NAME, DEMO_MOUNT_PATH, FILE_SYSTEM_NAME, 32, NULL)) {
        printf("mount succ\n");

        fp = fopen(DEMO_MOUNT_PATH"/C/test.txt", "w+");
        if (fp) {
            printf("fopen succ\n");
            fwrite(buf, sizeof(buf), 1, fp);
            fclose(fp);

            memset(buf, 0, sizeof(buf));
            fp = fopen(DEMO_MOUNT_PATH"/C/test.txt", "r");
            if (fp) {
                fread(buf, sizeof(buf), 1, fp);
                printf("test.txt: %s\n", buf);
                fclose(fp);
            }
        }

#ifdef NANDFLASH_FS_STRESS_TEST
        printf("\n--- stress test ---\n");
        stress_file_rw_test();
#endif
    } else {
        printf("mount failed\n");
    }

    printf("\ndemo done\n");
}

#endif
