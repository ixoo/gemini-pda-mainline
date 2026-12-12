/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The Gemini's I2C chips, as register files with the values the real ones were seen with.
 * Chips that are fitted but not modelled (touch, camera) do not answer.
 */
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/core/irq.h"
#include "ui/input.h"
#include "gemini.h"

#define TYPE_GEMINI_CHIP "gemini-i2c-chip"
OBJECT_DECLARE_SIMPLE_TYPE(GeminiChip, GEMINI_CHIP)

typedef struct ChipDesc {
    const char *name;
    uint8_t addr;
    bool wide;                          /* 16-bit registers, high byte first */
    const uint32_t *regs;               /* register << 16 | value, ends with UINT32_MAX */
    uint16_t (*read)(GeminiChip *c, uint8_t reg);
    void (*write)(GeminiChip *c, uint8_t reg, uint16_t val);    /* already stored */
} ChipDesc;

struct GeminiChip {
    I2CSlave parent_obj;

    const ChipDesc *desc;
    uint16_t reg[256];
    bool known[256], logged[256];
    uint8_t ptr;
    int byte;                           /* position in the message */
    uint8_t high;
    qemu_irq irq;
    bool key[8][7];                     /* the keyboard matrix */
    uint8_t rows_seen;
};

static void chip_reset_regs(GeminiChip *c)
{
    memset(c->reg, 0, sizeof(c->reg));
    for (const uint32_t *r = c->desc->regs; *r != UINT32_MAX; r++) {
        c->reg[*r >> 16] = *r;
        c->known[*r >> 16] = true;
    }
}

static void chip_restore(GeminiChip *c, uint8_t reg)
{
    for (const uint32_t *r = c->desc->regs; *r != UINT32_MAX; r++) {
        if (*r >> 16 == reg) {
            c->reg[reg] = *r;
        }
    }
}

static void chip_log(GeminiChip *c, uint8_t reg, uint16_t val, const char *what)
{
    if (!c->known[reg] && !c->logged[reg]) {
        c->logged[reg] = true;
        qemu_log_mask(LOG_UNIMP, "mt6797: %s+0x%02x %s 0x%02x: not modelled\n",
                      c->desc->name, reg, what, val);
    }
}

static int chip_event(I2CSlave *i2c, enum i2c_event event)
{
    GEMINI_CHIP(i2c)->byte = 0;
    return 0;
}

static uint8_t chip_recv(I2CSlave *i2c)
{
    GeminiChip *c = GEMINI_CHIP(i2c);
    uint16_t val;

    if (c->desc->wide && (c->byte++ & 1)) {
        return c->reg[c->ptr++];
    }
    val = c->desc->read ? c->desc->read(c, c->ptr) : c->reg[c->ptr];
    chip_log(c, c->ptr, val, "read");
    if (c->desc->wide) {
        return val >> 8;
    }
    c->ptr++;
    return val;
}

static int chip_send(I2CSlave *i2c, uint8_t data)
{
    GeminiChip *c = GEMINI_CHIP(i2c);
    uint16_t val = data;

    if (c->byte++ == 0) {
        c->ptr = data;
        return 0;
    }
    if (c->desc->wide) {
        if (!(c->byte & 1)) {
            c->high = data;
            return 0;
        }
        val |= c->high << 8;
    }
    chip_log(c, c->ptr, val, "write");
    c->reg[c->ptr] = val;
    if (c->desc->write) {
        c->desc->write(c, c->ptr, val);
    }
    c->ptr++;
    return 0;
}

/* BQ25896 charger: as LK leaves it, with no cable and the same 4.0 V battery. */

static void bq25896_write(GeminiChip *c, uint8_t reg, uint16_t val)
{
    switch (reg) {
    case 0x02:
        c->reg[reg] &= ~0x80;           /* a conversion is done at once */
        break;
    case 0x03:
        c->reg[reg] &= ~0x40;           /* watchdog kick */
        break;
    case 0x0b ... 0x0c: case 0x0e ... 0x14:
        chip_restore(c, reg);           /* read only */
        break;
    }
}

