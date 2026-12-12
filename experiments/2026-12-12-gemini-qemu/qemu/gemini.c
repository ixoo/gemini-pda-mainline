/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Planet Computers Gemini PDA (MediaTek MT6797X).
 *
 * The evidence behind each block, and what is only a stub, is in the experiment record.
 */
#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "qobject/qlist.h"
#include "exec/cpu-common.h"
#include "hw/arm/bsa.h"
#include "hw/arm/linux-boot-if.h"
#include "hw/arm/machines-qom.h"
#include "hw/char/serial-mm.h"
#include "hw/core/boards.h"
#include "hw/core/qdev-properties.h"
#include "hw/intc/arm_gicv3.h"
#include "system/address-spaces.h"
#include "system/system.h"
#include "gemini.h"
#include "mtblk.h"

#define NUM_CPUS    10
#define NUM_SPIS    352     /* as the GICD reports on hardware */

/* Cluster affinity: LL, L, and the two A72s. */
static const uint32_t cpu_mpidr[NUM_CPUS] = {
    0x000, 0x001, 0x002, 0x003, 0x100, 0x101, 0x102, 0x103, 0x200, 0x201,
};

/*
 * MCUCFG, 0x10220000. Only the interrupt polarity registers do anything: a set bit inverts
 * the line on its way to the GIC. Almost every MT6797 line is active low.
 */
#define POL0        0x620   /* SPI 0-255 */
#define POL1        0x690   /* SPI 256-383 */

typedef struct Mcucfg {
    MtBlk b;
    qemu_irq spi[NUM_SPIS];
    uint32_t wired[NUM_SPIS / 32], asserted[NUM_SPIS / 32];
} Mcucfg;

static void mcucfg_update(Mcucfg *s, int n)
{
    uint32_t pol = s->b.regs[(n < 256 ? POL0 / 4 + n / 32 : POL1 / 4 + (n - 256) / 32)];
    bool active_low = n != 170 && n != 178;     /* EINT and PWRAP are active high */
    bool level = extract32(s->asserted[n / 32], n % 32, 1) ^ active_low;

    if (extract32(s->wired[n / 32], n % 32, 1)) {
        qemu_set_irq(s->spi[n], level ^ extract32(pol, n % 32, 1));
    }
}

static void mcucfg_set_irq(void *opaque, int n, int level)
{
    Mcucfg *s = opaque;

    s->wired[n / 32] |= 1u << (n % 32);
    s->asserted[n / 32] = deposit32(s->asserted[n / 32], n % 32, 1, !!level);
    mcucfg_update(s, n);
}

static void mcucfg_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    int first;

    if (off >= POL0 && off < POL0 + 0x20) {
        first = (off - POL0) * 8;
    } else if (off >= POL1 && off < POL1 + 0x10) {
        first = 256 + (off - POL1) * 8;
    } else {
        return;
    }
    for (int i = 0; i < 32 && first + i < NUM_SPIS; i++) {
        if (extract32(val ^ old, i, 1)) {
            mcucfg_update((Mcucfg *)b, first + i);
        }
    }
}

static void mcucfg_init(MtBlk *b)
{
    Mcucfg *s = (Mcucfg *)b;

    qdev_init_gpio_in(DEVICE(b), mcucfg_set_irq, NUM_SPIS);
    qdev_init_gpio_out(DEVICE(b), s->spi, NUM_SPIS);
}

static const MtRange mcucfg_ranges[] = {
    { POL0, POL0 + 0x1c }, { POL1, POL1 + 0xc }, { MT_END }
};

static const MtBlkOps mcucfg_ops = {
    .size = 0x1000, .ranges = mcucfg_ranges, .write = mcucfg_write, .init = mcucfg_init,
};

static ARMCPU *create_cpus(void)
{
    ARMCPU *first = NULL;

    for (int i = 0; i < NUM_CPUS; i++) {
        const char *type = i < 8 ? ARM_CPU_TYPE_NAME("cortex-a53") :
                                   ARM_CPU_TYPE_NAME("cortex-a72");
        Object *cpu = object_new(type);

        object_property_set_int(cpu, "mp-affinity", cpu_mpidr[i], &error_abort);
        object_property_set_int(cpu, "midr", i < 8 ? 0x410fd034 : 0x410fd081, &error_abort);
        object_property_set_int(cpu, "cntfrq", 13000000, &error_abort);
        object_property_set_int(cpu, "reset-cbar", 0x19000000, &error_abort);
        object_property_set_int(cpu, "psci-conduit", QEMU_PSCI_CONDUIT_SMC, &error_abort);
        object_property_set_bool(cpu, "start-powered-off", i > 0, &error_abort);
        /* The firmware speaks PSCI 0.2 and takes FIQs itself. */
        ARM_CPU(cpu)->psci_version = QEMU_PSCI_VERSION_0_2;
        ARM_CPU(cpu)->firmware_takes_fiq = true;
        qdev_realize_and_unref(DEVICE(cpu), NULL, &error_fatal);
        first = first ?: ARM_CPU(cpu);
    }
    return first;
}

