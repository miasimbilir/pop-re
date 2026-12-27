#!/usr/bin/env python3
"""Pictures of every page of the menus and of the translated game, in every language and with every kind of input device, and contact sheets of them.

  py -3 tests/screens.py [options]          -> <out>/<lang>_<device>_<scene>_<screen>.png (320x200), for the scenes of SHEET also 640x480 (final_...)
  --lang en,tr,..   default: all of lang/languages.txt        --device keyboard,xbox,playstation,nintendo   default: keyboard
  --scene a,b,..    default: all                              --sheet   makes <out>/sheet_<lang>.png, the most important screens of a language
  --version v11   another release of the game (default v10)
  --exe, --game, --out (default runs/screens), --jobs (default 5), --engine interp
"""
import argparse
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from versions import VERSIONS, exe_of
KEYS = dict(ok='enter', back='esc', up='up', down='down', left='left', right='right', menu='esc', any='space')
PAD = dict(ok='pad:a', back='pad:b', up='pad:dpup', down='pad:dpdown', left='pad:dpleft', right='pad:dpright', menu='pad:start', any='pad:a')


class Script:
    """Input steps and the moments of the pictures; every press takes 300 ms of the clock t."""
    def __init__(self, device):
        self.names, self.pad = PAD if device != 'keyboard' else KEYS, device != 'keyboard'
        self.t, self.lines, self.shots = 5600, ['500 down pad:attach'] if self.pad else [], {}

    def press(self, *what):
        for w in what:
            if isinstance(w, tuple):                    # ('name of the picture',)
                self.shots[self.t] = w[0]
                self.t += 100
            elif isinstance(w, int):
                self.t += w
            elif '=' in w:
                self.lines.append('%d poke %s' % (self.t, w))
            else:
                self.lines.append('%d press %s' % (self.t, self.names.get(w, w)))
                self.t += 300

    def hold(self, key, start, end):
        key = self.names[key]
        self.lines += ['%d down %s' % (self.t + start, key), '%d up %s' % (self.t + end, key)]


DIE = ('HP=0000', 'HP_DELTA=ffff')           # names of src/ui/addresses.h
SAND = ('any', 'ok', 'down', 'down', 'ok', 'ok', 6000)          # a run in Hourglass mode


def intro(s):
    for ms, name in ((6000, 'presents'), (9500, 'author'), (22000, 'title'), (31000, 'story1'), (99000, 'story2'), (112000, 'credits')):
        s.shots[ms] = name
    s.t = 112000


def menus(s):
    s.press('any', ('main',), 'ok', ('modes',), 'down', 'down', 'ok', ('warning_hourglass',), 'back', 'down', ('modes_last',), 'ok', ('warning_onelife',), 'back', 'back')
    s.press('down', 'ok', 'down', ('options_screen',), 'down', ('options_picture',), 'right', ('options_smooth',), 'right', ('options_crt',), 'right', 'down', ('options_light',), 'down', ('options_volume',))
    s.press('down', ('options_sand',), 'right', 'right', ('options_sand_off',), 'right', 'down', ('options_rumble',), 'right', ('options_rumble_off',), 'right', 'down', ('options_controls',), 'ok', ('controls',), 'back')
    s.press('down', ('options_back',), 'ok', 'down', 'ok', ('scores',), 'back', 'down', 'down', ('main_link',), 'ok')


def scores_empty(s):
    s.press('any', 'down', 'down', 'ok', ('scores_empty',))


def modern(s):              # with a saved game: every state of the pause menu
    s.press('any', ('main_saved',), 'up', ('main_saved_new',), 'ok', 'ok', 5000, 'menu', ('pause',), 'down', ('pause_too_early',), 'down', ('pause_restart',), 'down', 'ok', ('options_run',), 'up', 'up', 'ok', ('controls_run',), 'back', 'down', 'down', 'down')
    s.press('down', 'down', 'down', 'down', ('options_run_sand',), 'back', 'down', 'ok', ('leave_saved',), 'back', 'down', 'ok', 'down', ('exit_saved',), 'back', 'back', 1000)
    s.press('NEXT_LEVEL=0003', 6000, 'menu', 'down', ('pause_can_save',), 'ok', 1500, ('pause_saved',))


