/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The MT6797 display path, OVL0 -> OVL0-2L -> OVL1-2L -> ... -> RDMA0 -> ... -> DSI0, the
 * M4U in front of its reads, and the panel.
 *
 * It starts as LK leaves it: scanning out the boot framebuffer. Frames end at the measured
 * 54 Hz; that raises the interrupts. The picture is composed when the host looks at it,
 * from the overlay registers of that moment. Colour processing, FIFOs, shadow registers and
 * the MMSYS routing are storage only.
 */
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/timer.h"
#include "system/physmem.h"
#include "ui/console.h"
#include "gemini.h"
#include "mtblk.h"

#define WIDTH           1080
#define HEIGHT          2160
#define FRAME_NS        (NANOSECONDS_PER_SECOND / 54)

#define REG(blk, off)   ((blk)->regs[(off) / 4])

/* Overlay */
#define OVL_INTEN       0x004
#define OVL_INTSTA      0x008
#define OVL_EN          0x00c
#define OVL_DATAPATH    0x024
#define OVL_BGCLR       0x028
#define OVL_SRC_CON     0x02c
#define OVL_CON(n)      (0x030 + 0x20 * (n))
#define OVL_SIZE(n)     (0x038 + 0x20 * (n))
#define OVL_OFFSET(n)   (0x03c + 0x20 * (n))
#define OVL_PITCH(n)    (0x044 + 0x20 * (n))
#define OVL_ADDR(n)     (0xf40 + 0x20 * (n))
#define OVL_FRAME_DONE  (1 << 1)

/* RDMA */
#define RDMA_INTEN      0x000
#define RDMA_INTSTA     0x004
#define RDMA_CON        0x010

/* DSI */
#define DSI_START       0x000
#define DSI_INTEN       0x008
#define DSI_INTSTA      0x00c
#define DSI_CON         0x010
#define DSI_MODE        0x014
#define DSI_RX0         0x074
#define DSI_CMDQ0       0x200
#define DSI_RX_READY    (1 << 0)
#define DSI_CMD_DONE    (1 << 1)
#define DSI_VM_DONE     (1 << 3)
#define DSI_BUSY        (1u << 31)

/* Panel commands */
#define DCS_POWER_MODE  0x0a
#define DCS_SLEEP_IN    0x10
#define DCS_SLEEP_OUT   0x11
#define DCS_DISPLAY_OFF 0x28
#define DCS_DISPLAY_ON  0x29

#define MIPITX_PLL_CON0 0x050

/* M4U */
#define M4U_PT_BASE     0x000
#define M4U_INVALIDATE  0x020
#define M4U_INT_CTL     0x120
#define M4U_INT_MAIN    0x124
#define M4U_CPE_DONE    0x12c
#define M4U_FAULT_ST    0x134
#define M4U_FAULT_VA    0x13c
#define M4U_INT_ID      0x150
#define LARB_MMU_EN     0xfc0

typedef struct Dsi {
    MtBlk b;
    GeminiDisplay d;
    QemuConsole *con;
    QEMUTimer frame;
    bool running;       /* sending video */
    bool stopping;      /* until the frame ends */
    bool awake, on;     /* the panel */
} Dsi;

static void int_update(MtBlk *b, uint32_t en, uint32_t sta)
{
    qemu_set_irq(b->irq, !!(REG(b, en) & REG(b, sta)));
}

/* M4U: a two-level table of 1 MiB and 4 KiB entries, with 16-fold ones. */

