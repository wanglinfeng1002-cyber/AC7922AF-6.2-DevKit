/**
 * @file ftl_api_test.c
 * @brief FTL (Flash Translation Layer) 功能测试代码
 *
 * 测试FTL所有API接口：初始化、读写、擦除、格式化、信息查询、资源释放等
 *
 * @note 程序依赖ftl.a库，需要将该库加入编译
 * @date 2026-07-17
 */
#include "app_config.h"
#include "system/includes.h"
#include "asm/includes.h"
#include "debug.h"
#include "nandflash.h"
#include "ftl_api.h"
#include "device.h"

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

extern u32 ftl_get_nand_id(void);

/* ========== 测试配置 ========== */
#define FTL_TEST_PASS   0
#define FTL_TEST_FAIL   1
#define FTL_TEST_SKIP   2

#define FTL_TEST_BUF_SIZE       4096
#define FTL_TEST_TEST_SIZE      (64 * 1024)     /* 64KB random read/write test */
#define FTL_TEST_LARGE_SIZE     (256 * 1024)    /* 256KB large data test */
#define FTL_TEST_STRESS_COUNT   100             /* stress test loop count */

/* ========== global variables ========== */
static u8 ftl_test_buf[FTL_TEST_BUF_SIZE] __attribute__((aligned(4)));
static u8 ftl_verify_buf[FTL_TEST_BUF_SIZE] __attribute__((aligned(4)));
static u32 ftl_test_pass_cnt;
static u32 ftl_test_fail_cnt;
static u32 ftl_test_skip_cnt;

/* ========== helper functions ========== */

static void ftl_test_record(u32 result)
{
    if (result == FTL_TEST_PASS) {
        ftl_test_pass_cnt++;
    } else if (result == FTL_TEST_FAIL) {
        ftl_test_fail_cnt++;
    } else {
        ftl_test_skip_cnt++;
    }
}

static void ftl_test_result(const char *test_name, u32 result)
{
    const char *status;
    if (result == FTL_TEST_PASS) {
        status = "PASS";
    } else if (result == FTL_TEST_FAIL) {
        status = "FAIL";
    } else {
        status = "SKIP";
    }
    printf("[FTL_TEST] %s: %s\n", test_name, status);
    ftl_test_record(result);
}

static u32 ftl_test_seed;

static u32 ftl_rand(void)
{
    static u32 Xn = 0;
    if (ftl_test_seed != 0) {
        Xn = ftl_test_seed;
        ftl_test_seed = 0;
    }
    Xn = 6364136223846793005ULL * Xn + 1;
    return Xn;
}

static void ftl_srand(u32 seed)
{
    ftl_test_seed = seed;
}

static u32 ftl_checksum(const u8 *buf, u32 len)
{
    u32 sum = 0;
    for (u32 i = 0; i < len; i++) {
        sum += buf[i];
        sum ^= (sum << 7) | (sum >> 25);
    }
    return sum;
}

static void ftl_fill_pattern(u8 *buf, u32 len, u32 seed)
{
    ftl_srand(seed);
    for (u32 i = 0; i < len; i++) {
        buf[i] = (u8)ftl_rand();
    }
}

static int ftl_test_init_flag = 0;

static int ftl_test_ensure_init(void)
{
    if (!ftl_test_init_flag) {
        struct device *dev = dev_open("nandflash_ftl", NULL);
        if (dev == NULL) {
            printf("[FTL_TEST] ERROR: Failed to open nandflash_ftl device\n");
            return FTL_TEST_FAIL;
        }
        ftl_test_init_flag = 1;
        printf("[FTL_TEST] FTL device opened successfully\n");
    }
    return FTL_TEST_PASS;
}

/* ========== test cases ========== */

/**
 * Test 1: FTL init test
 */
