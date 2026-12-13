#!/bin/bash
# One-command build + install of Mutate for Logic Pro. Run from the project folder:  ./scripts/install-mac.sh
set -e
cd "$(dirname "$0")/.."
command -v cmake >/dev/null || { echo "Install CMake first:  brew install cmake"; exit 1; }
xcode-select -p >/dev/null 2>&1 || { echo "Install Xcode command line tools first:  xcode-select --install"; exit 1; }
cmake -B build -G Xcode
cmake --build build --config Release --parallel
AU="$HOME/Library/Audio/Plug-Ins/Components/Mutate.component"
[ -d "$AU" ] || cp -R build/Mutate_artefacts/Release/AU/Mutate.component "$HOME/Library/Audio/Plug-Ins/Components/"
xattr -dr com.apple.quarantine "$AU" 2>/dev/null || true
codesign --force --deep -s - "$AU"
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "---- validating with auval ----"
auval -v aumu Mut1 Mutt | tail -5
echo
echo "Done. Open Logic > new Software Instrument track > instrument slot > AU Instruments > Mutate > Stereo."
echo "If it isn't listed: Logic > Settings > Plug-in Manager > select Mutate > Reset & Rescan Selection."
