#!/usr/bin/env python3
"""The texts in lang/ -> src/ui/lang_data.c. Run by every build.

  make_lang.py                            write the C file (only when something changed); problems are printed as warnings
  make_lang.py check [PRINCE.EXE [-v]]    exit code 1 with any problem; with the player's program also measures every text (-v prints all widths)
  make_lang.py width PRINCE.EXE <text>..  pixels in the menu font and in the large and small type of the story pages

lang/languages.txt: "code = own name", English first; then per language ui_<code>.txt (menus) and, but for English, game_<code>.txt (the game's
own texts). Text files: UTF-8, "key = text", "#" at the beginning of a line = comment, "|" = line break, {1} {2} ... = values, any order.
In a game file a line "#@ <width>x<lines> [status]" before a key names the box; status = bottom line: nothing below the base line is visible.
Reported for every language: duplicate, missing, unknown and unused keys, other {n} than in the reference (English menus; the first
game file), letters that src/ui/font.c or src/hooks/text_story.c does not have, texts wider or longer than their place.
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
OUT = os.path.join(ROOT, 'src', 'ui', 'lang_data.c')
problems = []

# Room for one line of a menu text in pixels, some air on both sides included (src/ui/menu.c, menu_draw.c); the first pattern that fits counts.
# Between the pillars of the main menu are 160 pixels, in the small carpets 207, on a framed page 290. The two swords beside a chosen line take 64
# and at best 5 more on each side.
ROOM = [(re.compile(p), w) for p, w in (
    (r'new_game|continue|options|controls|scores|quit', 88), (r'saved_game.*', 154), (r'title_(leave|pause|running)|saved_stays.*|lost', 190), (r'title_.*', 190),
    (r'save_.*|saved|restart_info', 190), (r'.*_info|.*_warning|no_scores', 268),
    (r'resume|go_on|save|restart|main_menu|exit|ready|not_ready|stay|leave', 120), (r'language|full_screen|picture|volume|sand|rumble', 103),
    (r'language_auto|picture_.*|sand_auto|on|off', 94), (r'level', 66), (r'modern|classic|hourglass|one_life', 110), (r'time_left', 216))]
NAME_ROOM = 74                                                      # the names of the languages stand in the same column as the other values and have a flag beside them (20)
# Texts that stand side by side: keys, room for all of them together without the space between them
TOGETHER = [(('title_best', 'time_used'), 204), (('card_best', 'card_record'), 166), (('card_reached', 'level'), 166),
            *[(('card_mode', m), 166) for m in ('modern', 'classic', 'hourglass', 'one_life')],
            (('name_letter', 'name_next', 'name_back', 'name_done'), 200)]
CONTROLS_ROOM, CONTROLS_GAP, PAD_BUTTONS = 282, 12, 35              # the three columns of the controls page
KEY_CAP, KEY_GAP, ARROWS = 6, 2, 24                                 # a key cap is so much wider than its text (src/ui/buttons.c); two arrow keys
HINT_GAP, HINTS_GAP = 4, 7                                          # the line at the foot of a page: between key and text, between hints
FEET_ROOM, PANEL_ROOM, HINTS_ROOM = 136, 192, 280                   # that line in the main menu, in the small carpets, on a framed page
VALUES = {'{1}': '12', '{2}': '44', '{3}': '44'}                    # as wide as they get


def warn(text):
    problems.append(text)


def source(*path):
    with open(os.path.join(ROOT, 'src', *path), encoding='utf-8') as f:
        return f.read()


def read(name):
    """{key: text}, {key: box}; a missing file is reported and empty"""
    texts, boxes, box = {}, {}, None
    try:
        with open(os.path.join(ROOT, 'lang', name), encoding='utf-8-sig') as f:
            lines = f.read().splitlines()
    except FileNotFoundError:
        warn('lang/%s: missing' % name)
        return texts, boxes
    for n, line in enumerate(lines, 1):
        where = 'lang/%s:%d' % (name, n)
        if line.startswith('#@'):
            box = line[2:].split()
        if not line.strip() or line.startswith('#'):
            continue
        key, eq, text = (s.strip() for s in line.partition('='))
        if not eq or not re.fullmatch(r'[A-Za-z0-9_.\-]+', key):
            warn('%s: not "key = text": %s' % (where, line))
            continue
        if key in texts:
            warn('%s: duplicate key %s' % (where, key))
        texts[key] = text
        if box:
            boxes[key], box = box, None
    return texts, boxes


def compare(name, ref, texts):
    for key in ref:
        if key not in texts:
            warn('lang/%s: %s is missing' % (name, key))
        elif set(re.findall(r'\{\d\}', ref[key])) != set(re.findall(r'\{\d\}', texts[key])):
            warn('lang/%s: %s has other values {n} than the reference' % (name, key))
    for key in texts:
        if key not in ref:
            warn('lang/%s: %s is not in the reference file' % (name, key))


# ---- the letters, read from the C sources
class MenuFont:
    """widths and what is below the base line; the built-in glyphs only with the player's program"""
    def __init__(self):
        self.own, self.bottom, self.built_in = {}, {}, {}
        src = source('ui', 'font.c')
        for ch, kind, rows in re.findall(r'\{ 0x([0-9A-F]{4}), (LETTER|BOTTOM|SIGN), "([#. ]+)" \}', src):
            rows = rows.split()
            if len(rows) != 10 or len({len(r) for r in rows}) != 1:
                warn('src/ui/font.c: U+%s does not have 10 rows of the same length' % ch)
            (self.bottom if kind == 'BOTTOM' else self.own)[chr(int(ch, 16))] = len(rows[0]), '#' in rows[8] + rows[9]
        self.same = {chr(int(ch, 16)): c[-1] for ch, c in re.findall(r"\{ 0x([0-9A-F]{4}), '(\\?.)' \}", src)}

    def load(self, exe):
        with open(exe, 'rb') as f:
            d = f.read()
        b = d[int.from_bytes(d[8:10], 'little') * 16 + 0x1A130:]
        u16 = lambda o: b[o] | b[o + 1] << 8   # noqa: E731
        if b[:4] != b'\x20\x83\x07\x00':
            sys.exit('%s: no font at the expected place' % exe)
        self.built_in = {chr(0x20 + i): (u16(u16(10 + 2 * i) + 2), u16(u16(10 + 2 * i)) > 7) for i in range(100)}

    def knows(self, c):
        return c in self.own or ' ' <= self.same.get(c, c) < '\x7f'

    def glyph(self, c, bottom=False):
        return bottom and self.bottom.get(c) or self.own.get(c) or self.built_in.get(self.same.get(c, c), (6, False))

    def width(self, s):
        return sum(self.glyph(c)[0] + 1 for c in s) - 1


