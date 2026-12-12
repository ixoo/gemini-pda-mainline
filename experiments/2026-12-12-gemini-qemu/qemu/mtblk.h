/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * A block of 32-bit MT6797 registers.
 *
 * Every register is storage. A block lists the registers it models, with their reset
 * values, and hooks the ones that do something. The first read and the first write of any
 * register it does not list is logged with -d unimp, so nothing is accepted silently.
 */
#ifndef HW_ARM_MT6797_MTBLK_H
#define HW_ARM_MT6797_MTBLK_H

#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "qom/object.h"

#define TYPE_MT_BLK "mt6797-block"
OBJECT_DECLARE_SIMPLE_TYPE(MtBlk, MT_BLK)

typedef struct MtReg {
    uint32_t off, reset;
} MtReg;

/* A run of plain registers that reset to zero. */
typedef struct MtRange {
    uint32_t first, last;
} MtRange;

typedef struct MtBlkOps {
    uint32_t size;
    const MtReg *regs;          /* ends with off == MT_END */
    const MtRange *ranges;      /* ends with first == MT_END */
    uint32_t (*read)(MtBlk *b, uint32_t off);
    /* The new value is already stored; old is what it replaced. */
    void (*write)(MtBlk *b, uint32_t off, uint32_t val, uint32_t old);
    void (*init)(MtBlk *b);     /* once, at realize */
    void (*reset)(MtBlk *b);
} MtBlkOps;

#define MT_END UINT32_MAX

struct MtBlk {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    qemu_irq irq;
    const MtBlkOps *ops;
    char *name;
    uint32_t size;
    uint32_t *regs;
    unsigned long *known, *seen_read, *seen_write;
};

/* Registers a block type: the instance struct must start with an MtBlk. */
void mt_blk_register(const char *type, size_t instance_size, const MtBlkOps *ops);

/* Creates and maps a block. A NULL type gives one with no modelled registers. */
MtBlk *mt_blk_create(const char *type, const char *name, hwaddr base, uint32_t size);

/* set/clear register pairs, as most MediaTek blocks have them. */
static inline void mt_set(MtBlk *b, uint32_t sta, uint32_t bits)
{
    b->regs[sta / 4] |= bits;
}

static inline void mt_clr(MtBlk *b, uint32_t sta, uint32_t bits)
{
    b->regs[sta / 4] &= ~bits;
}

#endif
