#!/usr/bin/env python3
"""Instruction forms of the translated game code.

  py -3 tests/forms.py --covered <list written by cpu_native>   is every form in the game covered by a test? (exit code 1 = no)
  py -3 tests/forms.py --at <cs:ip>                             disassemble one block (image-relative address)
  py -3 tests/forms.py --tables                                 check gen/<version>/tables.c against the bytes of the program: order, instruction counts
Options: --gen <folder>, --version v10"""
import argparse
import collections
import os
import re
import struct
import sys
import capstone

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from versions import VERSIONS, exe_of
IMAGE_SEG = 0x0810
PREFIXES = (0x26, 0x2E, 0x36, 0x3E, 0xF0, 0xF2, 0xF3)
# Covered by hand-written cases in cpu_rules.c: segment registers, control transfer, interrupts, ports, processor control, ESC
RULES = {0x06, 0x07, 0x0E, 0x16, 0x17, 0x1E, 0x1F, 0x62, 0x6C, 0x6D, 0x6E, 0x6F, 0x8C, 0x8E, 0x9A, 0x9B, 0xC2, 0xC3, 0xC4, 0xC5, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
         *range(0xD8, 0xE0), *range(0xE4, 0xF0), 0xF4, 0xFA, 0xFB}
NO_RETURN = ('jmp', 'ljmp', 'ret', 'retf', 'iret', 'hlt')


def load_image(path):
    d = open(path, 'rb').read()
    return d[struct.unpack_from('<H', d, 8)[0] * 16:]


def leaders(gen):
    """[(image-relative cs, ip, ninsn, chunk)] in table order"""
    text = open(os.path.join(gen, 'tables.c')).read()
    text = text[text.index(' leaders[]'):]
    text = text[:text.index('};')]
    return [(int(a, 0) - IMAGE_SEG, int(b, 0), int(n, 0), int(c, 0)) for a, b, n, c in re.findall(r'\{\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*\}', text)]


def block(image, md, cs, ip, count):
    code = image[cs * 16 + ip:cs * 16 + ip + count * 16]
    return list(md.disasm(code, ip, count))


def print_block(where, gen, exe):
    cs, ip = (int(x, 16) for x in where.split(':'))
    known = {(c, i): n for c, i, n, _ in leaders(gen)}
    n = known.get((cs, ip))
    print('    %04x:%04x %s' % (cs, ip, '%d instructions' % n if n else 'is not a translated leader; the next instructions'))
    for i in block(load_image(exe), capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16), cs, ip, n or 8):
        print('      %04x  %-16s %s %s' % (i.address, i.bytes.hex(), i.mnemonic, i.op_str))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--covered')
    ap.add_argument('--at')
    ap.add_argument('--tables', action='store_true')
    ap.add_argument('--gen', default=os.path.join(ROOT, 'gen'))
    ap.add_argument('--version', default='v10', choices=VERSIONS)
    a = ap.parse_args()
    a.gen, a.exe = os.path.join(a.gen, a.version), exe_of(a.version)
    if a.at:
        print_block(a.at, a.gen, a.exe)
        return 0
    image, table = load_image(a.exe), leaders(a.gen)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
    md.detail = True
    known = {(cs, ip) for cs, ip, _, _ in table}
    problems, forms, count = [], collections.Counter(), 0
    keys = [((cs * 16 + ip), cs) for cs, ip, _, _ in table]
    if keys != sorted(keys):
        problems.append('leaders are not sorted by linear address, then cs')
    for cs, ip, n, _ in table:
        code = block(image, md, cs, ip, n)
        if len(code) != n:
            problems.append('%04x:%04x: %d instructions in the table, %d can be decoded' % (cs, ip, n, len(code)))
        for k, i in enumerate(code):
            count += 1
            if k and (cs, i.address & 0xFFFF) in known:
                problems.append('%04x:%04x: the block contains the leader %04x' % (cs, ip, i.address))
            if k + 1 < len(code) and (i.mnemonic in NO_RETURN or capstone.x86.X86_GRP_JUMP in i.groups or i.mnemonic.startswith(('call', 'lcall', 'loop', 'jcxz'))):
                problems.append('%04x:%04x: control transfer inside the block at %04x' % (cs, ip, i.address))
            b = bytes(i.bytes)
            rep = 0
            while b[0] in PREFIXES:
                rep = b[0] if b[0] in (0xF2, 0xF3) else rep
                b = b[1:]
            forms[(rep, b[0], b[1] if i.modrm or (len(b) > 1 and b[0] in range(0x80, 0x90)) else 0, i.mnemonic)] += 1
        if code:
            last = code[-1]
            nxt = (last.address + last.size) & 0xFFFF
            if last.mnemonic not in NO_RETURN + ('call', 'lcall') and (cs, nxt) not in known:      # behind a call: it may never return
                problems.append('%04x:%04x: falls through to %04x, which is not a leader (%s)' % (cs, ip, nxt, last.mnemonic))
    print('forms: %d blocks, %d instructions, %d different forms (prefix, opcode, ModRM)' % (len(table), count, len(forms)))
    if a.tables:
        for p in problems[:30]:
            print('  ' + p)
        print('forms: %d table problems' % len(problems))
        return 1 if problems else 0
    if a.covered:
        covered = set(open(a.covered).read().split('\n'))
        missing = collections.Counter()
        for (rep, op, m, name), n in forms.items():
            line = '%s%02x ' % ('%02x ' % rep if rep else '', op)
            transfer = op in (0xE8, 0xE9, 0xEA, 0xEB) or (op == 0xFF and m >> 3 & 7 in (2, 3, 4, 5))
            if line + '%02x' % m in covered or line + '00' in covered and m == 0 or op in RULES or transfer:
                continue
            missing[(line + '%02x' % m, name)] += n
        for (form, name), n in missing.most_common(40):
            print('  NOT COVERED: %s (%s) x%d' % (form, name, n))
        print('forms: %d of %d forms of the game are not covered' % (len(missing), len(forms)))
        return 1 if missing else 0
    for (rep, op, m, name), n in forms.most_common(40):
        print('  %5d  %02x %02x %02x %s' % (n, rep, op, m, name))
    return 0


if __name__ == '__main__':
    sys.exit(main())
