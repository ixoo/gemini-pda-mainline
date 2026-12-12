#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (c) 2026 Julien Etienne
"""Read-only dump of the MT6797 display pipeline registers.

Maps each block from /dev/mem with PROT_READ only and reads aligned 32-bit
words. It refuses to run unless the MMSYS parent clock is enabled (the station
names no MM power domain; the display keeps the domain the loader left on), and
skips every block whose MMSYS clock gate reads as off: reading a gated block can
stall the bus. It writes nothing to the hardware.
"""

import ctypes
import os
import sys

MMSYS = 0x14000000
CG0, CG1 = 0x100, 0x110  # gate status: a set bit means the clock is off

# name, base, gate (register, bit) or None, ranges to read
BLOCKS = [
    ("ovl0", 0x1400B000, (CG0, 15), [(0x000, 0x100), (0x200, 0x2A0), (0xF40, 0xF80)]),
    ("ovl0_2l", 0x1400D000, (CG0, 17), [(0x000, 0x100), (0x200, 0x2A0), (0xF40, 0xF80)]),
    ("ovl1_2l", 0x1400E000, (CG0, 18), [(0x000, 0x100), (0x200, 0x2A0), (0xF40, 0xF80)]),
    ("rdma0", 0x1400F000, (CG0, 19), [(0x000, 0x100), (0xF00, 0xF10)]),
    ("color0", 0x14013000, (CG0, 23), [(0x000, 0x40), (0x400, 0x440)]),
    ("ccorr0", 0x14014000, (CG0, 24), [(0x000, 0x40)]),
    ("aal0", 0x14015000, (CG0, 25), [(0x000, 0x40)]),
    ("gamma0", 0x14016000, (CG0, 26), [(0x000, 0x40)]),
    ("dsi0", 0x1401C000, (CG1, 0), [(0x000, 0x200)]),
    ("mutex", 0x1401F000, None, [(0x000, 0x100)]),
]

PAGE = 0x1000
PROT_READ, MAP_SHARED = 1, 1

libc = ctypes.CDLL(None, use_errno=True)
libc.mmap.restype = ctypes.c_void_p
libc.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int,
                      ctypes.c_int, ctypes.c_int, ctypes.c_long]
libc.munmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t]


def mm_clock_on():
    with open("/sys/kernel/debug/clk/mm_sel/clk_enable_count") as count:
        return int(count.read()) > 0


class Block:
    def __init__(self, fd, base):
        self.ptr = libc.mmap(None, PAGE, PROT_READ, MAP_SHARED, fd, base)
        if self.ptr in (None, ctypes.c_void_p(-1).value):
            raise OSError(ctypes.get_errno(), "mmap 0x%x" % base)

    def read(self, offset):
        return ctypes.c_uint32.from_address(self.ptr + offset).value

    def close(self):
        libc.munmap(self.ptr, PAGE)


def dump(name, block, ranges):
    for start, end in ranges:
        for row in range(start, end, 16):
            words = [block.read(off) for off in range(row, min(row + 16, end), 4)]
            print("%-8s +%03x: %s" % (name, row, " ".join("%08x" % w for w in words)))


def main():
    if not mm_clock_on():
        raise SystemExit("display-regs: mm_sel is off; nothing read")
    fd = os.open("/dev/mem", os.O_RDONLY | os.O_SYNC)
    try:
        mmsys = Block(fd, MMSYS)
        gates = {CG0: mmsys.read(CG0), CG1: mmsys.read(CG1)}
        print("mmsys cg0=%08x cg1=%08x" % (gates[CG0], gates[CG1]))
        dump("mmsys", mmsys, [(0x000, 0x200)])
        mmsys.close()
        for name, base, gate, ranges in BLOCKS:
            if gate and gates[gate[0]] >> gate[1] & 1:
                print("%-8s clock off, skipped" % name)
                continue
            block = Block(fd, base)
            dump(name, block, ranges)
            block.close()
    finally:
        os.close(fd)


if __name__ == "__main__":
    sys.exit(main())
