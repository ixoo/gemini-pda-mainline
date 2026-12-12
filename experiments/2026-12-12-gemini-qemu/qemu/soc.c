/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * MT6797 clocks, resets, power domains, watchdog, pins and external interrupts, the DVFS
 * processor as the bootloader leaves it, and the AUXADC.
 *
 * "Observed" values were read from the device and are in this repository's records.
 * "Derived" ones are the register encoding of an observed rate or state.
 */
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/timer.h"
#include "system/runstate.h"
#include "gemini.h"
#include "mtblk.h"

/* topckgen, 0x10000000: muxes. A cleared gate bit is an enabled clock. */

static const MtReg topckgen_regs[] = {
    { 0x040 }, { 0x050, 0x00010100 /* observed */ }, { 0x060, 0x01010001 /* observed */ },
    { 0x070, 0x02010100 /* derived: MSDC50_0 and MSDC30_1 on MSDCPLL */ },
    { 0x080 }, { 0x090 }, { 0x0a0 }, { 0x0b0 }, { 0x0c0 }, { 0x104 }, { MT_END }
};

static const MtBlkOps topckgen_ops = { .size = 0x1000, .regs = topckgen_regs };

/* apmixed, 0x1000c000: PLLs. They lock at once. */

static const MtReg apmixed_regs[] = {
    { 0x220, 0x00000001 }, { 0x224, 42 << 14 /* derived: MAINPLL 1092 MHz */ },
    { 0x22c, 0x00000001 },
    { 0x230, 0x00000001 }, { 0x234, 48 << 14 /* derived: UNIVPLL 1248 MHz */ },
    { 0x23c, 0x00000001 },
    { 0x240 }, { 0x244 }, { 0x24c },
    { 0x250, 0x00000021 }, { 0x254, 967916 /* derived: MSDCPLL 383999878 Hz */ },
    { 0x25c, 0x00000001 },
    { 0x260 }, { 0x264 }, { 0x26c }, { 0x270 }, { 0x274 }, { 0x27c },
    { 0x290 }, { 0x294 }, { 0x29c }, { 0x2a0 }, { 0x2a4 }, { 0x2a8 }, { 0x2b0 },
    { 0x2b4 }, { 0x2b8 }, { 0x2bc }, { 0x2c4 }, { 0x2e4 }, { 0x2e8 }, { 0x2f0 }, { MT_END }
};

static const MtBlkOps apmixed_ops = { .size = 0x1000, .regs = apmixed_regs };

/* mcumixed, 0x1001a000: the CPU PLLs, as observed at boot. */

static const MtReg mcumixed_regs[] = {
    { 0x204, 0xc1114000 }, { 0x214, 0x400c4000 }, { 0x224, 0xc10c1d89 }, { MT_END }
};

static const MtBlkOps mcumixed_ops = { .size = 0x1000, .regs = mcumixed_regs };

/* infracfg, 0x10001000: clock gates (a set status bit is a gated clock), bus protection. */

static void infracfg_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    switch (off) {
    case 0x080: mt_set(b, 0x090, val); break;
    case 0x084: mt_clr(b, 0x090, val); break;
    case 0x088: mt_set(b, 0x094, val); break;
    case 0x08c: mt_clr(b, 0x094, val); break;
    case 0x0a8: mt_set(b, 0x0b0, val); break;
    case 0x0ac: mt_clr(b, 0x0b0, val); break;
    case 0x090: case 0x094: case 0x0b0: case 0x228:
        b->regs[off / 4] = old;
        break;
    case 0x220:
        /* The bus acknowledges at once; it keeps the status bits nobody controls. */
        b->regs[0x228 / 4] = (b->regs[0x228 / 4] & ~old) | val;
        break;
    }
}

static const MtReg infracfg_regs[] = {
    { 0x080 }, { 0x084 }, { 0x088 }, { 0x08c }, { 0x0a8 }, { 0x0ac },
    { 0x090 }, { 0x094 }, { 0x0b0 /* observed: I2C6 and DMA ungated */ },
    { 0x140 }, { 0x144 },
    { 0x220, 0x000104b8 }, { 0x228, 0xe0415cb8 },       /* observed, as are the GPU's LDOs: */
    { 0xfbc }, { 0xfc0, 0x09090909 }, { 0xfc4 }, { 0xfc8, 0x9 }, { 0xfd8, 0xffffffff },
    { 0xfe4, 0x8000 },
    { 0xf00, 0x6d403a00 /* observed: memory in 4 GiB mode */ }, { MT_END }
};

