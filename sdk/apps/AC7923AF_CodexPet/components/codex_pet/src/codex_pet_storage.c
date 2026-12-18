/* SPDX-License-Identifier: Apache-2.0
 *
 * 💾 Codex Pet 动态素材 A/B 分区存储 - 杰理 AC7923A 适配版
 *
 * 源工程 (ESP32-P4) 用 esp_partition + mmap; 杰理 WL83 的 SPI Flash 不做数据段
 * 内存映射, 因此这里改成:
 *   - 分区: isd_config_rule.c 的 [RESERVED_CONFIG] 里预留 PETA 区 (见下方地址常量),
 *           该区不参与杰理文件系统分配, 也不会被升级流程擦掉 (PETA_OPT=1)。
 *   - 读写: norflash_write() + norflash_origin_read() 是官方成对的"不加解密"接口。
 *           注意本区地址低于 VM 区, 用 norflash_read() 会走系统加解密, 与写入不配对,
 *           所以全程只用 origin_read。
 *   - "mmap": map_active_slot() 把整包读进 SDRAM (16 MB, malloc 即可),
 *           codex_pet.c 用完后调 release_mapping() 释放。这样"擦写前必须先解除映射"
 *           的约束天然成立, 语义与源工程一致。
 *
 * 素材包格式 (codex_pet_package.h) 与上位机完全一致, 含包头 CRC、载荷 CRC 与
 * SHA-256 三重校验, 断电时旧槽仍然完整。
 */

#include "codex_pet_storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/includes.h"
#include "device/device.h"
#include "asm/sfc_norflash_api.h"
#include "esp_log.h"

static const char *TAG = "pet_storage";

/* 📍 预留分区: 与 cpu/wl83/tools/isd_config_rule.c 的 PETA_ADR/PETA_LEN 必须一致。
 * Flash 布局: app.bin (约 8 MB) → VM 0xC00000 → BTIF 0xC0A000 → 素材双槽
 * 0xC10000..0xFF0000 → 顶部 64K 留给 AUTO 定址的 USER/LOG 区。 */
#define PET_FLASH_BASE        0x00C10000u
#define PET_FLASH_TOTAL       0x003E0000u   /* 3.875 MB */
#define PET_SLOT_COUNT        2
#define PET_SLOT_SIZE         (PET_FLASH_TOTAL / PET_SLOT_COUNT)  /* 约 1.94 MB */

#define PET_FLASH_BLOCK       4096u
#define PET_SLOT_MIN_SIZE     0x100000u

typedef struct {
    bool valid;
    codex_pet_package_header_t header;
} slot_info_t;

typedef struct {
    bool active;
    bool failed;
    int target_slot;
    size_t expected_size;
    size_t received_size;
    size_t erased_bytes;        /* 目标槽起始处已擦除的字节数, 随写入按扇区推进 */
    uint32_t payload_crc;
    char expected_avatar_id[64];
    uint8_t expected_sha256[32];
    codex_pet_package_header_t header;
} transfer_t;

static bool s_initialized;
static bool s_flash_ready;
static slot_info_t s_slots[PET_SLOT_COUNT];
static int s_active_slot = -1;
static uint8_t *s_active_data;      /* 活动槽整包在 SDRAM 的副本, 相当于源工程的 mmap */
static transfer_t s_transfer;

/* ---------------------------------------------------------------- CRC / SHA */

/* 与源工程 crc32_update() 位级一致: ESP 的 esp_rom_crc32_le() 自带首尾取反,
 * ~esp_rom_crc32_le(~crc, ...) 展开后就是不带取反的标准反射式 CRC-32 迭代。 */
static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
        }
    }
    return crc;
}

static uint32_t crc32_bytes(const uint8_t *data, size_t size)
{
    return crc32_update(0xFFFFFFFFu, data, size) ^ 0xFFFFFFFFu;
}

