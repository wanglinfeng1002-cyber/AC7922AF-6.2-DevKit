#include "sgm41542s.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static uint8_t regs[256];
static int fail_read, fail_write, ignore, writes, faults, live;
static int rd(uint8_t reg, uint8_t *val)
{
    if (reg == fail_read) return -1;
    *val = regs[reg];
    if (reg == 9) { regs[reg] = live; faults++; }
    return 0;
}
static int wr(uint8_t reg, uint8_t val)
{
    writes++;
    if (reg == fail_write) return -1;
    if (reg != ignore) regs[reg] = val;
    return 0;
}
static const sgm41542s_bus bus = {rd, wr};
static void reset(void)
{
    memset(regs, 0, sizeof regs);
    fail_read = fail_write = ignore = -1;
    writes = faults = live = 0;
    regs[0] = 23; regs[1] = 0x9e; regs[5] = 0x9f; regs[6] = 0x46;
    regs[8] = 0x64; regs[10] = 0x80; regs[11] = 0x54; regs[18] = 4;
    regs[20] = 142; regs[22] = 45; regs[24] = 12;
}
static int prep(void) { return sgm41542s_prepare_usb_input(&bus, NULL); }
static void boot_tests(void)
{
    reset();
    assert(!prep() && regs[1] == 0x8e && regs[5] == 0x8f && regs[6] == 0x46 && regs[0] == 23);
    writes = 0;
    assert(!prep() && !writes);
    reset(); regs[0] = 0x80; regs[1] = 0x1b;
    assert(!prep() && regs[0] == 0x80 && regs[1] == 0x8f);
    for (int r = 0; r < 7; r++) {
        if (r != 1 && r != 5) continue;
        reset(); regs[0] = 0; fail_write = r; assert(prep() < 0);
        reset(); regs[0] = 0; ignore = r; assert(prep() < 0);
        reset(); fail_read = r; assert(prep() < 0);
    }
    reset(); fail_read = 6; assert(prep() < 0 && !writes);
    reset(); fail_read = 0; assert(prep() < 0 && !writes);
    reset(); regs[8] = 0x24; fail_write = 0; assert(prep() < 0);
    reset(); regs[8] = 0x24; ignore = 0; assert(prep() < 0);
    reset(); regs[18] |= 8; assert(prep() < 0 && !writes);
    reset(); regs[1] |= 0x20; assert(prep() < 0 && !writes);
    reset(); regs[8] = 0xe4; assert(prep() < 0 && !writes);
    reset(); regs[11] = 0; assert(prep() < 0 && !writes);
    reset(); regs[8] = regs[10] = 0; assert(prep() < 0 && !writes);
}
static void monitor_tests(uint32_t now)
{
    reset();
    devkit_supply s = {0};
    regs[9] = 0x80;
    assert(devkit_supply_poll(&s, &bus, now) == 1);
    assert(faults == 2 && s.history == 0x80 && !s.active && s.limit == 100);
    for (int i = 1; i <= 480; ++i) {
        regs[22] = i % 2 ? 36 : 38;
        assert(devkit_supply_poll(&s, &bus, now+=250) >= 0);
        assert(s.limit == 100);
    }
    assert(s.vbus_mv == 4500 && s.min_vbus_mv == 4400);
    regs[22] = 30;
    assert(!devkit_supply_poll(&s, &bus, now+=250) && s.limit == 30);
    regs[22] = 38;
    for (int i = 0; i < 20; ++i) {
        assert(!devkit_supply_poll(&s, &bus, now+=250));
        assert(s.limit == 30);
    }
    assert(!devkit_supply_poll(&s, &bus, now+=250) && s.limit == 40);
    for (int i = 1; i <= 48; ++i) {
        assert(!devkit_supply_poll(&s, &bus, now+=250));
        assert(s.limit == 40 + 10 * (i / 8));
    }
    for (int i = 0; i < 4; ++i) {
        s.limit = 90;
        regs[10] = (uint8_t[]){0, 0xc0, 0xa0, 0x80}[i];
        if (i == 3) fail_read = 8;
        devkit_supply_poll(&s, &bus, now+=250);
        assert(s.limit == 30 && !s.stable);
    }
    fail_read = -1;
    regs[1] = 0x1a; regs[5] = 0x9f; regs[6] = 0x46; regs[9] = 0x80;
    devkit_supply_poll(&s, &bus, now+=250);
    assert(regs[1] == 0x8e && regs[5] == 0x8f && regs[6] == 0x46 && s.limit == 30);
    s.limit = 100; live = 0x10;
    assert(devkit_supply_poll(&s, &bus, now+=2250) < 0 && s.limit == 30 && s.active == 0x10);
}
static void guard_tests(void)
{
    reset();
    devkit_supply s = {0};
    assert(devkit_supply_poll(&s, &bus, 0) == 1);
    for (uint32_t t = 250; t <= 1500; t += 250)
        devkit_supply_poll(&s, &bus, t);
    assert(s.vbus_mv == 4850 && s.sys_mv == 3863);
    regs[8] = 0x60; s.limit = 100;
    assert(!devkit_supply_poll(&s, &bus, 1750) && s.limit == 30);
    regs[8] = 0x64; regs[20] = 100; s.limit = 100;
    assert(!devkit_supply_poll(&s, &bus, 2000) && s.limit == 30);
    regs[20] = 142; regs[22] = 0; s.limit = 100;
    assert(devkit_supply_poll(&s, &bus, 2250) < 0 && s.limit == 30);
    regs[22] = 45; regs[17] = 0; ignore = 17;
    assert(devkit_supply_poll(&s, &bus, 2500) < 0 && !s.adc_on);
    ignore = -1;
    assert(devkit_supply_poll(&s, &bus, 2750) == 1);
    assert(s.adc_on && s.limit == 30);
    assert(!devkit_supply_poll(&s, &bus, 5000) && s.limit == 30);
    reset(); regs[8] |= 2;
    memset(&s, 0, sizeof s);
    assert(devkit_supply_poll(&s, &bus, 0) == 1 && s.limit == 30);
    reset(); regs[17] = 0; regs[18] = 8;
    memset(&s, 0, sizeof s);
    assert(devkit_supply_poll(&s, &bus, 0) < 0 && !writes);
    reset(); regs[8] = 0xe4;
    assert(devkit_supply_poll(&s, &bus, 0) < 0 && !writes);
}
static void budget_tests(void)
{
    const uint8_t sources[] = {0x24, 0xa4, 0x00, 0x44, 0x64, 0xc4};
    for (unsigned i = 0; i < sizeof sources; ++i) {
        for (unsigned code = 0; code <= 32; ++code) {
            reset();
            regs[8] = sources[i];
            regs[0] = 0xc0 | code;
            assert(!prep());
            unsigned ceiling = i < 2 ? 4 : i == 3 ? 14 : 32;
            assert(regs[0] == (0xc0 | (code < ceiling ? code : ceiling)));
            assert(regs[6] == 0x46);
        }
    }
    reset();
    regs[0] = 4; regs[8] = 0x24; regs[10] = 0xa0;
    devkit_supply s = {0};
    for (unsigned t = 0; t <= 5000; t += 250) {
        devkit_supply_poll(&s, &bus, t);
        assert(s.limit == 30 && regs[0] == 4 && regs[6] == 0x46);
    }
}