static const MtBlkOps infracfg_ops = {
    .size = 0x1000, .regs = infracfg_regs, .write = infracfg_write,
};

/* SPM, 0x10006000: power domains only. The PCM is not modelled. */

static const struct {
    uint32_t ctl, sta, pdn, ack, ack_reg;
} domains[] = {
    { 0x300, 1 << 7,  0x100, 12, 0x300 },   /* VDEC */
    { 0x308, 1 << 5,  0x300, 12, 0x308 },   /* ISP */
    { 0x314, 1 << 24, 0xf00, 12, 0x314 },   /* AUDIO */
    { 0x32c, 1 << 1,  0, 0, 0 },            /* CONN */
    { 0x334, 1 << 13, 0, 0, 0 },            /* MFG_ASYNC */
    { 0x338, 1 << 12, 0, 0, 0 },            /* MFG: its SRAM is in 0x33c */
    { 0x340, 1 << 11, 0x100, 20, 0x33c },   /* MFG cores 0-3 */
    { 0x344, 1 << 10, 0x100, 21, 0x33c },
    { 0x348, 1 << 9,  0x100, 22, 0x33c },
    { 0x34c, 1 << 8,  0x100, 23, 0x33c },
};

static void spm_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    if (off == 0x180 || off == 0x184) {
        b->regs[off / 4] = old;
        return;
    }
    if (off == 0x33c) {
        b->regs[off / 4] = (val & 0xffff) | (old & 0x00f00000) | (val & 3) << 16;
        return;
    }
    for (int i = 0; i < ARRAY_SIZE(domains); i++) {
        uint32_t acks = domains[i].pdn >> 8, mask = acks << domains[i].ack;
        uint32_t *ack = &b->regs[domains[i].ack_reg / 4];

        if (off != domains[i].ctl) {
            continue;
        }
        if (val & 4) {
            mt_set(b, 0x180, domains[i].sta);
        } else {
            mt_clr(b, 0x180, domains[i].sta);
        }
        if (val & 8) {
            mt_set(b, 0x184, domains[i].sta);
        } else {
            mt_clr(b, 0x184, domains[i].sta);
        }
        if (domains[i].ack) {
            *ack = (*ack & ~mask) | ((val >> 8) & acks) << domains[i].ack;
        }
    }
}

static const MtReg spm_regs[] = {
    { 0x000 },
    /* observed with Wi-Fi up, so with CONN (bit 1) on; the bootloader leaves it off */
    { 0x180, 0x2a00005c }, { 0x184, 0x2a00004c },
    { 0x314, 0x3330ff12 },                                              /* observed */
    { 0x300, 0x00001112 }, { 0x308, 0x00003312 }, { 0x32c, 0x00000012 },    /* derived */
    { 0x334, 0x00000012 }, { 0x338, 0x00000012 }, { 0x33c, 0x00f30003 },
    { 0x340, 0x00000112 }, { 0x344, 0x00000112 }, { 0x348, 0x00000112 },
    { 0x34c, 0x00000112 }, { MT_END }
};

static const MtBlkOps spm_ops = { .size = 0x1000, .regs = spm_regs, .write = spm_write };

/* TOPRGU, 0x10007000: watchdog and software reset. */

typedef struct Toprgu {
    MtBlk b;
    QEMUTimer timer;
} Toprgu;

#define WDT_MODE    (0x00 / 4)
#define WDT_LENGTH  (0x04 / 4)
#define WDT_STA     (0x0c / 4)

static void toprgu_kick(Toprgu *s)
{
    /* The counter is 11 bits of 512 ticks of 32 kHz. */
    uint64_t units = extract32(s->b.regs[WDT_LENGTH], 5, 11);

    if (s->b.regs[WDT_MODE] & 1) {
        timer_mod(&s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                  units * 512 * NANOSECONDS_PER_SECOND / 32768);
    } else {
        timer_del(&s->timer);
    }
}