static bool parse_sha256(const char *hex, uint8_t out[32])
{
    if (!hex || strlen(hex) != 64) return false;
    for (size_t i = 0; i < 32; ++i) {
        unsigned value = 0;
        for (size_t j = 0; j < 2; ++j) {
            char c = hex[i * 2 + j];
            unsigned digit;
            if (c >= '0' && c <= '9') digit = (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') digit = (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = (unsigned)(c - 'A' + 10);
            else return false;
            value = value * 16 + digit;
        }
        out[i] = (uint8_t)value;
    }
    return true;
}

static void format_sha256(const uint8_t sha[32], char out[65])
{
    static const char HEX[] = "0123456789abcdef";
    for (size_t i = 0; i < 32; ++i) {
        out[i * 2] = HEX[sha[i] >> 4];
        out[i * 2 + 1] = HEX[sha[i] & 0x0F];
    }
    out[64] = '\0';
}

/* ------------------------------------------------------------- flash 原语 */

static esp_err_t flash_ready(void)
{
    if (s_flash_ready) return ESP_OK;
    /* 多次 open 无副作用 (官方 flash_api 说明)。 */
    if (norflash_open(NULL, NULL, NULL) < 0) {
        ESP_LOGE(TAG, "❌ 打开 NOR Flash 失败");
        return ESP_FAIL;
    }
    s_flash_ready = true;
    return ESP_OK;
}

static size_t slot_offset(int slot)
{
    return PET_FLASH_BASE + (size_t)slot * PET_SLOT_SIZE;
}

static esp_err_t flash_read(size_t offset, void *buf, size_t len)
{
    if (flash_ready() != ESP_OK) return ESP_FAIL;
    /* 本区在 VM 之前, 只能用 origin_read 与 norflash_write 配对, 不能用 norflash_read。 */
    return norflash_origin_read((u8 *)buf, (u32)offset, (u32)len) < 0 ? ESP_FAIL : ESP_OK;
}

static esp_err_t flash_write(size_t offset, const void *buf, size_t len)
{
    if (flash_ready() != ESP_OK) return ESP_FAIL;
    return norflash_write(NULL, (void *)buf, (u32)len, (u32)offset) < 0 ? ESP_FAIL : ESP_OK;
}

/* 本 SDK 的 cpu.a 没有导出 norflash_erase_zone(), 只有 norflash_ioctl();
 * 按官方 flash_api 说明 IOCTL_ERASE_SECTOR 的 arg 就是要擦的扇区地址。
 *
 * ⚠️ 只用 4 KiB 扇区擦, 不用 IOCTL_ERASE_BLOCK (64 KiB): 本板 board_ac7923af.h
 * 定义了 CONFIG_SFC_ENABLE, 于是 lib_driver_config.c 里 norflash_write_cpu_unhold=0,
 * 写/擦 Flash 期间会 hold CPU 并关掉所有中断。扇区擦典型 ~45 ms, 块擦要 150~400 ms ——
 * 后者足以让 USB 掉线甚至喂不上看门狗。每擦一个扇区就让出调度, 把关中断窗口
 * 限制在单次扇区擦时间内。 */
static esp_err_t flash_erase(size_t offset, size_t len)
{
    if (flash_ready() != ESP_OK) return ESP_FAIL;
    for (size_t done = 0; done < len; done += PET_FLASH_BLOCK) {
        if (norflash_ioctl(NULL, IOCTL_ERASE_SECTOR, (u32)(offset + done)) < 0) {
            return ESP_FAIL;
        }
        os_time_dly(1);
    }
    return ESP_OK;
}

/* 目标槽按需擦除: 写到哪个扇区就擦到哪个扇区, 把 150 多个扇区、共 8 秒以上的
 * 擦除摊进传输过程 (USB 自带 NAK 流控), avatar_ready 不再被整槽擦除拖到上位机
 * 15 秒超时之后。写入严格顺序递增, 所以只需记录已擦除的前缀长度。 */
static esp_err_t ensure_erased(size_t end)
{
    while (s_transfer.erased_bytes < end) {
        esp_err_t ret = flash_erase(slot_offset(s_transfer.target_slot) + s_transfer.erased_bytes,
                                    PET_FLASH_BLOCK);
        if (ret != ESP_OK) return ret;
        s_transfer.erased_bytes += PET_FLASH_BLOCK;
    }
    return ESP_OK;
}

/* --------------------------------------------------------- 包头 / 载荷校验 */

static bool header_crc_valid(const codex_pet_package_header_t *header)
{
    codex_pet_package_header_t copy = *header;
    uint32_t expected = copy.header_crc32;
    copy.header_crc32 = 0;
    return crc32_bytes((const uint8_t *)&copy, sizeof(copy)) == expected;
}

static bool header_layout_valid(const codex_pet_package_header_t *header)
{
    if (memcmp(header->magic, CODEX_PET_PACKAGE_MAGIC, 4) != 0 ||
        header->version != CODEX_PET_PACKAGE_VERSION ||
        header->header_size != CODEX_PET_PACKAGE_HEADER_SIZE ||
        header->total_size < CODEX_PET_PACKAGE_HEADER_SIZE ||
        header->total_size > PET_SLOT_SIZE ||
        header->width == 0 || header->height == 0 ||
        header->frame_count == 0 ||
        header->frame_count > CODEX_PET_PACKAGE_MAX_FRAMES ||
        header->anim_entry_count == 0 ||
        header->anim_entry_count > CODEX_PET_PACKAGE_MAX_ANIM_ENTRIES ||
        header->state_count != CODEX_PET_PACKAGE_STATE_COUNT ||
        header->pixel_format != CODEX_PET_PACKAGE_PIXEL_I8 ||
        header->avatar_id[0] == '\0' ||
        header->avatar_id[sizeof(header->avatar_id) - 1] != '\0') {
        return false;
    }

    uint64_t state_end = (uint64_t)header->state_table_offset +
                         (uint64_t)header->state_count * sizeof(codex_pet_package_state_t);
    uint64_t frame_end = (uint64_t)header->frame_table_offset +
                         (uint64_t)header->anim_entry_count * sizeof(codex_pet_package_frame_t);
    uint64_t pixel_end = (uint64_t)header->pixel_data_offset + header->pixel_data_size;
    uint64_t frame_bytes = CODEX_PET_PACKAGE_I8_PALETTE_SIZE +
                           (uint64_t)header->width * header->height;
    uint64_t expected_pixels = frame_bytes * header->frame_count;
    /* 展开后 4 字节/像素; 装得进槽但展不开的包一律不收, 否则它会以最高
     * generation 留在 Flash 里, 下次开机又选中它、再次展开失败。 */
    uint64_t expanded_bytes = (uint64_t)header->width * header->height * 4u *
                              header->frame_count;
    if (expanded_bytes > CODEX_PET_PACKAGE_MAX_EXPANDED_BYTES) return false;
    return header->state_table_offset >= header->header_size &&
           header->frame_table_offset >= state_end &&
           header->pixel_data_offset >= frame_end &&
           pixel_end == header->total_size &&
           header->pixel_data_size == expected_pixels;
}

static bool verify_payload_crc(int slot, const codex_pet_package_header_t *header)
{
    uint8_t *buffer = malloc(PET_FLASH_BLOCK);
    if (!buffer) return false;

    uint32_t crc = 0xFFFFFFFFu;
    size_t offset = header->header_size;
    size_t remaining = header->total_size - header->header_size;
    while (remaining > 0) {
        size_t chunk = remaining < PET_FLASH_BLOCK ? remaining : PET_FLASH_BLOCK;
        if (flash_read(slot_offset(slot) + offset, buffer, chunk) != ESP_OK) {
            free(buffer);
            return false;
        }
        crc = crc32_update(crc, buffer, chunk);
        offset += chunk;
        remaining -= chunk;
    }
    free(buffer);
    return (crc ^ 0xFFFFFFFFu) == header->payload_crc32;
}

/* 动画表语义校验独立于 CRC: CRC 保证字节完整, 这里保证索引不越界。 */
static bool animation_valid(int slot, const codex_pet_package_header_t *header)
{
    codex_pet_package_state_t states[CODEX_PET_PACKAGE_STATE_COUNT];
    codex_pet_package_frame_t *entries =
        malloc(sizeof(codex_pet_package_frame_t) * CODEX_PET_PACKAGE_MAX_ANIM_ENTRIES);
    if (!entries) return false;

    bool ok = flash_read(slot_offset(slot) + header->state_table_offset,
                         states, sizeof(states)) == ESP_OK &&
              flash_read(slot_offset(slot) + header->frame_table_offset, entries,
                         header->anim_entry_count * sizeof(entries[0])) == ESP_OK;
    for (unsigned i = 0; ok && i < header->anim_entry_count; ++i) {
        if (entries[i].frame_index >= header->frame_count ||
            entries[i].duration_ms == 0) {
            ok = false;
        }
    }
    for (unsigned i = 0; ok && i < CODEX_PET_PACKAGE_STATE_COUNT; ++i) {
        if (states[i].entry_count == 0 ||
            (uint32_t)states[i].first_entry + states[i].entry_count >
                header->anim_entry_count) {
            ok = false;
        }
    }
    free(entries);
    return ok;
}

static bool scan_slot(int slot, slot_info_t *info)
{
    memset(info, 0, sizeof(*info));
    if (flash_read(slot_offset(slot), &info->header, sizeof(info->header)) != ESP_OK) {
        return false;
    }
    if (!header_layout_valid(&info->header) || !header_crc_valid(&info->header)) {
        return false;
    }
    if (!verify_payload_crc(slot, &info->header) || !animation_valid(slot, &info->header)) {
        ESP_LOGW(TAG, "⚠️ 宠物素材槽 %c 载荷 CRC 校验失败", 'A' + slot);
        return false;
    }
    info->valid = true;
    return true;
}

/* -------------------------------------------------------------- 活动槽副本 */

/* 源工程用 esp_partition_mmap 拿到 Flash 直接地址; 杰理这边整包读进 SDRAM。 */
static esp_err_t map_active_slot(int slot)
{
    size_t total = s_slots[slot].header.total_size;
    uint8_t *buf = malloc(total);
    if (!buf) {
        ESP_LOGE(TAG, "❌ 素材副本内存分配失败: size=%u", (unsigned)total);
        return ESP_ERR_NO_MEM;
    }
    if (flash_read(slot_offset(slot), buf, total) != ESP_OK) {
        free(buf);
        return ESP_FAIL;
    }
    if (s_active_data) free(s_active_data);
    s_active_data = buf;
    s_active_slot = slot;
    return ESP_OK;
}

/* ------------------------------------------------------------------- 公共 API */

esp_err_t codex_pet_storage_init(void)
{
    if (s_initialized) return ESP_OK;
    if (flash_ready() != ESP_OK) return ESP_FAIL;
    if (PET_SLOT_SIZE < PET_SLOT_MIN_SIZE) {
        ESP_LOGE(TAG, "❌ 宠物素材槽过小: %u", (unsigned)PET_SLOT_SIZE);
        return ESP_ERR_NOT_FOUND;
    }

    int best = -1;
    for (int slot = 0; slot < PET_SLOT_COUNT; ++slot) {
        if (scan_slot(slot, &s_slots[slot]) &&
            (best < 0 || s_slots[slot].header.generation >
                             s_slots[best].header.generation)) {
            best = slot;
        }
    }
    if (best >= 0) {
        esp_err_t ret = map_active_slot(best);
        if (ret != ESP_OK) return ret;
        ESP_LOGI(TAG, "✅ 已加载宠物素材槽 %c：%s generation=%u",
                 'A' + best, s_slots[best].header.avatar_id,
                 (unsigned)s_slots[best].header.generation);
    } else {
        ESP_LOGI(TAG, "💾 宠物素材分区为空，使用固件内置形象");
    }
    s_initialized = true;
    return ESP_OK;
}

esp_err_t codex_pet_storage_begin(size_t total_size, const char *avatar_id,
                                  const char *sha256_hex)
{
    esp_err_t ret = codex_pet_storage_init();
    if (ret != ESP_OK) return ret;
    if (s_transfer.active) return ESP_ERR_INVALID_STATE;
    /* 活动槽副本还在时不允许擦写: 与源工程一样先要求上层释放, 保证宠物不会
     * 在擦除期间拿着即将失效的帧数据。 */
    if (s_active_data) return ESP_ERR_INVALID_STATE;
    if (total_size < CODEX_PET_PACKAGE_HEADER_SIZE || total_size > PET_SLOT_SIZE ||
        !avatar_id || !avatar_id[0] || strlen(avatar_id) >= 64) {
        return ESP_ERR_INVALID_ARG;
    }

    transfer_t next;
    memset(&next, 0, sizeof(next));
    next.target_slot = s_active_slot == 0 ? 1 : 0;
    next.expected_size = total_size;
    next.payload_crc = 0xFFFFFFFFu;
    memcpy(next.expected_avatar_id, avatar_id, strlen(avatar_id) + 1);
    if (!parse_sha256(sha256_hex, next.expected_sha256)) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 首扇区会在第一段载荷写入前擦掉, 从那时起缓存中的旧槽信息就不可再用于
     * 状态报告和复用; 这里提前标记, 避免传输期间把它当作可激活的备用槽。 */
    s_slots[next.target_slot].valid = false;

    next.active = true;
    s_transfer = next;
    ESP_LOGI(TAG, "💾 开始接收宠物素材：slot=%c avatar=%s size=%u",
             'A' + s_transfer.target_slot, avatar_id, (unsigned)total_size);
    return ESP_OK;
}

esp_err_t codex_pet_storage_write(const uint8_t *data, size_t size)
{
    if (!s_transfer.active || !data || size == 0 ||
        size > s_transfer.expected_size - s_transfer.received_size) {
        return ESP_ERR_INVALID_ARG;
    }

    size_t stream_offset = s_transfer.received_size;
    size_t consumed = 0;
    /* 包头先留在 RAM, 提交时最后写 Flash: 断电时目标槽首扇区仍是空的, 不会
     * 被误判成有效包。 */
    if (stream_offset < sizeof(s_transfer.header)) {
        size_t header_remaining = sizeof(s_transfer.header) - stream_offset;
        size_t copy_size = size < header_remaining ? size : header_remaining;
        memcpy((uint8_t *)&s_transfer.header + stream_offset, data, copy_size);
        stream_offset += copy_size;
        consumed += copy_size;
    }

    if (consumed < size) {
        size_t payload_size = size - consumed;
        esp_err_t ret = ensure_erased(stream_offset + payload_size);
        if (ret == ESP_OK) {
            ret = flash_write(slot_offset(s_transfer.target_slot) + stream_offset,
                              data + consumed, payload_size);
        }
        if (ret != ESP_OK) {
            s_transfer.failed = true;
            return ret;
        }
        s_transfer.payload_crc = crc32_update(s_transfer.payload_crc,
                                              data + consumed, payload_size);
    }
    s_transfer.received_size += size;
    return ESP_OK;
}

esp_err_t codex_pet_storage_commit(void)
{
    if (!s_transfer.active || s_transfer.failed ||
        s_transfer.received_size != s_transfer.expected_size) {
        return ESP_ERR_INVALID_STATE;
    }
    codex_pet_package_header_t *header = &s_transfer.header;
    if (!header_layout_valid(header) || !header_crc_valid(header) ||
        header->total_size != s_transfer.expected_size ||
        strcmp(header->avatar_id, s_transfer.expected_avatar_id) != 0 ||
        memcmp(header->content_sha256, s_transfer.expected_sha256, 32) != 0 ||
        (s_transfer.payload_crc ^ 0xFFFFFFFFu) != header->payload_crc32 ||
        !animation_valid(s_transfer.target_slot, header)) {
        ESP_LOGE(TAG, "❌ 宠物素材完整性校验失败");
        return ESP_ERR_INVALID_CRC;
    }

    uint32_t generation = 1;
    if (s_active_slot >= 0) {
        generation = s_slots[s_active_slot].header.generation + 1;
        if (generation == 0) generation = 1;
    }
    header->generation = generation;
    header->header_crc32 = 0;
    header->header_crc32 = crc32_bytes((const uint8_t *)header, sizeof(*header));

    /* 载荷从 256 字节起就落在首扇区, 正常情况下它早已擦除; 这里只是兜底。 */
    esp_err_t ret = ensure_erased(PET_FLASH_BLOCK);
    if (ret == ESP_OK) {
        ret = flash_write(slot_offset(s_transfer.target_slot), header, sizeof(*header));
    }
    if (ret != ESP_OK) return ret;

    int target = s_transfer.target_slot;
    char committed_avatar[64];
    memcpy(committed_avatar, header->avatar_id, sizeof(committed_avatar));
    s_slots[target].header = *header;
    s_slots[target].valid = true;
    ret = map_active_slot(target);
    if (ret != ESP_OK) return ret;

    memset(&s_transfer, 0, sizeof(s_transfer));
    ESP_LOGI(TAG, "✅ 宠物素材提交成功：slot=%c avatar=%s generation=%u",
             'A' + target, committed_avatar, (unsigned)generation);
    return ESP_OK;
}

esp_err_t codex_pet_storage_activate(int slot, const char *avatar_id,
                                     const char *sha256_hex)
{
    esp_err_t ret = codex_pet_storage_init();
    if (ret != ESP_OK) return ret;
    if (s_transfer.active || s_active_data) return ESP_ERR_INVALID_STATE;
    if (slot < 0 || slot >= PET_SLOT_COUNT || slot == s_active_slot ||
        !s_slots[slot].valid || !avatar_id || !sha256_hex) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t expected_sha256[32];
    slot_info_t checked;
    if (!scan_slot(slot, &checked)) {
        s_slots[slot].valid = false;
        return ESP_ERR_INVALID_CRC;
    }
    s_slots[slot] = checked;
    const codex_pet_package_header_t *slot_header = &s_slots[slot].header;
    if (!parse_sha256(sha256_hex, expected_sha256) ||
        strcmp(slot_header->avatar_id, avatar_id) != 0 ||
        memcmp(slot_header->content_sha256, expected_sha256, 32) != 0) {
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t *sector = malloc(PET_FLASH_BLOCK);
    if (!sector) return ESP_ERR_NO_MEM;
    ret = flash_read(slot_offset(slot), sector, PET_FLASH_BLOCK);
    if (ret != ESP_OK) {
        free(sector);
        return ret;
    }

    codex_pet_package_header_t *header = (codex_pet_package_header_t *)sector;
    uint32_t generation = s_active_slot >= 0
                              ? s_slots[s_active_slot].header.generation + 1
                              : slot_header->generation + 1;
    if (generation == 0) generation = 1;
    header->generation = generation;
    header->header_crc32 = 0;
    header->header_crc32 = crc32_bytes((const uint8_t *)header, sizeof(*header));

    /* 首扇区同时包含包头和少量载荷, 必须整扇区读改写。断电时旧活动槽仍然
     * 完整, 目标槽只有在整个扇区重新写入后才会恢复为有效包。 */
    s_slots[slot].valid = false;
    ret = flash_erase(slot_offset(slot), PET_FLASH_BLOCK);
    if (ret == ESP_OK) {
        ret = flash_write(slot_offset(slot), sector, PET_FLASH_BLOCK);
    }
    if (ret != ESP_OK) {
        free(sector);
        return ret;
    }

    s_slots[slot].header = *header;
    s_slots[slot].valid = true;
    free(sector);
    ret = map_active_slot(slot);
    if (ret != ESP_OK) return ret;
    ESP_LOGI(TAG, "✅ 已复用宠物素材槽 %c：avatar=%s generation=%u",
             'A' + slot, avatar_id, (unsigned)generation);
    return ESP_OK;
}

void codex_pet_storage_abort(void)
{
    if (s_transfer.active) {
        ESP_LOGW(TAG, "⚠️ 已中止未完成的宠物素材传输");
        /* 按需擦除下, 一个字节都没落盘的传输不会碰目标槽; 重新校验一遍让
         * 槽里原有的包继续可用于状态报告和激活, 不必等到下次开机。 */
        if (s_transfer.erased_bytes == 0) {
            int target = s_transfer.target_slot;
            scan_slot(target, &s_slots[target]);
        }
    }
    memset(&s_transfer, 0, sizeof(s_transfer));
}

bool codex_pet_storage_is_receiving(void)
{
    return s_transfer.active;
}

size_t codex_pet_storage_remaining(void)
{
    return s_transfer.active ? s_transfer.expected_size - s_transfer.received_size : 0;
}

void codex_pet_storage_get_status(codex_pet_storage_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->active_slot = s_active_slot;
    out->receiving = s_transfer.active;
    out->received_size = s_transfer.received_size;
    out->expected_size = s_transfer.expected_size;
    if (s_active_slot >= 0 && s_slots[s_active_slot].valid) {
        const codex_pet_package_header_t *header = &s_slots[s_active_slot].header;
        out->available = true;
        out->active_size = header->total_size;
        memcpy(out->avatar_id, header->avatar_id, sizeof(out->avatar_id));
        format_sha256(header->content_sha256, out->sha256);
    }
    for (int slot = 0; slot < PET_SLOT_COUNT; ++slot) {
        codex_pet_storage_slot_status_t *slot_status = &out->slots[slot];
        if (!s_slots[slot].valid) continue;
        const codex_pet_package_header_t *header = &s_slots[slot].header;
        slot_status->available = true;
        slot_status->size = header->total_size;
        slot_status->generation = header->generation;
        memcpy(slot_status->avatar_id, header->avatar_id, sizeof(slot_status->avatar_id));
        format_sha256(header->content_sha256, slot_status->sha256);
    }
}

const uint8_t *codex_pet_storage_active_data(void)
{
    return s_active_data;
}

const codex_pet_package_header_t *codex_pet_storage_active_header(void)
{
    return s_active_slot >= 0 && s_slots[s_active_slot].valid
               ? &s_slots[s_active_slot].header
               : NULL;
}

void codex_pet_storage_release_mapping(void)
{
    if (s_active_data) {
        free(s_active_data);
        s_active_data = NULL;
    }
}

uint8_t *codex_pet_storage_take_mapping(void)
{
    uint8_t *data = s_active_data;
    s_active_data = NULL;
    return data;
}

esp_err_t codex_pet_storage_map_active(void)
{
    if (s_transfer.active || s_active_slot < 0 || !s_slots[s_active_slot].valid) {
        return ESP_ERR_INVALID_STATE;
    }
    return s_active_data ? ESP_OK : map_active_slot(s_active_slot);
}

void codex_pet_storage_restore_active(int slot)
{
    codex_pet_storage_release_mapping();
    /* 热加载失败仍显示旧素材; 新包保留为备用槽, 允许稍后重试。 */
    s_active_slot = slot >= 0 && slot < PET_SLOT_COUNT && s_slots[slot].valid ? slot : -1;
}