static DeviceState *create_gic(void)
{
    DeviceState *gic = qdev_new(gicv3_class_name());
    QList *regions = qlist_new();
    CPUState *cs;

    qlist_append_int(regions, NUM_CPUS);
    qdev_prop_set_array(gic, "redist-region-count", regions);
    qdev_prop_set_uint32(gic, "num-cpu", NUM_CPUS);
    qdev_prop_set_uint32(gic, "num-irq", NUM_SPIS + GIC_INTERNAL);
    qdev_prop_set_bit(gic, "has-security-extensions", true);
    object_property_set_link(OBJECT(gic), "sysmem", OBJECT(get_system_memory()), &error_fatal);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(gic), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(gic), 0, 0x19000000);
    sysbus_mmio_map(SYS_BUS_DEVICE(gic), 1, 0x19200000);

    CPU_FOREACH(cs) {
        static const int timer_ppi[] = {
            [GTIMER_PHYS] = ARCH_TIMER_NS_EL1_IRQ,
            [GTIMER_VIRT] = ARCH_TIMER_VIRT_IRQ,
            [GTIMER_HYP] = ARCH_TIMER_NS_EL2_IRQ,
            [GTIMER_SEC] = ARCH_TIMER_S_EL1_IRQ,
        };
        static const int lines[] = { ARM_CPU_IRQ, ARM_CPU_FIQ, ARM_CPU_VIRQ, ARM_CPU_VFIQ };
        DeviceState *cpu = DEVICE(cs);
        int ppi = NUM_SPIS + cs->cpu_index * GIC_INTERNAL;

        for (int i = 0; i < ARRAY_SIZE(timer_ppi); i++) {
            qdev_connect_gpio_out(cpu, i, qdev_get_gpio_in(gic, ppi + timer_ppi[i]));
        }
        qdev_connect_gpio_out_named(cpu, "gicv3-maintenance-interrupt", 0,
                                    qdev_get_gpio_in(gic, ppi + ARCH_GIC_MAINT_IRQ));
        qdev_connect_gpio_out_named(cpu, "pmu-interrupt", 0,
                                    qdev_get_gpio_in(gic, ppi + VIRTUAL_PMU_IRQ));
        for (int i = 0; i < ARRAY_SIZE(lines); i++) {
            sysbus_connect_irq(SYS_BUS_DEVICE(gic), cs->cpu_index + i * NUM_CPUS,
                               qdev_get_gpio_in(cpu, lines[i]));
        }
    }
    return gic;
}

