/* SPDX-License-Identifier: GPL-2.0-or-later */
/* See mtblk.h. */
#include "qemu/osdep.h"
#include "qemu/bitmap.h"
#include "qemu/log.h"
#include "qapi/error.h"
#include "hw/core/cpu.h"
#include "hw/core/qdev-properties.h"
#include "mtblk.h"

typedef struct MtBlkClass {
    SysBusDeviceClass parent_class;
    const MtBlkOps *ops;
} MtBlkClass;

DECLARE_CLASS_CHECKERS(MtBlkClass, MT_BLK, TYPE_MT_BLK)

static void mt_blk_log(MtBlk *b, uint32_t off, uint32_t val, bool write)
{
    if (test_bit(off / 4, b->known) ||
        test_and_set_bit(off / 4, write ? b->seen_write : b->seen_read)) {
        return;
    }
    qemu_log_mask(LOG_UNIMP, "mt6797: %s+0x%03x %s 0x%08x: not modelled\n", b->name, off,
                  write ? "write" : "read", val);
}

static uint64_t mt_blk_read(void *opaque, hwaddr addr, unsigned size)
{
    MtBlk *b = opaque;
    uint32_t off = addr & ~3;
    uint32_t val = b->ops && b->ops->read ? b->ops->read(b, off) : b->regs[off / 4];

    mt_blk_log(b, off, val, false);
    return extract64(val, (addr & 3) * 8, size * 8);
}

static void mt_blk_write(void *opaque, hwaddr addr, uint64_t data, unsigned size)
{
    MtBlk *b = opaque;
    uint32_t off = addr & ~3;
    uint32_t old = b->regs[off / 4];
    uint32_t val = deposit32(old, (addr & 3) * 8, size * 8, data);

    mt_blk_log(b, off, val, true);
    b->regs[off / 4] = val;
    if (b->ops && b->ops->write) {
        b->ops->write(b, off, val, old);
    }
}

static const MemoryRegionOps mt_blk_mmio = {
    .read = mt_blk_read,
    .write = mt_blk_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
    .impl = { .min_access_size = 1, .max_access_size = 4 },
};

static void mt_blk_reset(DeviceState *dev)
{
    MtBlk *b = MT_BLK(dev);

    memset(b->regs, 0, b->size);
    for (const MtReg *r = b->ops ? b->ops->regs : NULL; r && r->off != MT_END; r++) {
        b->regs[r->off / 4] = r->reset;
    }
    if (b->ops && b->ops->reset) {
        b->ops->reset(b);
    }
}

static void mt_blk_realize(DeviceState *dev, Error **errp)
{
    MtBlk *b = MT_BLK(dev);
    size_t words;

    b->ops = MT_BLK_GET_CLASS(dev)->ops;
    if (b->ops && b->ops->size) {
        b->size = b->ops->size;
    }
    words = b->size / 4;
    b->regs = g_new0(uint32_t, words);
    b->known = bitmap_new(words);
    b->seen_read = bitmap_new(words);
    b->seen_write = bitmap_new(words);
    for (const MtReg *r = b->ops ? b->ops->regs : NULL; r && r->off != MT_END; r++) {
        set_bit(r->off / 4, b->known);
    }
    for (const MtRange *r = b->ops ? b->ops->ranges : NULL; r && r->first != MT_END; r++) {
        bitmap_set(b->known, r->first / 4, (r->last - r->first) / 4 + 1);
    }
    memory_region_init_io(&b->mmio, OBJECT(dev), &mt_blk_mmio, b, b->name, b->size);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &b->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &b->irq);
    if (b->ops && b->ops->init) {
        b->ops->init(b);
    }
}

static const Property mt_blk_props[] = {
    DEFINE_PROP_STRING("name", MtBlk, name),
    DEFINE_PROP_UINT32("size", MtBlk, size, 0x1000),
};

static void mt_blk_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = mt_blk_realize;
    device_class_set_legacy_reset(dc, mt_blk_reset);
    device_class_set_props(dc, mt_blk_props);
    dc->user_creatable = false;
}

static void mt_blk_sub_class_init(ObjectClass *oc, const void *data)
{
    MT_BLK_CLASS(oc)->ops = data;
}

static const TypeInfo mt_blk_type = {
    .name = TYPE_MT_BLK,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(MtBlk),
    .class_size = sizeof(MtBlkClass),
    .class_init = mt_blk_class_init,
};

void mt_blk_register(const char *type, size_t instance_size, const MtBlkOps *ops)
{
    TypeInfo info = {
        .name = type,
        .parent = TYPE_MT_BLK,
        .instance_size = instance_size,
        .class_init = mt_blk_sub_class_init,
        .class_data = ops,
    };

    type_register_static(&info);
}

MtBlk *mt_blk_create(const char *type, const char *name, hwaddr base, uint32_t size)
{
    DeviceState *dev = qdev_new(type ?: TYPE_MT_BLK);

    qdev_prop_set_string(dev, "name", name);
    if (size) {
        qdev_prop_set_uint32(dev, "size", size);
    }
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, base);
    return MT_BLK(dev);
}

static void mt_blk_register_types(void)
{
    type_register_static(&mt_blk_type);
}

type_init(mt_blk_register_types)
