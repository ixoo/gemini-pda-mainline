/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HW_ARM_MT6797_GEMINI_H
#define HW_ARM_MT6797_GEMINI_H

#include "hw/i2c/i2c.h"
#include "hw/sd/sd.h"
#include "target/arm/cpu.h"
#include "mtblk.h"

#define GEMINI_RAM_BASE         0x40000000ULL
#define GEMINI_FB_BASE          0x7dfb0000ULL

#define TYPE_MT6797_MCUCFG      "mt6797-mcucfg"
#define TYPE_MT6797_CHIPID      "mt6797-chipid"
#define TYPE_MT6797_TOPCKGEN    "mt6797-topckgen"
#define TYPE_MT6797_APMIXED     "mt6797-apmixed"
#define TYPE_MT6797_MCUMIXED    "mt6797-mcumixed"
#define TYPE_MT6797_INFRACFG    "mt6797-infracfg"
#define TYPE_MT6797_SPM         "mt6797-spm"
#define TYPE_MT6797_TOPRGU      "mt6797-toprgu"
#define TYPE_MT6797_GPIO        "mt6797-gpio"
#define TYPE_MT6797_EINT        "mt6797-eint"
#define TYPE_MT6797_CSPM        "mt6797-cspm"
#define TYPE_MT6797_AUXADC      "mt6797-auxadc"
#define TYPE_MT6797_PWRAP       "mt6797-pwrap"
#define TYPE_MT6797_I2C         "mt6797-i2c"
#define TYPE_MT6797_MSDC        "mt6797-msdc"
#define TYPE_MT6797_MTU3        "mt6797-mtu3"
#define TYPE_MT6797_IPPC        "mt6797-ssusb-ippc"
#define TYPE_MT6797_M4U          "mt6797-m4u"
#define TYPE_MT6797_LARB         "mt6797-larb"
#define TYPE_MT6797_SMI_COMMON   "mt6797-smi-common"
#define TYPE_MT6797_OVL          "mt6797-ovl"
#define TYPE_MT6797_RDMA         "mt6797-rdma"
#define TYPE_MT6797_DSI          "mt6797-dsi"
#define TYPE_MT6797_MIPI_TX      "mt6797-mipi-tx"
#define TYPE_MT6797_MMSYS        "mt6797-mmsys"
#define TYPE_MT6797_MUTEX        "mt6797-mutex"
#define TYPE_MT6797_MFGCFG       "mt6797-mfgcfg"
#define TYPE_MT6797_MALI         "mt6797-mali"
#define TYPE_MT6797_APDMA       "mt6797-ap-dma"

/* Loads an Android boot image the way the retained LK does, and starts cpu on it. */
void gemini_lk_boot(ARMCPU *cpu, const char *image, uint64_t ram_size);

/* Ties an I2C controller to its window in the AP DMA block; gives its bus. */
I2CBus *mt6797_i2c_bus(MtBlk *i2c, MtBlk *apdma, uint32_t window);

/* Whether a USB cable is in, with a host at its other end. Known once the MTU3 is made. */
bool mt6797_usb_cable(void);

/* The bus a card goes on. */
SDBus *mt6797_msdc_bus(MtBlk *msdc);

/* What the DSI block needs to show a picture; filled in by the board. */
typedef struct GeminiDisplay {
    MtBlk *ovl[3], *larb[2], *rdma, *mipi_tx, *m4u;
} GeminiDisplay;

GeminiDisplay *mt6797_dsi_display(MtBlk *dsi);

/* Puts the board's chips on bus number n. The lines are the two input chips' interrupts. */
void gemini_i2c_chips(int n, I2CBus *bus, qemu_irq keyboard_int, qemu_irq touch_int);

#endif
