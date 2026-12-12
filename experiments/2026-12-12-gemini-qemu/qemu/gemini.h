/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HW_ARM_MT6797_GEMINI_H
#define HW_ARM_MT6797_GEMINI_H

#include "hw/i2c/i2c.h"
#include "target/arm/cpu.h"
#include "mtblk.h"

#define GEMINI_RAM_BASE         0x40000000ULL
#define GEMINI_FB_BASE          0x7dfb0000ULL

#define TYPE_MT6797_MCUCFG      "mt6797-mcucfg"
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
#define TYPE_MT6797_APDMA       "mt6797-ap-dma"

/* Loads an Android boot image the way the retained LK does, and starts cpu on it. */
void gemini_lk_boot(ARMCPU *cpu, const char *image, uint64_t ram_size);

/* Ties an I2C controller to its window in the AP DMA block; gives its bus. */
I2CBus *mt6797_i2c_bus(MtBlk *i2c, MtBlk *apdma, uint32_t window);

/* Puts the board's chips on bus number n. keyboard_int is the keyboard's interrupt line. */
void gemini_i2c_chips(int n, I2CBus *bus, qemu_irq keyboard_int);

#endif
