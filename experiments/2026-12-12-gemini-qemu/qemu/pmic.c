/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The PMIC wrapper at 0x1000d000, already started as LK leaves it, and the MT6351 behind it.
 *
 * The identity and the rail states are observed. The battery is made up: 4.0 V, 25 C, no
 * charger and no current. Registers the model does not know read what was last written, or
 * zero, and are logged like the SoC's.
 */
#include "qemu/osdep.h"
#include "system/runstate.h"
#include "qemu/bitmap.h"
#include "qemu/log.h"
#include "system/rtc.h"
#include "gemini.h"
#include "mtblk.h"

#define PMIC_REGS       0x4000      /* 16-bit, at even addresses */

#define PWRAP_INIT_DONE2    0x9c
#define PWRAP_WACS2_CMD     0xa0
#define PWRAP_WACS2_RDATA   0xa4
#define PWRAP_WACS2_VLDCLR  0xa8
#define RDATA_IDLE          (1 << 20 | 1 << 21)     /* sync idle, init done */
#define RDATA_VALID         (6 << 16)               /* waiting for VLDCLR */

#define SEL(uv)         (((uv) - 600000) / 6250)    /* buck selector */
#define VBAT_CODE       24273       /* 4.0 V, of 5.4 V in 15 bits */
#define BATTERY_TEMP_CODE   937     /* 25 C in the board's table */

typedef struct Pwrap {
    MtBlk b;
    uint16_t reg[PMIC_REGS];
    DECLARE_BITMAP(known, PMIC_REGS);
    DECLARE_BITMAP(seen_read, PMIC_REGS);
    DECLARE_BITMAP(seen_write, PMIC_REGS);
    qemu_irq eint;
} Pwrap;

static const struct {
    uint16_t reg, val;
} pmic_reset[] = {
    { 0x0200, 0x5140 }, { 0x0202, 0x5120 },     /* chip and revision */
    { 0x0220, 0x0006 },                         /* TOPSTATUS: no key pressed */
    { 0x0222, 0 }, { 0x02b6, 0 },
    { 0x02c2, 0 }, { 0x02c8, 0 }, { 0x02ce, 0 }, { 0x02d4, 0 }, { 0x02da, 0 },
    { 0x02e0, 0 }, { 0x02e2, 0 }, { 0x02e4, 0 }, { 0x02e6, 0 },
    /* Bucks: control, enable, selector, selector when on */
    { 0x0600, 2 }, { 0x0604, 1 }, { 0x0608, SEL(900000) }, { 0x060a, SEL(850000) },
    { 0x0614, 0 }, { 0x0618, 1 }, { 0x061c, SEL(1218750) }, { 0x061e, 0 },
    { 0x0628, 2 }, { 0x062c, 1 }, { 0x0630, SEL(900000) }, { 0x0632, SEL(1000000) },
    { 0x063c, 2 }, { 0x0640, 1 }, { 0x0644, SEL(900000) }, { 0x0646, SEL(850000) },
    { 0x0650, 2 }, { 0x0654, 1 }, { 0x0658, SEL(1000000) }, { 0x065a, SEL(1100000) },
    { 0x0664, 0 }, { 0x0668, 1 }, { 0x066c, SEL(1000000) }, { 0x066e, 0 },
    { 0x0678, 0 }, { 0x067c, 1 }, { 0x0680, SEL(675000) }, { 0x0682, 0 },
    { 0x068c, 0 }, { 0x0690, 0 }, { 0x0694, 0 }, { 0x0696, 0 },
    { 0x06a0, 2 }, { 0x06a4, 1 }, { 0x06a8, SEL(1050000) }, { 0x06aa, SEL(1100000) },
    /* LDOs seen on: VEMC, VMCH, VMC. The always-on rails are derived: the board runs. */
    { 0x0a28, 2 }, { 0x0a2e, 2 }, { 0x0aaa, 2 }, { 0x0a34, 2 }, { 0x0a4c, 2 },
    { 0x0a00, 2 }, { 0x0a74, 2 },
    { 0x0a0c, 0x1a60 },                         /* VCN28, observed */
    { 0x0ad2, 0 }, { 0x0ace, 0 }, { 0x0ae2, 0x0600 },
    /* derived: on hardware the kernel finds these at the board's voltage, and VCAMD at 1.2 V */
    { 0x0a12, 0 }, { 0x0ad6, 0x0300 }, { 0x0a3a, 0 }, { 0x0ae6, 0x0500 }, { 0x0a58, 0 },
    { 0x0b14, 0x0600 }, { 0x0a40, 0 }, { 0x0b00, 0x0500 },
    { 0x0e2a, 0x8000 | VBAT_CODE },             /* the pack at power-on */
    { 0x0e98, 0 }, { 0x0ca4, 0x0001 }, { 0x0ca6, 0 }, { 0x0ca8, 0 }, { 0x0caa, 0 },
    { 0x0cba, 0 }, { 0x0f78, 0 }, { 0x0fa0, 0 }, { 0x0fa2, 0 },
    { 0x4000, 0 }, { 0x4002, 0 }, { 0x4004, 0 }, { 0x4008, 0 }, { 0x403c, 0 },
};

static void pmic_irq(Pwrap *s)
{
    uint32_t pending = 0;

    for (int i = 0; i < 4; i++) {
        pending |= s->reg[(0x2e0 + i * 2) / 2] & s->reg[(0x2c2 + i * 6) / 2];
    }
    qemu_set_irq(s->eint, !!pending);
}

static void pmic_log(Pwrap *s, uint16_t adr, uint16_t val, bool write)
{
    if (!test_bit(adr / 2, s->known) &&
        !test_and_set_bit(adr / 2, write ? s->seen_write : s->seen_read)) {
        qemu_log_mask(LOG_UNIMP, "mt6797: mt6351+0x%04x %s 0x%04x: not modelled\n", adr,
                      write ? "write" : "read", val);
    }
}