static bool m4u_translate(Dsi *s, MtBlk *larb, int larb_id, int port, uint32_t va,
                          hwaddr *pa)
{
    MtBlk *m4u = s->d.m4u;
    uint32_t pte, mask;

    if (!extract32(REG(larb, LARB_MMU_EN), port, 1)) {
        *pa = va;
        return true;
    }
    physical_memory_read((REG(m4u, M4U_PT_BASE) & ~0x7f) + (va >> 20) * 4, &pte, 4);
    if ((pte & 3) == 1) {
        physical_memory_read((pte & ~0x3ff) + extract32(va, 12, 8) * 4, &pte, 4);
        mask = pte & 2 ? 0xfff : pte & 1 ? 0xffff : 0;
    } else {
        mask = !(pte & 2) ? 0 : pte & (1 << 18) ? 0xffffff : 0xfffff;
    }
    if (!mask) {
        if (!REG(m4u, M4U_FAULT_ST)) {
            REG(m4u, M4U_FAULT_ST) = 1;
            REG(m4u, M4U_FAULT_VA) = va & ~0xfff;
            REG(m4u, M4U_INT_ID) = larb_id << 7 | port << 2;
            qemu_set_irq(m4u->irq, REG(m4u, M4U_INT_MAIN) & 1);
        }
        return false;
    }
    /* In its 4 GiB mode it sees memory below 4 GiB one address bit higher. */
    *pa = (uint64_t)extract32(pte, 9, 1) << 32 | (pte & ~mask) | (va & mask);
    if (*pa >= 0x140000000ULL) {
        *pa -= 0x100000000ULL;
    }
    return true;
}

static void m4u_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    switch (off) {
    case M4U_INVALIDATE:
        b->regs[off / 4] = 0;
        if (val) {
            REG(b, M4U_CPE_DONE) = 1;       /* nothing is cached */
        }
        break;
    case M4U_INT_CTL:
        if (val & (1 << 12)) {
            REG(b, M4U_FAULT_ST) = 0;
            qemu_irq_lower(b->irq);
        }
        break;
    case M4U_FAULT_ST:
        b->regs[off / 4] = old;
        break;
    }
}

static const MtRange m4u_ranges[] = {
    { 0x000, 0x000 }, { 0x020, 0x028 }, { 0x038, 0x038 }, { 0x048, 0x054 }, { 0x080, 0x088 },
    { 0x110, 0x118 }, { 0x120, 0x154 }, { MT_END }
};

static const MtBlkOps m4u_ops = { .size = 0x1000, .ranges = m4u_ranges, .write = m4u_write };

/* SMI: the larbs start bypassing the M4U. */

static const MtRange larb_ranges[] = {
    { 0x000, 0x040 }, { 0x200, 0x27c }, { 0x380, 0x3fc }, { 0xf00, 0xffc }, { MT_END }
};

static const MtBlkOps larb_ops = { .size = 0x1000, .ranges = larb_ranges };

static const MtRange smi_common_ranges[] = {
    { 0x100, 0x11c }, { 0x200, 0x23c }, { 0x300, 0x300 }, { 0x444, 0x444 }, { MT_END }
};

static const MtBlkOps smi_common_ops = { .size = 0x1000, .ranges = smi_common_ranges };

/* Composition */

/* Reads one line of a layer as a8r8g8b8 into row. False for a format it does not know. */
static bool layer_line(Dsi *s, int ovl, int layer, int y, int width, uint32_t *row)
{
    static const struct {
        int larb, port;
    } ports[] = { { 0, 0 }, { 0, 1 }, { 5, 1 } };
    MtBlk *b = s->d.ovl[ovl];
    uint32_t con = REG(b, OVL_CON(layer)), pitch = REG(b, OVL_PITCH(layer)) & 0xffff;
    int fmt = extract32(con, 12, 4), bpp = fmt == 0 ? 2 : fmt == 1 ? 3 : 4;
    bool swap = extract32(con, 24, 1);
    uint32_t va = REG(b, OVL_ADDR(layer)) + (extract32(con, 9, 1) ? -y : y) * pitch;
    uint8_t line[WIDTH * 4];

    if (fmt > 3) {
        qemu_log_mask(LOG_UNIMP, "mt6797: %s: layer format %d: not modelled\n", b->name, fmt);
        return false;
    }
    if (extract32(con, 10, 1)) {
        va -= width * bpp - 1;              /* the address is the line's last byte */
    }
    for (int done = 0; done < width * bpp;) {
        int n = MIN(width * bpp - done, 0x1000 - ((va + done) & 0xfff));
        hwaddr pa;

        if (m4u_translate(s, s->d.larb[ports[ovl].larb == 5], ports[ovl].larb,
                          ports[ovl].port, va + done, &pa)) {
            physical_memory_read(pa, line + done, n);
        } else {
            memset(line + done, 0, n);
        }
        done += n;
    }
    for (int x = 0; x < width; x++) {
        const uint8_t *p = line + (extract32(con, 10, 1) ? width - 1 - x : x) * bpp;
        uint32_t v;

        switch (fmt) {
        case 0:
            v = p[0] | p[1] << 8;
            v = 0xff000000 | (v & 0xf800) << 8 | (v & 0xe000) << 3 | (v & 0x7e0) << 5 |
                (v & 0x600) >> 1 | (v & 0x1f) << 3 | (v & 0x1c) >> 2;
            break;
        case 1:
            v = 0xff000000 | p[2] << 16 | p[1] << 8 | p[0];
            break;
        case 2:
            v = (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0];
            break;
        default:
            v = (uint32_t)p[0] << 24 | p[3] << 16 | p[2] << 8 | p[1];
            break;
        }
        if (swap) {
            v = (v & 0xff00ff00) | (v & 0xff) << 16 | extract32(v, 16, 8);
        }
        row[x] = v;
    }
    return true;
}

