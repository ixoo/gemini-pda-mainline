/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * What the preloader, the secure firmware and LK leave behind for the kernel: the image
 * unpacked at its header's addresses, the device tree as LK rewrites it, and CPU0 at EL2.
 * LK facts: docs/hardware/lk.md. The reservations are those of a recorded boot.
 */
#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "hw/arm/linux-boot-if.h"
#include "hw/core/loader.h"
#include "system/device_tree.h"
#include "system/reset.h"
#include "target/arm/cpu.h"
#include "gemini.h"
#include <libfdt.h>
#include <zlib.h>

#define KERNEL_MAX      0x03200000      /* LK's limit on the unpacked kernel */
#define DTB_MAX         (512 * KiB)

#define ATAG_BOOT       0x41000802
#define ATAG_DEVINFO    0x41000804
#define DEVINFO_WORDS   100

typedef struct LkBoot {
    ARMCPU *cpu;
    uint64_t entry, dtb;
} LkBoot;

static const struct {
    const char *name;
    uint32_t base, size;
    bool nomap;
} mblocks[] = {
    { "mblock-1-log-store",                 0x7ff80000, 0x00080000, false },
    { "mblock-2-atf-log-reserved",          0x7ff40000, 0x00040000, true },
    { "mblock-3-framebuffer",               GEMINI_FB_BASE, 0x01f90000, true },
    { "mblock-4-SCP-reserved",              0xbfdf0000, 0x00200000, true },
    { "mblock-5-ccci",                      0x88000000, 0x00600000, true },
    { "mblock-6-ccci",                      0xb4000000, 0x0a000000, false },
    { "mblock-7-ccci",                      0xbe000000, 0x00c00000, false },
    { "reserve-memory-dram_r0_dummy_read",  0x7dfaf000, 0x00001000, false },
    { "reserve-memory-dram_r1_dummy_read",  0x87fff000, 0x00001000, false },
};

static void lk_fixup(void *fdt, uint64_t initrd, uint32_t initrd_size, uint64_t ram_size)
{
    uint32_t boot[3] = { cpu_to_le32(3), cpu_to_le32(ATAG_BOOT), 0 /* normal boot */ };
    uint32_t devinfo[DEVINFO_WORDS + 3] = { 0 };

    qemu_fdt_setprop_string(fdt, "/", "model", "MT6797X");
    qemu_fdt_setprop_sized_cells(fdt, "/memory@40000000", "reg", 2, GEMINI_RAM_BASE, 2,
                                 ram_size);
    for (int i = 0; i < ARRAY_SIZE(mblocks); i++) {
        g_autofree char *node = g_strdup_printf("/reserved-memory/%s", mblocks[i].name);

        qemu_fdt_add_subnode(fdt, node);
        qemu_fdt_setprop_sized_cells(fdt, node, "reg", 2, mblocks[i].base, 2,
                                     mblocks[i].size);
        if (mblocks[i].nomap) {
            qemu_fdt_setprop(fdt, node, "no-map", NULL, 0);
        }
    }

    /* LK swaps the modem's two dynamic reservations for the mblocks above. */
    fdt_del_node(fdt, fdt_path_offset(fdt, "/reserved-memory/reserve-memory-ccci_md1"));
    fdt_del_node(fdt, fdt_path_offset(fdt, "/reserved-memory/reserve-memory-ccci_share"));

    /* Calibration stays blank: the real words belong to one unit. */
    devinfo[0] = cpu_to_le32(ARRAY_SIZE(devinfo));
    devinfo[1] = cpu_to_le32(ATAG_DEVINFO);
    devinfo[DEVINFO_WORDS + 2] = cpu_to_le32(DEVINFO_WORDS);
    qemu_fdt_setprop(fdt, "/chosen", "atag,devinfo", devinfo, sizeof(devinfo));
    qemu_fdt_setprop(fdt, "/chosen", "atag,boot", boot, sizeof(boot));
    qemu_fdt_setprop_cell(fdt, "/chosen", "linux,initrd-start", initrd);
    qemu_fdt_setprop_cell(fdt, "/chosen", "linux,initrd-end", initrd + initrd_size);
    qemu_fdt_setprop_string(fdt, "/chosen", "bootargs",
                            "console=tty0 console=ttyMT0,921600n1 maxcpus=5 "
                            "androidboot.hardware=mt6797 boot_reason=0");
    qemu_fdt_add_subnode(fdt, "/firmware/android");
    qemu_fdt_setprop_string(fdt, "/firmware/android", "compatible", "android,firmware");
    qemu_fdt_setprop_string(fdt, "/firmware/android", "hardware", "mt6797");
    qemu_fdt_setprop_string(fdt, "/firmware/android", "mode", "normal");
    qemu_fdt_setprop_string(fdt, "/firmware/android", "serialno", "QEMU000000000000");
}

