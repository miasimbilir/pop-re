"""Release package (RecompLauncher format): a portable ZIP, no installer.

Contents: the program, SDL3, recomplauncher.json, README.txt, LICENSE.txt, licenses/.
No game files: the script stops if a packaged file is one of the game's files or contains one.
Usage: package.py [windows] [build folder]        after tools/build.sh         -> package/output/PoP-RE-<version>-windows-x64.zip
       package.py linux <folder>                  with a stripped pop-re and libSDL3.so.0, see README.md    -> ...-linux-x64.zip
       package.py macos <folder>                  called by tools/package_macos.sh: checks all files in the folder, adds README.txt"""
import hashlib, os, re, sys, time, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
args = sys.argv[1:]
linux, macos = args[:1] == ['linux'], args[:1] == ['macos']
if args[:1] in (['linux'], ['windows'], ['macos']): args = args[1:]
if (linux or macos) and not args: sys.exit(__doc__)
build = args[0] if args else 'build'
program = 'PoP RE.app' if macos else './pop-re' if linux else 'pop-re.exe'
saves = '~/Library/Application Support/PoP RE/saves' if macos else f'recompdata{"/" if linux else chr(92)}saves next to the program'
first = """If macOS does not let it start the first time: System Settings, Privacy & Security, Open Anyway.
""" if macos else ''
version = re.search(r'#define APP_VERSION\s+"([^"]+)"', open('src/host/version.h', encoding='utf-8').read()).group(1)

README = f"""PoP RE {version}
Prince of Persia (DOS, 1990) recompiled for today's PCs: native 64-bit, full screen, menus, gamepads, four ways to play,
torchlight (Options turns it off), an hourglass for your hour, and the game in English, Turkish, Spanish, French, Italian,
German or Brazilian Portuguese.

You need your own copy of Prince of Persia for DOS, release 1.0, 1.1, 1.3 or 1.4. No game files are included.

With RecompLauncher: add PoP RE, choose your copy, press Play.
By hand: extract this zip into a folder, start {program} and choose your copy when asked: its zip file, its PRINCE.EXE or its folder.
The files are copied once; your copy stays as it is.
{first}
Keys: arrow keys run, jump and crouch; Shift careful step, drink, take the sword, strike; Space time left; Esc menu;
Alt+Enter full screen or window. Gamepad: A jump, B crouch, X or a shoulder button for Shift, Y time left, Start menu.
All of it is shown under Options, Controls in the game's menu.
Settings, saves and scores: {saves}.

Recomp and Turkish translation: MiAsimBilir (x.com/miasimbilir). The other translations have not been read by native speakers;
corrections are welcome: https://github.com/miasimbilir/pop-re/issues
Prince of Persia (c) 1989, 1990 Jordan Mechner / Broderbund Software. Fan project, not affiliated with Jordan Mechner or Ubisoft.
Third-party: SDL3 (zlib license), see licenses.
"""
files = [
    *([(f'{build}/pop-re', 'pop-re'), (f'{build}/libSDL3.so.0', 'libSDL3.so.0')] if linux else
      [(f'{build}/Release/pop-re.exe', 'pop-re.exe'), (f'{build}/Release/SDL3.dll', 'SDL3.dll')]),
    ('package/recomplauncher.json', 'recomplauncher.json'),
    ('LICENSE', 'LICENSE.txt'),
    ('third_party/sdl3/licenses/SDL3/LICENSE.txt', 'licenses/SDL3-zlib.txt'),
]
if macos: files = [(os.path.join(d, f), f) for d, _, names in os.walk(build) for f in names]
missing = [src for src, _ in files if not os.path.exists(src)]
if missing: sys.exit('missing: ' + ', '.join(missing))

game = [open(os.path.join(d, f), 'rb').read() for d, _, names in os.walk('original') for f in names]
if not game: sys.exit('STOP: nothing in original/ to compare the package with')
pieces = [g[len(g) // 2:len(g) // 2 + 64] for g in game if len(g) > 1000]
for src, _ in files:
    data = open(src, 'rb').read()
    if data in game: sys.exit('STOP: game file in the package: ' + src)
    if any(p in data for p in pieces if len(set(p)) > 16): sys.exit('STOP: part of a game file in ' + src)

if macos:
    open(f'{build}/README.txt', 'w', encoding='utf-8').write(README)
    sys.exit()

os.makedirs('package/output', exist_ok=True)
out = f'package/output/PoP-RE-{version}-{"linux" if linux else "windows"}-x64.zip'
programs = {'pop-re', 'libSDL3.so.0'}


def put(z, name, data):             # Linux: with the rights of each file, so that the program can be started after unpacking
    i = zipfile.ZipInfo(name, time.localtime()[:6])
    i.compress_type, i.create_system, i.external_attr = zipfile.ZIP_DEFLATED, 3, (0o100755 if name in programs else 0o100644) << 16
    z.writestr(i, data)


with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    if linux:
        for src, dst in files: put(z, dst, open(src, 'rb').read() if dst in programs else open(src, 'rb').read().replace(b'\r\n', b'\n'))
        put(z, 'README.txt', README)
    else:
        for src, dst in files: z.write(src, dst)
        z.writestr('README.txt', README.replace('\n', '\r\n'))
data = open(out, 'rb').read()
print(out, len(data), 'bytes, sha256', hashlib.sha256(data).hexdigest())