class StoryType:
    """the two serif types of text_story.c: (width, top row relative to the base line) of a letter"""
    def __init__(self):
        src = source('hooks', 'text_story.c')
        cut = lambda start: src[src.index(start):src.index('\n};', src.index(start))]   # noqa: E731
        code = lambda s: chr(int(s, 16)) if s.startswith('0x') else s[-2]    # noqa: E731
        self.g = {}
        for t in ('LARGE', 'SMALL'):
            for ch, w, top in re.findall(r"\{ ('\\?.'), \d+, \d+, \d+, (\d+), \d+, (-?\d+) \}", cut('Box %s_BOXES' % t)):
                self.g[t, code(ch)] = int(w), int(top)
        marks = {}
        for t, ch, top, rows in re.findall(r"\{ (LARGE|SMALL), ('\\?.'|0x\w+|[A-Z]+), (-?\d+), \"([#. ]+)\" \}", cut('DRAWN[] = {')):
            rows = rows.split()
            if len({len(r) for r in rows}) != 1:
                warn('src/hooks/text_story.c: the rows of %s %s have different lengths' % (t, ch))
            if ch[0] != "'" and ch.isupper():
                marks[t, ch] = len(rows[0]), len(rows)
            else:
                self.g[t, code(ch)] = len(rows[0]), int(top)
        for t in ('LARGE', 'SMALL'):
            self.g[t, 'ı'] = self.g[t, 'i'][0], -6 if t == 'LARGE' else -5
        self.g['LARGE', 'C'] = self.g['LARGE', 'G']
        for t, ch, base, dx in re.findall(r"\{ (LARGE|SMALL), ('.'|0x\w+), ('.'), -?\d+, -?\d+, (\d+|MIRRORED) \}", cut('PARTS[] = {')):
            w, top = self.g[t, code(base)]
            old = self.g.get((t, code(ch)), (0, top))
            self.g[t, code(ch)] = max(old[0], w + int(dx.replace('MIRRORED', '0'))), old[1]
        under = re.search(r'enum \{ (.*?TAIL)', src)[1]
        for ch, base, mark in re.findall(r"\{ ('.'|0x\w+), ('.'|0x\w+), ([A-Z]+) \}", cut('MARKED[] = {')):
            for t in ('LARGE', 'SMALL'):
                if (t, code(base)) in self.g and (t, mark) in marks:
                    (w, top), (mw, mh) = self.g[t, code(base)], marks[t, mark]
                    self.g[t, code(ch)] = max(w, mw), top if mark in under else top - mh - 1
        self.initials = {a: int(w) for a, w in re.findall(r"ch == '(.)'\) ok = cut\(\d+, \d+, \d+, (\d+)", src)}
        self.initials.update((a, int(w)) for a, w in re.findall(r"^    \{ '(.)', (\d+), \d+, \{$", src, re.M))
        self.stories = [(int(m[0]), m[1], m[2], *map(int, m[3].split(','))) for m in
                        re.findall(r'\{ (4\d), GAME_KEY\("(\w+)"\),\s*(LARGE|SMALL), ([\d, ]+) \}', cut('STORIES[] = {'))]

    def width(self, t, s):
        x = 0
        for c in s:
            if c == ' ':
                x += 7 if t == 'LARGE' else 5
            elif c == '…':
                x += 3 * (self.g[t, '.'][0] + (7 if t == 'LARGE' else 3)) - (6 if t == 'LARGE' else 2)
            else:
                x += self.g.get((t, c), (0, 0))[0] + 1
        return x - 1

    def fill(self, story, text):
        """the lines of a page as set_story() breaks them, with the free pixels of each"""
        page, _, t, _, _, _, beside, below, narrow, ix, _ = story
        beside, out = min(beside, ix + self.initials.get(text[0], 0) + 6), []
        for part in text[1:].split('|'):
            line = None
            for word in re.split(r' (?![:;!?…])', part):
                x = beside if len(out) < narrow else below
                longer = word if line is None else line + ' ' + word
                if line and x + self.width(t, longer) > PAGE_WIDTH[page]:
                    out.append((line, PAGE_WIDTH[page] - x - self.width(t, line)))
                    longer = word
                line = longer
            x = beside if len(out) < narrow else below
            out.append((line, PAGE_WIDTH[page] - x - self.width(t, line)))
        return out


