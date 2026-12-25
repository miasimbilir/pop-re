#!/usr/bin/env python3
"""Runs the game twice, interpreted and translated, with the same input and compares the state logs (one line per 50 virtual ms:
registers, flags, checksums of memory, video memory and palette). Exit code 0 = identical, 1 = different or untranslated code met inside
the program (code that the game loads at run time, the sound drivers of 1.4, always runs on the interpreter), 2 = could not run.

  py -3 tests/compare_engines.py [options] [input script ...]      default: every tests/input/*.txt and tests/scripts/*.txt,
                                                                  but not the ones that belong to another release (v13_fight.txt)
  --duration <ms>   virtual time per script (default: "# duration <ms>" in the script, else 60000)
  --monkey <n>      n more scripts with random keys (--seed for others); they go through the levels with the "megahit" cheat keys;
                    with --set ui=1 also through the menus, a mode after the other
  --bisect          after a difference: find the first block that behaves differently (needs --trace-exe)
  --against <exe>   compare two programs instead of two engines, e.g. one built from code that was translated without hooks; that one shows the
                    game of 1990, so add --set ui=0 --set language=en (some scripts choose Turkish)
  --set <k>=<v>     a setting for every script
  --version v11     another release of the game (default v10)
  --exe, --trace-exe, --game, --out   programs, game folder, output folder (default runs/compare)
A script may contain "# args <DOS command line>" (megahit becomes the cheat word of the release) and "# set <key>=<value> ..." (settings, e.g. ui=1)."""
import argparse
import concurrent.futures
import os
import random
import re
import subprocess
import sys
import tempfile
import time

ENGINES = ('interp', 'gen')
CHEAT = {'v13': 'improved', 'v14': 'improved'}          # the word that takes the place of "megahit"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import forms
from versions import VERSIONS, exe_of


def script_options(path):
    text = open(path, encoding='utf-8').read() if path else ''
    return {k: v.strip() for k, v in re.findall(r'^#\s*(duration|args|set)\s+(.*)$', text, re.M)}


def run(a, exe, engine, script, duration, folder, extra=None):
    """Runs the program with a fresh data folder; returns (exit code, seconds). engine = a name for the files; 'interp' selects the interpreter."""
    env = {k: v for k, v in os.environ.items() if not k.startswith('POP_')}
    env.update(POP_AUTO='1', POP_GAME=a.game, POP_DURATION=str(duration),
               POP_ARGS=script_options(script).get('args', '').replace('megahit', CHEAT.get(a.version, 'megahit')))
    env.update(('POP_SET_' + k, v) for k, v in (kv.split('=', 1) for kv in script_options(script).get('set', '').split() + a.set))
    env.update(extra or {})
    if script:
        env['POP_INPUT'] = script
    if engine == 'interp':
        env['POP_ENGINE'] = 'interp'
    t = time.time()
    with open(os.path.join(folder, engine + '-output.txt'), 'w') as out, tempfile.TemporaryDirectory(prefix=engine + '-data-', dir=folder) as data:
        env['POP_DATA'] = data
        try:
            r = subprocess.run([exe], cwd=ROOT, env=env, stdout=out, stderr=out, timeout=a.timeout).returncode
        except subprocess.TimeoutExpired:
            r = 'timeout'
    return r, time.time() - t


def run_both(a, exes, names, script, duration, folder, extra):
    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        return list(pool.map(lambda i: run(a, exes[i], names[i], script, duration, folder, extra[i]), (0, 1)))


def first_difference(p, q):
    """(line number, last equal line, line of p, line of q), or None"""
    last, n = '', 0
    with open(p) as f, open(q) as g:
        while True:
            x, y = f.readline(), g.readline()
            n += 1
            if x != y:
                return n, last, x.strip(), y.strip()
            if not x:
                return None
            last = x.strip()


def changed_fields(x, y):
    a, b = (dict(re.findall(r'(\w+)=(\w+)', s)) for s in (x, y))
    return ', '.join('%s %s/%s' % (k, a[k], b.get(k)) for k in a if a[k] != b.get(k)) or 'position'