static bool is_ldo(uint16_t adr)
{
    return adr >= 0x0a00 && adr < 0x0ac0;
}

static uint16_t pmic_read(Pwrap *s, uint16_t adr)
{
    uint16_t val = s->reg[adr / 2];

    if (adr >= 0x400a && adr <= 0x4016) {
        /* RTC: the host's time, year counted from 1900, month and weekday from 1 */
        struct tm tm;

        qemu_get_timedate(&tm, 0);
        return ((int[]) { tm.tm_sec, tm.tm_min, tm.tm_hour, tm.tm_mday, tm.tm_wday + 1,
                          tm.tm_mon + 1, tm.tm_year })[(adr - 0x400a) / 2];
    }
    if (is_ldo(adr)) {
        val = deposit32(val, 15, 1, extract32(val, 1, 1));      /* reported on */
    } else if (adr >= 0x604 && adr <= 0x6a4 && (adr - 0x604) % 0x14 == 0) {
        val = deposit32(val, 13, 1, extract32(val, 0, 1));
    } else if (adr == 0x0f78) {
        /* VBUS. The BC1.1 comparator stays low, which is what a plain host port gives. */
        val = deposit32(val, 5, 1, mt6797_usb_cable());
    } else if (adr == 0x0690) {
        val = deposit32(val, 13, 1, extract32(val, 0, 1));
    }
    pmic_log(s, adr, val, false);
    return val;
}

static void pmic_write(Pwrap *s, uint16_t adr, uint16_t val)
{
    pmic_log(s, adr, val, true);
    if (adr >= 0x02c2 && adr <= 0x02d8) {
        uint16_t *con = &s->reg[(0x2c2 + (adr - 0x2c2) / 6 * 6) / 2];

        switch ((adr - 0x2c2) % 6) {
        case 0: *con = val; break;
        case 2: *con |= val; break;
        case 4: *con &= ~val; break;
        }
        pmic_irq(s);
        return;
    }
    switch (adr) {
    case 0x02e0 ... 0x02e6:
        s->reg[adr / 2] &= ~val;
        pmic_irq(s);
        return;
    case 0x0200: case 0x0202: case 0x0220:
        return;
    case 0x0ca4:
        /* the gauge latches its counters as soon as it is asked */
        val = deposit32(val, 10, 1, extract32(val, 9, 1));
        break;
    case 0x403c:
        /* The RTC takes over BBPU. With its key and bit 2 clear, the supplies go off. */
        if (s->reg[0x4000 / 2] >> 8 == 0x43 && !(s->reg[0x4000 / 2] & (1 << 2))) {
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        }
        return;
    case 0x0e98:
        /* ADC requests: the battery's temperature, then its voltage */
        if (val & (1 << 3)) {
            s->reg[0x0e06 / 2] = 0x8000 | BATTERY_TEMP_CODE;
        }
        if (val & (1 << 1)) {
            s->reg[0x0e32 / 2] = 0x8000 | VBAT_CODE;
        }
        return;
    }
    s->reg[adr / 2] = val;
}

static void pwrap_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    Pwrap *s = (Pwrap *)b;
    uint32_t *rdata = &b->regs[PWRAP_WACS2_RDATA / 4];

    switch (off) {
    case PWRAP_WACS2_CMD:
        if (val >> 31) {
            pmic_write(s, extract32(val, 16, 14) << 1, val);
        } else {
            *rdata = RDATA_IDLE | RDATA_VALID | pmic_read(s, extract32(val, 16, 14) << 1);
        }
        break;
    case PWRAP_WACS2_VLDCLR:
        *rdata = RDATA_IDLE;
        break;
    case PWRAP_WACS2_RDATA:
        *rdata = old;
        break;
    }
}

static void pwrap_init(MtBlk *b)
{
    Pwrap *s = (Pwrap *)b;

    for (int i = 0; i < ARRAY_SIZE(pmic_reset); i++) {
        set_bit(pmic_reset[i].reg / 2, s->known);
    }
    for (int i = 0; i < 4; i++) {
        set_bit((0x2c4 + i * 6) / 2, s->known);
        set_bit((0x2c6 + i * 6) / 2, s->known);
    }
    set_bit(0x0e06 / 2, s->known);
    set_bit(0x0e32 / 2, s->known);
    qdev_init_gpio_out(DEVICE(b), &s->eint, 1);
}

static void pwrap_reset(MtBlk *b)
{
    Pwrap *s = (Pwrap *)b;

    memset(s->reg, 0, sizeof(s->reg));
    for (int i = 0; i < ARRAY_SIZE(pmic_reset); i++) {
        s->reg[pmic_reset[i].reg / 2] = pmic_reset[i].val;
    }
}

static const MtReg pwrap_regs[] = {
    { PWRAP_INIT_DONE2, 1 }, { PWRAP_WACS2_CMD }, { PWRAP_WACS2_RDATA, RDATA_IDLE },
    { PWRAP_WACS2_VLDCLR }, { 0xc0 }, { 0xc8 }, { 0xcc }, { 0xf4 }, { 0xfc }, { 0x100 },
    { 0x1cc }, { 0x1d4 }, { MT_END }
};

static const MtBlkOps pwrap_ops = {
    .size = 0x1000, .regs = pwrap_regs, .write = pwrap_write, .init = pwrap_init,
    .reset = pwrap_reset,
};

static void pmic_register_types(void)
{
    mt_blk_register(TYPE_MT6797_PWRAP, sizeof(Pwrap), &pwrap_ops);
}

type_init(pmic_register_types)
