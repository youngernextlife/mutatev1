# Mutate One-Shot Suite - JUCE instrument (AU / VST3 / Standalone)

Native rebuild of the web prototype. Load a one-shot; every sample is trimmed of leading silence and tuned to C.

* **Mode 1 - Resynth**: 7-gene hybrid resynthesis (transient core handed over to an oscillator/FM/noise body built from the sample's own harmonics), 8 branches around the centre, *Mutation depth* sets how far they diverge. Safety limiter keeps peaks <= 0.89.
* **Mode 2 - Combine**: phase-safe layer combiner from your library (root layer pan 0, others +-0.15..0.35, per-layer volume / reverse / octave / 0.5x-1x-2x / lock, resonance suppressor, bus compressor, *Effects intensity*).
* **Random trigger**: every key picks a random library one-shot or one of the 8 variations of the current mode (no immediate repeats). Key sets the pitch (C3 = original).
* Click a node = select + audition (sound only on click/key, never on hover). Double-click = promote to centre (Mode 2 bounces the layers). Triple-click = send to the other mode and save to the library. Drag a node out of the plugin = 24-bit WAV. *Export kit* writes centre + 8 variations + library as WAVs.
* Library folder: `~/Music/Mutate/Library` (WAV). Drop any WAV onto the plugin window to use it as the seed.
* Key release gates the voice with a 10 ms release.

Not ported from the web app: Companion tab (phone/mic recording) and the Presets tab (use the host's preset system - plugin state, including the loaded sample, is saved with the project).

## Fastest way into Logic (Mac)
```sh
cd mutate-juce && ./scripts/install-mac.sh
```
It builds the universal (Apple Silicon + Intel) ad-hoc-signed AU, installs it, removes the quarantine flag, runs `auval`, and tells you where to find it in Logic. No Mac to build on: push the folder to GitHub, run the **Build Mutate (macOS AU + VST3)** workflow, download `Mutate-Installer.pkg`, double-click it (right-click > Open if Gatekeeper complains), restart Logic.

## Build on macOS and use in Logic Pro (manual)

Requirements: Xcode command line tools / Xcode, CMake >= 3.22.

```sh
git clone <this folder>  &&  cd mutate-juce          # JUCE 8.0.6 is downloaded automatically by CMake
cmake -B build -G Xcode
cmake --build build --config Release --parallel
```
`COPY_PLUGIN_AFTER_BUILD` installs the AU to `~/Library/Audio/Plug-Ins/Components/Mutate.component` (and the VST3 to `~/Library/Audio/Plug-Ins/VST3`). Then:

```sh
auval -v aumu Mut1 Ynlf          # validate the AU (should end with AU VALIDATION SUCCEEDED)
killall -9 AudioComponentRegistrar   # force a rescan if Logic doesn't see it
```
In Logic: open the Plug-in Manager (Mixer > Plug-in manager), *Reset & Rescan Selection* if needed, then create a **Software Instrument** track, click the instrument slot > AU Instruments > Mutate > Stereo.
First launch of an unsigned build: if macOS blocks it, run `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Mutate.component`.

No Mac? Push this folder to GitHub: `.github/workflows/build-mac.yml` builds the universal AU + VST3 + Standalone on a macOS runner and uploads them as an artifact.

## Linux build / tests (what was run during development)
```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
build/mutate_test                                   # DSP core tests (pitch lock, limiter, live==baked, release, mode 2)
xvfb-run build/mutate_processor_test_artefacts/Release/mutate_processor_test   # processor: bake, keys, audition, random trigger, editor paint
```

## Phone companion hand-off (Inbox)
The plugin watches `~/Music/Mutate/Inbox`. Any audio file the phone app puts there (WAV/AIFF/FLAC/M4A/CAF/MP3) is picked up once it stops growing, trimmed of leading silence, tuned to C, saved to the Library as `Mutate_Phone_<name>.wav` (so it immediately becomes a **Mode 2 layer source** and a **Random Trigger** pick), and the original is moved to `Inbox/processed`.
* **Use last phone recording** button, or enable **Auto-seed**, makes the newest recording the **Mode 1 seed**.
* Transport is just a folder: point the phone app's export at iCloud Drive and symlink/sync `~/Music/Mutate/Inbox` to that folder (or AirDrop/Finder-share into it). A later network/Bonjour transfer can write into the same folder with no plugin change.

### Upgrading from an earlier build
The AU identity changed (manufacturer `Ynlf`, shown in Logic under the **youngernextlife** folder). Remove the old one first, then rescan:
```sh
sudo rm -rf /Library/Audio/Plug-Ins/Components/Mutate.component /Library/Audio/Plug-Ins/VST3/Mutate.vst3
rm -rf ~/Library/Audio/Plug-Ins/Components/Mutate.component
killall -9 AudioComponentRegistrar
```

## Updating (no manual downloads)
Every push to `main` builds on a Mac runner and publishes the **latest** release. On your Mac, double-click **Update Mutate.command** (one-time: `brew install gh && gh auth login`). It installs the new AU/VST3 for your user and rescans; restart Logic to load it.
