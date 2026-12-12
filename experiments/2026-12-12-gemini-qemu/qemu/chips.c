/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The Gemini's I2C chips, as register files with the values the real ones were seen with.
 * The camera is fitted but not modelled, so it does not answer.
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
    union {
        struct {
            bool key[8][7];             /* the keyboard matrix */
            uint8_t rows_seen;
        };
        struct {
            int x, y;                   /* on the panel's picture */
            bool down, reported;
        };
    };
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

/* BQ25896 charger: as LK leaves it, with the same 4.0 V battery. */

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

static uint16_t bq25896_read(GeminiChip *c, uint8_t reg)
{
    if (mt6797_usb_cable()) {
        switch (reg) {
        case 0x0b: return 0x34;         /* a USB host port, charging, power good */
        case 0x11: return 0x98;         /* VBUS attached, 5.0 V */
        }
    }
    return c->reg[reg];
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

/*
 * NT36772 touch controller: hardware commands at 0x62, its memory at 0x01. The pages the
 * driver selects hold different registers at different offsets, so one set serves them all.
 * A finger gives a record per movement and an empty one when it lifts, each with a pulse.
 */
#define PANEL_WIDTH     1080
#define PANEL_HEIGHT    2160

static const uint32_t nt36772_hw_regs[] = { 0x000000, UINT32_MAX };
static const uint32_t nt36772_regs[] = {
    0x4e0000, 0x4f0000, 0x500003, 0x510072, 0x520066, 0x530003,         /* trim */
    0x6000a0, 0x610000, 0x620000, 0x630000, 0x640000,                   /* out of reset */
    0x780005, 0x7900fa, 0x7a0012, 0x7b0020, 0x7c0004, 0x7d0038, 0x7e0008, 0x7f0070,
    0x80000e, 0x81000a, 0x820000, 0x830001, 0x840001, 0x850000, 0x860008, 0x870012,
    0x9a0001, 0x9b0001, 0xff0000, UINT32_MAX
};

static uint16_t nt36772_read(GeminiChip *c, uint8_t reg)
{
    /* The sensor is mounted upside down against the picture. */
    int x = PANEL_WIDTH - 1 - c->x, y = PANEL_HEIGHT - 1 - c->y;

    if (reg > 64) {
        return c->reg[reg];
    }
    c->known[reg] = true;
    if (!c->down) {
        return 0;
    }
    switch (reg) {
    case 0:
        return 1 << 3 | 1;              /* first finger, touching */
    case 1:
        return x >> 4;
    case 2:
        return y >> 4;
    case 3:
        return (x & 15) << 4 | (y & 15);
    case 4:
        return 8;                       /* width and pressure, made up */
    case 5:
        return 60;
    }
    return 0;
}

static void touch_event(DeviceState *dev, QemuConsole *src, QemuInputEvent *evt)
{
    GeminiChip *c = GEMINI_CHIP(dev);

    if (evt->type == INPUT_EVENT_KIND_BTN) {
        if (evt->btn.button == INPUT_BUTTON_LEFT) {
            c->down = evt->btn.down;
        }
    } else if (evt->abs.axis == INPUT_AXIS_X) {
        c->x = qemu_input_scale_axis(evt->abs.value, INPUT_EVENT_ABS_MIN, INPUT_EVENT_ABS_MAX,
                                     0, PANEL_WIDTH - 1);
    } else if (evt->abs.axis == INPUT_AXIS_Y) {
        c->y = qemu_input_scale_axis(evt->abs.value, INPUT_EVENT_ABS_MIN, INPUT_EVENT_ABS_MAX,
                                     0, PANEL_HEIGHT - 1);
    }
}

static void touch_sync(DeviceState *dev)
{
    GeminiChip *c = GEMINI_CHIP(dev);

    if (c->down || c->reported) {
        c->reported = c->down;
        qemu_irq_pulse(c->irq);
    }
}

static const QemuInputHandler touch_handler = {
    .name = "Gemini touchscreen", .mask = INPUT_EVENT_MASK_BTN | INPUT_EVENT_MASK_ABS,
    .event = touch_event, .sync = touch_sync,
};

static const struct {
    int bus;
    ChipDesc desc;
} chips[] = {
    { 0, { "bq25896", 0x6b, false, bq25896_regs, bq25896_read, bq25896_write } },
    { 0, { "fusb301a", 0x25, false, fusb301_regs } },
    { 1, { "bmi160", 0x69, false, bmi160_regs, NULL, bmi160_write } },
    { 1, { "stk3311", 0x48, false, stk3311_regs } },
    { 1, { "fusb301", 0x25, false, fusb301_regs } },
    { 4, { "nt36772-hw", 0x62, false, nt36772_hw_regs } },
    { 4, { "nt36772", 0x01, false, nt36772_regs, nt36772_read } },
    { 5, { "aw9523", 0x5b, false, aw9523_regs, aw9523_read, aw9523_write } },
    { 6, { "da9214", 0x68, false, da9214_regs } },
    { 6, { "da9214-page2", 0x69, false, da9214_page2_regs } },
    { 7, { "rt5735", 0x1c, false, rt5735_regs } },
    { 8, { "aw9120", 0x2c, true, aw9120_regs, NULL, aw9120_write } },
};

void gemini_i2c_chips(int n, I2CBus *bus, qemu_irq keyboard_int, qemu_irq touch_int)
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
        } else if (c->desc->read == nt36772_read) {
            c->irq = touch_int;
            qemu_input_handler_activate(qemu_input_handler_register(DEVICE(c),
                                                                    &touch_handler));
        }
    }
}

static void chip_reset(DeviceState *dev)
{
    GeminiChip *c = GEMINI_CHIP(dev);

    chip_reset_regs(c);
    if (c->desc->read == aw9523_read) {
        c->rows_seen = 0xff;
        qemu_set_irq(c->irq, 1);
    }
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
