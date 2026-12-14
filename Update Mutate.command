#!/bin/bash
# Double-click: downloads the newest Mutate build from GitHub, installs the AU + VST3 for your user, and rescans.
# One-time setup:  brew install gh  &&  gh auth login
cd "$(dirname "$0")"
command -v gh >/dev/null || { echo "Install the GitHub CLI first:  brew install gh   then   gh auth login"; read -n1 -p "Press any key"; exit 1; }
T=$(mktemp -d)
gh release download latest -R youngernextlife/mutatev1 -p Mutate-Plugins.zip -D "$T" --clobber || { echo "Download failed (run: gh auth login)"; read -n1 -p "Press any key"; exit 1; }
ditto -x -k "$T/Mutate-Plugins.zip" "$T/x"
mkdir -p ~/Library/Audio/Plug-Ins/Components ~/Library/Audio/Plug-Ins/VST3
rm -rf ~/Library/Audio/Plug-Ins/Components/Mutate.component ~/Library/Audio/Plug-Ins/VST3/Mutate.vst3
sudo rm -rf /Library/Audio/Plug-Ins/Components/Mutate.component /Library/Audio/Plug-Ins/VST3/Mutate.vst3 2>/dev/null   # old pkg installs, if any
cp -R "$T/x/Mutate.component" ~/Library/Audio/Plug-Ins/Components/
cp -R "$T/x/Mutate.vst3" ~/Library/Audio/Plug-Ins/VST3/
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Mutate.component ~/Library/Audio/Plug-Ins/VST3/Mutate.vst3 2>/dev/null
codesign --force --deep -s - ~/Library/Audio/Plug-Ins/Components/Mutate.component
killall -9 AudioComponentRegistrar 2>/dev/null
auval -v aumu Mut1 Ynlf | tail -3
echo; echo "Updated. Quit and reopen Logic (or Plug-in Manager > Reset & Rescan Selection)."
