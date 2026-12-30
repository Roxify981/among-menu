#!/usr/bin/env bash
# Builds AmongMenu.dylib, injects it into the decrypted IPA, and re-zips it.
#
#   ./patch_ipa.sh decrypted_ipa.part1 decrypted_ipa.part2 decrypted_ipa.part3
#   ./patch_ipa.sh AmongUs.ipa                      # a single .ipa works too
#
# Needs macOS (Xcode command line tools) because the iOS SDK is only there.
# Output: AmongUs-patched.ipa (unsigned: sign it with Sideloadly / ESign / etc.)
set -euo pipefail

[ $# -ge 1 ] || { echo "usage: $0 <ipa | part1 part2 part3...>"; exit 1; }
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${OUT:-$PWD/AmongUs-patched.ipa}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "==> 1/5 joining input"
if [ $# -eq 1 ]; then cp "$1" "$WORK/app.ipa"; else cat "$@" > "$WORK/app.ipa"; fi

echo "==> 2/5 building AmongMenu.dylib"
xcrun --sdk iphoneos clang++ -arch arm64 -std=c++17 -O2 \
  -miphoneos-version-min=14.0 -fobjc-arc -dynamiclib \
  -framework UIKit -framework Foundation -framework QuartzCore \
  -install_name @executable_path/Frameworks/AmongMenu.dylib \
  "$HERE/src/features.cpp" "$HERE/src/Menu.mm" -o "$WORK/AmongMenu.dylib"
codesign -f -s - "$WORK/AmongMenu.dylib" 2>/dev/null || true

echo "==> 3/5 unpacking IPA"
unzip -q "$WORK/app.ipa" -d "$WORK/x"
rm "$WORK/app.ipa"
APP="$(ls -d "$WORK"/x/Payload/*.app | head -n1)"
EXE_NAME="$(python3 -c "import plistlib,sys;print(plistlib.load(open(sys.argv[1],'rb'))['CFBundleExecutable'])" "$APP/Info.plist")"
echo "    app: $(basename "$APP")  executable: $EXE_NAME"

echo "==> 4/5 injecting"
mkdir -p "$APP/Frameworks"
cp "$WORK/AmongMenu.dylib" "$APP/Frameworks/AmongMenu.dylib"
python3 -m pip install --quiet --disable-pip-version-check lief
python3 "$HERE/inject.py" "$APP/$EXE_NAME" "@executable_path/Frameworks/AmongMenu.dylib"

echo "==> 5/5 zipping to $OUT"
rm -f "$OUT"
( cd "$WORK/x" && zip -qry "$OUT" Payload )
echo "done: $OUT"