static void blend(uint32_t *dst, const uint32_t *src, int n, uint32_t con, bool const_only)
{
    for (int x = 0; x < n; x++) {
        uint32_t a = 255, out = 0xff000000;

        if (extract32(con, 8, 1)) {
            a = (con & 0xff) * (const_only ? 255 : src[x] >> 24) / 255;
        }
        for (int c = 0; c < 24; c += 8) {
            out |= (extract32(src[x], c, 8) * a + extract32(dst[x], c, 8) * (255 - a)) / 255
                   << c;
        }
        dst[x] = out;
    }
}

static void compose_line(Dsi *s, int y, uint32_t *out)
{
    uint32_t row[WIDTH];

    memset(out, 0, WIDTH * 4);
    for (int i = 0; i < 3; i++) {
        MtBlk *b = s->d.ovl[i];

        if (!(REG(b, OVL_EN) & 1)) {
            continue;
        }
        if (!extract32(REG(b, OVL_DATAPATH), 2, 1)) {       /* not over the one before */
            for (int x = 0; x < WIDTH; x++) {
                out[x] = REG(b, OVL_BGCLR);
            }
        }
        for (int l = 0; l < (i ? 2 : 4); l++) {
            uint32_t size = REG(b, OVL_SIZE(l)), offset = REG(b, OVL_OFFSET(l));
            int x0 = extract32(offset, 0, 12), y0 = extract32(offset, 16, 12);
            int w = MIN((int)extract32(size, 0, 12), WIDTH - x0);

            if (extract32(REG(b, OVL_SRC_CON), l, 1) && w > 0 && y >= y0 &&
                y < y0 + extract32(size, 16, 12) && layer_line(s, i, l, y - y0, w, row)) {
                blend(out + x0, row, w, REG(b, OVL_CON(l)),
                      extract32(REG(b, OVL_PITCH(l)), 28, 1));
            }
        }
    }
}

static bool display_update(void *opaque)
{
    Dsi *s = opaque;
    DisplaySurface *surface = qemu_console_surface(s->con);
    bool lit = s->running && s->awake && s->on && (REG(s->d.rdma, RDMA_CON) & 1) &&
               (REG(s->d.mipi_tx, MIPITX_PLL_CON0) & 1);

    if (surface_width(surface) != WIDTH || surface_height(surface) != HEIGHT) {
        qemu_console_resize(s->con, WIDTH, HEIGHT);
        surface = qemu_console_surface(s->con);
    }
    for (int y = 0; y < HEIGHT; y++) {
        uint32_t *line = (uint32_t *)((uint8_t *)surface_data(surface) +
                                      y * surface_stride(surface));

        if (lit) {
            compose_line(s, y, line);
        } else {
            memset(line, 0, WIDTH * 4);
        }
    }
    qemu_console_update(s->con, 0, 0, WIDTH, HEIGHT);
    return true;
}

