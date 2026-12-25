#!/usr/bin/env python3
"""Instruction-level code map of an (unpacked) real-mode MZ executable.

Usage: py -3 tools/codemap.py [-v] [v10 | v11 | v13 | v14 | EXE]        prints a summary (and a report of everything that is not code)

Code is found by following the control flow from: the entry point, far pointers in relocated data, far pointers built by
code ("mov [x],off / mov [x+2],seg", "push seg / push off", ...), jump tables, tables of near code pointers (find_near_tables)
and finally unreferenced functions between known code ("gaps") that decode cleanly.

Addresses: "lin" is the linear offset inside the load image, "seg" is an image-relative paragraph (IMAGE_SEG is added
by recompile.py). Instructions are keyed by (seg, ip): the same bytes may be reached with two CS values.
"""
import bisect
import collections
import os
import struct
import sys
import capstone
from capstone import x86

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from versions import VERSIONS, exe_of

TERMINATORS = ('ret', 'retf', 'iret', 'jmp', 'ljmp')
CONDITIONAL = ('loop', 'loope', 'loopne', 'jcxz')
CALL_EXIT = bytes.fromhex('b8ff00500eff16')     # C runtime: mov ax,0FFh / push ax / push cs / call [exit routine]; never returns


class Image:
    def __init__(self, path):
        d = open(path, 'rb').read()
        h = struct.unpack('<14H', d[:28])
        if h[0] not in (0x5A4D, 0x4D5A):
            raise ValueError('%s: not an MZ executable' % path)
        size = h[2] * 512 - ((512 - h[1]) if h[1] else 0)
        self.path, self.data, self.hdr = path, d, h
        self.img = d[h[4] * 16:size]
        self.entry = (h[11], h[10])
        self.stack = (h[7], h[8])
        pairs = [struct.unpack_from('<HH', d, h[12] + 4 * i) for i in range(h[3])]
        self.relocs = {seg * 16 + off for off, seg in pairs}
        self.segments = sorted({self.u16(r) for r in self.relocs} | {self.entry[0]})      # every segment the program names

    def u16(self, a):
        return struct.unpack_from('<H', self.img, a)[0]


class Insn:
    __slots__ = ('seg', 'ip', 'lin', 'size', 'mn', 'cs', 'target', 'far', 'flow')

    def __init__(self, seg, ip, cs):
        self.seg, self.ip, self.lin = seg, ip, seg * 16 + ip
        self.cs, self.size, self.mn = cs, cs.size, cs.mnemonic
        self.target = None          # (seg, ip) of a direct jump or call
        self.flow = 'next'          # next | call | jump | cond | end | int
        self.far = False

    @property
    def next(self):
        return (self.seg, (self.ip + self.size) & 0xFFFF)

    def __str__(self):
        return '%04x:%04x %s %s' % (self.seg, self.ip, self.mn, self.cs.op_str)


class DecodeError(Exception):
    pass


