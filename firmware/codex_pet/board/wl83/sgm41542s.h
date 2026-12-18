#ifndef DEVKIT_SGM41542S_H
#define DEVKIT_SGM41542S_H

typedef struct {
    int (*read)(unsigned char reg, unsigned char *value);
    int (*write)(unsigned char reg, unsigned char value);
} sgm41542s_bus;

typedef struct {
    int id_ok, vbus_present, bc12_pending, hiz, otg;
    int iindpm_updated, vindpm_updated, reg01_updated, error;
    unsigned char id, status, status2;
    unsigned char reg00_before, reg00_after;
    unsigned char reg01_before, reg01_after;
    unsigned char reg06_before, reg06_after;
    unsigned char reg0f;
    unsigned before_ma, after_ma;
    unsigned before_vindpm_mv, after_vindpm_mv;
    unsigned before_sys_min_mv, after_sys_min_mv;
    int pfm_dis_before, pfm_dis_after;
} sgm41542s_usb_prep;

/* Dual-scenario boot/runtime power conditioner:
 * - When VBUS is present (and not HIZ/OTG), ensures IINDPM >= min_input_ma,
 *   target VINDPM (with VINDPM_OS=0), PFM_DIS=1 and SYS_MIN=3700mV.
 * - On pure-battery cold startup (!vbus_present), performs 0 register writes.
 * - On USB hot-unplug (!vbus_present with residual PFM_DIS=1/SYS_MIN=3700mV),
 *   restores PFM_DIS=0/SYS_MIN=3500mV once while preserving CHG/OTG/MIN_BAT_SEL. */
int sgm41542s_prepare_usb_input(const sgm41542s_bus *bus, unsigned min_input_ma,
                                unsigned target_vindpm_mv, sgm41542s_usb_prep *out);
#endif
