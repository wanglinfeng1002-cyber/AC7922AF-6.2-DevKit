/* SGM41542S on the batteryless 6.2-inch DevKit. */
#include <string.h>
#include "sgm41542s.h"

static unsigned decode_iindpm_ma(unsigned char reg00)
{
    unsigned n = reg00 & 0x3f;
    if (n > 32) n = 32;
    return 100 + n * 100;
}

static unsigned decode_vindpm_mv(unsigned char reg06, unsigned char reg0f)
{
    static const unsigned offsets[] = {3900, 5900, 7500, 10500};
    return offsets[reg0f & 3] + (reg06 & 15) * 100;
}

static unsigned decode_sys_min_mv(unsigned char reg01)
{
    static const unsigned mv[8] = {2600, 2800, 3000, 3200, 3400, 3500, 3600, 3700};
    return mv[(reg01 >> 1) & 7];
}

static int update_reg01(const sgm41542s_bus *b, unsigned char want01,
                        sgm41542s_usb_prep *r, int err_base)
{
    if ((r->reg01_before & 0xbf) == want01) return 0;
    if (b->write(0x01, want01)) { r->error = err_base; return err_base; }
    if (b->read(0x01, &r->reg01_after)) { r->error = err_base - 1; return err_base - 1; }
    r->after_sys_min_mv = decode_sys_min_mv(r->reg01_after);
    r->pfm_dis_after = !!(r->reg01_after & 0x80);
    if ((r->reg01_after & 0xbf) != want01) {
        r->error = err_base - 2;
        return err_base - 2;
    }
    r->reg01_updated = 1;
    return 0;
}

int sgm41542s_prepare_usb_input(const sgm41542s_bus *b, sgm41542s_usb_prep *out)
{
    sgm41542s_usb_prep tmp;
    sgm41542s_usb_prep *r = out ? out : &tmp;
    unsigned char id, reg00, reg01, reg06, status, status2, reg0f, reg12;
    memset(r, 0, sizeof(*r));
    if (!b || !b->read || !b->write) { r->error = -30; return -30; }
    if (b->read(0x0b, &id)) { r->error = -1; return -1; }
    r->id = id;
    if ((id & 0x7c) != 0x54) { r->error = -8; return -8; }
    r->id_ok = 1;
    if (b->read(0x00, &reg00) || b->read(0x01, &reg01) || b->read(0x06, &reg06) ||
        b->read(0x08, &status) || b->read(0x0a, &status2) ||
        b->read(0x0f, &reg0f) || b->read(0x12, &reg12)) {
        r->error = -2;
        return -2;
    }
    r->status = status;
    r->status2 = status2;
    r->reg0f = reg0f;
    r->reg00_before = r->reg00_after = reg00;
    r->reg01_before = r->reg01_after = reg01;
    r->reg06_before = r->reg06_after = reg06;
    /* Power-on default REG12=0x04 has bit 2 set (BC1.2_EN); EN_HIZ is strictly bit 3 (0x08). */
    r->hiz = !!(reg12 & 0x08);
    r->otg = (status >> 5) == 7 || (reg01 & 0x20);
    r->vbus_present = !!((status2 & 0x80) || (status & 0x04));
    r->bc12_pending = !r->otg && !r->hiz && !!(status2 & 0x80) && !(status & 0x04);
    r->before_ma = r->after_ma = decode_iindpm_ma(reg00);
    r->before_vindpm_mv = r->after_vindpm_mv = decode_vindpm_mv(reg06, reg0f);
    r->before_sys_min_mv = r->after_sys_min_mv = decode_sys_min_mv(reg01);
    r->pfm_dis_before = r->pfm_dis_after = !!(reg01 & 0x80);
    if (r->hiz || r->otg || !r->vbus_present) return r->error = -16;

    /* Disable charging before any other tuning. REG01[6] is a self-clearing strobe.
     * Keep MIN_BAT_SEL. Never echo OTG/CHG. SYS_MIN=3.7 V, PFM disabled. */
    if (update_reg01(b, (reg01 & 1u) | 0x8eu, r, -13)) return r->error;

    /* USB-only board: disable just the charger's I2C timeout. Do not touch
     * the WL83 watchdog, thermal protection or the charge safety timer. */
    unsigned char wd, actual;
    if (b->read(0x05, &wd)) return r->error = -17;
    if (wd & 0x30) {
        wd &= ~0x30u;
        if (b->write(0x05, wd) || b->read(0x05, &actual) || actual != wd)
            return r->error = -18;
    }
    if (reg0f & 3) return r->error = -19;

    /* BC1.2 owns the input budget. Never raise IINDPM or lower VINDPM.
     * A warm reboot may retain a previous firmware's excessive limit. */
    unsigned type = status >> 5;
    unsigned ceiling = (type == 1 || type == 5) ? 500 : type == 2 ? 1500 : 0;
    if ((status & 4) && (status2 & 0x80) && ceiling && r->before_ma > ceiling) {
        unsigned char val = (reg00 & 0xc0) | (ceiling / 100 - 1);
        if (b->write(0x00, val)) return r->error = -3;
        if (b->read(0x00, &r->reg00_after)) return r->error = -4;
        r->after_ma = decode_iindpm_ma(r->reg00_after);
        if (r->reg00_after != val) return r->error = -5;
        r->iindpm_updated = 1;
    }
    return 0;
}