static int pg_reads;
static int pg_drops(uint8_t reg, uint8_t *v)
{
    if (reg == 8 && ++pg_reads == 2) regs[8] = 0x60;
    return rd(reg, v);
}

static void transient_tests(void)
{
    reset();
    devkit_supply s = {0};
    const sgm41542s_bus changing = {pg_drops, wr};
    for (unsigned t = 0; t < 2000; t += 250) devkit_supply_poll(&s, &bus, t);
    assert(!devkit_supply_poll(&s, &changing, 2000));
    assert(!(s.status & 4) && s.limit == 30);
    regs[8] = 0x64;
    for (unsigned t = 2250; t < 7250; t += 250) devkit_supply_poll(&s, &bus, t);
    regs[9] = 0x10; /* Input fault cleared just before the first step. */
    assert(devkit_supply_poll(&s, &bus, 7250) < 0);
    assert(s.history == 0x10 && !s.active && s.limit == 30 && !s.stable);
    for (unsigned t = 7500; t < 12500; t += 250) devkit_supply_poll(&s, &bus, t);
    assert(s.limit == 30);
    assert(!devkit_supply_poll(&s, &bus, 12500) && s.limit == 40);
    regs[9] = 0x20;
    assert(devkit_supply_poll(&s, &bus, 12750) < 0 && s.limit == 30);
    assert(s.retries == 1);
}

static void restart_tests(uint32_t start)
{
    reset();
    devkit_supply s = {0};
    for (unsigned t = 0; t <= 30000; t += 250) {
        regs[17] = 0;
        int ret = devkit_supply_poll(&s, &bus, start+t);
        if (t < 2500) assert(ret == 1 && s.limit == 100);
        else assert(ret < 0 && s.limit == 30 && !s.sys_mv);
    }
    for (unsigned t = 30250; t <= 50000; t += 250)
        devkit_supply_poll(&s, &bus, start+t);
    assert(s.limit == 100 && s.sys_mv == 3863);
    for (unsigned t = 50250; t <= 53000; t += 250) {
        regs[17] = 0;
        devkit_supply_poll(&s, &bus, start+t);
    }
    assert(s.limit == 30);
}

static void relapse_tests(void)
{
    reset();
    devkit_supply s = {0};
    unsigned attempts = 0, last = 0;
    for (unsigned t = 0; t <= 200000; t += 250) {
        regs[10] = t >= 1750 && s.limit >= 40 ? 0xc0 : 0x80;
        devkit_supply_poll(&s, &bus, t);
        if (t < 1750) continue;
        assert(s.limit <= 40);
        if (s.limit == 40) {
            if (attempts) assert(t-last >= (5000u << (attempts < 4 ? attempts : 4)));
            last = t;
            ++attempts;
        }
    }
    assert(attempts == 5 && s.retries == 4);
    regs[10] = 0x80;
    for (unsigned t = 200250; t <= 330000; t += 250) devkit_supply_poll(&s, &bus, t);
    assert(s.limit == 100 && !s.retries);
}

int main(void)
{
    boot_tests();
    guard_tests();
    budget_tests();
    transient_tests();
    restart_tests(0);
    restart_tests(UINT32_MAX - 1500);
    relapse_tests();
    monitor_tests(0);
    monitor_tests(UINT32_MAX-122000);
    puts("devkit power regression OK");
    return 0;
}
