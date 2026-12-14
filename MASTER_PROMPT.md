# MASTER PROMPT: Mutate One-Shot Suite (native AU instrument for Logic Pro)

## Goal
Build **Mutate**, a native macOS Audio Unit instrument (JUCE 8 / C++17 / CMake) that loads in Logic Pro from day one under **youngernextlife > Mutate**, and that I can update from any Claude Code session with a one-double-click install. Also ship VST3 + Standalone. The plugin takes a one-shot sample and mutates it into new one-shots, combines samples, and later receives recordings from my phone companion app.

## Non-negotiable delivery rules (do these FIRST, before any feature)
1. Milestone 0 is an empty-but-valid AU instrument that passes `auval -v aumu Mut1 Ynlf` on a macOS CI runner and appears in Logic. No features until this works end to end.
2. Identity: company `youngernextlife`, manufacturer code `Ynlf`, plugin code `Mut1`, AU type MusicDevice (`IS_SYNTH`, MIDI in, stereo out), bundle id `com.youngernextlife.mutate`. Never change these once released (Logic caches by code).
3. Repo: `youngernextlife/mutatev1` (private). GitHub Actions on **macos-15** (macos-14 jobs get cancelled on this account). Universal arm64+x86_64, ad-hoc signed (`CODE_SIGN_IDENTITY "-"`).
4. Every push to `main` builds, runs `auval`, and republishes the **latest** release (`Mutate-Plugins.zip`, `Mutate-Installer.pkg`, `Mutate-Standalone.zip`). `Update Mutate.command` on my Mac downloads it with `gh`, installs to `~/Library/Audio/Plug-Ins`, clears quarantine, re-signs ad hoc, kills `AudioComponentRegistrar`, runs `auval`. If my Mac is attached through Remote Control, build and install there directly instead.
5. The plugin constructor must not touch the disk, network or threads' heavy work. Scan the library and inbox from a timer after load. Audio thread: no allocation, no locks that can block, no file IO.
6. A master soft limiter on the output; live voices limited after stereo widening; never exceed 0.89 per voice; no NaN/Inf can reach the host. Test at 44.1/48/96 kHz and block sizes 32-2048.
7. Test before every push: DSP core tests, a fuzz test (7 source types x 9 variations x 3 sample rates x 3 pitches), and a headless processor test (bake both modes, MIDI, release, random trigger, inbox). Report failures plainly.
8. Be honest about what was verified: say what ran on Linux, what ran on the macOS runner, and what has not been opened in Logic.

## Architecture
* `MutateCore` static library, plain C++17, no JUCE: analysis, genome, hybrid voice, Mode 2 combiner. Same code bakes previews offline and plays live keys.
* JUCE plugin: `AudioProcessorValueTreeState` params, XML state (including the seed sample), background `ThreadPool` bakes, banks published to the audio thread through a SpinLock-guarded `shared_ptr` with a graveyard so the audio thread never frees memory.
* Editor: clean **white** UI, no dark mode (set a light LookAndFeel); 9 nodes (centre + 8 variations) radiating by divergence, MIDI keyboard, Mode 2 layer rows, status line. Plain ASCII strings.

## Product rules
* Every sample is trimmed of leading silence and tuned to the nearest C on import. Key C3 (MIDI 60) plays the original pitch.
* Sound only on click or key press, never on hover. Key release gates the voice with a 10 ms release.
* Click = select + audition. Double-click = promote to centre (Mode 2 bounces the layers). Triple-click = send to the other mode and save to the library. Every node: Add to Library and drag-out 24-bit WAV. Export kit button.
* **Mode 1 Resynth**: analyse the sample's "sonic DNA" (harmonics, noise, envelope, 24-band spectrum, formants); 7 genes (partials, FM/inharmonic, formants, filter, noise, transient, micro-modulation); hybrid voice = original transient core handed over phase-matched to an oscillator/FM/noise body; Mutation depth sets how far the 8 branches diverge; safety limiter.
* **Mode 2 Combine**: phase-safe layer combiner from the library. Root layer pan 0, others at +-0.15..0.35, per layer volume / reverse / +-12 octave / 0.5x-1x-2x / lock; align onsets; check polarity and +-1.4 ms nudge on the low band; duplicate guard; resonance suppressor; bus compressor; Randomize and Effects intensity.
* **Random Trigger** button: each key picks a random library one-shot or one of the current mode's variations (source selectable; no immediate repeats). Key sets pitch.
* No arp, no stutter.
* Library: `~/Music/Mutate/Library` (WAV). Drop a WAV on the window to load a seed.

## Phone companion hand-off
Watch `~/Music/Mutate/Inbox`. When a file stops growing: trim + tune to C, save to the library as `Mutate_Phone_<name>.wav`, archive the original to `Inbox/processed`. It becomes a Mode 2 layer source and a Random Trigger pick; "Use last phone recording" or "Auto-seed" makes it the Mode 1 seed. Transport is just a folder (iCloud Drive / AirDrop); later transports write to the same folder.

## Roadmap after Milestone 0
1. Mode 1 end to end with the node UI. 2. Library + drag-out + export. 3. Mode 2 + layer editor. 4. Random Trigger. 5. Inbox + phone app. 6. iOS/AUv3 target with a touch layout (core is already portable). 7. Preset browser, per-node A/B, undo.

## How we work
Small steps. After each change: run tests, push, wait for the macOS build, report the result, and give me one instruction ("double-click Update Mutate.command, restart Logic"). When something fails in Logic I will paste the exact message; ask for the Console.app crash log if needed. Keep this prompt and the README current.

## Existing code to start from
`youngernextlife/mutatev1` already contains a working core, plugin, editor, tests, CI and updater. Start from it rather than from scratch unless it blocks Milestone 0.
