/* SPDX-License-Identifier: Apache-2.0
 * 复用本项目 codex/bsp 67d70fab 产测的 iic3 地址白名单、身份和寄存器配置。
 * 充电芯片地址 0x6B 不参与探测。只在 Everest 的单独采样任务使用。
 */
#include "device/includes.h"
#include "device/iic.h"

_Static_assert(IOCTL_IIC_START == 0x4901 && IOCTL_IIC_TX_BYTE_WITH_START_BIT == 0x40014904 &&
               IOCTL_IIC_RX_BYTE_WITH_STOP_BIT == 0x80044909, "WL83 IIC ioctl ABI");

typedef enum {
    HW_IMU_MSA321, HW_IMU_QMI8658, HW_IMU_SC7A20
} hw_imu_chip_t;

typedef struct {
    hw_imu_chip_t chip;
    const char *name;
    u8 addr, id_reg, id;
} hw_imu_candidate_t;

static const hw_imu_candidate_t s_imu_candidates[] = {
    {HW_IMU_MSA321,  "MSA321",  0x62, 0x01, 0x13},
    {HW_IMU_MSA321,  "MSA321",  0x26, 0x01, 0x13},
    {HW_IMU_QMI8658, "QMI8658", 0x6A, 0x00, 0x05},
    {HW_IMU_SC7A20,  "SC7A20",  0x18, 0x0F, 0x11},
    {HW_IMU_SC7A20,  "SC7A20",  0x19, 0x0F, 0x11},
};

/* Only the known IMU addresses may receive a register pointer or data write. */
static bool hw_imu_reg_address_allowed(u8 addr)
{
    for (unsigned i = 0; i < sizeof(s_imu_candidates) / sizeof(s_imu_candidates[0]); ++i)
        if (s_imu_candidates[i].addr == addr) return true;
    return false;
}

static int hw_imu_select_register(void *bus, u8 addr, u8 reg)
{
    int ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, addr << 1);
    if (ret) return ret;
    delay(10);
    return dev_ioctl(bus, IOCTL_IIC_TX_BYTE, reg);
}

static int hw_imu_read(void *bus, u8 addr, u8 reg, u8 *data, unsigned count)
{
    if (!hw_imu_reg_address_allowed(addr)) return -1;
    dev_ioctl(bus, IOCTL_IIC_START, 0);
    int ret = hw_imu_select_register(bus, addr, reg);
    if (!ret) {
        delay(10);
        ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_START_BIT, (addr << 1) | 1);
    }
    if (!ret) {
        delay(10);
        for (unsigned i = 0; i < count; ++i) {
            const u32 cmd = i + 1 == count ? IOCTL_IIC_RX_BYTE_WITH_STOP_BIT : IOCTL_IIC_RX_BYTE_WITH_ACK;
            if ((ret = dev_ioctl(bus, cmd, (u32)(uintptr_t)&data[i])) != 0) {
                break;
            }
        }
    }
    if (ret) dev_ioctl(bus, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(bus, IOCTL_IIC_STOP, 0);
    return ret;
}

