#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Print the guest's kernel log from its memory.

The station's forced command line keeps the console at loglevel 4, so most of a boot is only
in the log buffer. Start run.sh with "-qmp unix:SOCKET,server=on,wait=off", then:

  dmesg.py SOCKET SYSTEM_MAP
"""
import json
import os
import socket
import struct
import sys
import tempfile


class Qmp:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.connect(path)
        self.lines = self.sock.makefile()
        self.lines.readline()
        self.run('qmp_capabilities')

    def run(self, command, **arguments):
        self.sock.sendall(json.dumps({'execute': command, 'arguments': arguments}).encode())
        while True:
            reply = json.loads(self.lines.readline())
            if 'error' in reply:
                raise RuntimeError(reply['error']['desc'])
            if 'return' in reply:
                return reply['return']

    def memory(self, address, size):
        with tempfile.NamedTemporaryFile() as f:
            self.run('memsave', val=address, size=size, filename=f.name)
            return f.read()


def symbol(path, name):
    with open(path) as f:
        for line in f:
            address, _, found = line.split()[:3]
            if found == name:
                return int(address, 16)
    raise KeyError(name)


def records(qmp, system_map):
    # struct printk_ringbuffer, through its pointer
    ring, = struct.unpack('<Q', qmp.memory(symbol(system_map, 'prb'), 8))
    raw = qmp.memory(ring, 88)
    count_bits, descs, infos, head, tail = struct.unpack_from('<I4xQQQQ', raw)
    size_bits, data = struct.unpack_from('<I4xQ', raw, 48)
    count, size = 1 << count_bits, 1 << size_bits
    descs = qmp.memory(descs, count * 24)
    infos = qmp.memory(infos, count * 88)
    text = qmp.memory(data, size)
    mask = (1 << 62) - 1
    number = tail & mask
    while number <= head & mask:
        index = number % count
        number += 1
        state, begin, end = struct.unpack_from('<QQQ', descs, index * 24)
        seq, ns, length = struct.unpack_from('<QQH', infos, index * 88)
        if state & mask != number - 1 or state >> 62 not in (1, 2) or begin & 1:
            continue
        start = begin % size
        if begin >> size_bits != end >> size_bits and end % size:
            start = 0  # wrapped: the block starts over at the beginning
        yield ns, text[start + 8:start + 8 + length].decode(errors='replace')


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    for ns, line in records(Qmp(sys.argv[1]), sys.argv[2]):
        print(f'[{ns // 10**9:5d}.{ns // 1000 % 10**6:06d}] {line}')


if __name__ == '__main__':
    main()
