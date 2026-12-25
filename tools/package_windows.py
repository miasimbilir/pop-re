"""Windows release package (RecompLauncher format): a portable ZIP, no installer.

Contents: pop-re.exe, SDL3.dll, recomplauncher.json, README.txt, LICENSE.txt, licenses/.
No game files: the script stops if a packaged file is one of the game's files or contains one.
Usage: py -3 tools/package_windows.py [build folder]   ->  package/output/PoP-RE-<version>-windows-x64.zip"""
import hashlib, os, re, sys, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
build = sys.argv[1] if len(sys.argv) > 1 else 'build'
version = re.search(r'#define APP_VERSION\s+"([^"]+)"', open('src/host/version.h', encoding='utf-8').read()).group(1)

README = f"""PoP RE {version}
Prince of Persia (DOS, 1990) recompiled for today's PCs: native 64-bit, full screen, menus, gamepads, four ways to play,
an hourglass for your hour, and the game in English, Turkish, Spanish, French, Italian, German or Brazilian Portuguese.

You need your own copy of Prince of Persia for DOS, release 1.0, 1.1, 1.3 or 1.4. No game files are included.

With RecompLauncher: add PoP RE, choose your copy, press Play.
By hand: extract this zip into a folder, start pop-re.exe and choose your copy when asked: its zip file, its PRINCE.EXE or its folder.
The files are copied once; your copy stays as it is.

Keys: arrow keys run, jump and crouch; Shift careful step, drink, take the sword, strike; Space time left; Esc menu;
Alt+Enter full screen or window. Gamepad: A jump, B crouch, X or a shoulder button for Shift, Y time left, Start menu.
All of it is shown under Options, Controls in the game's menu.
Settings, saves and scores: recompdata\\saves next to pop-re.exe.

Recomp and Turkish translation: MiAsimBilir (x.com/miasimbilir). The other translations have not been read by native speakers;
corrections are welcome: https://github.com/miasimbilir/pop-re/issues
Prince of Persia (c) 1989, 1990 Jordan Mechner / Broderbund Software. Fan project, not affiliated with Jordan Mechner or Ubisoft.
Third-party: SDL3 (zlib license), see licenses.
"""
files = [
    (f'{build}/Release/pop-re.exe', 'pop-re.exe'),
    (f'{build}/Release/SDL3.dll', 'SDL3.dll'),
    ('package/recomplauncher.json', 'recomplauncher.json'),
    ('LICENSE', 'LICENSE.txt'),
    ('third_party/sdl3/licenses/SDL3/LICENSE.txt', 'licenses/SDL3-zlib.txt'),
]
missing = [src for src, _ in files if not os.path.exists(src)]
if missing: sys.exit('missing: ' + ', '.join(missing))

game = [open(os.path.join(d, f), 'rb').read() for d, _, names in os.walk('original') for f in names]
if not game: sys.exit('STOP: nothing in original/ to compare the package with')
pieces = [g[len(g) // 2:len(g) // 2 + 64] for g in game if len(g) > 1000]
for src, _ in files:
    data = open(src, 'rb').read()
    if data in game: sys.exit('STOP: game file in the package: ' + src)
    if any(p in data for p in pieces if len(set(p)) > 16): sys.exit('STOP: part of a game file in ' + src)

os.makedirs('package/output', exist_ok=True)
out = f'package/output/PoP-RE-{version}-windows-x64.zip'
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for src, dst in files: z.write(src, dst)
    z.writestr('README.txt', README.replace('\n', '\r\n'))
data = open(out, 'rb').read()
print(out, len(data), 'bytes, sha256', hashlib.sha256(data).hexdigest())
