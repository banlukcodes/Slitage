#!/bin/bash
# Installerar Slitage (AU + VST3, och den fristående appen om den finns) för den inloggade användaren.
# Högerklicka och välj "Öppna" första gången.

set -e
cd "$(dirname "$0")"

AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"

echo ""
echo "  SLITAGE – installation"
echo "  ----------------------"

if [ ! -d "Slitage.component" ] || [ ! -d "Slitage.vst3" ]; then
    echo "  Hittar inte Slitage.component och Slitage.vst3 i samma mapp som det här skriptet."
    exit 1
fi

mkdir -p "$AU_DIR" "$VST3_DIR"
rm -rf "$AU_DIR/Slitage.component" "$VST3_DIR/Slitage.vst3"
cp -R "Slitage.component" "$AU_DIR/"
cp -R "Slitage.vst3" "$VST3_DIR/"

# Ta bort macOS-spärren för nedladdade filer (pluginet är inte signerat med ett Apple Developer-ID)
xattr -dr com.apple.quarantine "$AU_DIR/Slitage.component" "$VST3_DIR/Slitage.vst3" 2>/dev/null || true

# Be macOS läsa in Audio Units på nytt
killall -9 AudioComponentRegistrar 2>/dev/null || true

if [ -d "Slitage.app" ]; then
    mkdir -p "$HOME/Applications"
    rm -rf "$HOME/Applications/Slitage.app"
    cp -R "Slitage.app" "$HOME/Applications/"
    xattr -dr com.apple.quarantine "$HOME/Applications/Slitage.app" 2>/dev/null || true
    echo "  ✓ Fristående app:  ~/Applications/Slitage.app"
fi

echo "  ✓ Audio Unit:      $AU_DIR/Slitage.component"
echo "  ✓ VST3:            $VST3_DIR/Slitage.vst3"
echo ""
echo "  Klart! Starta om Logic eller ditt musikprogram, så finns Slitage under Lindra Audio."
echo ""
