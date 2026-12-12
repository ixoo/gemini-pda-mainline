#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Makes a blank eMMC image for the model: a GPT with one empty ext4 partition named
"linux", where the station's init looks for its data. Nothing in it comes from a device.
usage: emmc.py IMAGE [DIRECTORY]   (needs mke2fs; DIRECTORY is copied into the partition)"""
import struct
import subprocess
import sys
import uuid
import zlib

SECTORS = 1 << 21               # 1 GiB
FIRST, LAST = 2048, SECTORS - 2048
DISK = uuid.uuid4()
LINUX = uuid.UUID("0fc63daf-8483-4772-8e79-3d69d8477de4")


def header(this, other, table, entries):
    fields = [b"EFI PART", 0x10000, 92, 0, 0, this, other, 34, SECTORS - 34,
              DISK.bytes_le, table, 128, 128, zlib.crc32(entries)]
    fmt = "<8sIIIIQQQQ16sQIII"
    fields[3] = zlib.crc32(struct.pack(fmt, *fields))
    return struct.pack(fmt, *fields)


entries = struct.pack("<16s16sQQQ72s", LINUX.bytes_le, uuid.uuid4().bytes_le, FIRST,
                      LAST, 0, "linux".encode("utf-16-le")).ljust(128 * 128, b"\0")
mbr = bytes(446) + struct.pack("<B3sB3sII", 0, b"\0\2\0", 0xee, b"\xff" * 3, 1,
                               SECTORS - 1) + bytes(48) + b"\x55\xaa"
with open(sys.argv[1], "xb") as image:
    image.truncate(SECTORS * 512)
    image.write(mbr + header(1, SECTORS - 1, 2, entries).ljust(512, b"\0") + entries)
    image.seek((SECTORS - 33) * 512)
    image.write(entries + header(SECTORS - 1, 1, SECTORS - 33, entries))
content = ["-d", sys.argv[2]] if len(sys.argv) > 2 else []
subprocess.run(["mke2fs", "-q", "-t", "ext4", "-L", "linux", *content, "-E",
                f"offset={FIRST * 512}", sys.argv[1], f"{(LAST - FIRST + 1) // 2}k"],
               check=True)
