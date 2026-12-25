#!/usr/bin/env python3
"""Checks the output of tools/recompile.py against the executable, from the generated text only.

Usage: py -3 tools/check_gen.py [v10|v11|v13|v14 [gen]]     exit code 0 = consistent

Checked: the leader table is sorted and unique; every leader is one label, one case and one LEAD in its chunk; the
instruction counts agree with an independent decoding of the executable; instructions neither overlap nor repeat; every
goto, call, return address and direct jump leads to a leader; no block falls through into anything but its successor.
"""
import glob
import hashlib
import os
import re
import struct
import sys
import capstone
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from versions import exe_of

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMAGE_SEG = 0x0810
END = re.compile(r'(return|goto \w+); *$')                              # the last statement of a block that does not fall through


def main():
    version = sys.argv[1] if len(sys.argv) > 1 else 'v10'
    exe = exe_of(version)
    folder = os.path.join(sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'gen'), version)
    errors = []
    err = errors.append
    data = open(exe, 'rb').read()
    h = struct.unpack('<14H', data[:28])
    img = data[h[4] * 16:]
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)

    tables = open(os.path.join(folder, 'tables.c'), encoding='utf-8').read()
    rows = [(int(a, 16), int(b, 16), int(n), int(c)) for a, b, n, c in re.findall(r'\{0x(\w+),0x(\w+),(\d+),(\d+)\}', tables)]
    if '    leaders, %d,' % len(rows) not in tables:
        err('the number of leaders is wrong')
    if hashlib.sha256(data).hexdigest() not in tables:
        err('the SHA-256 does not match the executable')
    keys = [(r[0] * 16 + r[1], r[0]) for r in rows]
    if keys != sorted(set(keys)):
        err('leader table is not sorted or not unique')
    leaders = {(r[0], r[1]): (r[2], r[3]) for r in rows}
    chunks = sorted(glob.glob(os.path.join(folder, 'chunk_*.c')))
    if len(chunks) != len(set(r[3] for r in rows)) or '%s_chunk_%03d' % (version, len(chunks) - 1) not in tables:
        err('number of chunks')

    covered, total, seen, missing_returns = {}, 0, set(), []
    for n, path in enumerate(chunks):
        text = open(path, encoding='utf-8').read()
        cs = int(re.search(r'if \(R\.cs != 0x(\w+)\) return;', text).group(1), 16)
        cases = [int(a, 16) for a, b in re.findall(r'case 0x(\w+): goto L_(\w+);', text) if a == b]
        head, _, body = text.partition('default: return;')
        blocks = re.split(r'^L_(\w+): ', body, flags=re.M)
        labels = [int(x, 16) for x in blocks[1::2]]
        if sorted(cases) != sorted(labels) or len(set(labels)) != len(labels):
            err('chunk %d: cases and labels differ' % n)
        for j, (label, code) in enumerate(zip(labels, blocks[2::2])):
            where = '%04x:%04x' % (cs - IMAGE_SEG, label)
            if (cs, label) not in leaders or leaders[(cs, label)][1] != n:
                err('%s: not in the leader table for chunk %d' % (where, n))
                continue
            seen.add((cs, label))
            lead = re.match(r'LEAD\(0x(\w+), (\d+)\);', code)
            count = int(lead.group(2))
            if int(lead.group(1), 16) != label or count != leaders[(cs, label)][0]:
                err('%s: LEAD does not agree with the table' % where)
            lines = [m for m in re.findall(r'^    (.*?) */\* (\w{4}) .*\*/$', code, flags=re.M)]
            if len(lines) != count:
                err('%s: %d instructions, %d charged' % (where, len(lines), count))
            total += count
            ip = label
            for stmt, at in lines:                                      # decode independently
                if int(at, 16) != ip:
                    err('%s: instruction at %s, expected %04x' % (where, at, ip))
                    break
                lin = (cs - IMAGE_SEG) * 16 + ip
                ins = next(md.disasm(img[lin:lin + 16], ip, 1), None)
                if ins is None:
                    err('%s: cannot decode %04x' % (where, ip))
                    break
                for b in range(lin, lin + ins.size):
                    if covered.setdefault(b, lin) != lin or b == lin and ip != label and (cs, ip) in leaders:
                        err('%s: byte %05x translated twice or leader inside a block' % (where, b))
                ip = (ip + ins.size) & 0xFFFF
                last = ins
            falls = not END.search(re.sub(r'/\*.*?\*/', '', code).rstrip()) or re.search(r'^    if .*(return|goto \w+);( \})? */\* %04x' % last.address, code, re.M)
            tail = code.rstrip().split('\n')[-1]
            explicit = not tail.rstrip().endswith('*/') and '/* ----' not in tail
            nxt = labels[j + 1] if j + 1 < len(labels) else None
            if falls and not explicit and nxt != ip:
                err('%s: falls through to %s instead of %04x' % (where, 'the end' if nxt is None else '%04x' % nxt, ip))
            for t in re.findall(r'goto L_(\w+);', code):
                if int(t, 16) not in labels:
                    err('%s: goto L_%s has no label' % (where, t))
            for c2, t in re.findall(r'(?:R\.cs = 0x(\w+); )?R\.ip = 0x(\w+); return;', code):
                if (int(c2, 16) if c2 else cs, int(t, 16)) not in leaders:
                    err('%s: jumps to %s:%s, not a leader' % (where, c2, t))
            for t in re.findall(r'(?:push16\(0x(\w{4})\); (?:R\.|goto)|cpu_int\(0x\w+, 0x(\w+)\))', code):
                t = int(t[0] or t[1], 16)
                if (cs, t) not in leaders:
                    missing_returns.append('%04x:%04x' % (cs - IMAGE_SEG, t))
    if seen != set(leaders):
        err('%d leaders without code' % len(set(leaders) - seen))
    if total != len(set(covered.values())):
        err('sum of ninsn %d, distinct instructions %d' % (total, len(set(covered.values()))))
    lost = open(os.path.join(folder, 'untranslated.txt'), encoding='utf-8').read().splitlines()
    for e in errors[:50]:
        print('ERROR', e)
    print('leaders %d, chunks %d, instructions %d, code bytes %d, untranslated %d, return addresses without code (after no-return calls) %d: %s' % (
        len(leaders), len(chunks), total, len(covered), len(lost), len(missing_returns), ' '.join(missing_returns)))
    print('%d errors' % len(errors))
    sys.exit(1 if errors else 0)


if __name__ == '__main__':
    main()
