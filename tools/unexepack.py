#!/usr/bin/env python3
"""Expands a Microsoft EXEPACK compressed DOS executable into a plain MZ image with relocations.

Usage: py -3 -I tools/unexepack.py IN.EXE OUT.EXE
"""
import struct
import sys


def unpack(data):
    h = struct.unpack('<14H', data[:28])
    if h[0] not in (0x5A4D, 0x4D5A):
        raise ValueError('not an MZ executable')
    size = h[2] * 512 - ((512 - h[1]) if h[1] else 0)
    image = data[h[4] * 16:size]
    hdr = h[11] * 16                                   # EXEPACK header sits at CS:0
    real_ip, real_cs, _mem, packed_size, real_sp, real_ss, dest_len = struct.unpack_from('<7H', image, hdr)
    pos = hdr + 14
    skip_len = 1
    if image[pos:pos + 2] != b'RB':
        skip_len = struct.unpack_from('<H', image, pos)[0]
        pos += 2
    if image[pos:pos + 2] != b'RB' or h[10] not in (16, 18):
        raise ValueError('EXEPACK signature not found')

    comp = image[:(h[11] - skip_len + 1) * 16]
    out_size = (dest_len - skip_len + 1) * 16
    buf = bytearray(out_size + 16)
    buf[:len(comp)] = comp
    src, dst = len(comp), out_size
    while buf[src - 1] == 0xFF:                        # paragraph padding
        src -= 1
    while True:
        op = buf[src - 1]
        n = buf[src - 2] << 8 | buf[src - 3]
        src -= 3
        if op & 0xFE == 0xB0:
            src -= 1
            fill = buf[src]
            buf[dst - n:dst] = bytes([fill]) * n
            dst -= n
        elif op & 0xFE == 0xB2:
            for _ in range(n):
                src -= 1
                dst -= 1
                buf[dst] = buf[src]
        else:
            raise ValueError('bad EXEPACK opcode %02x at %x' % (op, src))
        if op & 1:
            break
    out = bytes(buf[:out_size])

    # Relocation table: 16 groups of (count, offsets...) after the "Packed file is corrupt" message.
    stub = image[hdr:hdr + packed_size]
    msg = stub.find(b'Packed file is corrupt')
    p = msg + 22
    relocs = []
    for seg in range(16):
        n = struct.unpack_from('<H', stub, p)[0]
        p += 2
        for i in range(n):
            relocs.append((seg * 0x1000, struct.unpack_from('<H', stub, p)[0]))
            p += 2
    return out, relocs, (real_cs, real_ip, real_ss, real_sp), h


def write_mz(path, out, relocs, regs, h):
    cs, ip, ss, sp = regs
    hdr_size = (28 + 4 * len(relocs) + 511) // 512 * 512
    total = hdr_size + len(out)
    # keep the total memory request (image + minalloc) of the packed file
    packed_total = (h[2] * 32 - h[4]) + h[5]
    minalloc = max(0, packed_total - len(out) // 16)
    hdr = struct.pack('<14H', 0x5A4D, total % 512, (total + 511) // 512, len(relocs), hdr_size // 16,
                      minalloc, h[6], ss, sp, 0, ip, cs, 28, 0)
    rel = b''.join(struct.pack('<HH', off, seg) for seg, off in relocs)
    open(path, 'wb').write((hdr + rel).ljust(hdr_size, b'\0') + out)


if __name__ == '__main__':
    data = open(sys.argv[1], 'rb').read()
    out, relocs, regs, h = unpack(data)
    write_mz(sys.argv[2], out, relocs, regs, h)
    print('image %d bytes, %d relocations, CS:IP %04x:%04x SS:SP %04x:%04x' % ((len(out), len(relocs)) + regs))