static void toprgu_expired(void *opaque)
{
    Toprgu *s = opaque;

    if (s->b.regs[WDT_MODE] & 8) {
        s->b.regs[WDT_MODE] &= ~8;      /* interrupt first, then reset */
        qemu_irq_raise(s->b.irq);
        toprgu_kick(s);
        return;
    }
    error_printf("mt6797: the watchdog expired\n");
    qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
}

static void toprgu_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    Toprgu *s = (Toprgu *)b;

    switch (off) {
    case 0x00:
        b->regs[WDT_MODE] = val >> 24 == 0x22 ? val & 0xffffff : old;
        toprgu_kick(s);
        break;
    case 0x04:
        b->regs[WDT_LENGTH] = (val & 0x1f) == 8 ? val & 0xffe0 : old;
        break;
    case 0x08:
        b->regs[off / 4] = 0;
        if (val == 0x1971) {
            toprgu_kick(s);
        }
        break;
    case 0x0c:
        b->regs[WDT_STA] = old;
        break;
    case 0x14:
        if (val == 0x1209) {
            error_printf("mt6797: software reset\n");
            qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
        }
        break;
    case 0x18:
        b->regs[off / 4] = val >> 24 == 0x88 ? val & 0xffffff : old;
        break;
    case 0x30:
        b->regs[off / 4] = val >> 24 == 0x33 ? val & 0xffffff : old;
        break;
    case 0x34:
        b->regs[off / 4] = val >> 24 == 0x44 ? val & 0xffffff : old;
        break;
    }
}

static void toprgu_init(MtBlk *b)
{
    timer_init_ns(&((Toprgu *)b)->timer, QEMU_CLOCK_VIRTUAL, toprgu_expired, b);
}

static void toprgu_reset(MtBlk *b)
{
    toprgu_kick((Toprgu *)b);
}

static const MtReg toprgu_regs[] = {
    { 0x00, 0x00000015 /* observed */ }, { 0x04, 0x0000ffe0 }, { 0x08 }, { 0x0c }, { 0x14 },
    { 0x18 }, { 0x30, 0x003c0003 /* observed */ }, { 0x34, 0x00300004 /* observed */ },
    { MT_END }
};

static const MtBlkOps toprgu_ops = {
    .size = 0x1000, .regs = toprgu_regs, .write = toprgu_write, .init = toprgu_init,
    .reset = toprgu_reset,
};

/*
 * GPIO, 0x10005000: 262 pins. Direction, output, input and mode registers, each with a set
 * and a clear alias. in[] is what the board drives; a pin set to output reads its own level.
 */
#define NUM_PINS    262
#define GPIO_DIR    0x000
#define GPIO_DO     0x100
#define GPIO_DI     0x200
#define GPIO_MODE   0x300

typedef struct Gpio {
    MtBlk b;
    uint32_t in[9];
    qemu_irq out[NUM_PINS];         /* to the board */
    qemu_irq level[NUM_PINS];       /* to EINT */
} Gpio;

static uint32_t gpio_levels(Gpio *s, int bank)
{
    uint32_t dir = s->b.regs[(GPIO_DIR + bank * 0x10) / 4];

    return (s->b.regs[(GPIO_DO + bank * 0x10) / 4] & dir) | (s->in[bank] & ~dir);
}

static void gpio_update(Gpio *s, int bank)
{
    uint32_t levels = gpio_levels(s, bank);

    for (int i = 0; i < 32 && bank * 32 + i < NUM_PINS; i++) {
        qemu_set_irq(s->level[bank * 32 + i], extract32(levels, i, 1));
        if (extract32(s->b.regs[(GPIO_DIR + bank * 0x10) / 4], i, 1)) {
            qemu_set_irq(s->out[bank * 32 + i], extract32(levels, i, 1));
        }
    }
}

static void gpio_set_in(void *opaque, int pin, int level)
{
    Gpio *s = opaque;

    s->in[pin / 32] = deposit32(s->in[pin / 32], pin % 32, 1, !!level);
    gpio_update(s, pin / 32);
}

