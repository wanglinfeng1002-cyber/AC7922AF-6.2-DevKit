/* Host adapter for the real WL83 PWM writer. A rejected command must never
 * bypass the cap by driving the backlight GPIO high. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uintptr_t u32;
typedef int OS_MUTEX;
typedef struct { int pwm_ch, point_bit, duty; } pwm_config_t;
enum { IOCTL_IIC_START, IOCTL_IIC_STOP, IOCTL_IIC_TX_STOP_BIT,
       IOCTL_IIC_TX_BYTE_WITH_START_BIT, IOCTL_IIC_TX_BYTE,
       IOCTL_IIC_RX_BYTE_WITH_NACK, IOCTL_PWM_SET_RUN, IOCTL_PWM_SET_DUTY,
       PWM_TIMER2_OPCH, IO_PORTB_01 };
static int pwm, failed, opens, forced_off;
/* Valid, preconfigured USB input. Emulate the register select/read sequence. */
static u8 reg, regs[32] = {
    [0] = 23, [1] = 0x8e, [5] = 0x8f, [6] = 0x42,
    [8] = 0x64, [10] = 0x80, [11] = 0x54, [18] = 4
};
static int no_monitor;
static int dev_ioctl(void *dev, int op, u32 arg)
{
    if (dev == regs) {
        if (op == IOCTL_IIC_TX_BYTE) {
            assert(arg < sizeof regs);
            reg = (u8)arg;
        } else if (op == IOCTL_IIC_RX_BYTE_WITH_NACK) {
            *(u8 *)arg = regs[reg];
        }
        return 0;
    }
    assert(dev == &pwm && (op == IOCTL_PWM_SET_DUTY || op == IOCTL_PWM_SET_RUN));
    if (failed == op) return -1;
    pwm = ((pwm_config_t *)arg)->duty;
    return 0;
}
static void *dev_open(const char *name, void *arg)
{
    (void)arg;
    if (!strcmp(name, "iic3")) return regs;
    assert(!strcmp(name, "pwm1"));
    ++opens;
    return failed == -1 ? NULL : &pwm;
}
static void dev_close(void *dev) { assert(dev == &pwm); }
static void gpio_direction_output(int pin, int level)
{
    assert(pin == IO_PORTB_01 && !level);
    ++forced_off;
    pwm = 0;
}
static int os_mutex_pend(int *lock, int timeout)
{
    assert(!*lock && !timeout);
    *lock = 1;
    return 0;
}
static void os_mutex_post(int *lock) { assert(*lock); *lock = 0; }
#define os_mutex_create(lock) (*(lock) = 0)
#define thread_fork(name,priority,stack,queue,pid,task,arg) ((void)(task), no_monitor)
#define timer_get_ms() 0u
#define msleep(ms) ((void)(ms))
#define is_reset_source(source) 0
#define is_system_reset(source) 0
#include "devkit_power.inc"

int main(void)
{
    assert(lamp_update(100, -1) < 0 && !opens);
    regs[9] = 0x10;
    devkit_power_start("iic3");
    assert(lamp_limit == 30 && !opens);
    regs[9] = 0;
    no_monitor = 1;
    devkit_power_start("iic3");
    assert(lamp_limit == 30 && !opens);
    no_monitor = 0;
    devkit_power_start("iic3");
    assert(lamp_limit == 100 && !opens);
    assert(!lamp_update(100, -1) && pwm == 100);
    assert(!lamp_update(-1, 30) && pwm == 30);
    assert(!lamp_update(16, -1) && pwm == 16);
    assert(!lamp_update(-1, 100) && pwm == 16);
    assert(!lamp_update(0, -1) && pwm == 0);
    assert(!lamp_update(-1, 100) && pwm == 0 && opens == 1);
    int errors[] = {-1, IOCTL_PWM_SET_RUN, IOCTL_PWM_SET_DUTY};
    for (unsigned i = 0; i < 3; i++) {
        int before = forced_off;
        failed = errors[i];
        assert(lamp_update(80, 30) < 0 && !lamp_applied && !lamp_pwm && !pwm);
        assert(forced_off == before + 1 && !lamp_lock);
    }
    failed = 0;
    assert(!lamp_update(-1, 30) && pwm == 30);
    assert(!lamp_update(-1, 100) && pwm == 80);
    assert(!lamp_update(-1, 30) && pwm == 30 && !lamp_lock);
    puts("devkit PWM regression OK");
    return 0;
}
