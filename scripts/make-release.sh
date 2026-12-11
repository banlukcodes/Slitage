#!/bin/bash
# Bygger Slitage i release-läge, kör alla tester och packar en zip att dela.
# Ett test som misslyckas stoppar skriptet, så ingen zip byggs av en version som inte klarar testerna.
#
#   ./scripts/make-release.sh

set -euo pipefail
cd "$(dirname "$0")/.."

VERSION=$(sed -n 's/^project(Slitage VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
BUILD=build
OUT=Release
ZIP="$OUT/Slitage-$VERSION-macOS.zip"

echo "==> Konfigurerar"
cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" > /dev/null

echo "==> Bygger AU, VST3, AAX, fristående app och testprogram"
cmake --build "$BUILD" --target Slitage_AU Slitage_VST3 Slitage_AAX Slitage_Standalone \
      SlitageDspTests SlitagePluginTests SlitageUpdateTests SlitageHostTests -j "$(sysctl -n hw.ncpu)" > /dev/null

echo "==> Kör tester"
"$BUILD/SlitageDspTests_artefacts/Release/SlitageDspTests" "$BUILD/test-output" --quick | tail -1
"$BUILD/SlitagePluginTests_artefacts/Release/SlitagePluginTests" "$BUILD/test-output" | tail -1
"$BUILD/SlitageUpdateTests_artefacts/Release/SlitageUpdateTests" | tail -1
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 2
auval -strict -v aufx Sltg Lnda | grep "AU VALIDATION"
"$BUILD/SlitageHostTests_artefacts/Release/SlitageHostTests" | tail -1

echo "==> Samlar filer i $OUT/"
ART="$BUILD/Slitage_artefacts/Release"
mkdir -p "$OUT"
rm -rf "$OUT/Slitage.component" "$OUT/Slitage.vst3" "$OUT/Slitage.app"
cp -R "$ART/AU/Slitage.component" "$ART/VST3/Slitage.vst3" "$ART/Standalone/Slitage.app" "$OUT/"
cp "Installer/Installera Slitage.command" "Installer/LÄS MIG.txt" "Docs/Slitage-manual.html" "$OUT/"
chmod +x "$OUT/Installera Slitage.command"
codesign --force --deep --sign - "$OUT/Slitage.app" 2>/dev/null   # ad hoc, like the plug-ins

echo "==> Packar $ZIP"
STAGE="$(mktemp -d)/Slitage $VERSION"
mkdir -p "$STAGE"
cp -R "$OUT/Slitage.component" "$OUT/Slitage.vst3" "$OUT/Slitage.app" \
      "$OUT/Installera Slitage.command" "$OUT/LÄS MIG.txt" "$OUT/Slitage-manual.html" "$STAGE/"
rm -f "$ZIP"
xattr -cr "$STAGE"
ditto -c -k --norsrc --noextattr --noacl --keepParent "$STAGE" "$ZIP"
rm -rf "$(dirname "$STAGE")"

echo ""
echo "Klart: $ZIP ($(du -h "$ZIP" | cut -f1))"
