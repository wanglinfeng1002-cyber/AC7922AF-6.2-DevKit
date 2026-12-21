/* Included once from the active WL83 board file, with its SDK configuration. */
#include "asm/power/power_reset.h"
#include "sgm41542s.h"

#define CHARGER_IIC_WRITE (0x6b << 1)
static void *s_charger_iic;
static const char *power_port;
static devkit_supply supply = { .limit = DEVKIT_SAFE_DUTY };

static int charger_select(u8 reg)
{
    int ret = dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, CHARGER_IIC_WRITE);
    return ret ? ret : dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE, reg);
}

static int charger_read(u8 reg, u8 *value)
{
    int ret = dev_ioctl(s_charger_iic, IOCTL_IIC_START, 0);
    if (!ret) ret = charger_select(reg);
    if (!ret) {
        ret = dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE_WITH_START_BIT, CHARGER_IIC_WRITE | 1);
    }
    if (!ret) {
        ret = dev_ioctl(s_charger_iic, IOCTL_IIC_RX_BYTE_WITH_NACK, (u32)value);
    }
    dev_ioctl(s_charger_iic, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(s_charger_iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static int charger_write(u8 reg, u8 value)
{
    int ret = dev_ioctl(s_charger_iic, IOCTL_IIC_START, 0);
    if (!ret) ret = charger_select(reg);
    if (!ret) {
        ret = dev_ioctl(s_charger_iic, IOCTL_IIC_TX_BYTE, value);
    }
    dev_ioctl(s_charger_iic, IOCTL_IIC_TX_STOP_BIT, 0);
    dev_ioctl(s_charger_iic, IOCTL_IIC_STOP, 0);
    return ret;
}

static const sgm41542s_bus power_bus = { charger_read, charger_write };
static OS_MUTEX lamp_lock;
static int lamp_ready;
static void *lamp_pwm;
static u8 lamp_request, lamp_limit = DEVKIT_SAFE_DUTY;
static volatile u8 lamp_applied;

/* UI callers and the independent supply task share one PWM writer. Zero is
 * sticky across recovery. No PWM failure may turn PB1 into a full-on output. */
static int lamp_update(int request, int limit)
{
    if (!lamp_ready || os_mutex_pend(&lamp_lock, 0)) return -1;
    if (request >= 0) lamp_request = request > 100 ? 100 : request;
    if (limit >= 0) lamp_limit = limit;
    u8 duty = lamp_request < lamp_limit ? lamp_request : lamp_limit;
    int ret = 0;
    if (!duty && !lamp_pwm && request < 0) goto done;
    if (!duty) goto off;
    if (lamp_applied == duty) goto done;
    pwm_config_t cfg = { .pwm_ch = PWM_TIMER2_OPCH, .point_bit = 1, .duty = duty };
    if (!lamp_pwm) {
        lamp_pwm = dev_open("pwm1", NULL);
        if (!lamp_pwm) {
            ret = -1;
            goto off;
        }
        ret = dev_ioctl(lamp_pwm, IOCTL_PWM_SET_RUN, (u32)&cfg);
        if (ret) goto off;
    }
    ret = dev_ioctl(lamp_pwm, IOCTL_PWM_SET_DUTY, (u32)&cfg);
    if (!ret) {
        lamp_applied = duty;
        goto done;
    }
off:
    if (lamp_pwm) dev_close(lamp_pwm);
    lamp_pwm = NULL;
    lamp_applied = 0;
    gpio_direction_output(IO_PORTB_01, 0);
done:
    os_mutex_post(&lamp_lock);
    return ret;
}

static void devkit_power_task(void *unused)
{
    (void)unused;
    uint32_t report_at = timer_get_ms() - 10000u;
    int previous = 0;
    for (;;) {
        uint32_t now = timer_get_ms();
        u8 before = supply.limit;
        if (!s_charger_iic) s_charger_iic = dev_open(power_port, NULL);
        int ret = s_charger_iic ? devkit_supply_poll(&supply, &power_bus, now) : -27;
        /* Keep the shared IIC device open across transient NACKs. */
        if (!s_charger_iic) supply.limit = DEVKIT_SAFE_DUTY;
        int pwm = lamp_update(-1, supply.limit);
        if (now - report_at >= 10000u || before != supply.limit || ret != previous) {
            printf("[POWER] USB type=%u PG=%u DPM=%u/%u VBUS=%umV SYS=%umV IUSB=%umA IIN_CODE=%u BL_LIMIT=%u%% BL=%u%% min=%u/%u ret=%d pwm=%d\n",
                   supply.status >> 5, !!(supply.status & 4), !!(supply.status2 & 0x40),
                   !!(supply.status2 & 0x20), supply.vbus_mv, supply.sys_mv, supply.ibus_ma,
                   supply.input_code, supply.limit, lamp_applied, supply.min_vbus_mv,
                   supply.min_sys_mv, ret, pwm);
            report_at = now;
        }
        if (s_charger_iic && (supply.history || supply.active))
            printf("[POWER] SGM41542S history=%02x live=%02x\n", supply.history, supply.active);
        previous = ret;
        msleep(250);
    }
}

static void devkit_power_start(const char *port)
{
    power_port = port;
    lamp_ready = !os_mutex_create(&lamp_lock);
    if (!lamp_ready) printf("[POWER] PWM mutex unavailable\n");
    printf("[POWER] reset por=%d lvd=%d dvdd=%d wdt=%d/%d sw=%d mclr=%d exception=%d assert=%d\n",
           is_reset_source(P33_VDDIO_POR_RST), is_reset_source(P33_VDDIO_LVD_RST),
           is_reset_source(MSYS_DVDD_POR_RST), is_reset_source(P33_WDT_RST),
           is_reset_source(P11_WDT_RST), is_reset_source(P33_SOFT_RST),
           is_reset_source(P33_MCLR_RST), is_system_reset(EXCEPTION_FLAG), is_system_reset(ASSERT_FLAG));
    printf("[POWER] reset detail msys_sw=%d p11_sw=%d dvdd2=%d pin=%d/%d update=%d\n",
           is_reset_source(MSYS_SOFT_RST), is_reset_source(P11_SOFT_RST),
           is_reset_source(MSYS_DVDD2_POR_RST), is_reset_source(P33_PPINR_RST),
           is_reset_source(P33_PPINR1_RST), is_system_reset(UPDATE_FLAG));
    sgm41542s_usb_prep prep = {0};
    int ret = -27;
    for (unsigned i = 0; i < 30; ++i) {
        if (!s_charger_iic) s_charger_iic = dev_open(port, NULL);
        if (s_charger_iic)
            ret = sgm41542s_prepare_usb_input(&power_bus, &prep);
        if (!ret && !prep.bc12_pending) break;
        if (ret && i >= 2) break;
        msleep(20);
    }
    if (!ret && prep.bc12_pending) ret = -28;
    if (!ret) {
        ret = devkit_check_faults(&supply, &power_bus);
        if (supply.history || supply.active)
            printf("[POWER] boot history=%02x live=%02x\n", supply.history, supply.active);
    }
    printf("[POWER] SGM41542S id=%02x ret=%d VBUS=%d BC12=%d PG=%d IIN=%u->%u mA\n",
           prep.id, ret, prep.vbus_present, prep.bc12_pending, !!(prep.status & 4),
           prep.before_ma, prep.after_ma);
    printf("[POWER] REG01=%02x->%02x PFM_DIS=%d SYS_MIN=%u VINDPM=%u mV\n",
           prep.reg01_before, prep.reg01_after, prep.pfm_dis_after,
           prep.after_sys_min_mv, prep.after_vindpm_mv);
    supply.limit = DEVKIT_SAFE_DUTY;
    if (!ret && (prep.status & 4) && !(prep.status & 2) &&
        (prep.status2 & 0xe0) == 0x80)
        supply.limit = DEVKIT_MAX_DUTY;
    lamp_update(-1, supply.limit);
    if (thread_fork("devkit_power", 10, 2048, 0, NULL, devkit_power_task, NULL)) {
        supply.limit = DEVKIT_SAFE_DUTY;
        printf("[POWER] monitor unavailable, retaining safe PWM limit\n");
        lamp_update(-1, supply.limit);
    }
}
