/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The MT6797 I2C controller and its channel of the AP DMA.
 *
 * A transfer happens at once when it is started. What is kept is the protocol: length
 * registers, FIFO or DMA, write-then-read, held repeated starts, and the interrupts. Bus
 * speed, arbitration and FIFO limits are not.
 */
#include "qemu/osdep.h"
#include "system/physmem.h"
#include "gemini.h"
#include "mtblk.h"

#define R(off)          (b->regs[(off) / 4])

#define I2C_DATA        0x00
#define I2C_ADDR        0x04
#define I2C_INTR_MASK   0x08
#define I2C_INTR_STAT   0x0c
#define I2C_CONTROL     0x10
#define I2C_LEN         0x14
#define I2C_TRANSAC     0x18
#define I2C_START       0x24
#define I2C_FIFO_STAT   0x30
#define I2C_FIFO_CLR    0x38
#define I2C_HS          0x48
#define I2C_SOFTRESET   0x50
#define I2C_LEN_AUX     0x6c

#define INTR_COMP       0x01
#define INTR_ACKERR     0x02
#define INTR_RESTART    0x10

#define CTRL_DMA        0x04
#define CTRL_DIR_CHANGE 0x10

typedef struct MtI2c {
    MtBlk b;
    I2CBus *bus;
    MtBlk *apdma;
    uint32_t window;
    uint8_t fifo[16];
    int head, count;
    bool held;          /* stopped at a repeated start */
} MtI2c;

static void i2c_update(MtBlk *b)
{
    qemu_set_irq(b->irq, !!(R(I2C_INTR_STAT) & R(I2C_INTR_MASK)));
}

static void i2c_fifo_clear(MtI2c *s)
{
    s->head = s->count = 0;
}

static void i2c_push(MtI2c *s, uint8_t val)
{
    if (s->count < ARRAY_SIZE(s->fifo)) {
        s->fifo[(s->head + s->count++) % ARRAY_SIZE(s->fifo)] = val;
    }
}

static uint8_t i2c_pop(MtI2c *s)
{
    uint8_t val = s->fifo[s->head];

    if (s->count) {
        s->head = (s->head + 1) % ARRAY_SIZE(s->fifo);
        s->count--;
    }
    return val;
}

/* One direction of a transfer. False if the chip did not answer. */
static bool i2c_phase(MtI2c *s, bool read, int len)
{
    MtBlk *b = &s->b;
    uint32_t *dma = &s->apdma->regs[s->window / 4];
    hwaddr mem = read ? (uint64_t)(dma[0x58 / 4] & 0xf) << 32 | dma[0x20 / 4] :
                        (uint64_t)(dma[0x54 / 4] & 0xf) << 32 | dma[0x1c / 4];
    bool use_dma = R(I2C_CONTROL) & CTRL_DMA;

    if (i2c_start_transfer(s->bus, extract32(R(I2C_ADDR), 1, 7), read)) {
        return false;
    }
    for (int i = 0; i < len; i++) {
        uint8_t byte;

        if (read) {
            byte = i2c_recv(s->bus);
            if (use_dma) {
                physical_memory_write(mem + i, &byte, 1);
            } else {
                i2c_push(s, byte);
            }
        } else {
            if (use_dma) {
                physical_memory_read(mem + i, &byte, 1);
            } else {
                byte = i2c_pop(s);
            }
            if (i2c_send(s->bus, byte)) {
                return false;
            }
        }
    }
    return true;
}

static void i2c_start(MtI2c *s, uint32_t start)
{
    MtBlk *b = &s->b;
    uint32_t len = R(I2C_LEN);
    bool ok;

    if (R(I2C_HS) && (start >> 15) && !s->held) {
        /* High speed: the first restart comes after the master code. */
        s->held = true;
        R(I2C_INTR_STAT) |= INTR_RESTART;
        i2c_update(b);
        return;
    }
    if (R(I2C_CONTROL) & CTRL_DIR_CHANGE) {
        /* The read length is in its own register, or packed above the write length. */
        int rlen = len >> 8 ? extract32(len, 8, 5) : extract32(R(I2C_LEN_AUX), 0, 16);

        ok = i2c_phase(s, false, len & 0xff) && i2c_phase(s, true, rlen);
    } else {
        ok = i2c_phase(s, R(I2C_ADDR) & 1, len);
    }

    if (ok && (start >> 15)) {
        s->held = true;
        R(I2C_INTR_STAT) |= INTR_RESTART;
    } else {
        i2c_end_transfer(s->bus);
        s->held = false;
        R(I2C_INTR_STAT) |= INTR_COMP | (ok ? 0 : INTR_ACKERR);
    }
    i2c_update(b);
}

static uint32_t i2c_read(MtBlk *b, uint32_t off)
{
    MtI2c *s = (MtI2c *)b;

    switch (off) {
    case I2C_DATA:
        return i2c_pop(s);
    case I2C_FIFO_STAT:
        return s->count << 4;
    }
    return b->regs[off / 4];
}

static void i2c_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    MtI2c *s = (MtI2c *)b;

    switch (off) {
    case I2C_DATA:
        i2c_push(s, val);
        break;
    case I2C_INTR_STAT:
        b->regs[off / 4] = old & ~val;
        i2c_update(b);
        break;
    case I2C_INTR_MASK:
        i2c_update(b);
        break;
    case I2C_START:
        b->regs[off / 4] = 0;
        if (val & 1) {
            i2c_start(s, val);
        }
        break;
    case I2C_FIFO_CLR:
        i2c_fifo_clear(s);
        b->regs[off / 4] = 0;
        break;
    case I2C_SOFTRESET:
        i2c_fifo_clear(s);
        if (s->held) {
            i2c_end_transfer(s->bus);
            s->held = false;
        }
        b->regs[off / 4] = 0;
        break;
    }
}

static void i2c_init(MtBlk *b)
{
    ((MtI2c *)b)->bus = i2c_init_bus(DEVICE(b), "i2c");
}

I2CBus *mt6797_i2c_bus(MtBlk *i2c, MtBlk *apdma, uint32_t window)
{
    MtI2c *s = (MtI2c *)i2c;

    s->apdma = apdma;
    s->window = window;
    return s->bus;
}

static const MtRange i2c_ranges[] = {
    { 0x00, 0x28 }, { 0x30, 0x38 }, { 0x40, 0x40 }, { 0x48, 0x48 }, { 0x50, 0x54 },
    { 0x6c, 0x6c }, { MT_END }
};

static const MtBlkOps i2c_ops = {
    .size = 0x1000, .ranges = i2c_ranges, .read = i2c_read, .write = i2c_write,
    .init = i2c_init,
};

/* AP DMA, 0x11000000: one window per channel; only the I2C ones are used. */

static void apdma_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    switch (off & 0x7f) {
    case 0x08:      /* enable: the controller takes the data when it starts */
    case 0x0c:      /* reset */
        b->regs[off / 4] = 0;
        break;
    }
}

static const MtRange apdma_ranges[] = { { 0x100, 0x5fc }, { MT_END } };

static const MtBlkOps apdma_ops = {
    .size = 0x1000, .ranges = apdma_ranges, .write = apdma_write,
};

static void i2c_register_types(void)
{
    mt_blk_register(TYPE_MT6797_I2C, sizeof(MtI2c), &i2c_ops);
    mt_blk_register(TYPE_MT6797_APDMA, sizeof(MtBlk), &apdma_ops);
}

type_init(i2c_register_types)
