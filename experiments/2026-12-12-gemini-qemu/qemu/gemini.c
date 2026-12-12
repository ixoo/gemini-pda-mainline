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
#include "system/block-backend.h"
#include "system/blockdev.h"
#include "system/system.h"
#include "gemini.h"
#include "mali-frame.h"
#include "mtblk.h"

#define TYPE_GEMINI_MACHINE MACHINE_TYPE_NAME("gemini-pda")
OBJECT_DECLARE_SIMPLE_TYPE(GeminiMachine, GEMINI_MACHINE)

struct GeminiMachine {
    MachineState parent_obj;
    bool no_gpu;
};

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
    { TYPE_MT6797_CHIPID, "chipid", 0x08000000, 0x1000 },
    { TYPE_MT6797_TOPCKGEN, "topckgen", 0x10000000, 0x1000 },
    { TYPE_MT6797_INFRACFG, "infracfg", 0x10001000, 0x1000 },
    { NULL, "iocfg",        0x10002000, 0x1000 },
    { TYPE_MT6797_GPIO, "gpio", 0x10005000, 0x1000 },
    { TYPE_MT6797_SPM, "spm", 0x10006000, 0x1000 },
    { TYPE_MT6797_TOPRGU, "toprgu", 0x10007000, 0x1000, 137 },
    { TYPE_MT6797_EINT, "eint", 0x1000b000, 0x1000, 170 },
    { TYPE_MT6797_APMIXED, "apmixed", 0x1000c000, 0x1000 },
    { TYPE_MT6797_PWRAP, "pwrap", 0x1000d000, 0x1000, 178 },
    { TYPE_MT6797_MCUMIXED, "mcumixed", 0x1001a000, 0x1000 },
    { TYPE_MT6797_M4U, "m4u", 0x10205000, 0x1000, 156 },
    { NULL, "gce",          0x10212000, 0x1000, 152 },
    { TYPE_MT6797_MIPI_TX, "mipi-tx", 0x10215000, 0x1000 },
    { NULL, "mipi-rx",      0x10217000, 0x2000 },
    { NULL, "a72-power",    0x10222000, 0x1000 },
    { TYPE_MT6797_APDMA, "ap-dma", 0x11000000, 0x1000 },
    { TYPE_MT6797_AUXADC, "auxadc", 0x11001000, 0x1000, 74 },
    { TYPE_MT6797_I2C, "i2c0", 0x11007000, 0x1000, 84 },
    { TYPE_MT6797_I2C, "i2c1", 0x11008000, 0x1000, 85 },
    { NULL, "therm",        0x1100b000, 0x1000, 78 },
    { NULL, "btif",         0x1100c000, 0x1000, 130 },
    { TYPE_MT6797_I2C, "i2c6", 0x1100e000, 0x1000, 88 },
    { NULL, "disp-pwm",     0x1100f000, 0x1000 },
    { TYPE_MT6797_I2C, "i2c7", 0x11010000, 0x1000, 89 },
    { TYPE_MT6797_I2C, "i2c4", 0x11011000, 0x1000, 90 },
    { TYPE_MT6797_I2C, "i2c8", 0x11014000, 0x1000, 96 },
    { TYPE_MT6797_CSPM, "cspm", 0x11015000, 0x1000, 161 },
    { TYPE_MT6797_I2C, "i2c5", 0x1101c000, 0x1000, 83 },
    { NULL, "usb11",        0x11200000, 0x1000, 73 },
    { NULL, "usb11-phy",    0x11210000, 0x1000 },
    { NULL, "afe",          0x11220000, 0x1000, 151 },
    { TYPE_MT6797_MSDC, "msdc0", 0x11230000, 0x10000, 79 },
    { TYPE_MT6797_MSDC, "msdc1", 0x11240000, 0x10000, 80 },
    { NULL, "xhci",         0x11270000, 0x1000, 126 },
    { TYPE_MT6797_MTU3, "mtu3", 0x11271000, 0x3000, 127 },
    { TYPE_MT6797_IPPC, "ssusb-ippc", 0x11280000, 0x1000 },
    { NULL, "usb3-phy",     0x11290000, 0x1000 },
    { TYPE_MT6797_MFGCFG, "mfgcfg", 0x13000000, 0x1000 },
    { TYPE_MT6797_MALI, "mali", 0x13040000, 0x4000, 264 },
    { TYPE_MT6797_MMSYS, "mmsys", 0x14000000, 0x1000 },
    { TYPE_MT6797_OVL, "ovl0", 0x1400b000, 0x1000, 213 },
    { TYPE_MT6797_OVL, "ovl0-2l", 0x1400d000, 0x1000, 215 },
    { TYPE_MT6797_OVL, "ovl1-2l", 0x1400e000, 0x1000, 216 },
    { TYPE_MT6797_RDMA, "rdma0", 0x1400f000, 0x1000, 217 },
    { NULL, "color",        0x14013000, 0x1000 },
    { NULL, "ccorr",        0x14014000, 0x1000 },
    { NULL, "aal",          0x14015000, 0x1000 },
    { NULL, "gamma",        0x14016000, 0x1000 },
    { NULL, "od",           0x14017000, 0x1000 },
    { NULL, "dither",       0x14018000, 0x1000 },
    { NULL, "ufoe",         0x14019000, 0x1000 },
    { TYPE_MT6797_DSI, "dsi0", 0x1401c000, 0x1000, 229 },
    { TYPE_MT6797_MUTEX, "mm-mutex", 0x1401f000, 0x1000, 202 },
    { TYPE_MT6797_LARB, "larb0", 0x14020000, 0x1000 },
    { TYPE_MT6797_LARB, "larb5", 0x14021000, 0x1000 },
    { TYPE_MT6797_SMI_COMMON, "smi-common", 0x14022000, 0x1000 },
    { NULL, "vdecsys",      0x16000000, 0x10000 },
    { NULL, "larb1",        0x16010000, 0x10000 },
    { NULL, "vdec",         0x16020000, 0x10000, 240 },
    { NULL, "vencsys",      0x17000000, 0x2000 },
    { NULL, "conn",         0x18000000, 0x100000 },
    { NULL, "camsys",       0x1a000000, 0x60000 },
};