static const uint32_t bq25896_regs[] = {
    0x00003f, 0x010006, 0x020011, 0x03001a, 0x040008, 0x050011, 0x060082, 0x07009d,
    0x08009b, 0x090044, 0x0a0073, 0x0b0000, 0x0c0000, 0x0d0093, 0x0e0055, 0x0f0055,
    0x10003e, 0x110000, 0x120000, 0x130000, 0x140002, UINT32_MAX
};

/* FUSB301 and FUSB301A Type-C controllers, nothing attached */
static const uint32_t fusb301_regs[] = {
    0x010012, 0x020004, 0x030000, 0x100000, 0x110000, 0x120000, 0x130000, UINT32_MAX
};

/* BMI160 motion sensor: identity only, every sample reads zero */

static void bmi160_write(GeminiChip *c, uint8_t reg, uint16_t val)
{
    if (reg == 0x7e && val == 0xb6) {
        chip_reset_regs(c);
    }
}

static const uint32_t bmi160_regs[] = { 0x0000d1, 0x7e0000, 0x7f0000, UINT32_MAX };

/* STK3311-like light sensor: the identity the real one reports */
static const uint32_t stk3311_regs[] = { 0x3e0011, UINT32_MAX };

/* DA9214 CPU bucks: the primary page and "page 2" at the next address */
static const uint32_t da9214_regs[] = {
    0x000000, 0x5100c1, 0x56007b, 0x5d0001, 0x5e0000, 0xd3001f, 0xd70046, 0xd90046,
    0xda0046, UINT32_MAX
};
static const uint32_t da9214_page2_regs[] = { 0x0500d9, 0x0600d0, 0x4700c0, UINT32_MAX };

/* RT5735 GPU buck: identity */
static const uint32_t rt5735_regs[] = { 0x030010, UINT32_MAX };

/* AW9120 notification LEDs */

static void aw9120_write(GeminiChip *c, uint8_t reg, uint16_t val)
{
    if (reg == 0) {
        chip_reset_regs(c);
    }
}

static const uint32_t aw9120_regs[] = { 0x00b223, 0x010000, 0x520000, UINT32_MAX };

/*
 * AW9523 expander with the keyboard behind it: rows on port 0, pulled up, and columns on
 * port 1. A pressed key ties its row to its column. The interrupt is low from a change on an
 * enabled input until the port is read.
 */
static uint8_t aw9523_rows(GeminiChip *c)
{
    uint8_t rows = 0xff;

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 7; col++) {
            if (c->key[row][col] && !extract32(c->reg[0x05] | c->reg[0x03], col, 1)) {
                rows &= ~(1 << row);
            }
        }
    }
    return rows;
}

static void aw9523_update(GeminiChip *c)
{
    qemu_set_irq(c->irq, !((aw9523_rows(c) ^ c->rows_seen) & c->reg[0x04] & ~c->reg[0x06]));
}

static uint16_t aw9523_read(GeminiChip *c, uint8_t reg)
{
    if (reg == 0x00) {
        c->rows_seen = aw9523_rows(c);
        aw9523_update(c);
        return c->rows_seen;
    }
    return reg == 0x01 ? c->reg[0x03] : c->reg[reg];
}

static void aw9523_write(GeminiChip *c, uint8_t reg, uint16_t val)
{
    if (reg == 0x7f) {
        chip_reset_regs(c);
    } else if (reg == 0x10) {
        chip_restore(c, reg);
    }
    aw9523_update(c);
}

static const uint32_t aw9523_regs[] = {
    0x000000, 0x010000, 0x020000, 0x030000, 0x040000, 0x050000, 0x060000, 0x070000,
    0x100023, 0x110000, 0x1200ff, 0x1300ff, 0x7f0000, UINT32_MAX
};

