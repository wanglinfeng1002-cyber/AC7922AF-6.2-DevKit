/* USB 供电准备沿用同板 AIGallery 的 SGM41542S 驱动。 */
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

int sgm41542s_prepare_usb_input(const sgm41542s_bus *b, unsigned min_input_ma,
                                unsigned target_vindpm_mv, sgm41542s_usb_prep *out)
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
    r->otg = ((status >> 5) & 7) == 7;
    r->vbus_present = !!((status2 & 0x80) || (status & 0x04));
    r->bc12_pending = !r->otg && !r->hiz && !!(status2 & 0x80) && !(status & 0x04);
    r->before_ma = r->after_ma = decode_iindpm_ma(reg00);
    r->before_vindpm_mv = r->after_vindpm_mv = decode_vindpm_mv(reg06, reg0f);
    r->before_sys_min_mv = r->after_sys_min_mv = decode_sys_min_mv(reg01);
    r->pfm_dis_before = r->pfm_dis_after = !!(reg01 & 0x80);
    if (r->hiz || r->otg) return 0;

    if (!r->vbus_present) {
        if ((reg01 & 0x8e) == 0x8e) {
            return update_reg01(b, (unsigned char)((reg01 & 0x31) | 0x0a), r, -16);
        }
        return 0;
    }

    if (min_input_ma > 0) {
        unsigned target_code = min_input_ma <= 100 ? 0 : (min_input_ma - 100 + 99) / 100;
        if (target_code > 32) target_code = 32;
        unsigned cur_code = (reg00 & 0x3f) > 32 ? 32 : (reg00 & 0x3f);
        if (cur_code < target_code) {
            unsigned char val = (unsigned char)((reg00 & 0xc0) | target_code);
            if (b->write(0x00, val)) { r->error = -3; return -3; }
            if (b->read(0x00, &r->reg00_after)) { r->error = -4; return -4; }
            r->after_ma = decode_iindpm_ma(r->reg00_after);
            if ((r->reg00_after & 0xc0) != (reg00 & 0xc0) ||
                r->after_ma < 100 + target_code * 100) {
                r->error = -5;
                return -5;
            }
            r->iindpm_updated = 1;
        }
    }

    if (target_vindpm_mv >= 3900 && (reg0f & 3) == 0) {
        unsigned target_code = target_vindpm_mv >= 5400 ? 15 : (target_vindpm_mv - 3900) / 100;
        unsigned cur_vcode = reg06 & 0x0f;
        if (cur_vcode != target_code) {
            unsigned char val = (unsigned char)((reg06 & 0xf0) | target_code);
            if (b->write(0x06, val)) { r->error = -6; return -6; }
            if (b->read(0x06, &r->reg06_after)) { r->error = -7; return -7; }
            r->after_vindpm_mv = decode_vindpm_mv(r->reg06_after, reg0f);
            if ((r->reg06_after & 0xf0) != (reg06 & 0xf0) ||
                (unsigned)(r->reg06_after & 0x0f) != target_code) {
                r->error = -12;
                return -12;
            }
            r->vindpm_updated = 1;
        }
    }

    return update_reg01(b, (unsigned char)((reg01 & 0x31) | 0x8e), r, -13);
}