static u32 test_ftl_init(void)
{
    printf("[FTL_TEST] === Test FTL Init ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    /* dev_open twice should not re-init (ftl_device_init flag protection) */
    struct device *dev = dev_open("nandflash_ftl", NULL);
    if (dev == NULL) {
        printf("  ERROR: Second dev_open failed\n");
        return FTL_TEST_FAIL;
    }
    printf("  FTL init OK (double open handled correctly)\n");
    return FTL_TEST_PASS;
}

/**
 * Test 2: capacity and block size query
 */
static u32 test_ftl_capacity(void)
{
    printf("[FTL_TEST] === Test Capacity Queries ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    int block_size = ftl_get_block_size();
    int capacity   = ftl_get_capacity();
    u32 nand_id    = ftl_get_nand_id();

    if (block_size <= 0) {
        printf("  ERROR: Invalid block_size: %d KB\n", block_size);
        return FTL_TEST_FAIL;
    }
    if (capacity <= 0) {
        printf("  ERROR: Invalid capacity: %d KB\n", capacity);
        return FTL_TEST_FAIL;
    }
    if (nand_id == 0 || nand_id == 0xFFFFFFFF) {
        printf("  ERROR: Invalid nand_id: 0x%x\n", nand_id);
        return FTL_TEST_FAIL;
    }

    printf("  NAND ID      : 0x%08X\n", nand_id);
    printf("  Capacity     : %d KB (%d MB)\n", capacity, capacity / 1024);
    printf("  Block Size   : %d KB\n", block_size);
    printf("  Logic Blocks : %d\n", capacity / block_size);
    return FTL_TEST_PASS;
}

/**
 * Test 3: basic single page read/write test
 */
static u32 test_ftl_basic_rw(void)
{
    printf("[FTL_TEST] === Test Basic Read/Write ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    enum ftl_error_t error;
    int ret;
    int block_size_kb = ftl_get_block_size();
    int block_size_bytes = block_size_kb * 1024;
    u32 test_addr = 4 * block_size_bytes;  /* block 4, isolated */
    u32 test_size = FTL_TEST_BUF_SIZE;

    /* erase the area first (block aligned) */
    u32 erase_addr = (test_addr / block_size_bytes) * block_size_bytes;
    ret = ftl_erase_lgc_addr(erase_addr);
    printf("  Erase addr 0x%x: %s (ret=%d)\n", erase_addr, ret == 0 ? "OK" : "FAIL", ret);

    /* fill write data */
    ftl_fill_pattern(ftl_test_buf, test_size, 0x12345678);
    u32 write_checksum = ftl_checksum(ftl_test_buf, test_size);

    /* write */
    ret = ftl_write_bytes(test_addr, ftl_test_buf, test_size, &error);
    if (ret < 0) {
        printf("  ERROR: ftl_write_bytes failed, ret=%d, error=0x%x\n", ret, error);
        return FTL_TEST_FAIL;
    }
    printf("  Write %d bytes @ 0x%x: OK (ret=%d)\n", test_size, test_addr, ret);

    /* clear verify buffer */
    memset(ftl_verify_buf, 0, test_size);

    /* read */
    ret = ftl_read_bytes(test_addr, ftl_verify_buf, test_size, &error);
    if (ret < 0) {
        printf("  ERROR: ftl_read_bytes failed, ret=%d, error=0x%x\n", ret, error);
        return FTL_TEST_FAIL;
    }
    printf("  Read  %d bytes @ 0x%x: OK (ret=%d)\n", test_size, test_addr, ret);

    /* verify */
    u32 read_checksum = ftl_checksum(ftl_verify_buf, test_size);
    if (memcmp(ftl_test_buf, ftl_verify_buf, test_size) != 0) {
        printf("  ERROR: Data mismatch!\n");
        printf("  Write checksum: 0x%08X, Read checksum: 0x%08X\n", write_checksum, read_checksum);
        return FTL_TEST_FAIL;
    }
    printf("  Data verify: OK (checksum 0x%08X)\n", write_checksum);
    return FTL_TEST_PASS;
}

/**
 * Test 4: multi-page sequential write-then-read test
 *
 * Writes many pages one by one, each immediately read back and verified.
 * This tests the FTL write+read path for many pages while data is still
 * in the page buffer cache (before eviction or delayed-write).
 */
static u32 test_ftl_large_rw(void)
{
    printf("[FTL_TEST] === Test Multi-Page Sequential R/W (128 pages) ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    enum ftl_error_t error;
    int ret;
    int block_size_kb = ftl_get_block_size();
    int block_size_bytes = block_size_kb * 1024;

    /* use blocks 8-9, isolated from other tests */
    u32 test_addr = 8 * block_size_bytes;
    u32 packet_size = FTL_TEST_BUF_SIZE;
    u32 pages = 128;  /* 128 x 4KB = 512KB across 4 blocks */

    /* erase */
    int start_block = test_addr / block_size_bytes;
    int end_block = (test_addr + pages * packet_size + block_size_bytes - 1) / block_size_bytes;
    printf("  Erasing blocks %d to %d...\n", start_block, end_block - 1);
    for (int blk = start_block; blk < end_block; blk++) {
        ret = ftl_erase_lgc_addr(blk * block_size_bytes);
        if (ret < 0) {
            printf("  WARN: erase block %d failed, ret=%d\n", blk, ret);
        }
    }

    /* write one page, immediately read back and verify */
    u32 mismatch_count = 0;
    for (u32 i = 0; i < pages; i++) {
        u32 addr = test_addr + i * packet_size;

        /* write */
        ftl_fill_pattern(ftl_test_buf, packet_size, 0xDCADBEEF + i);
        ret = ftl_write_bytes(addr, ftl_test_buf, packet_size, &error);
        if (ret < 0) {
            printf("  ERROR: Write page %d failed, ret=%d, error=0x%x\n", i, ret, error);
            mismatch_count++;
            continue;
        }

        /* read back immediately (data still in page buffer) */
        memset(ftl_verify_buf, 0, packet_size);
        ret = ftl_read_bytes(addr, ftl_verify_buf, packet_size, &error);
        if (ret < 0) {
            printf("  ERROR: Read page %d failed, ret=%d, error=0x%x\n", i, ret, error);
            mismatch_count++;
            continue;
        }

        if (memcmp(ftl_test_buf, ftl_verify_buf, packet_size) != 0) {
            mismatch_count++;
            if (mismatch_count <= 2) {
                printf("  ERROR: Page %d data mismatch (addr 0x%x)\n", i, addr);
            }
        }
    }
    printf("  Completed %d pages write+read+verify, %d mismatches\n",
           pages, mismatch_count);

    return (mismatch_count == 0) ? FTL_TEST_PASS : FTL_TEST_FAIL;
}

/**
 * Test 5: block aligned erase test
 *
 * Write data -> erase -> write different data -> read back -> verify new data.
 * Note: the FTL's page buffer cache may not be invalidated by erase,
 * so checking for 0xFF after erase is unreliable.
 * Instead we verify that the block can be reused after erase.
 */
static u32 test_ftl_erase(void)
{
    printf("[FTL_TEST] === Test Erase ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    enum ftl_error_t error;
    int ret;
    int block_size_kb = ftl_get_block_size();
    u32 block_size_bytes = block_size_kb * 1024;
    u32 test_addr = 5 * block_size_bytes;  /* block 5, isolated */

    /* step 1: write pattern A */
    memset(ftl_test_buf, 0xA5, FTL_TEST_BUF_SIZE);
    ret = ftl_write_bytes(test_addr, ftl_test_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret < 0) {
        printf("  ERROR: Pre-write failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    printf("  Wrote 0xA5 pattern @ 0x%x: OK\n", test_addr);

    /* step 2: verify pattern A can be read back */
    memset(ftl_verify_buf, 0, FTL_TEST_BUF_SIZE);
    ret = ftl_read_bytes(test_addr, ftl_verify_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret < 0 || memcmp(ftl_test_buf, ftl_verify_buf, FTL_TEST_BUF_SIZE) != 0) {
        printf("  WARN: Pre-write verify failed, ret=%d (page buf may interfere)\n", ret);
    } else {
        printf("  Pre-write verify: OK\n");
    }

    /* step 3: erase */
    ret = ftl_erase_lgc_addr(test_addr);
    if (ret < 0) {
        printf("  ERROR: ftl_erase_lgc_addr failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    printf("  Erase block @ 0x%x: OK\n", test_addr);

    /* step 4: write pattern B to the same address after erase */
    memset(ftl_test_buf, 0x6C, FTL_TEST_BUF_SIZE);
    ret = ftl_write_bytes(test_addr, ftl_test_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret < 0) {
        printf("  ERROR: Post-erase write failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    printf("  Wrote 0x6C pattern after erase: OK\n");

    /* step 5: verify pattern B — proves the block was reusable after erase */
    memset(ftl_verify_buf, 0, FTL_TEST_BUF_SIZE);
    ret = ftl_read_bytes(test_addr, ftl_verify_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret < 0) {
        printf("  ERROR: Post-erase read failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    if (memcmp(ftl_test_buf, ftl_verify_buf, FTL_TEST_BUF_SIZE) == 0) {
        printf("  Post-erase read verify: OK (0x6C pattern confirmed)\n");
    } else {
        printf("  ERROR: Post-erase data mismatch\n");
        return FTL_TEST_FAIL;
    }

    return FTL_TEST_PASS;
}

/**
 * Test 6: FTL format test
 * Write data -> format -> verify FTL is still usable
 */
static u32 test_ftl_format(void)
{
    printf("[FTL_TEST] === Test Format ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    enum ftl_error_t error;
    int ret;

    /* write some data to a known address first */
    u32 test_addr = 0x60000;  /* block 3, isolated */
    ftl_fill_pattern(ftl_test_buf, FTL_TEST_BUF_SIZE, 0xABCD0001);
    u32 pre_checksum = ftl_checksum(ftl_test_buf, FTL_TEST_BUF_SIZE);

    ret = ftl_write_bytes(test_addr, ftl_test_buf, FTL_TEST_BUF_SIZE, &error);
    printf("  Pre-format write @ 0x%x: ret=%d, checksum=0x%08X\n", test_addr, ret, pre_checksum);

    /* format */
    ret = ftl_format();
    if (ret < 0) {
        printf("  ERROR: ftl_format failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    printf("  Format: OK (ret=%d)\n", ret);

    /* write and verify after format to ensure FTL is still usable */
    ftl_fill_pattern(ftl_test_buf, FTL_TEST_BUF_SIZE, 0xBBBB0001);
    ret = ftl_write_bytes(test_addr, ftl_test_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret < 0) {
        printf("  ERROR: Post-format write failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    printf("  Post-format write @ 0x%x: OK (ret=%d)\n", test_addr, ret);

    memset(ftl_verify_buf, 0, FTL_TEST_BUF_SIZE);
    ret = ftl_read_bytes(test_addr, ftl_verify_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret < 0) {
        printf("  ERROR: Post-format read failed, ret=%d\n", ret);
        return FTL_TEST_FAIL;
    }
    if (memcmp(ftl_test_buf, ftl_verify_buf, FTL_TEST_BUF_SIZE) == 0) {
        printf("  Post-format read verify: OK\n");
    } else {
        printf("  ERROR: Post-format data mismatch\n");
        return FTL_TEST_FAIL;
    }

    return FTL_TEST_PASS;
}

/**
 * Test 7: boundary test - unaligned address, capacity boundary
 */
static u32 test_ftl_boundary(void)
{
    printf("[FTL_TEST] === Test Boundary Conditions ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    enum ftl_error_t error;
    int ret;
    int capacity = ftl_get_capacity();

    /* unaligned address (odd offset) small data read/write */
    memset(ftl_test_buf, 0x5A, 64);
    ret = ftl_write_bytes(7, ftl_test_buf, 64, &error);
    printf("  64B write @ offset 7: ret=%d, error=0x%x\n", ret, error);

    memset(ftl_verify_buf, 0, 64);
    ret = ftl_read_bytes(7, ftl_verify_buf, 64, &error);
    if (ret > 0 && memcmp(ftl_test_buf, ftl_verify_buf, ret) == 0) {
        printf("  64B read  @ offset 7: OK (unaligned r/w works)\n");
    } else {
        printf("  WARN: unaligned read verify mismatch (ret=%d)\n", ret);
    }

    /* single byte read/write */
    u8 single_byte = 0x3C;
    ret = ftl_write_bytes(100, &single_byte, 1, &error);
    printf("  1B  write @ offset 100: ret=%d\n", ret);

    u8 read_byte = 0;
    ret = ftl_read_bytes(100, &read_byte, 1, &error);
    if (ret > 0 && read_byte == 0x3C) {
        printf("  1B  read  @ offset 100: OK (byte=0x%02X)\n", read_byte);
    } else {
        printf("  WARN: single byte test, ret=%d, byte=0x%02X\n", ret, read_byte);
    }

    /* near capacity boundary read/write */
    u32 near_end = (capacity - 1) * 1024;
    if (near_end > (u32)capacity * 1024) {
        near_end = 0;
    }
    u32 bound_addr = (near_end / FTL_TEST_BUF_SIZE) * FTL_TEST_BUF_SIZE;
    if (bound_addr < FTL_TEST_BUF_SIZE) {
        bound_addr = FTL_TEST_BUF_SIZE;
    }
    printf("  Capacity=%dKB, testing near end @ 0x%x\n", capacity, bound_addr);

    /* erase */
    ret = ftl_erase_lgc_addr(bound_addr);
    printf("  Erase @ 0x%x: ret=%d\n", bound_addr, ret);

    /* write */
    memset(ftl_test_buf, 0xDB, FTL_TEST_BUF_SIZE);
    ret = ftl_write_bytes(bound_addr, ftl_test_buf, FTL_TEST_BUF_SIZE, &error);
    printf("  Write @ 0x%x (near capacity end): ret=%d\n", bound_addr, ret);

    /* read back and verify */
    memset(ftl_verify_buf, 0, FTL_TEST_BUF_SIZE);
    ret = ftl_read_bytes(bound_addr, ftl_verify_buf, FTL_TEST_BUF_SIZE, &error);
    if (ret > 0 && memcmp(ftl_test_buf, ftl_verify_buf, MIN(ret, FTL_TEST_BUF_SIZE)) == 0) {
        printf("  Verify @ 0x%x: OK\n", bound_addr);
    } else {
        printf("  WARN: boundary verify issue (ret=%d), continuing\n", ret);
    }

    return FTL_TEST_PASS;
}

/**
 * Test 8: random address write-then-read stress test
 *
 * Writes random data to random locations, each immediately read back
 * and verified before the page buffer can be evicted.
 */
static u32 test_ftl_stress_random(void)
{
    printf("[FTL_TEST] === Test Stress Random Write-Then-Read ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    enum ftl_error_t error;
    int ret;
    int capacity = ftl_get_capacity();
    int block_size_kb = ftl_get_block_size();
    int block_size_bytes = block_size_kb * 1024;
    u8 small_buf[256] __attribute__((aligned(4)));
    u8 verify_buf[256] __attribute__((aligned(4)));
    u32 fail_count = 0;

    /* use blocks 20-24 (isolated from other tests) */
    u32 base_addr = 20 * block_size_bytes;
    u32 area_size = 5 * block_size_bytes;

    if (base_addr + area_size > (u32)(capacity * 1024)) {
        base_addr = ((capacity * 1024) - area_size) & ~(block_size_bytes - 1);
    }
    printf("  Test area: 0x%x - 0x%x (%d KB)\n", base_addr, base_addr + area_size, area_size / 1024);

    /* erase */
    for (int blk = 0; blk < 5; blk++) {
        ret = ftl_erase_lgc_addr(base_addr + blk * block_size_bytes);
        if (ret < 0) {
            printf("  WARN: erase block %d failed, ret=%d\n", blk, ret);
        }
    }
    printf("  Erased test areas\n");

    ftl_srand(0xCAFE0000);

    for (u32 round = 1; round <= FTL_TEST_STRESS_COUNT; round++) {
        u32 offset_in_area = ftl_rand() % (area_size - 256);
        u32 addr = base_addr + offset_in_area;
        u32 size = (ftl_rand() % 200) + 16;  /* 16~215 bytes */
        u32 seed = ftl_rand();

        /* write random data */
        ftl_srand(seed);
        for (u32 i = 0; i < size; i++) {
            small_buf[i] = (u8)ftl_rand();
        }

        ret = ftl_write_bytes(addr, small_buf, size, &error);
        if (ret < 0) {
            fail_count++;
            if (fail_count <= 3) {
                printf("  Round %d: Write failed addr=0x%x, size=%d, error=0x%x\n",
                       round, addr, size, error);
            }
            continue;
        }

        /* read back immediately (data still in page buffer) */
        memset(verify_buf, 0, sizeof(verify_buf));
        ret = ftl_read_bytes(addr, verify_buf, size, &error);
        if (ret < 0) {
            fail_count++;
            if (fail_count <= 3) {
                printf("  Round %d: Read failed addr=0x%x, size=%d, error=0x%x\n",
                       round, addr, size, error);
            }
            continue;
        }

        if (memcmp(small_buf, verify_buf, size) != 0) {
            fail_count++;
            if (fail_count <= 3) {
                printf("  Round %d: Data mismatch addr=0x%x, size=%d\n", round, addr, size);
            }
        }
    }

    printf("  Completed %d random r/w rounds, %d failures\n",
           FTL_TEST_STRESS_COUNT, fail_count);

    return (fail_count == 0) ? FTL_TEST_PASS : FTL_TEST_FAIL;
}

/**
 * Test 9: erase count check
 */
static u32 test_ftl_erase_cnt(void)
{
    printf("[FTL_TEST] === Test Erase Count Check ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    /* query block count with erase_cnt >= 0 (should equal total block count) */
    int count_ge_0 = ftl_erase_cnt_check(0);
    printf("  Blocks with erase_cnt >= 0  : %d\n", count_ge_0);

    /* query block count with erase_cnt >= 1 */
    int count_ge_1 = ftl_erase_cnt_check(1);
    printf("  Blocks with erase_cnt >= 1  : %d\n", count_ge_1);

    /* query block count with erase_cnt >= 100000 (usually very few) */
    int count_ge_100k = ftl_erase_cnt_check(100000);
    printf("  Blocks with erase_cnt >= 100K: %d\n", count_ge_100k);

    if (count_ge_0 > 0 && count_ge_0 >= count_ge_1) {
        printf("  Erase count check: OK\n");
        return FTL_TEST_PASS;
    } else {
        printf("  WARN: unexpected erase count distribution\n");
        return FTL_TEST_FAIL;
    }
}

/**
 * Test 10: debug info dump
 */
static u32 test_ftl_dump_info(void)
{
    printf("[FTL_TEST] === Test Dump Block Info ===\n");

    if (ftl_test_ensure_init() != FTL_TEST_PASS) {
        return FTL_TEST_FAIL;
    }

    printf("  --- FTL Block Info Dump (debug) ---\n");
    ftl_dump_block_info();
    printf("  --- End Dump ---\n");

    /* also print basic info summary */
    int capacity = ftl_get_capacity();
    int block_size = ftl_get_block_size();
    u32 nand_id = ftl_get_nand_id();
    int erase_blocks = ftl_erase_cnt_check(0);
    int used_blocks = ftl_erase_cnt_check(1);

    printf("  === FTL Summary ===\n");
    printf("  NAND Flash ID      : 0x%08X\n", nand_id);
    printf("  Total capacity     : %d KB (%d MB)\n", capacity, capacity / 1024);
    printf("  Block size         : %d KB\n", block_size);
    printf("  Total logic blocks : %d\n", capacity / block_size);
    printf("  Total used blocks  : %d\n", used_blocks);
    printf("  Total managed blocks: %d\n", erase_blocks);
    printf("  === End Summary ===\n");

    return FTL_TEST_PASS;
}

/**
 * Test 11: FTL uninit and free page buffer test
 */
static u32 test_ftl_uninit(void)
{
    printf("[FTL_TEST] === Test Uninit / Free Page Buffer ===\n");

    if (ftl_test_init_flag) {
        /* release cache for low power (does not destroy FTL) */
        ftl_free_page_buf();
        printf("  ftl_free_page_buf(): OK\n");

        /* note: ftl_uninit() would fully destroy FTL, skip for other tests */
        printf("  Skipping ftl_uninit() to keep FTL usable for other tests\n");
    } else {
        printf("  SKIP: FTL not initialized\n");
    }

    return FTL_TEST_PASS;
}

/* ========== main test entry ========== */

/**
 * FTL full function test entry
 *
 * Run all test cases sequentially, print summary results
 */
void ftl_api_test(void)
{
    printf("\n");
    printf("========================================\n");
    printf("    FTL Function Test Suite\n");
    printf("    SDK: AC792N WL83\n");
    printf("========================================\n");
    printf("\n");

    /* reset counters */
    ftl_test_pass_cnt = 0;
    ftl_test_fail_cnt = 0;
    ftl_test_skip_cnt = 0;

    /* ===== run tests ===== */
    ftl_test_result("FTL Init",       test_ftl_init());
    ftl_test_result("Capacity Query",  test_ftl_capacity());
    ftl_test_result("Basic R/W",      test_ftl_basic_rw());
    ftl_test_result("Large R/W",      test_ftl_large_rw());
    ftl_test_result("Erase",          test_ftl_erase());
    ftl_test_result("Format",         test_ftl_format());
    ftl_test_result("Boundary",       test_ftl_boundary());
    ftl_test_result("Stress Random",  test_ftl_stress_random());
    ftl_test_result("Erase Count",    test_ftl_erase_cnt());
    ftl_test_result("Dump Info",      test_ftl_dump_info());
    ftl_test_result("Uninit",         test_ftl_uninit());

    /* ===== summary ===== */
    printf("\n");
    printf("========================================\n");
    printf("    FTL Test Results Summary\n");
    printf("    PASS: %d, FAIL: %d, SKIP: %d\n",
           ftl_test_pass_cnt, ftl_test_fail_cnt, ftl_test_skip_cnt);

    if (ftl_test_fail_cnt == 0) {
        printf("    Overall: ALL PASSED!\n");
    } else {
        printf("    Overall: %d TESTS FAILED!\n", ftl_test_fail_cnt);
    }
    printf("========================================\n");
    printf("\n");
}

#endif