static MtBlk *block(MtBlk **created, const char *name)
{
    for (int i = 0; i < ARRAY_SIZE(blocks); i++) {
        if (!strcmp(blocks[i].name, name)) {
            return created[i];
        }
    }
    g_assert_not_reached();
}

/* Which external interrupt a pin is, from the pin controller driver's table. */
static int pin_to_eint(int pin)
{
    static const struct {
        int first, last, eint;
    } runs[] = {
        { 28, 29, 17 }, { 31, 60, 19 }, { 61, 68, 0 }, { 69, 84, 49 }, { 85, 93, 8 },
        { 94, 98, 65 }, { 106, 113, 73 }, { 126, 141, 81 }, { 151, 157, 97 },
        { 179, 181, 104 }, { 183, 219, 107 }, { 232, 261, 144 },
    };

    for (int i = 0; i < ARRAY_SIZE(runs); i++) {
        if (pin >= runs[i].first && pin <= runs[i].last) {
            return runs[i].eint + pin - runs[i].first;
        }
    }
    return -1;
}

#define PIN_LID         66
#define PIN_CARD        67
#define PIN_TOUCH       85
#define PIN_KEYBOARD    87
#define EINT_PMIC       176

/* The first drive is the eMMC, the second the card: -drive if=sd,index=0 or 1. */
static bool attach_drive(MtBlk *msdc, int index, const char *type)
{
    DriveInfo *drive = drive_get(IF_SD, 0, index);
    DeviceState *card;

    if (!drive) {
        return false;
    }
    card = qdev_new(type);
    qdev_prop_set_drive_err(card, "drive", blk_by_legacy_dinfo(drive), &error_fatal);
    qdev_realize_and_unref(card, BUS(mt6797_msdc_bus(msdc)), &error_fatal);
    return true;
}