PAGE_WIDTH = {42: 272, 43: 267, 44: 264}
LABEL_ROOM, TITLE_ROOM = 122, {'title_presents': (126, 1), 'title_game': (120, 2)}      # credits: left column; title: width, lines
SERIF_KEYS = ('story_', 'credit_', 'title_')


# ---- measuring; say(ok, text) prints a line, a problem always
class Measure:
    def __init__(self, name, verbose):
        self.name, self.verbose = name, verbose

    def __call__(self, key, got, room, what='px', more=''):
        line = '%-22s %3d of %3d %s%s' % (key, got, room, what, more and '  ' + more)
        if got > room:
            warn('%s: does not fit: %s' % (self.name, line))
        if self.verbose:
            print('  %s%s' % (line, '  <-- does not fit' if got > room else ''))


def fill_in(text, values=VALUES):
    return re.sub(r'\{\d\}', lambda m: values.get(m[0], m[0]), text)


def measure_menus(code, t, font, verbose):
    say = Measure('lang/ui_%s.txt' % code, verbose)
    wide = lambda key: max(map(font.width, fill_in(t[key]).split('|'))) if key in t else 0   # noqa: E731
    for key in t:
        for pattern, room in ROOM:
            if pattern.fullmatch(key):
                say(key, wide(key), room)
                break
    for keys, room in TOGETHER:
        say(' + '.join(keys), sum(map(wide, keys)), room)
    caps = lambda key: sum(font.width(c) + KEY_CAP + KEY_GAP for c in t.get(key, '').split(' + ')) - KEY_GAP   # noqa: E731
    select, back = caps('key_enter') + HINT_GAP + wide('hint_select'), HINTS_GAP + caps('key_menu') + HINT_GAP + wide('hint_back')
    say('foot of the main menu', select, FEET_ROOM)
    say('foot of a carpet', select + back, PANEL_ROOM)
    say('foot of the options', ARROWS + HINT_GAP + wide('hint_change') + back, HINTS_ROOM)
    say('foot of a report card', caps('key_enter') + HINT_GAP + wide('hint_next'), HINTS_ROOM)
    columns = (max(wide(k) for k in t if k.startswith('do_')), max(wide('keyboard'), *(caps(k) for k in ('key_shift', 'key_restart', 'key_save', 'key_menu'))),
               max(wide('gamepad'), wide('pad_in_menu'), PAD_BUTTONS))
    say('controls page', sum(columns) + 2 * CONTROLS_GAP, CONTROLS_ROOM, 'px', 'columns %d, %d, %d' % columns)