static const GraphicHwOps display_hw_ops = { .gfx_update = display_update };

/* DSI and the panel */

static uint8_t panel_read(Dsi *s, uint8_t reg)
{
    switch (reg) {
    case DCS_POWER_MODE:    /* 0x9c when on: observed */
        return 0x08 | (s->awake ? 0x90 : 0) | (s->on ? 0x04 : 0);
    case 0xdb:
        return 0x80;                        /* observed */
    }
    qemu_log_mask(LOG_UNIMP, "mt6797: panel register 0x%02x read: not modelled\n", reg);
    return 0;
}

static void dsi_command(Dsi *s)
{
    MtBlk *b = &s->b;
    uint32_t head = REG(b, DSI_CMDQ0);
    bool is_long = extract32(head, 0, 2) == 2;
    uint8_t dcs = is_long ? REG(b, DSI_CMDQ0 + 4) : extract32(head, 16, 8);

    REG(b, DSI_INTSTA) |= DSI_CMD_DONE;
    if (extract32(head, 2, 1)) {            /* a read: short answer, one byte */
        REG(b, DSI_RX0) = panel_read(s, dcs) << 8 | 0x21;
        REG(b, DSI_INTSTA) |= DSI_RX_READY;
        return;
    }
    switch (dcs) {
    case DCS_SLEEP_IN:
        s->awake = false;
        break;
    case DCS_SLEEP_OUT:
        s->awake = true;
        break;
    case DCS_DISPLAY_OFF:
        s->on = false;
        break;
    case DCS_DISPLAY_ON:
        s->on = true;
        break;
    }
}

static void dsi_set_running(Dsi *s, bool running)
{
    s->running = running;
    s->stopping = false;
    if (running) {
        REG(&s->b, DSI_INTSTA) |= DSI_BUSY;
        timer_mod(&s->frame, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + FRAME_NS);
    } else {
        REG(&s->b, DSI_INTSTA) &= ~DSI_BUSY;
        timer_del(&s->frame);
    }
}

static void dsi_frame_end(void *opaque)
{
    Dsi *s = opaque;

    for (int i = 0; i < 3; i++) {
        if (REG(s->d.ovl[i], OVL_EN) & 1) {
            REG(s->d.ovl[i], OVL_INTSTA) |= OVL_FRAME_DONE;
            int_update(s->d.ovl[i], OVL_INTEN, OVL_INTSTA);
        }
    }
    if (REG(s->d.rdma, RDMA_CON) & 1) {
        REG(s->d.rdma, RDMA_INTSTA) |= 0x26;        /* start, end and target line */
        int_update(s->d.rdma, RDMA_INTEN, RDMA_INTSTA);
    }
    if (s->stopping) {
        dsi_set_running(s, false);
        REG(&s->b, DSI_INTSTA) |= DSI_VM_DONE;
        int_update(&s->b, DSI_INTEN, DSI_INTSTA);
    } else {
        timer_mod(&s->frame, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + FRAME_NS);
    }
}

static void dsi_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    Dsi *s = (Dsi *)b;

    switch (off) {
    case DSI_START:
        if (s->running) {
            s->stopping = !(val & 1);       /* video stops after its frame */
        } else if (val & ~old & 1) {
            if (REG(b, DSI_MODE) & 3) {
                dsi_set_running(s, true);
            } else {
                dsi_command(s);
            }
        }
        break;
    case DSI_INTSTA:
        b->regs[off / 4] = old & (val | DSI_BUSY);  /* write 0 to clear */
        break;
    case DSI_CON:
        if (val & 1) {                      /* engine reset: the mode stays, see 0496 */
            dsi_set_running(s, false);
        }
        break;
    }
    int_update(b, DSI_INTEN, DSI_INTSTA);
}

static void dsi_init(MtBlk *b)
{
    Dsi *s = (Dsi *)b;

    timer_init_ns(&s->frame, QEMU_CLOCK_VIRTUAL, dsi_frame_end, s);
    s->con = qemu_graphic_console_create(DEVICE(b), 0, &display_hw_ops, s);
    qemu_console_resize(s->con, WIDTH, HEIGHT);
}