class CodeMap:
    def __init__(self, image):
        self.im = image
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
        self.md.detail = True
        self.cache = {}
        self.roots = {}             # (seg, ip) -> reason; in order of discovery
        self.noreturn = set()       # function entries that never return
        self.rejected = {}          # pointer candidates found to be wrong
        self.near = {}              # tables of near code pointers used through a register: linear address -> (code segment, words)
        self.solve()

    # ---- decoding --------------------------------------------------------------------------------------------------
    def decode(self, seg, ip):
        k = (seg, ip)
        if k not in self.cache:
            self.cache[k] = self._decode(seg, ip)
        i = self.cache[k]
        if i is None:
            raise DecodeError('cannot decode %04x:%04x %s' % (seg, ip, self.im.img[seg * 16 + ip:][:8].hex()))
        return i

    def _decode(self, seg, ip):
        im, a = self.im, seg * 16 + ip
        cs = next(self.md.disasm(im.img[a:a + 16], ip, 1), None)
        if cs is None:
            return None
        i = Insn(seg, ip, cs)
        op = cs.operands[0] if cs.operands else None
        imm = op is not None and op.type == x86.X86_OP_IMM
        if i.mn in ('lcall', 'ljmp'):
            i.far = True
            i.flow = 'call' if i.mn == 'lcall' else 'jump'
            if imm:
                i.target = (im.u16(a + i.size - 2), im.u16(a + i.size - 4))
        elif i.mn in ('call', 'jmp'):
            i.flow = 'call' if i.mn == 'call' else 'jump'
            if imm:
                i.target = (seg, op.imm & 0xFFFF)
        elif i.mn in TERMINATORS:
            i.flow = 'end'
        elif i.mn in CONDITIONAL or (x86.X86_GRP_JUMP in cs.groups and imm):
            i.flow = 'cond'
            i.target = (seg, op.imm & 0xFFFF)
        elif i.mn in ('int', 'int3', 'into'):
            i.flow = 'int'
        elif i.mn == 'hlt':
            i.flow = 'int'
        return i

    # ---- control flow ----------------------------------------------------------------------------------------------
    def exits(self, prev, i):
        """DOS terminate calls: INT 20h, INT 21h with AH=4Ch (or 31h) loaded by one of the two instructions before."""
        if i.mn != 'int':
            return False
        n = i.cs.operands[0].imm & 0xFF
        if n == 0x20:
            return True
        if n == 0x21:
            for p in prev[-2:]:
                b = bytes(p.cs.bytes)
                if b[0] == 0xB4 and b[1] in (0x4C, 0x31) or b[0] == 0xB8 and b[2] in (0x4C, 0x31):
                    return True
        return False

    def trace(self, start, known, limit=None):
        """Follow the flow from 'start'; returns ({key: Insn}, [leaders]) for everything not in 'known'."""
        new, work, leaders = {}, [start], []
        while work:
            k = work.pop()
            leaders.append(k)
            prev = []
            while k not in new and k not in known:
                i = self.decode(*k)
                new[k] = i
                if limit and len(new) > limit:
                    raise DecodeError('too long')
                if i.flow in ('jump', 'cond', 'call') and i.target:
                    work.append(i.target)
                if i.mn in ('jmp', 'call') and not i.target:
                    work.extend(self.jump_table(i))
                if i.flow in ('jump', 'end') or self.exits(prev, i) or i.flow == 'call' and (
                        i.target in self.noreturn or self.im.img[i.lin - 5:i.lin + 2] == CALL_EXIT):
                    self.stops.add(k)
                    break
                if i.flow in ('call', 'cond', 'int'):
                    leaders.append(i.next)
                prev.append(i)
                k = i.next
        return new, leaders

    def jump_table(self, i):
        """jmp cs:[bx+T] guarded by 'cmp ax,N / ja' (or jbe): N+1 near offsets at cs:T. Without this guard (sound drivers) the table
        ends where the code of one of its targets begins: at most 16 commands."""
        op, seg = i.cs.operands[0], i.seg
        if op.type != x86.X86_OP_MEM or i.cs.bytes[0] != 0x2E or not op.mem.base:
            return []
        t = seg * 16 + (op.mem.disp & 0xFFFF)
        n = None
        # The guard is just before, or in the block that jumps back here: 3D nn nn 77/76 = cmp ax,imm16 / ja,jbe.
        for lo, hi in ((i.lin - 24, i.lin), (i.lin, t)):
            for p in range(hi - 4, lo - 1, -1):
                b = self.im.img[p:p + 4]
                if b[0] == 0x3D and b[3] in (0x77, 0x76) and b[2] == 0:
                    n = b[1] + 1
                    break
            if n is not None:
                break
        if n is None:
            n, end = 0, 34
            while 2 * n < min(end, 32):
                w = self.im.u16(t + 2 * n) - (op.mem.disp & 0xFFFF)
                end = min(end, w) if w > 0 else end
                n += 1
            if 2 * n != end:
                self.notes.append('jump table without bound at %s' % i)
                return []
        self.tables[t] = (seg, n, i.lin)
        return [(seg, self.im.u16(t + 2 * k)) for k in range(n)]

    def solve(self):
        self.roots[self.im.entry] = 'entry'
        while True:
            self.follow()
            if self.find_noreturn() or self.find_pointers() or self.find_gaps():
                continue
            # A constant accepted before the code around it was known: the middle of a function is not a pointer target.
            false = [r for r, why in self.roots.items() if ' built at ' in why and not self.starts_function(r)]
            if not false:
                break
            for r in false:
                self.rejected[r] = self.roots.pop(r)
        self.check()

    def follow(self):
        self.insns, self.tables, self.notes, self.stops = {}, {}, [], set()
        self.leaders, self.errors, self.owner = set(), [], {}
        for r in sorted(self.roots, key=lambda r: not self.trusted(r)):      # certain roots first, else order of discovery
            stops, tables = set(self.stops), dict(self.tables)
            try:
                new, leaders = self.trace(r, self.insns)
                if not self.trusted(r):
                    self.verify(new)
            except DecodeError as e:
                self.stops, self.tables = stops, tables
                if self.trusted(r):
                    self.errors.append('root %04x:%04x (%s): %s' % (r + (self.roots[r], e)))
                else:
                    self.notes.append('root %04x:%04x (%s) dropped: %s' % (r + (self.roots[r], e)))
                continue
            self.insns.update(new)
            self.leaders.update(leaders)
            for i in new.values():
                for b in range(i.lin, i.lin + i.size):
                    self.owner.setdefault(b, i)
        self.functions = {i.target for i in self.insns.values() if i.flow == 'call' and i.target}
        self.functions |= {r for r in self.roots if r in self.insns}

    def trusted(self, r):
        return self.roots[r].startswith(('entry', 'near pointer table'))

    def successors(self, i):
        k = (i.seg, i.ip)
        out = [i.target] if i.target and i.flow != 'call' else []
        if i.flow == 'jump' and not i.target:
            for t, (seg, n, a) in self.tables.items():
                if a == i.lin:
                    return [(seg, self.im.u16(t + 2 * j)) for j in range(n)]
            return ['unknown']
        if k not in self.stops:
            out.append(i.next)
        return out

    def find_noreturn(self):
        """A function never returns when no ret/retf/iret (or unknown jump) can be reached from its entry."""
        returns, back, work = set(), collections.defaultdict(list), []
        for k, i in self.insns.items():
            if i.flow == 'end':
                work.append(k)
                continue
            for s in self.successors(i):
                if s == 'unknown' or s not in self.insns:
                    work.append(k)
                else:
                    back[s].append(k)
        while work:
            k = work.pop()
            if k not in returns:
                returns.add(k)
                work.extend(back[k])
        found = {f for f in self.functions if f in self.insns and f not in returns} - self.noreturn
        self.noreturn |= found
        return bool(found)

    # ---- code pointers ---------------------------------------------------------------------------------------------
    def code_segments(self):
        return {i.seg for i in self.insns.values()}

    def plausible(self, k, limit=4000):
        """Would tracing from k add only clean code? Returns (new instructions, leaders) or None."""
        seg, ip = k
        if seg * 16 + ip >= len(self.im.img):
            return None
        stops = set(self.stops)
        tables = dict(self.tables)
        try:
            new, leaders = self.trace(k, self.insns, limit)
            self.verify(new)
            return new, leaders
        except DecodeError as e:
            self.why = str(e)
            return None
        finally:
            self.stops, self.tables = stops, tables

    def verify(self, new):
        """Raises DecodeError when a set of new instructions does not look like code."""
        mine, tabs = {}, self.table_bytes()
        for i in new.values():
            for b in range(i.lin, i.lin + i.size):
                o = self.owner.get(b) or mine.get(b)
                if o is not None and o.lin != i.lin:
                    raise DecodeError('%s overlaps %s' % (i, o))
                if b in tabs:
                    raise DecodeError('%s overlaps a jump table' % i)
                if o is not None and o.seg != i.seg:
                    raise DecodeError('%s already reached as %s' % (i, o))
                mine[b] = i
            raw = bytes(i.cs.bytes)
            if raw[:2] == b'\0\0' or raw[0] in (0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x6C, 0x6D, 0x6E, 0x6F, 0xF0, 0xF1) or 0xD8 <= raw[0] <= 0xDF:
                raise DecodeError('unlikely instruction %s' % i)
            rel = [r - i.lin for r in range(i.lin, i.lin + i.size) if r in self.im.relocs]
            if rel and rel != [i.size - 2]:
                raise DecodeError('relocation in the middle of %s' % i)
            if raw[0] in (0x9A, 0xEA) and not rel:
                raise DecodeError('far target without relocation: %s' % i)

    def find_pointers(self):
        """Adds roots for code addresses found in data and immediates; True when something new was added."""
        im, segs = self.im, self.code_segments()
        order = self.ordered()
        cand = {}                   # (seg, ip) -> (reason, trusted)

        def add(seg, off, why, trusted=False):
            cand.setdefault((seg, off), (why, trusted))

        for r in sorted(im.relocs):
            seg = im.u16(r)
            i = self.owner.get(r)
            if seg not in segs:
                continue
            if i is None:
                if r >= self.data_start():
                    add(seg, im.u16(r - 2), 'far pointer in data at %05x' % (r - 2))
            elif not i.far:
                for off in self.immediates_near(order, i, 2, 2):
                    add(seg, off, 'far pointer built at %04x:%04x' % (i.seg, i.ip))
        for n, i in enumerate(order):
            raw = bytes(i.cs.bytes)
            nxt = order[n + 1] if n + 1 < len(order) else None
            if raw == b'\x0e' and nxt and nxt.mn == 'pop' or i.mn == 'mov' and i.cs.op_str.endswith(', cs'):
                for off in self.immediates_near(order, i, 4, 4):
                    add(i.seg, off, 'cs pointer built at %04x:%04x' % (i.seg, i.ip))
            elif raw == b'\xcd\x21':                               # set interrupt vector
                back = [bytes(o.cs.bytes) for o in order[max(0, n - 4):n]]
                if any(b[0] == 0xB4 and b[1] == 0x25 or b[0] == 0xB8 and b[2] == 0x25 for b in back):
                    for b in back:
                        if b[0] == 0xBA:
                            add(i.seg, b[1] | b[2] << 8, 'interrupt handler set at %04x:%04x' % (i.seg, i.ip))
        stores = [o for o in order if o.cs.bytes[0] == 0xC7]
        for i in self.insns.values():
            if i.flow in ('call', 'jump') and not i.target and i.mn in ('call', 'jmp'):
                for off, where in self.slot_values(order, stores, i):
                    add(i.seg, off, 'near pointer stored at %04x:%04x' % (i.seg, where))
        self.find_near_tables(order)
        for lin, (seg, words) in self.near.items():
            for off in words:
                add(seg, off, 'near pointer table at %05x' % lin, True)
        found = False
        for k, (why, trusted) in cand.items():
            if k in self.roots or k in self.rejected:
                continue
            if not trusted and not self.starts_function(k):
                self.notes.append('candidate %04x:%04x (%s) rejected: not at a function start' % (k + (why,)))
            elif k in self.insns or self.plausible(k) is not None:
                self.roots[k] = why
                found = True
            else:
                self.notes.append('candidate %04x:%04x (%s) rejected: %s' % (k + (why, self.why)))
        return found

    def find_near_tables(self, order):
        """Tables of near code pointers in the video and music drivers, recognised by the instructions that use them."""
        def words(seg, off, n):
            a = seg * 16 + off
            return [self.im.u16(a + 2 * k) for k in range(n)] if a + 2 * n <= len(self.im.img) else []

        def close(off, w):                          # the raster operations are next to their table
            return abs(w - off) < 0x400

        for n, i in enumerate(order[:-1]):
            b, seg = bytes(i.cs.bytes), i.seg
            if b[0] == 0xB8 and order[n + 1].mn == 'pop':
                # Video driver: mov ax,T / pop si. The 8 entry points; one of them is the function right behind the table.
                t = b[1] | b[2] << 8
                w = words(seg, t, 8)
                if t + 16 in w and all(abs(x - t) < 0x1800 for x in w):
                    self.near[seg * 16 + t] = (seg, w)
            elif b[:2] == b'\x2e\x8b' and len(b) == 5 and b[2] >> 6 == 2:
                # Raster operations, by the drawing mode: mov reg,cs:[reg+T]; 4 words
                t = b[3] | b[4] << 8
                w = words(seg, t, 4)
                if w and all(close(t, x) for x in w):
                    self.near[seg * 16 + t] = (seg, w)
            elif b[:2] == b'\xc7\x46':
                # The same through a variable: mov word ptr [bp+x],T; 8 words, or the last 4 of them
                t = b[3] | b[4] << 8
                w = words(seg, t, 8)
                if t > 0x400 and w and all(close(t, x) for x in w[:4]):
                    self.near[seg * 16 + t] = (seg, w if all(close(t, x) for x in w) else w[:4])
            elif b[0] == 0xFF and b[1] >> 3 == 0x1A:
                # Music driver: mov cx,DATA / mov ds,cx / ... / mov cl,4 / shr al,cl / ... / mov cx,[si+T] / call cx; 16 commands
                before = [bytes(o.cs.bytes) for o in order[max(0, n - 20):n]]
                data = [o for o in order[max(0, n - 20):n] if o.cs.bytes[0] == 0xB9 and o.lin + 1 in self.im.relocs]
                if data and b'\xb1\x04' in before and b'\xd2\xe8' in before and before[-1][:2] == b'\x8b\x8c':
                    t = self.im.u16(data[-1].lin + 1) * 16 + (before[-1][2] | before[-1][3] << 8)
                    self.near[t] = (seg, words(t >> 4, t & 15, 16))

    def data_start(self):
        """First data segment: the smallest segment named by a relocation above every code segment."""
        top = max(self.code_segments())
        return min([s for s in self.im.segments if s > top] or [len(self.im.img) >> 4]) * 16

    def ordered(self):
        return sorted(self.insns.values(), key=lambda i: i.lin)

    def starts_function(self, k):
        """The byte before belongs to an instruction without successor, or to data."""
        o = self.owner.get(k[0] * 16 + k[1] - 1)
        return o is None or (o.seg, o.ip) in self.stops

    def immediates_near(self, order, i, before, after):
        """Unrelocated constants next to i: stored into memory if i stores into memory, else pushed or in AX/DX/BX (mov, lea)."""
        out = []
        store = i.cs.operands and i.cs.operands[0].type == x86.X86_OP_MEM
        n = bisect.bisect_left(self.lins(order), i.lin)
        for o in order[max(0, n - before):n] + order[n + 1:n + 1 + after]:
            b = bytes(o.cs.bytes)
            if any(r in self.im.relocs for r in range(o.lin, o.lin + o.size)):
                continue
            if o.seg == i.seg and (not store and (b[0] in (0x68, 0xB8, 0xBA, 0xBB) or b[0] == 0x8D and b[1] & 0xC7 == 6) or
                                     store and (b[0] == 0xC7 or b[:2] == b'\x26\xc7')):
                out.append(b[-2] | b[-1] << 8)
        return out

    def lins(self, order):
        if getattr(self, '_lins_of', None) is not order:
            self._lins_of, self._lins = order, [i.lin for i in order]
        return self._lins

    def slot_values(self, order, stores, i):
        """Constants stored ("mov word ptr [slot],imm" in 'stores') into the memory word used by an indirect near jump or call."""
        op = i.cs.operands[0]
        n = bisect.bisect_left(self.lins(order), i.lin)
        if op.type == x86.X86_OP_REG:                       # mov reg,[slot] / jmp reg
            p = order[n - 1]
            if p.mn != 'mov' or p.cs.operands[0].type != x86.X86_OP_REG or p.cs.operands[0].reg != op.reg \
                    or p.cs.operands[1].type != x86.X86_OP_MEM:
                return []
            op = p.cs.operands[1]
        slot = (op.mem.base, op.mem.index, op.mem.disp & 0xFFFF)
        out = []
        for o in stores:
            b = bytes(o.cs.bytes)
            if o.seg != i.seg or slot[0] and abs(o.lin - i.lin) > 0x1000:
                continue
            m = o.cs.operands[0].mem
            if (m.base, m.index, m.disp & 0xFFFF) == slot:
                out.append((b[-2] | b[-1] << 8, o.ip))
        return out

    # ---- gaps ------------------------------------------------------------------------------------------------------
    def gaps(self):
        """[(seg, start lin, end lin)] of bytes inside code segments that are not covered by instructions."""
        segs = sorted(self.code_segments())
        out = []
        for n, s in enumerate(segs):
            end = segs[n + 1] * 16 if n + 1 < len(segs) else self.data_start()
            a = s * 16
            while a < end:
                if a in self.owner:
                    a += 1
                    continue
                b = a
                while b < end and b not in self.owner:
                    b += 1
                out.append((s, a, b))
                a = b
        return out

    def table_bytes(self):
        out = set()
        for t, (seg, n, a) in self.tables.items():
            out.update(range(t, t + 2 * n))
        for t, (seg, words) in self.near.items():
            out.update(range(t, t + 2 * len(words)))
        return out

    def find_gaps(self):
        """Unreferenced code: a gap (after padding) behind a return or jump that decodes to clean code."""
        tabs = self.table_bytes()
        found = False
        for seg, a, b in self.gaps():
            while a < b and (a in tabs or self.im.img[a] in (0x90, 0x00)):
                a += 1
            k = (seg, a - seg * 16)
            if a >= b or a in self.owner or k in self.roots or not self.starts_function(k):
                continue
            r = self.plausible(k)
            if r is None:
                continue
            self.roots[k] = 'unreferenced'
            found = True
            self.insns.update(r[0])                 # provisional: follow() runs again from all roots
            for i in r[0].values():
                for x in range(i.lin, i.lin + i.size):
                    self.owner.setdefault(x, i)
        return found

    # ---- checks ----------------------------------------------------------------------------------------------------
    def check(self):
        first = {}
        for k in sorted(self.insns, key=lambda k: (k[0] * 16 + k[1], k[0])):
            i = self.insns[k]
            for b in range(i.lin, i.lin + i.size):
                o = first.setdefault(b, i)
                if o.lin != i.lin:
                    self.errors.append('%s overlaps %s' % (i, o))
                    break
                if o.seg != i.seg:
                    self.errors.append('%s also reached as %04x:%04x' % (i, o.seg, o.ip))
                    break
            rel = [r - i.lin for r in range(i.lin, i.lin + i.size) if r in self.im.relocs]
            if rel and rel != [i.size - 2]:
                self.errors.append('relocation in the middle of %s' % i)
        ds = self.data_start()
        tabs = self.table_bytes()
        self.lost_relocs = [r for r in sorted(self.im.relocs) if r < ds and r not in self.owner and r not in tabs]
        self.indirect = [i for i in self.insns.values() if i.flow in ('call', 'jump') and not i.target]


