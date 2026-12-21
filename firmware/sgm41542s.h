#ifndef DEVKIT_SGM41542S_H
#define DEVKIT_SGM41542S_H

typedef struct {
    int (*read)(unsigned char reg, unsigned char *value);
    int (*write)(unsigned char reg, unsigned char value);
} sgm41542s_bus;

typedef struct {
    int id_ok, vbus_present, bc12_pending, hiz, otg;
    int iindpm_updated, reg01_updated, error;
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

/* Batteryless DevKit only. Never change HIZ, OTG or an absent supply. */
int sgm41542s_prepare_usb_input(const sgm41542s_bus *bus, sgm41542s_usb_prep *out);

#include <stdint.h>
enum { DEVKIT_SAFE_DUTY = 30, DEVKIT_MAX_DUTY = 100 };
typedef struct {
    uint32_t stable_since, adc_started, checked_at, sampled_at;
    uint32_t last_valid, last_raise;
    unsigned vbus_mv, sys_mv, ibus_ma, min_vbus_mv, min_sys_mv;
    unsigned char limit, stable, adc_on, configured, status, status2;
    unsigned char history, active, input_code;
    unsigned char sampling, raised, retries;
} devkit_supply;

/* Check live and latched faults before enabling any load at boot. */
int devkit_check_faults(devkit_supply *s, const sgm41542s_bus *bus);
int devkit_supply_poll(devkit_supply *s, const sgm41542s_bus *bus,
                       uint32_t now);
#endif