static void dsi_reset(MtBlk *b)
{
    Dsi *s = (Dsi *)b;

    s->awake = s->on = true;
    dsi_set_running(s, true);
}

GeminiDisplay *mt6797_dsi_display(MtBlk *dsi)
{
    return &((Dsi *)dsi)->d;
}

/* All but the sizes were read on the device with LK's picture up. */
static const MtReg dsi_regs[] = {
    { 0x000, 1 }, { 0x008, 0x3 }, { 0x00c, 0x80000792 }, { 0x010, 0x2 }, { 0x014, 0x3 },
    { 0x018, 0x1003c }, { 0x01c, 3 << 16 | WIDTH * 3 }, { 0x020, 3 }, { 0x024, 15 },
    { 0x028, 10 }, { 0x02c, HEIGHT }, { 0x038, HEIGHT << 16 | WIDTH }, { 0x050, 28 },
    { 0x054, 148 }, { 0x058, 116 }, { 0x060 }, { 0x064 }, { 0x074 }, { 0x078 }, { 0x07c },
    { 0x080 }, { 0x084 }, { 0x104 }, { 0x108 }, { 0x110, 0x080f0708 }, { 0x114, 0x10280c20 },
    { 0x118, 0x0a280100 }, { 0x11c, 0x00102406 }, { 0x130 }, { MT_END }
};

static const MtRange dsi_ranges[] = { { 0x200, 0x27c }, { MT_END } };

static const MtBlkOps dsi_ops = {
    .size = 0x1000, .regs = dsi_regs, .ranges = dsi_ranges, .write = dsi_write,
    .init = dsi_init, .reset = dsi_reset,
};

static const MtReg mipi_tx_regs[] = {
    { 0x00, 0x3 }, { 0x04, 1 }, { 0x08, 1 }, { 0x0c, 1 }, { 0x10, 1 }, { 0x14, 1 }, { 0x40 },
    { 0x44, 0x01249241 }, { 0x50, 0xf0002001 }, { 0x54 }, { 0x58, 0x43b13b13 },   /* observed */
    { 0x60 }, { 0x68, 0x1 }, { MT_END }
};

static const MtBlkOps mipi_tx_ops = { .size = 0x1000, .regs = mipi_tx_regs };

/* OVL0 scans out LK's framebuffer; the two smaller ones are in its path, empty. */

static void ovl_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    if (off == OVL_INTSTA) {
        b->regs[off / 4] = old & val;
    }
    int_update(b, OVL_INTEN, OVL_INTSTA);
}

static void ovl_reset(MtBlk *b)
{
    if (strcmp(b->name, "ovl0")) {
        REG(b, OVL_DATAPATH) = 1 << 2;
        return;
    }
    REG(b, OVL_INTEN) = 0xe;
    REG(b, OVL_INTSTA) = 0x2;
    REG(b, OVL_SRC_CON) = 1;
    REG(b, OVL_CON(0)) = 0x20ff;
    REG(b, OVL_SIZE(0)) = HEIGHT << 16 | WIDTH;
    REG(b, OVL_PITCH(0)) = 4352;
    REG(b, OVL_ADDR(0)) = GEMINI_FB_BASE;
}

static const MtReg ovl_regs[] = {
    { OVL_EN, 1 }, { 0x020, HEIGHT << 16 | WIDTH }, { OVL_BGCLR, 0xff000000 },
    { 0x240, 1 } /* flow state: idle, as nothing is ever in flight */, { MT_END }
};

static const MtRange ovl_ranges[] = {
    { 0x004, 0x044 }, { 0x050, 0x064 }, { 0x070, 0x084 }, { 0x090, 0x0a4 }, { 0x0c0, 0x0c8 },
    { 0x0e0, 0x0e8 }, { 0x100, 0x108 }, { 0x120, 0x128 }, { 0x2d0, 0x2d0 }, { 0xf40, 0xf40 },
    { 0xf60, 0xf60 }, { 0xf80, 0xf80 }, { 0xfa0, 0xfa0 }, { MT_END }
};