def measure_game(code, t, boxes, font, story, verbose):
    say = Measure('lang/game_%s.txt' % code, verbose)
    for key, box in boxes.items():
        if key not in t:
            continue
        w, n = map(int, box[0].split('x'))
        values = {'{1}': fill_in(t.get('disk_name', ''), {'{1}': ' 2'}), '{2}': 'A'} if key == 'insert_disk' else {'{1}': 'A'} if key.startswith('drive_') else VALUES
        lines = []
        for part in fill_in(t[key], values).split('|'):         # the game breaks at the last space that fits (0c79:3e99)
            line = ''
            for word in part.split(' '):
                longer = line + ' ' + word if line else word
                if line and font.width(longer) > w:
                    lines.append(line)
                    longer = word
                line = longer
            lines.append(line)
        say(key, max(map(font.width, lines)) + 1, w)
        say(key, len(lines), n, 'lines')
        if len(lines) > t[key].count('|') + 1:
            warn('lang/game_%s.txt: %s: the game breaks a line by itself, put a | where it looks best' % (code, key))
        if 'status' in box:
            low = sorted({c for c in t[key] if font.glyph(c, True)[1]})
            if low or t[key] != t[key].upper():
                warn('lang/game_%s.txt: %s: the bottom line wants capitals that stand on the base line %s' % (code, key, ' '.join(low)))
    for s in story.stories:
        if s[1] not in t:
            continue
        text, lines = t[s[1]], story.fill(s, t[s[1]])
        if text[0] not in story.initials:
            warn('lang/game_%s.txt: %s: no large initial %s (there are %s)' % (code, s[1], text[0], ' '.join(sorted(story.initials))))
        say(s[1], len(lines), s[5], 'lines')
        for line, free in lines:
            if verbose:
                print('      %3d px free  %s' % (free, line))
            if free < 0:
                warn('lang/game_%s.txt: %s: a word is wider than the page: %s' % (code, s[1], line))
        if any(s[3] + story.g.get((s[2], c), (0, 0))[1] < 0 for c in lines[0][0]):
            warn('lang/game_%s.txt: %s: an accent in the first line is higher than the page' % (code, s[1]))
    for key in t:
        if key.startswith('credit_'):
            say(key, story.width('SMALL', t[key]), LABEL_ROOM)
        if key in TITLE_ROOM:
            say(key, max(story.width('SMALL', p) for p in t[key].split('|')), TITLE_ROOM[key][0])
            say(key, t[key].count('|') + 1, TITLE_ROOM[key][1], 'lines')
    if any(8 + story.g.get(('SMALL', c), (0, 0))[1] < 0 for c in t.get('credit_program', '')):
        warn('lang/game_%s.txt: credit_program: an accent is higher than the page' % code)


# ---- checks of the texts alone
def check_letters(code, ui, game, font, story):
    for name, texts in (('ui', ui), ('game', game)):
        for key, text in texts.items():
            serif = name == 'game' and key.startswith(SERIF_KEYS)
            types = () if not serif else (next((s[2] for s in story.stories if s[1] == key), 'SMALL'),)
            letters = set(text[1:] if key.startswith('story_') else text) - set('| …') if serif else set(text)
            bad = sorted(c for c in letters if (any((t, c) not in story.g for t in types) if serif else not font.knows(c)))
            if bad and not key.startswith('box_'):              # message boxes are drawn by the system
                warn('lang/%s_%s.txt: %s: no such letter in %s: %s' % (name, code, key, 'src/hooks/text_story.c' if serif else 'src/ui/font.c',
                                                                      ' '.join('%s U+%04X' % (c, ord(c)) for c in bad)))
    if 'name_none' in ui and not re.fullmatch(r'[A-Z]{1,24}', ui['name_none']):
        warn('lang/ui_%s.txt: name_none: only the letters A to Z' % code)


def check_keys(ui, game):
    code = {p: source(*os.path.relpath(p, os.path.join(ROOT, 'src')).split(os.sep)) for p in glob.glob(os.path.join(ROOT, 'src', '*', '*.c')) if p != OUT}
    for path, text in sorted(code.items()):
        path = os.path.relpath(path, ROOT).replace('\\', '/')
        for pattern, known, name in ((r'\btr(?:_fill)?\("([^"]+)"', ui, 'ui'), (r'GAME_KEY\("([^"]+)"', game, 'game')):
            for key in sorted(set(re.findall(pattern, text)) - set(known)):
                if known:
                    warn('%s: key "%s" is in no %s file' % (path, key, name))
    every = ''.join(t for p, t in code.items() if os.path.basename(p) != 'lang_data.c')
    for name, known in (('ui', ui), ('game', game)):
        for key in known:
            if '"%s"' % key not in every:
                warn('lang/%s_*.txt: no program part uses %s' % (name, key))


