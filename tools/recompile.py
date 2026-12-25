#!/usr/bin/env python3
"""Translates the releases of PRINCE.EXE (unpacked real-mode MZ programs) to C.

Usage: py -3 tools/recompile.py [PRINCE.EXE | v10 | v11 | v13 | v14 ...] [--out=gen]
Without a program: every release found in original/ (tools/versions.py). The release is recognised by its SHA-256.

Output: programs.c          gen_programs: the translations in this folder
        ops.h               copy of tools/gen_ops.h
        <version>/chunk_NNN.c     'void v10_chunk_NNN(void)': enter at R.cs:R.ip (a leader), returns with the next R.cs:R.ip
        <version>/tables.c        leaders, chunks and the GenProgram
        <version>/hooks_table.c   from tools/hooks.py
        <version>/untranslated.txt instructions without translation (the program stops there at run time); empty is the goal

Model: every leader is a label and a case of the dispatch switch at 'D'. A jump to a leader of the same chunk is a goto,
anything else sets R.cs:R.ip and returns to the dispatcher. Flags are stored unless they are overwritten in the same block
before anything can see them.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from codemap import CodeMap, Image, ROOT
from versions import VERSIONS, exe_of, version_of

IMAGE_SEG = 0x0810
CHUNK_SIZE = 1300

C, P, A, Z, S, O = 1, 2, 4, 8, 16, 32
ALL = 63
R8 = ['R.a.b.l', 'R.c.b.l', 'R.d.b.l', 'R.b.b.l', 'R.a.b.h', 'R.c.b.h', 'R.d.b.h', 'R.b.b.h']
R16 = ['R.a.x', 'R.c.x', 'R.d.x', 'R.b.x', 'R.sp', 'R.bp', 'R.si', 'R.di']
SR = ['R.es', 'R.cs', 'R.ss', 'R.ds']
ALU = ['add', 'or', 'adc', 'sbb', 'and', 'sub', 'xor', 'cmp']
SHIFT = ['rol', 'ror', 'rcl', 'rcr', 'shl', 'shr', 'shl', 'sar']
CC = ['R.of', '!R.of', 'R.cf', '!R.cf', 'R.zf', '!R.zf', '(R.cf | R.zf)', '!(R.cf | R.zf)', 'R.sf', '!R.sf', 'R.pf', '!R.pf',
      'R.sf != R.of', 'R.sf == R.of', '(R.zf || R.sf != R.of)', '(!R.zf && R.sf == R.of)']
CC_FLAGS = [O, O, C, C, Z, Z, C | Z, C | Z, S, S, P, P, S | O, S | O, Z | S | O, Z | S | O]


class Untranslated(Exception):
    pass


class Code:
    """Translation of one instruction. '@' in a line stands for the mask of flags that must be stored."""
    def __init__(self, lines, sets=0, reads=0, maybe=False):
        self.lines = [lines] if isinstance(lines, str) else lines
        self.sets, self.reads = sets, reads
        self.kills = 0 if maybe else sets           # maybe: the flags can also stay unchanged


class Translator:
    def __init__(self, version, exe, hooks):
        self.version = version
        self.im = Image(exe)
        self.cm = CodeMap(self.im)
        if self.cm.errors:
            raise SystemExit(version + ': code map has errors:\n  ' + '\n  '.join(self.cm.errors))
        img = bytearray(self.im.img)
        for r in self.im.relocs:                    # same relocation as the loader
            v = (img[r] | img[r + 1] << 8) + IMAGE_SEG & 0xFFFF
            img[r:r + 2] = bytes((v & 0xFF, v >> 8))
        self.img = bytes(img)
        self.insns = self.cm.insns
        self.hooks = hooks
        self.leaders = {k for k in self.cm.leaders if k in self.insns}
        for k, fn in hooks.items():
            if k not in self.insns:
                raise SystemExit('hook %s: %04x:%04x is not an instruction' % (fn, k[0], k[1]))
            self.leaders.add(k)
        self.untranslated = []
        self.build_blocks()
        self.build_chunks()

    # ---- blocks and chunks -----------------------------------------------------------------------------------------
    def build_blocks(self):
        """leader -> its instructions, up to the next leader or the end of the flow."""
        self.blocks = {}
        for k in self.leaders:
            block, i = [], self.insns[k]
            while True:
                block.append(i)
                if (i.seg, i.ip) in self.cm.stops or i.next in self.leaders:
                    break
                if i.next not in self.insns:
                    raise SystemExit('flow leaves the known code after %s' % i)
                i = self.insns[i.next]
            self.blocks[k] = block

    def build_chunks(self):
        """Whole functions (from one function entry to the next), one code segment per chunk."""
        self.chunks, self.chunk_of = [], {}
        cur, size = [], 0
        for k in sorted(self.leaders, key=lambda k: (k[0] * 16 + k[1], k[0])):
            if cur and (k[0] != cur[0][0] or size >= CHUNK_SIZE and k in self.cm.functions):
                self.chunks.append(cur)
                cur, size = [], 0
            cur.append(k)
            size += len(self.blocks[k])
        self.chunks.append(cur)
        for n, c in enumerate(self.chunks):
            for k in c:
                self.chunk_of[k] = n

    # ---- control transfer ------------------------------------------------------------------------------------------
    def go(self, k, here):
        """Statement that continues at (image seg, ip)."""
        if self.chunk_of.get(k) == here:
            return 'goto L_%04x;' % k[1]
        cs = '' if self.chunks[here][0][0] == k[0] else 'R.cs = 0x%04x; ' % (k[0] + IMAGE_SEG)
        return '%sR.ip = 0x%04x; return;' % (cs, k[1])

    # ---- one instruction -------------------------------------------------------------------------------------------
    def translate(self, i, here):
        b = self.img[i.lin:i.lin + i.size]
        p = 0
        seg = rep = None
        while b[p] in (0x26, 0x2E, 0x36, 0x3E, 0xF2, 0xF3, 0xF0):
            if b[p] in (0xF2, 0xF3):
                rep = b[p]
            elif b[p] != 0xF0:
                seg = {0x26: 'R.es', 0x2E: 'R.cs', 0x36: 'R.ss', 0x3E: 'R.ds'}[b[p]]
            p += 1
        op = b[p]
        p += 1
        w = op & 1
        W = 16 if w else 8
        regs = R16 if w else R8
        nxt = i.next

        def u8():
            nonlocal p
            p += 1
            return b[p - 1]

        def u16():
            nonlocal p
            p += 2
            return b[p - 2] | b[p - 1] << 8

        def s8():
            v = u8()
            return (v | 0xFF00) if v & 0x80 else v

        def imm(width):
            return '0x%x' % (u16() if width == 16 else u8())

        mod = reg = rm = 0
        mseg = moff = None

        def modrm():
            nonlocal mod, reg, rm, mseg, moff
            m = u8()
            mod, reg, rm = m >> 6, m >> 3 & 7, m & 7
            if mod == 3:
                return
            base = [['R.b.x', 'R.si'], ['R.b.x', 'R.di'], ['R.bp', 'R.si'], ['R.bp', 'R.di'], ['R.si'], ['R.di'], ['R.bp'], ['R.b.x']][rm]
            if mod == 0 and rm == 6:
                base, disp = [], u16()
            else:
                disp = 0 if mod == 0 else s8() if mod == 1 else u16()
            mseg = seg or ('R.ss' if base and base[0] == 'R.bp' else 'R.ds')
            if not base:
                moff = '0x%04x' % disp
            elif base == [base[0]] and not disp:
                moff = base[0]
            else:
                moff = '(uint16_t)(%s)' % ' + '.join(base + (['0x%x' % disp] if disp else []))

        def need_mem():
            if mod == 3:
                raise Untranslated('register form')

        def get(width, off=None):                       # r/m operand
            if mod == 3:
                return (R16 if width == 16 else R8)[rm]
            return 'rd%d(%s, %s)' % (width, mseg, off or moff)

        def update(width, expr):
            """r/m = f(r/m); '#' in expr is the old value."""
            if mod == 3:
                r = (R16 if width == 16 else R8)[rm]
                return '%s = %s;' % (r, expr.replace('#', r))
            return 'o = %s; wr%d(%s, o, %s);' % (moff, width, mseg, expr.replace('#', 'rd%d(%s, o)' % (width, mseg)))

        def put(width, value):
            if mod == 3:
                return '%s = %s;' % ((R16 if width == 16 else R8)[rm], value)
            return 'wr%d(%s, %s, %s);' % (width, mseg, moff, value)

        def done(code):
            if p != len(b):
                raise SystemExit('%s: decoded %d of %d bytes' % (i, p, len(b)))
            return code

        ip_next = '0x%04x' % nxt[1]
        divide = 'if (!%s) { cpu_divide_error(0x%04x); return; }'

        if op < 0x40 and op & 7 < 6:                                            # ALU
            f = op >> 3
            sets, reads = ALL, C if f in (2, 3) else 0
            form = op & 7
            if form < 4:
                modrm()
            if form in (0, 1):
                if f == 7:
                    return done(Code('cmp%d(%s, %s, @);' % (W, get(W), regs[reg]), sets))
                return done(Code(update(W, '%s%d(#, %s, @)' % (ALU[f], W, regs[reg])), sets, reads))
            dst = regs[reg] if form < 4 else regs[0]
            src = get(W) if form < 4 else imm(W)
            if f == 7:
                return done(Code('cmp%d(%s, %s, @);' % (W, dst, src), sets))
            if f in (5, 6) and dst == src:                                      # sub/xor r,r
                return done(Code('%s = %s%d(0, 0, @);' % (dst, ALU[f], W), sets))
            return done(Code('%s = %s%d(%s, %s, @);' % (dst, ALU[f], W, dst, src), sets, reads))
        if op < 0x20 and op & 7 == 6:
            return done(Code('push16(%s);' % SR[op >> 3]))
        if op in (0x07, 0x17, 0x1F):
            return done(Code('%s = pop16();' % SR[op >> 3]))
        if op < 0x50 and op >= 0x40:
            r = R16[op & 7]
            return done(Code('%s = %s16(%s, @);' % (r, 'dec' if op & 8 else 'inc', r), ALL & ~C))
        if op < 0x58 and op >= 0x50:
            return done(Code('push16(%s);' % R16[op & 7]))
        if op < 0x60 and op >= 0x58:
            return done(Code('%s = pop16();' % R16[op & 7]))
        if op == 0x60:
            return done(Code('op_pusha();'))
        if op == 0x61:
            return done(Code('op_popa();'))
        if op in (0x68, 0x6A):
            return done(Code('push16(0x%x);' % (u16() if op == 0x68 else s8())))
        if op in (0x69, 0x6B):
            modrm()
            v = u16() if op == 0x69 else s8()
            return done(Code('%s = imul3(%s, 0x%x, @);' % (R16[reg], get(16), v), C | O))
        if op in (0x6C, 0x6D, 0x6E, 0x6F, 0xA4, 0xA5, 0xA6, 0xA7, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF):
            name = {0x6C: 'ins', 0x6E: 'outs', 0xA4: 'movs', 0xA6: 'cmps', 0xAA: 'stos', 0xAC: 'lods', 0xAE: 'scas'}[op & 0xFE]
            args = [seg or 'R.ds'] if name in ('outs', 'movs', 'cmps', 'lods') else []
            compare = name in ('cmps', 'scas')
            call = '%s%d(%s)' % (name, W, ', '.join(args + (['@'] if compare else [])))
            if not rep:
                return done(Code(call + ';', ALL if compare else 0))
            if compare:
                return done(Code('REPZ(%s, %d)' % (call.replace('@', '@ | F_Z'), rep == 0xF3), ALL, 0, True))
            return done(Code('REP(%s)' % call))
        if 0x70 <= op < 0x80:
            u8()
            return done(Code('if (%s) %s' % (CC[op & 15], self.block(self.go(i.target, here))), 0, CC_FLAGS[op & 15]))
        if 0x80 <= op < 0x84:
            modrm()
            f = reg
            v = '0x%x' % (u16() if op == 0x81 else (s8() if op == 0x83 else u8()))
            if f == 7:
                return done(Code('cmp%d(%s, %s, @);' % (W, get(W), v), ALL))
            return done(Code(update(W, '%s%d(#, %s, @)' % (ALU[f], W, v)), ALL, C if f in (2, 3) else 0))
        if op in (0x84, 0x85):
            modrm()
            return done(Code('test%d(%s, %s, @);' % (W, get(W), regs[reg]), ALL))
        if op in (0x86, 0x87):
            modrm()
            if mod == 3:
                return done(Code('v = %s; %s = %s; %s = %sv;' % (regs[rm], regs[rm], regs[reg], regs[reg], '' if w else '(uint8_t)')))
            return done(Code('o = %s; v = rd%d(%s, o); wr%d(%s, o, %s); %s = %sv;' % (
                moff, W, mseg, W, mseg, regs[reg], regs[reg], '' if w else '(uint8_t)')))
        if op in (0x88, 0x89):
            modrm()
            return done(Code(put(W, regs[reg])))
        if op in (0x8A, 0x8B):
            modrm()
            return done(Code('%s = %s;' % (regs[reg], get(W))))
        if op == 0x8C:
            modrm()
            return done(Code(put(16, SR[reg & 3])))
        if op == 0x8E:
            modrm()
            if reg & 3 == 1:
                raise Untranslated('mov cs')
            return done(Code('%s = %s;' % (SR[reg & 3], get(16))))
        if op == 0x8D:
            modrm()
            need_mem()
            return done(Code('%s = %s;' % (R16[reg], moff)))
        if op == 0x8F:
            modrm()
            return done(Code('v = pop16(); ' + put(16, 'v')))
        if op == 0x90:
            return done(Code(';'))
        if op < 0x98 and op > 0x90:
            r = R16[op & 7]
            return done(Code('v = R.a.x; R.a.x = %s; %s = v;' % (r, r)))
        if op == 0x98:
            return done(Code('R.a.x = (uint16_t)(int8_t)R.a.b.l;'))
        if op == 0x99:
            return done(Code('R.d.x = R.a.x & 0x8000 ? 0xffff : 0;'))
        if op == 0x9A:
            p += 4
            return done(Code('push16(R.cs); push16(%s); %s' % (ip_next, self.go(i.target, here)), 0, ALL))
        if op == 0x9B:
            return done(Code(';'))
        if op == 0x9C:
            return done(Code('push16(flags_get());', 0, ALL))
        if op == 0x9D:
            return done(Code('flags_set(pop16());', ALL))
        if op == 0x9E:
            return done(Code('v = R.a.b.h; R.cf = v & 1; R.pf = v >> 2 & 1; R.af = v >> 4 & 1; R.zf = v >> 6 & 1; R.sf = v >> 7 & 1;', ALL & ~O))
        if op == 0x9F:
            return done(Code('R.a.b.h = (uint8_t)flags_get();', 0, ALL & ~O))
        if 0xA0 <= op < 0xA4:
            m = '%s, 0x%04x' % (seg or 'R.ds', u16())
            return done(Code('wr%d(%s, %s);' % (W, m, regs[0]) if op & 2 else '%s = rd%d(%s);' % (regs[0], W, m)))
        if op in (0xA8, 0xA9):
            return done(Code('test%d(%s, %s, @);' % (W, regs[0], imm(W)), ALL))
        if 0xB0 <= op < 0xC0:
            return done(Code('%s = 0x%x;' % (R16[op & 7], u16()) if op & 8 else '%s = 0x%x;' % (R8[op & 7], u8())))
        if op in (0xC0, 0xC1, 0xD0, 0xD1, 0xD2, 0xD3):
            modrm()
            f = SHIFT[reg]
            count = str(u8()) if op < 0xD0 else 'R.c.b.l' if op & 2 else '1'
            sets = C | O if reg < 4 else ALL
            return done(Code(update(W, '%s%d(#, %s, @)' % (f, W, count)), sets, C if reg in (2, 3) else 0, count != '1'))
        if op in (0xC2, 0xC3):
            n = u16() if op == 0xC2 else 0
            return done(Code('R.ip = pop16();%s goto D;' % (' R.sp += 0x%x;' % n if n else ''), 0, ALL))
        if op in (0xCA, 0xCB):
            n = u16() if op == 0xCA else 0
            return done(Code('R.ip = pop16(); R.cs = pop16();%s goto D;' % (' R.sp += 0x%x;' % n if n else ''), 0, ALL))
        if op == 0xCF:
            return done(Code('R.ip = pop16(); R.cs = pop16(); flags_set(pop16()); goto D;', ALL, 0))
        if op in (0xC4, 0xC5):
            modrm()
            need_mem()
            return done(Code('o = %s; v = rd16(%s, o); %s = rd16(%s, (uint16_t)(o + 2)); %s = v;' % (
                moff, mseg, 'R.es' if op == 0xC4 else 'R.ds', mseg, R16[reg])))
        if op in (0xC6, 0xC7):
            modrm()
            return done(Code(put(W, imm(W))))
        if op == 0xC8:
            n, level = u16(), u8()
            if level:
                raise Untranslated('enter with nesting level')
            return done(Code('push16(R.bp); R.bp = R.sp; R.sp -= 0x%x;' % n))
        if op == 0xC9:
            return done(Code('R.sp = R.bp; R.bp = pop16();'))
        if op in (0xCC, 0xCD):
            n = 3 if op == 0xCC else u8()
            return done(Code('cpu_int(0x%02x, %s); return;' % (n, ip_next), 0, ALL))
        if op == 0xCE:
            return done(Code('if (R.of) { cpu_int(4, %s); return; }' % ip_next, 0, ALL))
        if op == 0xD7:
            return done(Code('R.a.b.l = rd8(%s, (uint16_t)(R.b.x + R.a.b.l));' % (seg or 'R.ds')))
        if 0xE0 <= op < 0xE4:
            u8()
            cond = {0xE0: '--R.c.x && !R.zf', 0xE1: '--R.c.x && R.zf', 0xE2: '--R.c.x', 0xE3: '!R.c.x'}[op]
            return done(Code('if (%s) %s' % (cond, self.block(self.go(i.target, here))), 0, Z if op < 0xE2 else 0))
        if op in (0xE4, 0xE5, 0xEC, 0xED):
            port = '0x%02x' % u8() if op < 0xE8 else 'R.d.x'
            return done(Code('%s = io_in%d(%s);' % (regs[0], W, port)))
        if op in (0xE6, 0xE7, 0xEE, 0xEF):
            port = '0x%02x' % u8() if op < 0xE8 else 'R.d.x'
            return done(Code('io_out%d(%s, %s);' % (W, port, regs[0])))
        if op == 0xE8:
            u16()
            return done(Code('push16(%s); %s' % (ip_next, self.go(i.target, here)), 0, ALL))
        if op in (0xE9, 0xEB):
            p += 2 if op == 0xE9 else 1
            return done(Code(self.go(i.target, here), 0, ALL))
        if op == 0xEA:
            p += 4
            return done(Code(self.go(i.target, here), 0, ALL))
        if op == 0xF4:
            return done(Code('R.ip = %s; cpu_idle(); return;' % ip_next, 0, ALL))
        if op == 0xF5:
            return done(Code('R.cf ^= 1;', C, C))
        if op in (0xF6, 0xF7):
            modrm()
            if reg < 2:
                x = get(W)
                return done(Code('test%d(%s, %s, @);' % (W, x, imm(W)), ALL))
            if reg == 2:
                return done(Code(update(W, '(uint%d_t)~#' % W)))
            if reg == 3:
                return done(Code(update(W, 'neg%d(#, @)' % W), ALL))
            if reg < 6:
                return done(Code('%s%d(%s, @);' % ('imul' if reg == 5 else 'mul', W, get(W)), C | O))
            return done(Code(divide % ('%s%d(%s)' % ('idiv' if reg == 7 else 'div', W, get(W)), i.ip), 0, ALL))
        if op in (0xF8, 0xF9):
            return done(Code('R.cf = %d;' % (op & 1), C))
        if op == 0xFA:
            return done(Code('R.iF = 0;'))
        if op == 0xFB:
            return done(Code('op_sti();'))
        if op in (0xFC, 0xFD):
            return done(Code('R.df = %d;' % (op & 1)))
        if op in (0xFE, 0xFF):
            modrm()
            if reg < 2:
                return done(Code(update(W, '%s%d(#, @)' % ('dec' if reg else 'inc', W)), ALL & ~C))
            if op == 0xFE or reg == 7:
                raise Untranslated('undefined opcode')
            if reg == 6:
                return done(Code('push16(%s);' % get(16)))
            if reg == 2:
                return done(Code('v = %s; push16(%s); R.ip = v; goto D;' % (get(16), ip_next), 0, ALL))
            if reg == 4:
                return done(Code('R.ip = %s; goto D;' % get(16), 0, ALL))
            need_mem()
            load = 'o = %s; v = rd16(%s, o); o = rd16(%s, (uint16_t)(o + 2)); ' % (moff, mseg, mseg)
            push = 'push16(R.cs); push16(%s); ' % ip_next if reg == 3 else ''
            return done(Code(load + push + 'R.ip = v; R.cs = o; goto D;', 0, ALL))
        raise Untranslated('opcode %02x' % op)

    @staticmethod
    def block(statements):
        return statements if statements.count(';') == 1 else '{ %s }' % statements

    # ---- output ----------------------------------------------------------------------------------------------------
    def emit_block(self, k, here, following):
        """C text of the block at leader k. 'following' is the leader emitted next (None at the end of the chunk)."""
        block = self.blocks[k]
        out = ['L_%04x: LEAD(0x%04x, %d);' % (k[1], k[1], len(block))]
        if k in self.hooks:
            out.append('    R.ip = 0x%04x; if (%s() == HOOK_JUMP) { if (g_quit) return; goto D; }' % (k[1], self.hooks[k]))
        codes = []
        for i in block:
            try:
                codes.append(self.translate(i, here))
            except Untranslated as e:
                self.untranslated.append('%s: %s' % (i, e))
                codes.append(Code('R.ip = 0x%04x; fatal("untranslated instruction at %04x:%04x"); return;' % (
                    i.ip, i.seg + IMAGE_SEG, i.ip), 0, ALL))
        live = ALL
        for i, c in reversed(list(zip(block, codes))):
            need = c.sets & live
            live = live & ~c.kills | c.reads
            c.text = ' '.join(c.lines).replace('@', str(need))
        for i, c in zip(block, codes):
            out.append('    %-70s /* %04x %s */' % (c.text, i.ip, (i.mn + ' ' + i.cs.op_str).strip()))
        last = block[-1]
        if (last.seg, last.ip) not in self.cm.stops and last.next != following:
            out.append('    ' + self.go(last.next, here))
        return out

    def emit_chunk(self, n):
        keys = self.chunks[n]
        seg = keys[0][0]
        out = ['/* Generated by tools/recompile.py. Image segment %04x, %04x-%04x. */' % (seg, keys[0][1], keys[-1][1]), '#include "../ops.h"', '']
        for fn in sorted({self.hooks[k] for k in keys if k in self.hooks}):
            out.append('int %s(void);' % fn)
        out += ['void %s_chunk_%03d(void) {' % (self.version, n), '    uint16_t o, v; (void)o; (void)v;',
                'D:  if (R.cs != 0x%04x) return;' % (seg + IMAGE_SEG), '    switch (R.ip) {']
        cases = ['case 0x%04x: goto L_%04x;' % (k[1], k[1]) for k in keys]
        out += ['    ' + ' '.join(cases[j:j + 4]) for j in range(0, len(cases), 4)]
        out += ['    default: return;', '    }']
        for j, k in enumerate(keys):
            if k in self.cm.functions:
                out.append('/* ---- %04x:%04x ---- */' % k)
            out += self.emit_block(k, n, keys[j + 1] if j + 1 < len(keys) else None)
        out.append('}')
        return '\n'.join(out) + '\n'

    def emit_tables(self):
        order = sorted(self.leaders, key=lambda k: (k[0] * 16 + k[1], k[0]))
        rows = ['{0x%04x,0x%04x,%d,%d}' % (k[0] + IMAGE_SEG, k[1], len(self.blocks[k]), self.chunk_of[k]) for k in order]
        out = ['/* Generated by tools/recompile.py. */', '#include "cpu.h"', 'static const GenLeader leaders[] = {']
        out += ['    ' + ', '.join(rows[j:j + 6]) + ',' for j in range(0, len(rows), 6)]
        chunks = ['%s_chunk_%03d' % (self.version, n) for n in range(len(self.chunks))]
        out += ['};'] + ['void %s(void);' % c for c in chunks]
        out += ['static const GenChunk chunks[] = {', '    ' + ', '.join(chunks), '};']
        out += ['extern const HookEntry %s_hooks[];' % self.version, 'const GenProgram %s_program = {' % self.version]
        out += ['    "%s", "%s",' % (self.version, VERSIONS[self.version][1])]
        out += ['    leaders, %d, chunks, %s_hooks, %d' % (len(rows), self.version, len(self.hooks)), '};']
        return '\n'.join(out) + '\n'

    def emit_hooks(self):
        out = ['/* Generated by tools/recompile.py from tools/hooks.py. */', '#include "cpu.h"']
        out += ['int %s(void);' % fn for fn in sorted(set(self.hooks.values()))]
        out += ['const HookEntry %s_hooks[] = {' % self.version]
        for k, fn in sorted(self.hooks.items()):
            code = self.img[k[0] * 16 + k[1]:][:4]              # after relocation, to recognise the program in memory
            out.append('    {0x%04x, 0x%04x, %s, "%s", {%s}},' % (k[0] + IMAGE_SEG, k[1], fn, fn, ', '.join('0x%02x' % b for b in code)))
        out += ['    {0}', '};']
        return '\n'.join(out) + '\n'

    def write(self, folder):
        os.makedirs(folder, exist_ok=True)
        files = {'chunk_%03d.c' % n: self.emit_chunk(n) for n in range(len(self.chunks))}
        files['tables.c'] = self.emit_tables()
        files['hooks_table.c'] = self.emit_hooks()
        files['untranslated.txt'] = ''.join(u + '\n' for u in self.untranslated)
        for name in os.listdir(folder):
            if name.startswith('chunk_') and name.endswith('.c') and name not in files:
                os.remove(os.path.join(folder, name))
        write_files(folder, files)

    def statistics(self):
        return self.version + ': instructions %d, leaders %d, chunks %d, hooks %d, untranslated instructions %d' % (
            len(self.insns), len(self.leaders), len(self.chunks), len(self.hooks), len(self.untranslated))


def write_files(folder, files):
    for name, text in files.items():                        # unchanged files keep their time stamp: no rebuild
        path = os.path.join(folder, name)
        if not os.path.exists(path) or open(path, encoding='utf-8').read() != text:
            with open(path, 'w', encoding='utf-8', newline='\n') as f:
                f.write(text)


def write_list(folder):
    """programs.c: every version that has been translated into this folder"""
    have = [v for v in VERSIONS if os.path.exists(os.path.join(folder, v, 'tables.c'))]
    out = ['/* Generated by tools/recompile.py. */', '#include "cpu.h"'] + ['extern const GenProgram %s_program;' % v for v in have]
    out += ['const GenProgram *const gen_programs[] = { %sNULL };' % ''.join('&%s_program, ' % v for v in have)]
    with open(os.path.join(HERE, 'gen_ops.h'), encoding='utf-8') as f:
        write_files(folder, {'programs.c': '\n'.join(out) + '\n', 'ops.h': f.read()})


def main():
    from hooks import HOOKS
    folder = next((a[6:] for a in sys.argv[1:] if a.startswith('--out=')), os.path.join(ROOT, 'gen'))
    asked = [a for a in sys.argv[1:] if not a.startswith('--')] or [v for v in VERSIONS if os.path.exists(exe_of(v))]
    for a in asked:
        exe = exe_of(a) if a in VERSIONS else a
        version = version_of(exe)
        if not version:
            raise SystemExit('%s is no known release; its SHA-256 is not in tools/versions.py' % exe)
        t = Translator(version, exe, HOOKS[version])
        t.write(os.path.join(folder, version))
        print(t.statistics())
    write_list(folder)


if __name__ == '__main__':
    main()