/* Key codes by row and column, as in the board's device tree */
static const uint16_t keymap[8][7] = {
    { 0x002, 0x003, 0x004, 0x005, 0x006, 0x007, 0x008 },
    { 0x016, 0x011, 0x015, 0x014, 0x012, 0x010, 0x013 },
    { 0x01f, 0x020, 0x00f, 0x021, 0x022, 0x01e, 0x023 },
    { 0x02c, 0x02e, 0x031, 0x02d, 0x02f, 0x030, 0x02a },
    { 0x033, 0x038, 0x032, 0x07d, 0x039, 0x034, 0x01d },
    { 0x028, 0x069, 0x06c, 0x036, 0x067, 0x06a, 0x026 },
    { 0x009, 0x00a, 0x00e, 0x019, 0x018, 0x01c, 0x00b },
    { 0x024, 0x025, 0x017, 0,     0,     0,     0 },
};

static void keyboard_event(DeviceState *dev, QemuConsole *src, QemuInputEvent *evt)
{
    GeminiChip *c = GEMINI_CHIP(dev);

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 7; col++) {
            if (evt->key.key && keymap[row][col] == evt->key.key) {
                c->key[row][col] = evt->key.down;
            }
        }
    }
    aw9523_update(c);
}

static const QemuInputHandler keyboard_handler = {
    .name = "Gemini keyboard", .mask = INPUT_EVENT_MASK_KEY, .event = keyboard_event,
};

static const struct {
    int bus;
    ChipDesc desc;
} chips[] = {
    { 0, { "bq25896", 0x6b, false, bq25896_regs, NULL, bq25896_write } },
    { 0, { "fusb301a", 0x25, false, fusb301_regs } },
    { 1, { "bmi160", 0x69, false, bmi160_regs, NULL, bmi160_write } },
    { 1, { "stk3311", 0x48, false, stk3311_regs } },
    { 1, { "fusb301", 0x25, false, fusb301_regs } },
    { 5, { "aw9523", 0x5b, false, aw9523_regs, aw9523_read, aw9523_write } },
    { 6, { "da9214", 0x68, false, da9214_regs } },
    { 6, { "da9214-page2", 0x69, false, da9214_page2_regs } },
    { 7, { "rt5735", 0x1c, false, rt5735_regs } },
    { 8, { "aw9120", 0x2c, true, aw9120_regs, NULL, aw9120_write } },
};

void gemini_i2c_chips(int n, I2CBus *bus, qemu_irq keyboard_int)
{
    for (int i = 0; i < ARRAY_SIZE(chips); i++) {
        GeminiChip *c;

        if (chips[i].bus != n) {
            continue;
        }
        c = GEMINI_CHIP(i2c_slave_new(TYPE_GEMINI_CHIP, chips[i].desc.addr));
        c->desc = &chips[i].desc;
        i2c_slave_realize_and_unref(I2C_SLAVE(c), bus, &error_fatal);
        if (c->desc->read == aw9523_read) {
            c->irq = keyboard_int;
            qemu_input_handler_activate(qemu_input_handler_register(DEVICE(c),
                                                                    &keyboard_handler));
        }
    }
}

static void chip_reset(DeviceState *dev)
{
    GeminiChip *c = GEMINI_CHIP(dev);

    chip_reset_regs(c);
    c->rows_seen = 0xff;
    qemu_set_irq(c->irq, 1);
}

static void chip_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(oc);

    device_class_set_legacy_reset(dc, chip_reset);
    dc->user_creatable = false;
    k->event = chip_event;
    k->recv = chip_recv;
    k->send = chip_send;
}

static const TypeInfo chip_type = {
    .name = TYPE_GEMINI_CHIP,
    .parent = TYPE_I2C_SLAVE,
    .instance_size = sizeof(GeminiChip),
    .class_init = chip_class_init,
};

static void chip_register_types(void)
{
    type_register_static(&chip_type);
}

type_init(chip_register_types)
