"""The first start (src/host/setup.c): every release from a zip, a folder and PRINCE.EXE; wrong, incomplete and damaged copies; the copy plays.
Usage: py -3 tests/setup_copies.py [program]        needs the releases in original/ (tools/versions.py); exit code 0 = all passed"""
import glob
import os
import random
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import versions

EXE = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else ROOT + '/build/Release/pop-re.exe'
os.makedirs(ROOT + '/runs', exist_ok=True)
WORK = tempfile.mkdtemp(prefix='setup şu ', dir=ROOT + '/runs')
OK, WRONG, NO_WRITE = 0, 3, 4
DRIVERS = {'DSB_PRO.DRV', 'MSB_PRO.DRV', 'PRESET33.DEF'}
NEEDED = set('''PRINCE.EXE DIGISND1.DAT DIGISND2.DAT DIGISND3.DAT FAT.DAT GUARD.DAT GUARD1.DAT GUARD2.DAT IBM_SND1.DAT IBM_SND2.DAT KID.DAT
    LEVELS.DAT MIDISND1.DAT MIDISND2.DAT PRINCE.DAT PV.DAT SHADOW.DAT SKEL.DAT TITLE.DAT VDUNGEON.DAT VIZIER.DAT VPALACE.DAT'''.split())
count = failures = 0


def run(source, mode='--prepare', data=None):
    global count
    count += 1
    data = data or '%s/d%d' % (WORK, count)
    os.makedirs(data, exist_ok=True)
    env = dict(os.environ, RECOMPLAUNCHER_DATA=data, POP_HIDDEN='1', SDL_AUDIO_DRIVER='dummy')
    r = subprocess.run([EXE, mode, '--game=' + source], capture_output=True, env=env, timeout=60)
    return r.returncode, r.stdout.decode('utf-8', 'replace').strip().replace('\r', ''), data


def check(title, good, detail=''):
    global failures
    failures += not good
    print('%-6s %s %s' % ('ok' if good else 'FAILED', title, '' if good else repr(detail)))


def originals(folder):
    return {os.path.basename(p).upper(): p for p in glob.glob(folder + '/*') + glob.glob(folder + '/SNDDRVRS/*') if os.path.isfile(p)}


def installed_right(result, folder, drivers):
    code, _, data = result
    files, source = {os.path.basename(p): p for p in glob.glob(glob.escape(data) + '/game/*')}, originals(folder)
    same = all(open(p, 'rb').read() == open(source[n], 'rb').read() for n, p in files.items())
    return code == OK and same and set(files) == NEEDED | (DRIVERS if drivers else set())


def make_zip(name, folder, method=zipfile.ZIP_DEFLATED, prefix='a/b/', change=str.lower, leave=()):
    path = '%s/%s.zip' % (WORK, name)
    with zipfile.ZipFile(path, 'w', method) as z:
        for d, _, names in os.walk(folder):
            for n in names:
                inside = os.path.relpath(os.path.join(d, n), folder).replace(os.sep, '/')
                if n.upper() not in leave:
                    z.write(os.path.join(d, n), prefix + change(inside))
    return path


for v, (name, _, _) in versions.VERSIONS.items():
    folder, four = os.path.dirname(versions.exe_of(v)), v == 'v14'
    zipped = make_zip(v, folder)
    r = run(zipped, '--identify')
    check(name + ' identified', r[0] == OK and 'Persia %s ' % name in r[1], r)
    r = run(zipped)
    check(name + ' deflated zip', installed_right(r, folder, four), r)
    check(name + ' prepared again', run('nothing', data=r[2])[0] == OK)
    env = dict(os.environ, POP_AUTO='1', POP_DATA=r[2], POP_DURATION='6000')
    env.pop('POP_GAME', None)
    played = subprocess.run([EXE], cwd=WORK, env=env, capture_output=True, timeout=60).returncode
    log = open(r[2] + '/pop-re-log.txt', encoding='utf-8').read()
    check(name + ' plays from the copy', played == 0 and 'version ' + name in log and 'host: 6000 virtual ms' in log, log)
    check(name + ' stored zip', installed_right(run(make_zip(v + 's', folder, zipfile.ZIP_STORED, '', str)), folder, four))
    check(name + ' folder', installed_right(run(folder), folder, four))
    check(name + ' PRINCE.EXE', installed_right(run(folder + '/PRINCE.EXE'), folder, four))
    check(name + ' our own copy', installed_right(run(r[2] + '/game'), folder, four))
    for lost in ('KID.DAT', 'MSB_PRO.DRV') if four else ('KID.DAT',):
        r = run(make_zip(v + 'x', folder, leave=(lost,)))
        check('%s without %s' % (name, lost), r[0] == WRONG and lost in r[1] and not os.path.exists(r[2] + '/game'), r)
    for cut, size in (('PV.DAT', 3000), ('DSB_PRO.DRV', 2000), ('PRESET33.DEF', 1000)) if four else (('PV.DAT', 3000),):
        copy = WORK + '/copy'
        shutil.copytree(folder, copy)
        os.truncate(originals(copy)[cut], size)
        r = run(copy)
        check('%s with a short %s' % (name, cut), r[0] == WRONG and cut in r[1], r)
        shutil.rmtree(copy)