static uint32_t gpio_read(MtBlk *b, uint32_t off)
{
    if (off >= GPIO_DI && off < GPIO_DI + 0x90) {
        return gpio_levels((Gpio *)b, (off - GPIO_DI) / 0x10);
    }
    return b->regs[(off & ~0xf) / 4];
}

static void gpio_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    uint32_t *reg = &b->regs[(off & ~0xf) / 4];

    if ((off & 0xf) == 4) {
        *reg |= val;
    } else if ((off & 0xf) == 8) {
        *reg &= ~val;
    }
    if (off < GPIO_DI && (off & 0xff) < 0x90) {
        gpio_update((Gpio *)b, (off & 0xff) / 0x10);
    }
}

static void gpio_init(MtBlk *b)
{
    qdev_init_gpio_in(DEVICE(b), gpio_set_in, NUM_PINS);
    qdev_init_gpio_out(DEVICE(b), ((Gpio *)b)->out, NUM_PINS);
    qdev_init_gpio_out_named(DEVICE(b), ((Gpio *)b)->level, "level", NUM_PINS);
}

static const MtRange gpio_ranges[] = {
    { GPIO_DIR, GPIO_DIR + 0x8c }, { GPIO_DO, GPIO_DO + 0x8c }, { GPIO_DI, GPIO_DI + 0x8c },
    { GPIO_MODE, GPIO_MODE + 0x20c }, { MT_END }
};

static const MtBlkOps gpio_ops = {
    .size = 0x1000, .ranges = gpio_ranges, .read = gpio_read, .write = gpio_write,
    .init = gpio_init,
};

/* EINT, 0x1000b000: 192 external interrupts into SPI 170. No debounce. */

#define NUM_EINT    192
#define EINT_STA    0x000
#define EINT_ACK    0x040
#define EINT_MASK   0x080
#define EINT_SENS   0x140   /* 1: level */
#define EINT_SOFT   0x200
#define EINT_POL    0x300   /* 1: high or rising */

typedef struct Eint {
    MtBlk b;
    uint32_t in[NUM_EINT / 32];
} Eint;

static void eint_update(Eint *s)
{
    uint32_t pending = 0;

    for (int i = 0; i < NUM_EINT / 32; i++) {
        uint32_t *regs = &s->b.regs[i];
        uint32_t active = ~(s->in[i] ^ regs[EINT_POL / 4]) & regs[EINT_SENS / 4];

        regs[EINT_STA / 4] |= active | regs[EINT_SOFT / 4];
        pending |= regs[EINT_STA / 4] & ~regs[EINT_MASK / 4];
    }
    qemu_set_irq(s->b.irq, !!pending);
}

static void eint_set_in(void *opaque, int n, int level)
{
    Eint *s = opaque;
    uint32_t *regs = &s->b.regs[n / 32], bit = 1u << (n % 32);

    if (extract32(s->in[n / 32], n % 32, 1) == !!level) {
        return;
    }
    s->in[n / 32] ^= bit;
    if (!(regs[EINT_SENS / 4] & bit) && !!(regs[EINT_POL / 4] & bit) == !!level) {
        regs[EINT_STA / 4] |= bit;
    }
    eint_update(s);
}

static void eint_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    uint32_t i = off & 0x3f;

    switch (off & ~0x3f) {
    case EINT_STA:
    case EINT_MASK:
    case EINT_SENS:
    case EINT_SOFT:
    case EINT_POL:
        b->regs[off / 4] = old;     /* read only: written through set and clear */
        break;
    case EINT_ACK:
        mt_clr(b, EINT_STA + i, val);
        break;
    case EINT_MASK + 0x40:
    case EINT_SENS + 0x40:
    case EINT_SOFT + 0x40:
    case EINT_POL + 0x40:
        mt_set(b, off - 0x40, val);
        break;
    case EINT_MASK + 0x80:
    case EINT_SENS + 0x80:
    case EINT_SOFT + 0x80:
    case EINT_POL + 0x80:
        mt_clr(b, off - 0x80, val);
        break;
    }
    eint_update((Eint *)b);
}

