#!/bin/bash
# macOS release package -> package/output/PoP-RE-<version>-macos-<arch>.zip        (first: tools/build-macos.sh with SDL3_SRC, see README.md)
# The zip holds PoP RE.app and, next to it, recomplauncher.json and README.txt. No game files: tools/package.py looks into every file.
# Icon: gen/pop-re.png (made by tools/make_icon.py from the player's own copy; never in the repository).
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION="$(tr -d '\r' < src/host/version.h | sed -n 's/^#define APP_VERSION  *"\([^"]*\)".*/\1/p')"
[ -n "$VERSION" ] || { echo "cannot read the version"; exit 1; }
B="${BUILD_DIR:-build-macos}"
[ -x "$B/pop-re" ] || { echo "build first: tools/build-macos.sh"; exit 1; }
[ -f gen/pop-re.png ] || { echo "gen/pop-re.png is missing (tools/make_icon.py)"; exit 1; }
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
APP="$WORK/zip/PoP RE.app"; C="$APP/Contents"
mkdir -p "$C/MacOS" "$C/Frameworks" "$C/Resources/licenses"
cp "$B/pop-re" "$C/MacOS/pop-re"

# SDL3 into the app; the program may load no other one: drop every other search path
REF="$(otool -L "$C/MacOS/pop-re" | awk '/libSDL3/ {print $1; exit}')"
NAME="$(basename "$REF")"
SDL="build-macos-sdl/install/lib/$NAME"
[ -n "$NAME" ] && [ -f "$SDL" ] || { echo "$SDL is missing: build with SDL3_SRC (tools/build-macos.sh)"; exit 1; }
cp -L "$SDL" "$C/Frameworks/$NAME"; chmod u+w "$C/Frameworks/$NAME"
install_name_tool -id "@rpath/$NAME" "$C/Frameworks/$NAME"
install_name_tool -change "$REF" "@rpath/$NAME" "$C/MacOS/pop-re"
otool -l "$C/MacOS/pop-re" | sed -n '/LC_RPATH/,/path/s/^ *path \(.*\) (offset [0-9]*)$/\1/p' | sort -u | while IFS= read -r r; do
  [ "$r" = "@executable_path/../Frameworks" ] || install_name_tool -delete_rpath "$r" "$C/MacOS/pop-re"
done
strip -x "$C/MacOS/pop-re" "$C/Frameworks/$NAME"

# both files, for every processor, must run on the macOS version that recomplauncher.json promises
WANT="$(python3 -c "import json; print(json.load(open('package/recomplauncher.json'))['system']['macos']['version'])")"
MINOS="$(for f in "$C/MacOS/pop-re" "$C/Frameworks/$NAME"; do otool -arch all -l "$f" | awk '$1=="minos" {print $2}'; done | sort -t. -k1,1n -k2,2n | tail -1)"
[ "${MINOS%.0}" = "${WANT%.0}" ] || { echo "needs macOS $MINOS, but package/recomplauncher.json says $WANT"; exit 1; }

# icon, texts
IS="$WORK/pop-re.iconset"; mkdir "$IS"
for b in 16 32 128 256 512; do
  sips -z $b $b gen/pop-re.png --out "$IS/icon_${b}x${b}.png" >/dev/null
  sips -z $((b*2)) $((b*2)) gen/pop-re.png --out "$IS/icon_${b}x${b}@2x.png" >/dev/null
done
iconutil -c icns "$IS" -o "$C/Resources/pop-re.icns"
cp third_party/sdl3/licenses/SDL3/LICENSE.txt "$C/Resources/licenses/SDL3-zlib.txt"
cp LICENSE "$C/Resources/LICENSE.txt"
cp package/recomplauncher.json "$WORK/zip/"
cat > "$C/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>PoP RE</string>
  <key>CFBundleDisplayName</key><string>PoP RE</string>
  <key>CFBundleIdentifier</key><string>com.miasimbilir.pop-re</string>
  <key>CFBundleExecutable</key><string>pop-re</string>
  <key>CFBundleIconFile</key><string>pop-re</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>CFBundleLocalizations</key><array><string>en</string><string>tr</string><string>es</string><string>fr</string><string>it</string><string>de</string><string>pt-BR</string></array>
  <key>LSMinimumSystemVersion</key><string>$MINOS</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.action-games</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSHumanReadableCopyright</key><string>Recomp: MiAsimBilir. Prince of Persia (c) 1989, 1990 Jordan Mechner / Broderbund Software. No game files included.</string>
</dict>
</plist>
PLIST
plutil -lint -s "$C/Info.plist"
python3 tools/package.py macos "$WORK/zip"          # README.txt, and the search for game files

codesign --force --sign - "$C/Frameworks/$NAME"
codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"
ARCH="$(lipo -archs "$C/MacOS/pop-re" | tr ' ' '-')"
case "$ARCH" in *-*) ARCH=universal ;; esac
mkdir -p package/output
ZIP="$PWD/package/output/PoP-RE-$VERSION-macos-$ARCH.zip"; rm -f "$ZIP"
ditto -c -k --norsrc --noextattr "$WORK/zip" "$ZIP"
echo "needs macOS $MINOS or later"
shasum -a 256 "$ZIP"