def modern_last(s):         # the saved game has less than a minute left; a pause in a cutscene: nothing can be saved
    s.press('any', ('main_last',), 'up', 'ok', 'ok', 5000, 'menu', 'up', 'up', 'ok', ('leave_last',), 'back', 'back', 1000, 'NEXT_LEVEL=0002', 3500, 'menu', 'down', ('pause_not_now',))


def save_failed(s):
    s.press('any', 'ok', 'ok', 5000, 'NEXT_LEVEL=0003', 6000, 'menu', 'down', 'ok', 1500, ('pause_failed',))


def classic(s):
    s.press('any', 'ok', 'down', 'ok', 5000, 'menu', ('pause_classic',), 'down', ('pause_classic_restart',), 'down', 'down', 'ok', ('leave_lost',))


def hourglass(s):
    s.press(*SAND, 'menu', ('pause_sand',), 'down', 'down', 'ok', ('leave_sand',), 'back', 'up', 'ok', 'up', 'up', 'up', 'up', 'left', ('options_no_sand',), 'back', ('pause_no_sand',))


def languages(s):           # every value of the language row; the page follows at once
    s.press('any', 'down', 'ok')
    for i in range(9):
        s.press('right', ('choice%d' % i,))


def one_life(s):
    s.press('any', 'ok', 'down', 'down', 'down', 'ok', 'ok', 6000, 'NEXT_LEVEL=000a', 6000, *DIE, 12000, ('card_lost',))


def dead(s):                # the messages of the game: level, time left, press a button
    s.press('any', 'ok', 'ok', 900, ('level',), 6000, 'pad:y' if s.pad else 'space', 200, ('time_left',), 2000, *DIE, 9000, ('press_button',))


def won(s):
    s.press('any', 'ok', 'ok', 4000, 'NEXT_LEVEL=000e', 4000)
    s.hold('right', 0, 1800)
    s.hold('left', 3200, 20000)
    s.t += 40000
    s.press(('ending',), 30000, *(['ok', 'up', 'ok', 'up'] if s.pad else 'test'), ('name',), 'menu' if s.pad else 'ok', 3000, ('card_won',))


SCENES = (intro, menus, languages, scores_empty, modern, modern_last, save_failed, classic, hourglass, one_life, dead, won)
# The screens of a contact sheet: device, scene, screen
SHEET = [('keyboard', a, b) for a, b in (
    ('intro', 'presents'), ('intro', 'story1'), ('menus', 'main'), ('modern', 'main_saved'), ('menus', 'modes'),
    ('menus', 'warning_hourglass'), ('menus', 'warning_onelife'), ('modern', 'options_run'), ('menus', 'controls'), ('menus', 'scores'),
    ('modern', 'pause_too_early'), ('modern', 'pause_saved'), ('modern', 'leave_saved'), ('hourglass', 'pause_sand'), ('hourglass', 'leave_sand'),
    ('dead', 'press_button'), ('won', 'ending'), ('won', 'name'), ('won', 'card_won'), ('one_life', 'card_lost'))]
SHEET += [(d, a, b) for d, row in (('xbox', 'options_volume'), ('playstation', 'main_link'))
          for a, b in (('modern', 'main_saved'), ('menus', 'controls'), ('menus', row), ('modern', 'pause_saved'), ('won', 'name'))]