static void lk_reset(void *opaque)
{
    LkBoot *lk = opaque;
    CPUState *cs;

    CPU_FOREACH(cs) {
        cpu_reset(cs);
    }
    cs = CPU(lk->cpu);
    arm_emulate_firmware_reset(cs, 2);
    lk->cpu->env.xregs[0] = lk->dtb;
    cpu_set_pc(cs, lk->entry);
    arm_rebuild_hflags(&lk->cpu->env);
}

static int gic_nonsecure(Object *obj, void *opaque)
{
    if (object_dynamic_cast(obj, TYPE_ARM_LINUX_BOOT_IF)) {
        ARM_LINUX_BOOT_IF_GET_CLASS(obj)->arm_linux_init(ARM_LINUX_BOOT_IF(obj), false);
    }
    return 0;
}

void gemini_lk_boot(ARMCPU *cpu, const char *image, uint64_t ram_size)
{
    g_autofree char *data = NULL;
    g_autofree uint8_t *kernel = g_malloc(KERNEL_MAX);
    g_autofree void *fdt = g_malloc0(2 * DTB_MAX);
    g_autofree void *aligned = NULL;
    const uint8_t *payload, *dtb = NULL;
    uint32_t ksize, kaddr, rsize, raddr, taddr, page;
    z_stream z = { 0 };
    gsize len;
    LkBoot *lk;

    if (!g_file_get_contents(image, &data, &len, NULL) || len < 4096 ||
        memcmp(data, "ANDROID!", 8)) {
        error_report("%s is not an Android boot image", image);
        exit(1);
    }
    ksize = ldl_le_p(data + 8);
    kaddr = ldl_le_p(data + 12);
    rsize = ldl_le_p(data + 16);
    raddr = ldl_le_p(data + 20);
    taddr = ldl_le_p(data + 32);
    page = ldl_le_p(data + 36);
    if (!is_power_of_2(page) ||
        (uint64_t)page + ROUND_UP((uint64_t)ksize, page) + rsize > len) {
        error_report("%s is truncated", image);
        exit(1);
    }
    payload = (uint8_t *)data + page;

    /* The last device tree in the last 512 KiB of the payload. */
    for (uint32_t i = ksize > DTB_MAX ? ksize - DTB_MAX : 0; i + 8 <= ksize; i++) {
        if (ldl_be_p(payload + i) == FDT_MAGIC && ldl_be_p(payload + i + 4) <= ksize - i) {
            dtb = payload + i;
        }
    }
    z.next_in = (uint8_t *)payload;
    z.avail_in = ksize;
    z.next_out = kernel;
    z.avail_out = KERNEL_MAX;
    if (!dtb || inflateInit2(&z, 31) != Z_OK || inflate(&z, Z_FINISH) != Z_STREAM_END) {
        error_report("%s: no gzip kernel with a device tree behind it", image);
        exit(1);
    }
    inflateEnd(&z);

    aligned = g_memdup2(dtb, ldl_be_p(dtb + 4));
    if (fdt_open_into(aligned, fdt, 2 * DTB_MAX)) {
        error_report("%s: bad device tree", image);
        exit(1);
    }
    lk_fixup(fdt, raddr, rsize, ram_size);
    fdt_pack(fdt);

    rom_add_blob_fixed("kernel", kernel, z.total_out, kaddr);
    rom_add_blob_fixed("ramdisk", payload + ROUND_UP(ksize, page), rsize, raddr);
    rom_add_blob_fixed("dtb", fdt, fdt_totalsize(fdt), taddr);

    object_child_foreach_recursive(object_get_root(), gic_nonsecure, NULL);
    lk = g_new(LkBoot, 1);
    *lk = (LkBoot) { .cpu = cpu, .entry = kaddr, .dtb = taddr };
    qemu_register_reset(lk_reset, lk);
}
