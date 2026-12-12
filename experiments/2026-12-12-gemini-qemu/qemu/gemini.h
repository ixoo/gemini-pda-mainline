/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HW_ARM_MT6797_GEMINI_H
#define HW_ARM_MT6797_GEMINI_H

#include "target/arm/cpu.h"

#define GEMINI_RAM_BASE     0x40000000ULL
#define GEMINI_FB_BASE      0x7dfb0000ULL

#define TYPE_MT6797_MCUCFG  "mt6797-mcucfg"
#define TYPE_MT6797_TOPRGU  "mt6797-toprgu"

/* Loads an Android boot image the way the retained LK does, and starts cpu on it. */
void gemini_lk_boot(ARMCPU *cpu, const char *image, uint64_t ram_size);

#endif
