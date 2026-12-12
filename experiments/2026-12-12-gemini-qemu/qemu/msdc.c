/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The MT6797 MMC controller: commands, and data by descriptor DMA. The card behind it is
 * QEMU's. Commands and data take no time and never fail in transit, so clock dividers, pad
 * delays and tuning are storage only.
 */
#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "hw/sd/sd.h"
#include "system/physmem.h"
#include "gemini.h"
#include "mtblk.h"

#define R(off)          (b->regs[(off) / 4])

#define MSDC_CFG        0x00
#define MSDC_PS         0x08
#define MSDC_INT        0x0c
#define MSDC_INTEN      0x10
#define MSDC_FIFOCS     0x14
#define SDC_CMD         0x34
#define SDC_ARG         0x38
#define SDC_STS         0x3c
#define SDC_RESP0       0x40
#define SDC_BLK_NUM     0x50
#define SDC_ACMD_RESP   0x80
#define MSDC_DMA_SA     0x90
#define MSDC_DMA_CTRL   0x98
#define MSDC_DMA_CFG    0x9c

#define CFG_RST         0x04
#define CFG_STABLE      0x80

#define INT_ACMDRDY     (1 << 3)
#define INT_ACMDTMO     (1 << 4)
#define INT_CMDRDY      (1 << 8)
#define INT_CMDTMO      (1 << 9)
#define INT_XFER_COMPL  (1 << 12)
#define INT_DXFER_DONE  (1 << 13)
#define INT_DATTMO      (1 << 14)

typedef struct Msdc {
    MtBlk b;
    SDBus bus;
    uint32_t data_cmd;          /* the command whose data has not moved yet, or 0 */
} Msdc;

static void msdc_update(MtBlk *b)
{
    qemu_set_irq(b->irq, !!(R(MSDC_INT) & R(MSDC_INTEN)));
}

/* Returns the response's length; a 136-bit one is stored last word first. */
static size_t msdc_request(Msdc *s, uint8_t cmd, uint32_t arg, uint32_t *resp)
{
    SDRequest req = { .cmd = cmd, .arg = arg };
    uint8_t raw[16];
    size_t len = sdbus_do_command(&s->bus, &req, raw, sizeof(raw));

    for (int i = 0; i < len / 4; i++) {
        resp[len / 4 - 1 - i] = ldl_be_p(raw + i * 4);
    }
    return len;
}

static void msdc_command(Msdc *s, uint32_t raw)
{
    MtBlk *b = &s->b;

    s->data_cmd = 0;
    if (extract32(raw, 28, 2) == 2) {           /* CMD23 first */
        bool ok = msdc_request(s, 23, R(SDC_BLK_NUM), &R(SDC_ACMD_RESP));

        R(MSDC_INT) |= ok ? INT_ACMDRDY : INT_ACMDTMO;
    }
    if (msdc_request(s, raw & 0x3f, R(SDC_ARG), &R(SDC_RESP0)) || !extract32(raw, 7, 3)) {
        R(MSDC_INT) |= INT_CMDRDY;
        if (extract32(raw, 11, 2)) {
            s->data_cmd = raw;
        }
    } else {
        R(MSDC_INT) |= INT_CMDTMO;
    }
}

/* One general descriptor points to a chain of buffer descriptors. */
static void msdc_dma(Msdc *s)
{
    MtBlk *b = &s->b;
    bool write = extract32(s->data_cmd, 13, 1);
    uint32_t left = R(SDC_BLK_NUM) * extract32(s->data_cmd, 16, 12);
    uint32_t desc[4];

    if (!s->data_cmd) {
        qemu_log_mask(LOG_GUEST_ERROR, "mt6797: %s: DMA without a data command\n", b->name);
        return;
    }
    s->data_cmd = 0;
    if (write ? !sdbus_receive_ready(&s->bus) : !sdbus_data_ready(&s->bus)) {
        R(MSDC_INT) |= INT_DATTMO;
        return;
    }

    physical_memory_read(R(MSDC_DMA_SA), desc, sizeof(desc));
    if ((desc[0] & 3) != 3) {
        qemu_log_mask(LOG_GUEST_ERROR, "mt6797: %s: bad DMA descriptor 0x%08x\n", b->name,
                      desc[0]);
        return;
    }
    physical_memory_read(desc[2], desc, sizeof(desc));
    for (;;) {
        uint32_t len = MIN(desc[3] & 0xffff, left);
        g_autofree uint8_t *buf = g_malloc(len);

        if (write) {
            physical_memory_read(desc[2], buf, len);
            sdbus_write_data(&s->bus, buf, len);
        } else {
            sdbus_read_data(&s->bus, buf, len);
            physical_memory_write(desc[2], buf, len);
        }
        left -= len;
        if (!left || (desc[0] & 1)) {
            break;
        }
        physical_memory_read(desc[1], desc, sizeof(desc));
    }
    R(MSDC_INT) |= left ? INT_DATTMO : INT_XFER_COMPL | INT_DXFER_DONE;
}

static uint32_t msdc_read(MtBlk *b, uint32_t off)
{
    if (off == MSDC_PS) {
        return (b->regs[off / 4] & 0xffff) | 1 << 24 |
               (0xf0 | sdbus_get_dat_lines(&((Msdc *)b)->bus)) << 16;
    }
    return b->regs[off / 4];
}

static void msdc_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    Msdc *s = (Msdc *)b;

    switch (off) {
    case MSDC_CFG:
        b->regs[off / 4] = (val & ~CFG_RST) | CFG_STABLE;
        if (val & CFG_RST) {
            s->data_cmd = 0;
        }
        break;
    case MSDC_INT:
        b->regs[off / 4] = old & ~val;
        break;
    case MSDC_FIFOCS:
    case SDC_STS:
        b->regs[off / 4] = 0;
        break;
    case SDC_CMD:
        msdc_command(s, val);
        break;
    case MSDC_DMA_CTRL:
        b->regs[off / 4] = val & ~7;
        if (val & 1) {
            msdc_dma(s);
        }
        break;
    case MSDC_DMA_CFG:
        b->regs[off / 4] = val & ~1;            /* never busy */
        break;
    }
    msdc_update(b);
}

static void msdc_init(MtBlk *b)
{
    qbus_init(&((Msdc *)b)->bus, sizeof(SDBus), TYPE_SD_BUS, DEVICE(b), "sd-bus");
}

SDBus *mt6797_msdc_bus(MtBlk *msdc)
{
    return &((Msdc *)msdc)->bus;
}

static const MtReg msdc_regs[] = { { MSDC_CFG, CFG_STABLE }, { MT_END } };

static const MtRange msdc_ranges[] = {
    { 0x04, 0x14 }, { 0x30, 0x50 }, { 0x64, 0x68 }, { 0x7c, 0x80 }, { 0x90, 0x9c },
    { 0xb0, 0xb8 }, { 0xec, 0xf4 }, { 0x188, 0x18c }, { 0x204, 0x20c }, { 0x21c, 0x220 },
    { 0x228, 0x228 }, { MT_END }
};

static const MtBlkOps msdc_ops = {
    .size = 0x1000, .regs = msdc_regs, .ranges = msdc_ranges, .read = msdc_read,
    .write = msdc_write, .init = msdc_init,
};

static void msdc_register_types(void)
{
    mt_blk_register(TYPE_MT6797_MSDC, sizeof(Msdc), &msdc_ops);
}

type_init(msdc_register_types)