def run(a, lang, device, scene):
    s, name = Script(device), '%s_%s_%s' % (lang, device, scene.__name__)
    scene(s)
    work = os.path.join(a.out, 'work', name)
    shutil.rmtree(work, ignore_errors=True)
    saves = os.path.join(work, 'data', 'saves')
    os.makedirs(saves)
    with open(os.path.join(saves, 'settings.ini'), 'w') as f:       # not POP_SET_language: that would hold the language row
        f.write('language=%s\n' % lang)
    if scene in (menus, modern):
        with open(os.path.join(saves, 'PRINCE.HOF'), 'wb') as f:
            f.write(struct.pack('<H', 6) + b''.join(n.encode().ljust(25, b'\0') + struct.pack('<HH', m, t) for n, m, t in (
                ('Scheherazade the Storyte', 42, 300), ('Ali Baba', 31, 12), ('Sindbad', 25, 700), ('Aladdin', 18, 400), ('Morgiana', 9, 100), ('Dunyazade', 3, 5))))
        with open(os.path.join(saves, 'records.ini'), 'w') as f:
            f.write('best_modern=1834\nbest_classic=2411\nbest_hourglass=3599\n')
    if scene in (modern, modern_last):
        with open(os.path.join(saves, 'PRINCE.SAV'), 'wb') as f:
            f.write(struct.pack('<HHHH', 38 if scene is modern else 1, 300, 12 if scene is modern else 5, 4))
    if scene is save_failed:
        os.makedirs(os.path.join(saves, 'PRINCE.SAV'))          # a folder of that name: the file cannot be written
    with open(os.path.join(work, 'input.txt'), 'w') as f:
        f.write('\n'.join(s.lines) + '\n')
    env = {k: v for k, v in os.environ.items() if not k.startswith('POP_')}
    env.update(POP_AUTO='1', POP_GAME=a.game, POP_DATA=os.path.join(work, 'data'), POP_INPUT=os.path.join(work, 'input.txt'), POP_DURATION=str(s.t + 200), POP_SET_ui='1',
               POP_CAPTURE=os.path.join(work, 'pictures'), POP_CAPTURE_AT=','.join(map(str, s.shots)), POP_PAD_STYLE=device if s.pad else '')
    if any(x[:2] == (device, scene.__name__) for x in SHEET):
        env['POP_CAPTURE_FINAL'] = '640x480'
    if a.engine:
        env['POP_ENGINE'] = a.engine
    with open(os.path.join(work, 'output.txt'), 'w') as out:
        code = subprocess.run([a.exe], cwd=ROOT, env=env, stdout=out, stderr=out, timeout=600).returncode
    if scene is menus and 'link: https://' not in open(os.path.join(work, 'output.txt'), errors='replace').read():
        code = 'the link was not opened'
    found = 0
    for ms, shot in s.shots.items():
        for kind in ('frame', 'final'):
            p = os.path.join(work, 'pictures', '%s_%06d.png' % (kind, ms))
            if os.path.exists(p):
                shutil.copy(p, os.path.join(a.out, '%s%s_%s.png' % ('final_' if kind == 'final' else '', name, shot)))
                found += kind == 'frame'
    return name, code, found, len(s.shots)


def paste(files, out, columns, size, gap=8):
    from PIL import Image
    w, h = size
    sheet = Image.new('RGB', (columns * (w + gap) + gap, (len(files) + columns - 1) // columns * (h + gap) + gap), (90, 90, 90))
    for i, p in enumerate(files):
        with Image.open(p) as im:
            im = im.convert('RGB')
            sheet.paste(im if im.size == size else im.resize(size, Image.NEAREST), (gap + i % columns * (w + gap), gap + i // columns * (h + gap)))
    sheet.save(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name, default in (('exe', 'build/Release/pop-re.exe'), ('out', 'runs/screens')):
        ap.add_argument('--' + name, default=os.path.join(ROOT, *default.split('/')))
    ap.add_argument('--version', default='v10', choices=VERSIONS)
    ap.add_argument('--game')
    ap.add_argument('--lang')
    ap.add_argument('--device', default='keyboard')
    ap.add_argument('--scene')
    ap.add_argument('--engine')
    ap.add_argument('--jobs', type=int, default=5)
    ap.add_argument('--sheet', action='store_true')
    a = ap.parse_args()
    a.exe, a.game, a.out = map(os.path.abspath, (a.exe, a.game or os.path.dirname(exe_of(a.version)), a.out))
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(ROOT, 'lang', 'languages.txt'), encoding='utf-8') as f:
        langs = [line.split('=')[0].strip() for line in f if '=' in line and not line.startswith('#')]
    langs = a.lang.split(',') if a.lang else langs
    jobs = [(a, lang, d, s) for lang in langs for d in a.device.split(',') for s in SCENES if not a.scene or s.__name__ in a.scene.split(',')]
    if a.sheet:
        jobs = [(a, lang, d, s) for lang in langs for d, name in dict.fromkeys(x[:2] for x in SHEET) for s in SCENES if s.__name__ == name]
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for name, code, found, wanted in pool.map(lambda j: run(*j), jobs):
            if code or found != wanted:
                bad = 1
                print('PROBLEM %s: exit code %s; %d of %d pictures' % (name, code, found, wanted))
    print('%d runs' % len(jobs))
    if a.sheet:
        for lang in langs:
            paste([os.path.join(a.out, 'final_%s_%s_%s_%s.png' % (lang, *x)) for x in SHEET], os.path.join(a.out, 'sheet_%s.png' % lang), 5, (640, 480))
    return bad


if __name__ == '__main__':
    sys.exit(main())