/* Everything on the SoC bus. spi is the interrupt, or 0 for none. */
static const struct {
    const char *type, *name;
    hwaddr base;
    uint32_t size;
    int spi;
} blocks[] = {
    { NULL, "topckgen",     0x10000000, 0x1000 },
    { NULL, "infracfg",     0x10001000, 0x1000 },
    { NULL, "iocfg",        0x10002000, 0x1000 },
    { NULL, "gpio",         0x10005000, 0x1000 },
    { NULL, "spm",          0x10006000, 0x1000 },
    { NULL, "toprgu",       0x10007000, 0x1000, 137 },
    { NULL, "eint",         0x1000b000, 0x1000, 170 },
    { NULL, "apmixed",      0x1000c000, 0x1000 },
    { NULL, "pwrap",        0x1000d000, 0x1000, 178 },
    { NULL, "mcumixed",     0x1001a000, 0x1000 },
    { NULL, "m4u",          0x10205000, 0x1000, 156 },
    { NULL, "gce",          0x10212000, 0x1000, 152 },
    { NULL, "mipi-tx",      0x10215000, 0x1000 },
    { NULL, "mipi-rx",      0x10217000, 0x2000 },
    { NULL, "a72-power",    0x10222000, 0x1000 },
    { NULL, "ap-dma",       0x11000000, 0x1000 },
    { NULL, "auxadc",       0x11001000, 0x1000, 74 },
    { NULL, "i2c0",         0x11007000, 0x1000, 84 },
    { NULL, "i2c1",         0x11008000, 0x1000, 85 },
    { NULL, "therm",        0x1100b000, 0x1000, 78 },
    { NULL, "btif",         0x1100c000, 0x1000, 130 },
    { NULL, "i2c6",         0x1100e000, 0x1000, 88 },
    { NULL, "disp-pwm",     0x1100f000, 0x1000 },
    { NULL, "i2c7",         0x11010000, 0x1000, 89 },
    { NULL, "i2c4",         0x11011000, 0x1000, 90 },
    { NULL, "i2c8",         0x11014000, 0x1000, 96 },
    { NULL, "cspm",         0x11015000, 0x1000, 161 },
    { NULL, "i2c5",         0x1101c000, 0x1000, 83 },
    { NULL, "usb11",        0x11200000, 0x1000, 73 },
    { NULL, "usb11-phy",    0x11210000, 0x1000 },
    { NULL, "afe",          0x11220000, 0x1000, 151 },
    { NULL, "msdc0",        0x11230000, 0x10000, 79 },
    { NULL, "msdc1",        0x11240000, 0x10000, 80 },
    { NULL, "xhci",         0x11270000, 0x1000, 126 },
    { NULL, "mtu3",         0x11271000, 0x3000, 127 },
    { NULL, "ssusb-ippc",   0x11280000, 0x1000 },
    { NULL, "usb3-phy",     0x11290000, 0x1000 },
    { NULL, "mfgcfg",       0x13000000, 0x1000 },
    { NULL, "mali",         0x13040000, 0x4000, 264 },
    { NULL, "mmsys",        0x14000000, 0x1000 },
    { NULL, "ovl0",         0x1400b000, 0x1000, 213 },
    { NULL, "ovl0-2l",      0x1400d000, 0x1000, 215 },
    { NULL, "ovl1-2l",      0x1400e000, 0x1000, 216 },
    { NULL, "rdma0",        0x1400f000, 0x1000, 217 },
    { NULL, "color",        0x14013000, 0x1000 },
    { NULL, "ccorr",        0x14014000, 0x1000 },
    { NULL, "aal",          0x14015000, 0x1000 },
    { NULL, "gamma",        0x14016000, 0x1000 },
    { NULL, "od",           0x14017000, 0x1000 },
    { NULL, "dither",       0x14018000, 0x1000 },
    { NULL, "ufoe",         0x14019000, 0x1000 },
    { NULL, "dsi0",         0x1401c000, 0x1000, 229 },
    { NULL, "mm-mutex",     0x1401f000, 0x1000, 202 },
    { NULL, "larb0",        0x14020000, 0x1000 },
    { NULL, "larb5",        0x14021000, 0x1000 },
    { NULL, "smi-common",   0x14022000, 0x1000 },
    { NULL, "vdecsys",      0x16000000, 0x10000 },
    { NULL, "larb1",        0x16010000, 0x10000 },
    { NULL, "vdec",         0x16020000, 0x10000, 240 },
    { NULL, "vencsys",      0x17000000, 0x2000 },
    { NULL, "conn",         0x18000000, 0x100000 },
    { NULL, "camsys",       0x1a000000, 0x60000 },
};

static void gemini_init(MachineState *machine)
{
    MemoryRegion *sysmem = get_system_memory();
    ARMCPU *cpu = create_cpus();
    DeviceState *gic = create_gic();
    MtBlk *mcucfg = mt_blk_create(TYPE_MT6797_MCUCFG, "mcucfg", 0x10220000, 0);

    memory_region_add_subregion(sysmem, GEMINI_RAM_BASE, machine->ram);

    for (int i = 0; i < NUM_SPIS; i++) {
        qdev_connect_gpio_out(DEVICE(mcucfg), i, qdev_get_gpio_in(gic, i));
    }

    for (int i = 0; i < ARRAY_SIZE(blocks); i++) {
        MtBlk *b = mt_blk_create(blocks[i].type, blocks[i].name, blocks[i].base,
                                 blocks[i].size);

        if (blocks[i].type && blocks[i].spi) {
            sysbus_connect_irq(SYS_BUS_DEVICE(b), 0,
                               qdev_get_gpio_in(DEVICE(mcucfg), blocks[i].spi));
        }
    }

    /* UART0: a 16550 with MediaTek's extra registers above it. */
    serial_mm_init(sysmem, 0x11002000, 2, qdev_get_gpio_in(DEVICE(mcucfg), 91),
                   26000000 / 16, serial_hd(0), DEVICE_LITTLE_ENDIAN);
    mt_blk_create(NULL, "uart0-ext", 0x11002020, 0x3e0);

    if (!machine->kernel_filename) {
        error_report("-kernel takes the boot2 image (an Android boot image)");
        exit(1);
    }
    gemini_lk_boot(cpu, machine->kernel_filename, machine->ram_size);
}

static void gemini_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Planet Computers Gemini PDA (MT6797X)";
    mc->init = gemini_init;
    mc->min_cpus = mc->max_cpus = mc->default_cpus = NUM_CPUS;
    mc->default_ram_size = 4 * GiB;
    mc->default_ram_id = "gemini.ram";
    mc->no_floppy = mc->no_cdrom = mc->no_parallel = true;
}

static const TypeInfo gemini_type = {
    .name = MACHINE_TYPE_NAME("gemini-pda"),
    .parent = TYPE_MACHINE,
    .class_init = gemini_class_init,
    .interfaces = aarch64_machine_interfaces,
};

static void gemini_register_types(void)
{
    mt_blk_register(TYPE_MT6797_MCUCFG, sizeof(Mcucfg), &mcucfg_ops);
    type_register_static(&gemini_type);
}

type_init(gemini_register_types)
