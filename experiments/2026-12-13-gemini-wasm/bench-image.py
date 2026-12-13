#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Replace a boot image's /init, to time basics on the same kernel. For the emulator only.

usage: bench-image.py BOOT_IMAGE INIT OUTPUT"""
import gzip
import struct
import sys


def entry(name, data, mode):
    """One file of a newc cpio archive."""
    name = name.encode() + b'\0'
    fields = (1, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name), 0)
    head = b'070701' + b''.join(b'%08X' % f for f in fields) + name
    return head + b'\0' * (-len(head) % 4) + data + b'\0' * (-len(data) % 4)


if len(sys.argv) != 4:
    sys.exit(__doc__)
image = open(sys.argv[1], 'rb').read()
kernel, _, ramdisk = struct.unpack_from('<III', image, 8)
page = struct.unpack_from('<I', image, 36)[0]
start = page + (kernel + page - 1) // page * page
root = image[start:start + ramdisk]
# A later archive replaces files of an earlier one.
root += b'\0' * (-len(root) % 4)
root += gzip.compress(entry('init', open(sys.argv[2], 'rb').read(), 0o100755) + entry('TRAILER!!!', b'', 0))
header = bytearray(image[:page])
struct.pack_into('<I', header, 16, len(root))
with open(sys.argv[3], 'wb') as out:
    out.write(header + image[page:start] + root + b'\0' * (-len(root) % page))