enum {
    ADC_WARMUP_MS = 1200, SAMPLE_TIMEOUT_MS = 2500,
    FIRST_RETRY_MS = 5000, STEP_MS = 2000, STEP_DUTY = 10,
    MAX_BACKOFF = 4, RELAPSE_MS = 30000
};

static int conservative(devkit_supply *s, int err)
{
    /* Count a failed recovery once, never once per poll. */
    if (s->raised && s->sampled_at - s->last_raise < RELAPSE_MS &&
        s->retries < MAX_BACKOFF)
        ++s->retries;
    s->raised = 0;
    s->limit = DEVKIT_SAFE_DUTY;
    s->stable = 0;
    if (err < 0) s->configured = 0;
    return err;
}

int devkit_check_faults(devkit_supply *s, const sgm41542s_bus *b)
{
    /* REG09 is read-to-clear. A transient input/thermal/charge fault
     * invalidates recovery too. A boot-time watchdog history alone does not. */
    if (b->read(0x09, &s->history) || b->read(0x09, &s->active))
        return -22;
    if (s->active) return -23;
    if (s->history & 0x30) return -29;
    return 0;
}

static void recover(devkit_supply *s, uint32_t now)
{
    if (s->limit == DEVKIT_MAX_DUTY) return;
    if (s->vbus_mv < 4300 || s->sys_mv < 3600) {
        s->stable = 0;
        return;
    }
    if (!s->stable) {
        s->stable = 1;
        s->stable_since = now;
        return;
    }
    uint32_t wait = s->limit == DEVKIT_SAFE_DUTY ?
                    (FIRST_RETRY_MS << s->retries) : STEP_MS;
    if (now - s->stable_since < wait) return;
    unsigned next = s->limit + STEP_DUTY;
    s->limit = next < DEVKIT_MAX_DUTY ? next : DEVKIT_MAX_DUTY;
    s->raised = 1;
    s->last_raise = s->stable_since = now;
}

/* Only the supply task polls. All elapsed times use unsigned subtraction. */
int devkit_supply_poll(devkit_supply *s, const sgm41542s_bus *b, uint32_t now)
{
    unsigned char ctl, sys, vbus, ibus, id;
    s->vbus_mv = s->sys_mv = s->ibus_ma = 0;
    s->history = s->active = s->status = s->status2 = 0;
    if (!s->limit) s->limit = DEVKIT_MAX_DUTY;
    if (now - s->sampled_at > 1000u) s->stable = 0;
    s->sampled_at = now;
    if (!s->sampling) {
        s->sampling = 1;
        s->last_valid = now;
    }
    if (s->raised && s->limit == DEVKIT_MAX_DUTY && now - s->last_raise >= RELAPSE_MS) {
        s->raised = 0;
        s->retries = 0;
    }

    if (b->read(0x0b, &id) || (id & 0x7c) != 0x54 ||
        b->read(0x08, &s->status) || b->read(0x0a, &s->status2))
        return conservative(s, -20);
    if (!(s->status2 & 0x80) || (s->status >> 5) == 7)
        return conservative(s, -21);

    int stressed = !(s->status & 4) || (s->status2 & 0x60) || (s->status & 2);
    if (!s->configured || now - s->checked_at >= 2000u) {
        sgm41542s_usb_prep prep;
        int err = sgm41542s_prepare_usb_input(b, &prep);
        if (err) return conservative(s, err);
        /* Either observation can veto recovery. Log the newest reading. */
        s->status = prep.status;
        s->status2 = prep.status2;
        stressed |= !(s->status & 4) || (s->status2 & 0xe0) != 0x80 || (s->status & 2);
        s->input_code = prep.reg00_after & 0x3f;
        s->configured = 1;
        s->checked_at = now;
    }
    int fault = devkit_check_faults(s, b);
    if (fault) return conservative(s, fault);
    if (b->read(0x11, &ctl)) return conservative(s, -24);
    if (!(ctl & 0x10)) {
        s->adc_on = 0;
        if (b->write(0x11, (ctl & ~0x20u) | 0x10u) ||
            b->read(0x11, &ctl) || !(ctl & 0x10)) return conservative(s, -25);
    }
    if (!s->adc_on) {
        s->adc_on = 1;
        s->adc_started = now;
    }
    /* Restarting conversion must never restart the sample deadline. */
    if (now - s->adc_started < ADC_WARMUP_MS) {
        s->stable = 0;
        if (now - s->last_valid >= SAMPLE_TIMEOUT_MS) return conservative(s, -31);
        return stressed ? conservative(s, 1) : 1;
    }
    if (b->read(0x14, &sys) || b->read(0x16, &vbus) || b->read(0x18, &ibus) ||
        !sys || !vbus || sys > 232 || ibus > 132) return conservative(s, -26);
    s->last_valid = now;
    s->sys_mv = 2304 + (sys * 1098u + 50) / 100;
    s->vbus_mv = 2600 + vbus * 50u;
    s->ibus_ma = (ibus * 251u + 5) / 10;
    if (!s->min_sys_mv || s->sys_mv < s->min_sys_mv) s->min_sys_mv = s->sys_mv;
    if (!s->min_vbus_mv || s->vbus_mv < s->min_vbus_mv) s->min_vbus_mv = s->vbus_mv;

    if (stressed || s->vbus_mv <= 4100 || s->sys_mv < 3500)
        return conservative(s, 0);
    recover(s, now);
    return 0;
}