static const MtBlkOps ovl_ops = {
    .size = 0x1000, .regs = ovl_regs, .ranges = ovl_ranges, .write = ovl_write,
    .reset = ovl_reset,
};

static void rdma_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    if (off == RDMA_INTSTA) {
        b->regs[off / 4] = old & val;
    }
    int_update(b, RDMA_INTEN, RDMA_INTSTA);
}

static const MtReg rdma_regs[] = {
    { 0x000, 0x3f }, { 0x004, 0x26 } /* observed */, { 0x010, 1 }, { 0x014, WIDTH },
    { 0x018, HEIGHT }, { 0x01c }, { 0x024 }, { 0x02c }, { 0x030 }, { 0x040 }, { 0xf00 },
    { MT_END }
};

static const MtBlkOps rdma_ops = { .size = 0x1000, .regs = rdma_regs, .write = rdma_write };

/* MMSYS: clock gates as observed; the routes are the path's, from the driver's table. */

static void mmsys_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    switch (off) {
    case 0x104: mt_set(b, 0x100, val); break;
    case 0x108: mt_clr(b, 0x100, val); break;
    case 0x114: mt_set(b, 0x110, val); break;
    case 0x118: mt_clr(b, 0x110, val); break;
    case 0x100: case 0x110:
        b->regs[off / 4] = old;
        break;
    }
}

static const MtReg mmsys_regs[] = {
    { 0x034, 1 }, { 0x038 }, { 0x03c, 1 }, { 0x040, 1 }, { 0x044 }, { 0x068, 1 }, { 0x06c },
    { 0x070 }, { 0x074 }, { 0x078 }, { 0x07c }, { 0x080 }, { 0x084 }, { 0x088 }, { 0x08c },
    { 0x090 }, { 0x094 }, { 0x098, 1 }, { 0x09c, 2 }, { 0x0a0, 1 },
    { 0x100, 0x00110000 }, { 0x104 }, { 0x108 }, { 0x110, 0xffffff00 }, { 0x114 }, { 0x118 },
    { 0x140, 0xffffffff }, { MT_END }
};

static const MtBlkOps mmsys_ops = { .size = 0x1000, .regs = mmsys_regs, .write = mmsys_write };

/* Display mutex: taking one always succeeds. */

static void mutex_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    if (off >= 0x20 && (off & 0x1f) == 4) {
        b->regs[off / 4] = val & 1 ? 3 : 0;
    }
}

static const MtReg mutex_regs[] = {
    { 0x20, 1 }, { 0x2c, 0x05fcb400 /* observed */ }, { 0x30, 0x41 /* observed */ }, { MT_END }
};

static const MtRange mutex_ranges[] = { { 0x00, 0x04 }, { 0x20, 0x15c }, { MT_END } };

static const MtBlkOps mutex_ops = {
    .size = 0x1000, .regs = mutex_regs, .ranges = mutex_ranges, .write = mutex_write,
};

static void disp_register_types(void)
{
    mt_blk_register(TYPE_MT6797_M4U, sizeof(MtBlk), &m4u_ops);
    mt_blk_register(TYPE_MT6797_LARB, sizeof(MtBlk), &larb_ops);
    mt_blk_register(TYPE_MT6797_SMI_COMMON, sizeof(MtBlk), &smi_common_ops);
    mt_blk_register(TYPE_MT6797_OVL, sizeof(MtBlk), &ovl_ops);
    mt_blk_register(TYPE_MT6797_RDMA, sizeof(MtBlk), &rdma_ops);
    mt_blk_register(TYPE_MT6797_DSI, sizeof(Dsi), &dsi_ops);
    mt_blk_register(TYPE_MT6797_MIPI_TX, sizeof(MtBlk), &mipi_tx_ops);
    mt_blk_register(TYPE_MT6797_MMSYS, sizeof(MtBlk), &mmsys_ops);
    mt_blk_register(TYPE_MT6797_MUTEX, sizeof(MtBlk), &mutex_ops);
}

type_init(disp_register_types)