one = WORK + '/one'                             # one data folder for one release after the other
for v in ('v10', 'v14', 'v11', 'v13'):
    folder = os.path.dirname(versions.exe_of(v))
    code = run(folder, data=one)[0]
    check('changed to ' + v, code == OK and open(one + '/game/PRINCE.EXE', 'rb').read() == open(versions.exe_of(v), 'rb').read())
other = WORK + '/other'                         # some other program of that name
os.makedirs(other)
open(other + '/PRINCE.EXE', 'wb').write(b'MZ' + bytes(100000))
check('wrong copy leaves the old one', run(other, data=one)[0] == WRONG and os.path.exists(one + '/game/PRINCE.EXE'))
os.truncate(one + '/game/KID.DAT', 100)
check('damaged copy is repaired', run(folder, data=one)[0] == OK and os.path.getsize(one + '/game/KID.DAT') > 100)
junk = WORK + '/junk'
shutil.copytree(folder, junk)
for i in range(90):
    open('%s/A%02d.DAT' % (junk, i), 'wb').write(b'x')
check('90 other DAT files, folder', installed_right(run(junk), folder, False))
check('90 other DAT files, zip', installed_right(run(make_zip('junk', junk)), folder, False))

MODS = ROOT + '/original/mod4d/game', ROOT + '/original/v14-with-SNES-levels-mod/POP1.4'
if all(map(os.path.isdir, MODS)):               # changed copies of the game, if they are there
    renamed = WORK + '/4d'
    shutil.copytree(ROOT + '/original/mod4d/game', renamed)
    check('4D game refused', run(renamed)[0] == WRONG)
    os.rename(renamed + '/4D_PRIN.EXE', renamed + '/PRINCE.EXE')
    for title, place in (('SNES levels', ROOT + '/original/v14-with-SNES-levels-mod/POP1.4'), ('4D game as PRINCE.EXE', renamed)):
        r = run(place)
        check(title + ' refused', r[0] == WRONG and 'version' in r[1], r)
for title, source in (('missing path', WORK + '/none'), ('empty path', ''), ('folder without a game', ROOT + '/src')):
    check(title, run(source)[0] == WRONG)

random.seed(1)
for v in ('v10', 'v14'):
    whole, codes = open('%s/%s.zip' % (WORK, v), 'rb').read(), {}
    for i in range(60):
        b = bytearray(whole)
        if i % 2:
            b = b[:random.randrange(len(b))]
        else:
            for _ in range(40):
                b[random.randrange(len(b))] = random.randrange(256)
            for _ in range(4):
                b[-random.randrange(1, 2500)] = random.randrange(256)
        with open(WORK + '/x.zip', 'wb') as f:
            f.write(b)
        code = run(WORK + '/x.zip')[0]
        codes[code] = codes.get(code, 0) + 1
    check('damaged zips of %s, exit codes %s' % (v, codes), set(codes) <= {OK, WRONG})

blocked = WORK + '/blocked'
os.makedirs(blocked)
open(blocked + '/game', 'w').close()
check('cannot write', run(os.path.dirname(versions.exe_of('v14')), data=blocked)[0] == NO_WRITE)
shutil.rmtree(WORK, ignore_errors=True)
print('ALL PASSED' if not failures else '%d FAILED' % failures)
sys.exit(failures != 0)