static void connect_board(MtBlk **created)
{
    static const struct {
        int n;
        uint32_t window;        /* of its AP DMA channel */
    } buses[] = {
        { 0, 0x100 }, { 1, 0x180 }, { 4, 0x300 }, { 5, 0x380 }, { 6, 0x500 }, { 7, 0x580 },
        { 8, 0x480 },
    };
    DeviceState *gpio = DEVICE(block(created, "gpio"));
    DeviceState *eint = DEVICE(block(created, "eint"));

    for (int pin = 0; pin < 262; pin++) {
        if (pin_to_eint(pin) >= 0) {
            qdev_connect_gpio_out_named(gpio, "level", pin,
                                        qdev_get_gpio_in(eint, pin_to_eint(pin)));
        }
    }
    qdev_connect_gpio_out(DEVICE(block(created, "pwrap")), 0,
                          qdev_get_gpio_in(eint, EINT_PMIC));
    for (int i = 0; i < ARRAY_SIZE(buses); i++) {
        g_autofree char *name = g_strdup_printf("i2c%d", buses[i].n);

        gemini_i2c_chips(buses[i].n,
                         mt6797_i2c_bus(block(created, name), block(created, "ap-dma"),
                                        buses[i].window),
                         qdev_get_gpio_in(gpio, PIN_KEYBOARD),
                         qdev_get_gpio_in(gpio, PIN_TOUCH));
    }
    qemu_irq_raise(qdev_get_gpio_in(gpio, PIN_LID));    /* the lid is open */

    *mt6797_dsi_display(block(created, "dsi0")) = (GeminiDisplay) {
        .ovl = { block(created, "ovl0"), block(created, "ovl0-2l"),
                 block(created, "ovl1-2l") },
        .larb = { block(created, "larb0"), block(created, "larb5") },
        .rdma = block(created, "rdma0"),
        .mipi_tx = block(created, "mipi-tx"),
        .m4u = block(created, "m4u"),
    };

    attach_drive(block(created, "msdc0"), 0, TYPE_EMMC);
    if (attach_drive(block(created, "msdc1"), 1, TYPE_SD_CARD)) {
        qemu_irq_raise(qdev_get_gpio_in(gpio, PIN_CARD));
    }
}

static void gemini_init(MachineState *machine)
{
    MemoryRegion *sysmem = get_system_memory();
    ARMCPU *cpu = create_cpus();
    DeviceState *gic = create_gic();
    MtBlk *mcucfg = mt_blk_create(TYPE_MT6797_MCUCFG, "mcucfg", 0x10220000, 0);
    MtBlk *b, *created[ARRAY_SIZE(blocks)];

    memory_region_add_subregion(sysmem, GEMINI_RAM_BASE, machine->ram);

    for (int i = 0; i < NUM_SPIS; i++) {
        qdev_connect_gpio_out(DEVICE(mcucfg), i, qdev_get_gpio_in(gic, i));
    }

    for (int i = 0; i < ARRAY_SIZE(blocks); i++) {
        const char *type = blocks[i].type;

        if (GEMINI_MACHINE(machine)->no_gpu && !strcmp(blocks[i].name, "mali")) {
            type = NULL;
        }
        b = created[i] = mt_blk_create(type, blocks[i].name, blocks[i].base, blocks[i].size);

        if (type && blocks[i].spi) {
            sysbus_connect_irq(SYS_BUS_DEVICE(b), 0,
                               qdev_get_gpio_in(DEVICE(mcucfg), blocks[i].spi));
        }
    }

    connect_board(created);
    if (!GEMINI_MACHINE(machine)->no_gpu) {     /* its job interrupt is in the table */
        b = block(created, "mali");
        sysbus_connect_irq(SYS_BUS_DEVICE(b), 1, qdev_get_gpio_in(DEVICE(mcucfg), 263));
        sysbus_connect_irq(SYS_BUS_DEVICE(b), 2, qdev_get_gpio_in(DEVICE(mcucfg), 262));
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

static bool gemini_get_gpu(Object *obj, Error **errp)
{
    return !GEMINI_MACHINE(obj)->no_gpu;
}

#ifdef CONFIG_DARWIN
static bool gemini_get_metal(Object *obj, Error **errp)
{
    return mali_use_metal;
}

static void gemini_set_metal(Object *obj, bool value, Error **errp)
{
    mali_use_metal = value;
}
#endif

static void gemini_set_gpu(Object *obj, bool value, Error **errp)
{
    GEMINI_MACHINE(obj)->no_gpu = !value;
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
    object_class_property_add_bool(oc, "gpu", gemini_get_gpu, gemini_set_gpu);
    object_class_property_set_description(oc, "gpu",
                                          "Model the Mali; without it, the desktop renders in "
                                          "software");
#ifdef CONFIG_DARWIN
    object_class_property_add_bool(oc, "metal", gemini_get_metal, gemini_set_metal);
    object_class_property_set_description(oc, "metal",
                                          "Draw the Mali's large jobs with the host's GPU");
#endif
}

static const TypeInfo gemini_type = {
    .name = TYPE_GEMINI_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(GeminiMachine),
    .class_init = gemini_class_init,
    .interfaces = aarch64_machine_interfaces,
};

static void gemini_register_types(void)
{
    mt_blk_register(TYPE_MT6797_MCUCFG, sizeof(Mcucfg), &mcucfg_ops);
    type_register_static(&gemini_type);
}

type_init(gemini_register_types)