def report(cm, verbose):
    im = cm.im
    segs = collections.Counter(k[0] for k in cm.insns)
    print('image %d bytes, %d relocations, data from %05x' % (len(im.img), len(im.relocs), cm.data_start()))
    print('instructions %d, functions %d, leaders %d, jump tables %d, near pointer tables %d, no-return functions %d, errors %d' % (
        len(cm.insns), len(cm.functions), len(cm.leaders), len(cm.tables), len(cm.near), len(cm.noreturn), len(cm.errors)))
    print('roots:', dict(collections.Counter(w.split(' ')[0] for w in cm.roots.values())))
    print('no-return:', ' '.join('%04x:%04x' % k for k in sorted(cm.noreturn)))
    print('per segment:', ' '.join('%04x=%d' % s for s in sorted(segs.items())))
    for e in cm.errors:
        print('ERROR', e)
    print('relocations in uncovered code: %d' % len(cm.lost_relocs), ' '.join('%05x' % r for r in cm.lost_relocs[:60]))
    tabs = cm.table_bytes()
    total = 0
    print('uncovered ranges (excluding jump tables and padding):')
    for seg, a, b in cm.gaps():
        body = [x for x in range(a, b) if x not in tabs]
        if not body or all(im.img[x] in (0, 0x90) for x in body) and len(body) < 16:
            continue
        total += len(body)
        print('  %04x:%04x-%04x %5d bytes  %s' % (seg, body[0] - seg * 16, body[-1] + 1 - seg * 16, len(body), im.img[body[0]:body[0] + 16].hex()))
    print('uncovered bytes: %d' % total)
    if verbose:
        for n in sorted(set(cm.notes)):
            print('note:', n)
        print('indirect calls and jumps:')
        for i in sorted(cm.indirect, key=lambda i: i.lin):
            print('  %05x %s' % (i.lin, i))
        for k, w in cm.roots.items():
            print('root %04x:%04x %s' % (k + (w,)))


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a != '-v'] or ['v10']
    cm = CodeMap(Image(exe_of(args[0]) if args[0] in VERSIONS else args[0]))
    report(cm, '-v' in sys.argv)
    sys.exit(1 if cm.errors else 0)