static void eint_init(MtBlk *b)
{
    qdev_init_gpio_in(DEVICE(b), eint_set_in, NUM_EINT);
}

static void eint_reset(MtBlk *b)
{
    memset(&b->regs[EINT_MASK / 4], 0xff, NUM_EINT / 8);
}

static const MtRange eint_ranges[] = {
    { 0x000, 0x014 }, { 0x040, 0x054 }, { 0x080, 0x094 }, { 0x0c0, 0x0d4 }, { 0x100, 0x114 },
    { 0x140, 0x154 }, { 0x180, 0x194 }, { 0x1c0, 0x1d4 }, { 0x200, 0x214 }, { 0x240, 0x254 },
    { 0x280, 0x294 }, { 0x300, 0x314 }, { 0x340, 0x354 }, { 0x380, 0x394 }, { 0x400, 0x414 },
    { MT_END }
};

static const MtBlkOps eint_ops = {
    .size = 0x1000, .ranges = eint_ranges, .write = eint_write, .init = eint_init,
    .reset = eint_reset,
};

/* The DVFS processor's SPM, 0x11015000, stopped: as observed on every boot. */

/* Chip identity: only the version word is on record. */
static const MtReg chipid_regs[] = { { 0x8, 0xca01 }, { MT_END } };
static const MtBlkOps chipid_ops = { .size = 0x1000, .regs = chipid_regs };

static const MtReg cspm_regs[] = {
    { 0x018, 0x00000004 }, { 0x01c, 0x00006c00 }, { 0x02c }, { 0x13c }, { 0x150 },
    { 0x178, 0x00048490 }, { 0x608, 0xbabebabe }, { 0x60c, 0xbabebabe },
    { 0x610, 0xbabebabe }, { 0x614, 0xbabebabe }, { 0x618, 0xbabebabe },
    { 0x61c, 0xbabebabe }, { 0x620, 0xbabebabe }, { MT_END }
};

static const MtBlkOps cspm_ops = { .size = 0x1000, .regs = cspm_regs };

/* AUXADC, 0x11001000: a conversion is done as soon as it is asked for. */

static void auxadc_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    if (off == 0x004) {
        for (int ch = 0; ch < 16; ch++) {
            if (!extract32(val, ch, 1)) {
                b->regs[0x014 / 4 + ch] &= ~0x1000;
            } else if (!extract32(old, ch, 1)) {
                /* Channel 0 is the board thermistor; made up: 25 C. */
                b->regs[0x014 / 4 + ch] = 0x1000 | (ch ? 0 : 1002);
            }
        }
    }
}

static const MtReg auxadc_regs[] = {
    { 0x004 }, { 0x010 }, { 0x014 }, { 0x094 }, { MT_END }
};

static const MtBlkOps auxadc_ops = {
    .size = 0x1000, .regs = auxadc_regs, .write = auxadc_write,
};

static void soc_register_types(void)
{
    mt_blk_register(TYPE_MT6797_TOPCKGEN, sizeof(MtBlk), &topckgen_ops);
    mt_blk_register(TYPE_MT6797_APMIXED, sizeof(MtBlk), &apmixed_ops);
    mt_blk_register(TYPE_MT6797_MCUMIXED, sizeof(MtBlk), &mcumixed_ops);
    mt_blk_register(TYPE_MT6797_INFRACFG, sizeof(MtBlk), &infracfg_ops);
    mt_blk_register(TYPE_MT6797_SPM, sizeof(MtBlk), &spm_ops);
    mt_blk_register(TYPE_MT6797_TOPRGU, sizeof(Toprgu), &toprgu_ops);
    mt_blk_register(TYPE_MT6797_GPIO, sizeof(Gpio), &gpio_ops);
    mt_blk_register(TYPE_MT6797_CHIPID, sizeof(MtBlk), &chipid_ops);
    mt_blk_register(TYPE_MT6797_EINT, sizeof(Eint), &eint_ops);
    mt_blk_register(TYPE_MT6797_CSPM, sizeof(MtBlk), &cspm_ops);
    mt_blk_register(TYPE_MT6797_AUXADC, sizeof(MtBlk), &auxadc_ops);
}

type_init(soc_register_types)