def engine_line(folder, engine):
    text = open(os.path.join(folder, engine + '-output.txt'), errors='replace').read()
    fallbacks = sorted(set(re.findall(r'interp fallback at (\S+)', text)))
    m = re.search(r'engine: (.*)', text)
    return m.group(1).strip() if m else '?', fallbacks


def bisect(a, script, folder, last, line):
    """Both engines again with a line per block (registers and a hash of the whole memory) between the last equal state and the first different one."""
    start = int(last.split()[1]) if last else 0
    end = int(line.split()[1]) if line else start + 1000000
    logs = [os.path.join(folder, 'trace-%s.txt' % e) for e in ENGINES]
    for hash_every in (100, 1):         # hashing is slow: find the neighbourhood first
        extra = [dict(POP_TRACE=log, POP_TRACE_FROM=str(start), POP_TRACE_TO=str(end), POP_TRACE_MEM=str(hash_every)) for log in logs]
        for engine, (r, s) in zip(ENGINES, run_both(a, [a.trace_exe] * 2, ENGINES, script, 10 ** 7, folder, extra)):
            print('  bisect: %s traced from icount %d to %d (exit %s, %.0f s)' % (engine, start, end, r, s))
        d = first_difference(*logs)
        if not d:
            print('  bisect: the traces are equal: the difference depends on where the engines poll')
            return
        if hash_every > 1:
            with open(logs[0]) as f:
                times = [int(line.split()[0]) for _, line in zip(range(d[0]), f)]
            start, end = times[max(0, (d[0] - 1) // hash_every - 1) * hash_every] if times else start, times[-1] + 100 if times else end
    n, last, x, y = d
    where = last.split()[1] if last else '?'
    print('  FIRST DIFFERENT BLOCK: %s (trace line %d; %s)' % (where, n, changed_fields(x, y)))
    print('    before: %s\n    interp: %s\n    gen:    %s' % (last, x, y))
    if last:
        forms.print_block(where, os.path.join(ROOT, 'gen', a.version), forms.exe_of(a.version))


def monkey_script(path, seed, duration, ui):
    """Random keys: start a game, then walk, jump, fight; now and then Shift+L (next level, needs megahit) and keys for the menus."""
    r = random.Random(seed)
    t, out = 3000, ['# random keys, seed %d' % seed, '# args megahit', '# duration %d' % duration, '2000 press space', '2600 press space']
    if ui:
        mode = seed % 4
        out += ['%d press %s' % (3200 + 300 * i, k) for i, k in enumerate(['down'] * mode + ['enter'] * (1 + mode // 2))]
        t = 6000
    keys = ['left', 'right', 'up', 'down', 'shift', 'shift+left', 'shift+right', 'left+up', 'right+up', 'space']
    weights = [8, 12, 5, 4, 6, 4, 4, 3, 5, 1]
    while t < duration:
        k = r.choices(keys, weights)[0]
        hold = r.choice([60, 120, 300, 700, 1500])
        out += ['%d down %s' % (t, k), '%d up %s' % (t + hold, k)]
        t += hold + r.choice([0, 30, 200, 600])
        if r.random() < 0.03:
            out.append('%d press shift+l' % (t + 20))
            t += 1500
        elif r.random() < 0.01:
            out.append('%d press ctrl+a' % (t + 20))
            t += 1500
        elif ui and r.random() < 0.12:
            for k in ['away' if r.random() < 0.1 else r.choice(['esc', 'esc', 'ctrl+r', 'ctrl+g', 'enter'])] + r.choices(['up', 'down', 'left', 'right', 'enter', 'esc'], [4, 8, 2, 2, 7, 3], k=r.randrange(8)):
                t += r.choice([60, 150, 400, 900, 3000])
                out.append('%d press %s' % (t, k))
    open(path, 'w', newline='\n').write('\n'.join(out) + '\n')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('scripts', nargs='*')
    ap.add_argument('--duration', type=int)
    ap.add_argument('--monkey', type=int, default=0)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--bisect', action='store_true')
    ap.add_argument('--against')
    ap.add_argument('--set', action='append', default=[])
    ap.add_argument('--exe', default=os.path.join(ROOT, 'build', 'Release', 'pop-re.exe'))
    ap.add_argument('--trace-exe', default=os.path.join(ROOT, 'build-tests', 'x64', 'Release', 'poptrace.exe'))
    ap.add_argument('--version', default='v10', choices=VERSIONS)
    ap.add_argument('--game')
    ap.add_argument('--out', default=os.path.join(ROOT, 'runs', 'compare'))
    ap.add_argument('--timeout', type=int, default=900)
    a = ap.parse_args()
    a.game = a.game or os.path.dirname(exe_of(a.version))
    a.exe, a.trace_exe, a.game, a.out = map(os.path.abspath, (a.exe, a.trace_exe, a.game, a.out))
    if not os.path.isfile(a.exe) or not os.path.isdir(a.game):
        print('compare_engines: %s or %s is missing' % (a.exe, a.game))
        return 2
    names, exes = ENGINES, [a.exe] * 2
    if a.against:
        names, exes = ('other', 'this'), [os.path.abspath(a.against), a.exe]
        a.bisect = False
    os.makedirs(a.out, exist_ok=True)
    folders_in = [os.path.join(ROOT, 'tests', d) for d in ('input', 'scripts')]
    scripts = [os.path.abspath(s) for s in a.scripts]
    if not scripts and not a.monkey:
        others = tuple(v + '_' for v in VERSIONS if v != a.version)
        scripts = [os.path.join(d, f) for d in folders_in if os.path.isdir(d) for f in sorted(os.listdir(d)) if f.endswith('.txt') and not f.startswith(others)]
    for i in range(a.monkey):
        p = os.path.join(a.out, 'monkey-%d.txt' % (a.seed + i))
        monkey_script(p, a.seed + i, a.duration or 120000, 'ui=1' in a.set)
        scripts.append(p)
    result, all_fallbacks = 0, set()
    for s in scripts:
        name = os.path.splitext(os.path.basename(s))[0]
        folder = os.path.join(a.out, name)
        os.makedirs(folder, exist_ok=True)
        duration = a.duration or int(script_options(s).get('duration', 60000))
        logs = [os.path.join(folder, e + '.txt') for e in names]
        for log in logs:
            open(log, 'w').close()
        results = run_both(a, exes, names, s, duration, folder, [dict(POP_HASHLOG=log) for log in logs])
        codes = [r for r, _ in results]
        used, fallbacks = engine_line(folder, names[1])
        all_fallbacks.update(fallbacks)
        d = first_difference(*logs)
        lines = sum(1 for _ in open(logs[0]))
        bad = d or codes[0] != codes[1] or codes[0] != 0 or lines == 0 or used != 'translated code'
        print('%-9s %s: %d states, exit codes %s/%s, %s%s' % ('DIFFERENT' if d else 'PROBLEM' if bad else 'same', name, lines, codes[0], codes[1], ', '.join('%s %.1f s' % (e, t) for e, (_, t) in zip(names, results)),
                                                              '' if used == 'translated code' else '; SECOND ENGINE WAS: ' + used))
        if d:
            print('  first difference in line %d (%s)\n    equal:  %s\n    %-7s %s\n    %-7s %s' % (d[0], changed_fields(d[2], d[3]), d[1], names[0] + ':', d[2], names[1] + ':', d[3]))
            if a.bisect:
                if os.path.isfile(a.trace_exe):
                    bisect(a, s, folder, d[1], d[2] or d[3])
                else:
                    print('  no %s: run tests/run.sh once' % a.trace_exe)
        if bad:
            result = 1
        sys.stdout.flush()
    size = len(forms.load_image(exe_of(a.version)))
    inside = {f for f in all_fallbacks if ':' in f and int(f[:4], 16) * 16 + int(f[5:9], 16) < size}
    if inside:
        print('MISSED CODE: untranslated entry points inside the program: ' + ' '.join(sorted(inside)))
        result = 1
    if all_fallbacks - inside:
        print('%d entry points in code loaded at run time (interpreted), segments %s' % (len(all_fallbacks - inside), ' '.join(sorted({f[:4] for f in all_fallbacks - inside}))))
    return result


if __name__ == '__main__':
    sys.exit(main())