def c_string(text):
    return 'NULL' if text is None else '"%s"' % text.replace('\\', '\\\\').replace('"', '\\"').replace('|', '\\n').replace('??', '?\\?')


def c_file(languages, ui, game):
    out = ['/* Made by tools/make_lang.py from the files in lang/. Do not edit. */\n#include "lang.h"\n']
    for name, texts in (('ui', ui), ('game', game)):
        keys = sorted({k for t in texts.values() for k in t}, key=str.encode)
        out.append('const char *const lang_%s_keys[] = {\n%s\n};\nconst int lang_%s_count = %d;\n' % (name, '\n'.join('    "%s",' % k for k in keys), name, len(keys)))
        for code, t in texts.items():
            out.append('static const char *const %s_%s[] = {\n%s\n};\n' % (name, code, '\n'.join('    %s,' % c_string(t.get(k)) for k in keys)))
    rows = ['    { "%s", %s, ui_%s, %s },' % (c, c_string(n), c, 'game_' + c if c in game else 'NULL') for c, n in languages.items()]
    out.append('const Language lang_table[] = {\n%s\n};\nconst int lang_count = %d;\n' % ('\n'.join(rows), len(rows)))
    return ''.join(out)


def write(text):
    try:
        with open(OUT, encoding='utf-8', newline='') as f:
            if f.read() == text:
                return
    except FileNotFoundError:
        pass
    tmp = '%s.%d' % (OUT, os.getpid())
    with open(tmp, 'w', encoding='utf-8', newline='') as f:
        f.write(text)
    try:
        os.replace(tmp, OUT)
    except PermissionError:                                     # another build reads the file at this moment; it is the same text or the next build writes it
        os.remove(tmp)
        warn('src/ui/lang_data.c is in use and was not written')


def main(args):
    font, story = MenuFont(), StoryType()
    if args[:1] == ['width'] and len(args) > 2:
        font.load(args[1])
        for s in args[2:]:
            print('%4d %4d %4d  %s' % (font.width(s), story.width('LARGE', s), story.width('SMALL', s), s))
        return 0
    check = args[:1] == ['check']
    languages = read('languages.txt')[0]
    if next(iter(languages), None) != 'en':
        warn('lang/languages.txt: the first language must be en')
    ui = {code: read('ui_%s.txt' % code)[0] for code in languages}
    files = {code: read('game_%s.txt' % code) for code in languages if code != 'en'}
    game = {code: t for code, (t, _) in files.items()}
    first = next(iter(game.values()), {})
    boxes = {}
    for code, (_, b) in files.items():                          # one box per key, whatever file names it
        for key, box in b.items():
            if boxes.setdefault(key, box) != box:
                warn('lang/game_%s.txt: %s has another box than in the other files' % (code, key))
    for code, name in languages.items():
        compare('ui_%s.txt' % code, ui.get('en', {}), ui[code])
        if code in game:
            compare('game_%s.txt' % code, first, game[code])
        check_letters(code, ui[code], game.get(code, {}), font, story)
        if not all(map(font.knows, name)):
            warn('lang/languages.txt: src/ui/font.c does not have all letters of %s' % name)
    check_keys(ui.get('en', {}), first)
    write(c_file(languages, ui, game))
    if check and len(args) > 1:
        font.load(args[1])
        for code in languages:
            verbose = '-v' in args
            if verbose:
                print('---- %s, %s' % (code, languages[code]))
            if font.width(languages[code]) > NAME_ROOM:
                warn('lang/languages.txt: %s is wider than %d pixels' % (languages[code], NAME_ROOM))
            measure_menus(code, ui[code], font, verbose)
            if code in game:
                measure_game(code, game[code], boxes, font, story, verbose)
    for p in problems:
        print('language: ' + p, file=sys.stderr)
    if check:
        print('%d languages, %d + %d texts each: %s' % (len(languages), len(ui.get('en', {})), len(first), '%d problems' % len(problems) if problems else 'no problems'))
    return 1 if check and problems else 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    sys.stderr.reconfigure(encoding='utf-8')
    sys.exit(main(sys.argv[1:]))