static int hw_imu_write(void *bus, u8 addr, u8 reg, u8 value)
{
    if (!hw_imu_reg_address_allowed(addr)) return -1;
    dev_ioctl(bus, IOCTL_IIC_START, 0);
    int ret = hw_imu_select_register(bus, addr, reg);
    if (!ret) {
        delay(10);
        ret = dev_ioctl(bus, IOCTL_IIC_TX_BYTE_WITH_STOP_BIT, value);
    }
    if (ret) dev_ioctl(bus, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(bus, IOCTL_IIC_STOP, 0);
    return ret;
}

static bool hw_imu_configure(void *bus, const hw_imu_candidate_t *sensor)
{
    const u8 addr = sensor->addr;
    if (sensor->chip == HW_IMU_MSA321) {
        if (hw_imu_write(bus, addr, 0x11, 0x1E) ||
            hw_imu_write(bus, addr, 0x10, 0x07) ||
            hw_imu_write(bus, addr, 0x0F, 0x02)) {
            return false;
        }
        u8 range = 0xFF, odr = 0xFF, pwr = 0xFF;
        if (hw_imu_read(bus, addr, 0x0F, &range, 1) ||
            hw_imu_read(bus, addr, 0x10, &odr, 1) ||
            hw_imu_read(bus, addr, 0x11, &pwr, 1)) {
            return false;
        }
        return (pwr & 0xC0) == 0x00 && (odr & 0x0F) == 0x07 && (range & 0x03) == 0x02;
    }
    if (sensor->chip == HW_IMU_SC7A20) {
        return !hw_imu_write(bus, addr, 0x23, 0x88) &&
               !hw_imu_write(bus, addr, 0x20, 0x57);
    }

    u8 ctrl1, ctrl7;
    if (hw_imu_read(bus, addr, 0x02, &ctrl1, 1) || hw_imu_read(bus, addr, 0x08, &ctrl7, 1))
        return false;
    /* Wake the serial interface, select little endian and enable address increment. */
    const u8 ctrl1_run = (ctrl1 & ~(BIT(0) | BIT(5))) | BIT(6);
    return (ctrl1 == ctrl1_run || !hw_imu_write(bus, addr, 0x02, ctrl1_run)) &&
           (!(ctrl7 & 0x03) || !hw_imu_write(bus, addr, 0x08, ctrl7 & ~0x03)) &&
           !hw_imu_write(bus, addr, 0x03, 0x25) &&
           !hw_imu_write(bus, addr, 0x04, 0x55) &&
           !hw_imu_write(bus, addr, 0x08, ctrl7 | 0x03);
}

static const hw_imu_candidate_t *hw_imu_probe(void *bus)
{
    for (unsigned i = 0; i < sizeof(s_imu_candidates) / sizeof(s_imu_candidates[0]); ++i) {
        const hw_imu_candidate_t *sensor = &s_imu_candidates[i];
        u8 id = 0;
        int ret = hw_imu_read(bus, sensor->addr, sensor->id_reg, &id, 1);
        static unsigned probes;
        if (probes < 10) printf("[Everest] probe %02x ret=%d reg=%02x id=%02x\n",sensor->addr,ret,sensor->id_reg,id);
        ++probes;
        if (!ret && id == sensor->id && hw_imu_configure(bus, sensor)) return sensor;
    }
    return NULL;
}

/* 采样线程只发布最新姿态。渲染线程取快照时不等待 I²C 事务。 */
typedef struct {
    int mg[3];
    unsigned seq, errors;
    bool online;
} ev_accel_t;
static ev_accel_t s_accel;
static OS_MUTEX s_accel_lock;
static bool s_accel_started;

static void ev_accel_task(void *arg)
{
    (void)arg;
    void *bus = NULL;
    const hw_imu_candidate_t *chip = NULL;
    ev_accel_t sample = {0};
    unsigned failures = 0, retries = 0;
    for (;;) {
        if (!bus) bus = dev_open("iic3", NULL);
        if (!chip && bus) {
            chip = hw_imu_probe(bus);
            if (chip) {
                printf("[Everest] motion %s addr=%02x id=%02x auto=0\n",
                       chip->name, chip->addr, chip->id);
                failures = retries = 0;
                os_time_dly(8);
            }
        }
        if (chip) {
            u8 data[6];
            u8 reg = chip->chip == HW_IMU_MSA321 ? 0x02 :
                     chip->chip == HW_IMU_SC7A20 ? 0xa8 : 0x35;
            bool ok = !hw_imu_read(bus, chip->addr, reg, data, 6);
            if (ok && chip->chip == HW_IMU_MSA321 && (sample.seq & 63u) == 0) {
                u8 pwr;
                ok = !hw_imu_read(bus, chip->addr, 0x11, &pwr, 1) && !(pwr & 0xc0);
            }
            if (ok) {
                int norm = 0;
                for (int i = 0; i < 3; ++i) {
                    int raw = (int16_t)(data[2*i] | (data[2*i+1] << 8));
                    int mg = chip->chip == HW_IMU_MSA321 ? (raw >> 4) * 1000 / 256 :
                             chip->chip == HW_IMU_SC7A20 ? raw >> 4 : raw * 1000 / 4096;
                    sample.mg[i] = mg;
                    norm += mg * mg;
                }
                ok = norm > 0;
            }
            if (ok) {
                failures = 0;
                sample.online = true;
                if (++sample.seq == 1)
                    printf("[Everest] accel first mg=%d,%d,%d\n",sample.mg[0],sample.mg[1],sample.mg[2]);
            } else {
                sample.errors++;
                sample.online = false;
                if (++failures >= 3) chip = NULL;
            }
        }
        if (!chip && !(retries++ % 20))
            printf("[Everest] motion offline iic3=%d, touch only, retry\n", bus != NULL);
        os_mutex_pend(&s_accel_lock, 0);
        s_accel = sample;
        os_mutex_post(&s_accel_lock);
        os_time_dly(chip ? 2 : 200);
    }
}

static ev_accel_t ev_motion_poll(everest_state_t *st)
{
    static unsigned last;
    ev_accel_t a = {0};
    if (!s_accel_started) return a;
    os_mutex_pend(&s_accel_lock, 0);
    a = s_accel;
    os_mutex_post(&s_accel_lock);
    if (a.online && a.seq != last) {
        last = a.seq;
        /* A91C 的背面 MSA321，横屏支架静置时原始读数约 (-845,10,-665) mg。
         * Y 沿屏长边，俯仰由 X、Z 在开机姿态附近的相对转动决定。 */
        everest_engine_gravity(st, a.mg[1], -a.mg[0], -a.mg[2]);
    }
    return a;
}
