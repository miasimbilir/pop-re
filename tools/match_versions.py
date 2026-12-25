#!/usr/bin/env python3
"""Lines up the instructions of version 1.0 with those of another release, to find code and variables again.

Usage: py -3 tools/match_versions.py v14 <output folder>
Writes code_v14.txt   one line per instruction of 1.0: its address and text, the matching instruction or '-'
       vars_v14.txt   DS offsets: 1.0 -> other release, with the number of instructions that say so
       new_v14.txt    the instructions of the other release without a partner in 1.0, with their neighbours' 1.0 addresses
Method: twelve equal instructions in a row that occur once in both programs, extended in both directions; then, between two
neighbouring matches of the same function, the longest common subsequence. Long numbers do not take part."""
import collections
import difflib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from codemap import CodeMap, Image
from versions import exe_of

RUN = 12


def load(version):
    cm = CodeMap(Image(exe_of(version)))
    return [(i.seg, i.ip, ('%s %s' % (i.mn, i.cs.op_str)).strip()) for i in cm.ordered()]


def plain(text):
    name = text.split(' ')[0]
    return name if name[0] == 'j' or name in ('call', 'lcall', 'loop') else re.sub(r'0x[0-9a-f]{3,}', 'N', text)


def runs(names):
    at = collections.defaultdict(list)
    for i in range(len(names) - RUN):
        at[tuple(names[i:i + RUN])].append(i)
    return at


def match(a, b):
    na, nb = [plain(x[2]) for x in a], [plain(x[2]) for x in b]
    ga, gb, m, used = runs(na), runs(nb), {}, set()
    for g, l in ga.items():
        if len(l) == 1 and len(gb.get(g, ())) == 1:
            for k in range(RUN):
                m[l[0] + k] = gb[g][0] + k
    used = set(m.values())
    for d in (1, -1):
        for i in sorted(m, reverse=d < 0):
            j = m[i]
            while 0 <= i + d < len(na) and 0 <= j + d < len(nb) and i + d not in m and j + d not in used and na[i + d] == nb[j + d]:
                i, j = i + d, j + d
                m[i] = j
                used.add(j)
    keys = sorted(m)
    for x, y in zip(keys, keys[1:]):                            # small differences between two matches
        if 1 < y - x < 400 and 1 < m[y] - m[x] < 400:
            for t, i1, i2, j1, j2 in difflib.SequenceMatcher(None, na[x + 1:y], nb[m[x] + 1:m[y]], autojunk=False).get_opcodes():
                if t == 'equal' and i2 - i1 > 1:
                    for k in range(i2 - i1):
                        m[x + 1 + i1 + k] = m[x] + 1 + j1 + k
    return m


def main():
    version, folder = sys.argv[1:3]
    a, b = load('v10'), load(version)
    m = match(a, b)
    os.makedirs(folder, exist_ok=True)
    name = lambda what: os.path.join(folder, '%s_%s.txt' % (what, version))
    numbers = collections.defaultdict(collections.Counter)
    with open(name('code'), 'w') as f:
        for i, (seg, ip, text) in enumerate(a):
            other = b[m[i]] if i in m else None
            f.write('%04x:%04x %-44s %s\n' % (seg, ip, text, '%04x:%04x %s' % other if other else '-'))
            if other:
                for x, y in zip(re.findall(r'\[(0x[0-9a-f]{2,4})\]', text), re.findall(r'\[(0x[0-9a-f]{2,4})\]', other[2])):
                    numbers[int(x, 16)][int(y, 16)] += 1
    with open(name('vars'), 'w') as f:
        for x in sorted(numbers):
            f.write('%04x -> %s\n' % (x, ', '.join('%04x (%d)' % c for c in numbers[x].most_common())))
    back = {j: i for i, j in m.items()}
    with open(name('new'), 'w') as f:
        last = None
        for j, (seg, ip, text) in enumerate(b):
            if j in back:
                last = back[j]
                continue
            if j - 1 in back or not j:
                f.write('\nbehind %s of 1.0:\n' % ('%04x:%04x %s' % a[last] if last is not None else 'the start'))
            f.write('  %04x:%04x %s\n' % (seg, ip, text))
            if j + 1 in back:
                f.write('before %04x:%04x %s of 1.0\n' % a[back[j + 1]])
    print('%s: %d of %d instructions of 1.0 found, %d new; %d variables, %d of them ambiguous' % (
        version, len(m), len(a), len(b) - len(m), len(numbers), sum(len(c) > 1 for c in numbers.values())))


if __name__ == '__main__':
    main()
