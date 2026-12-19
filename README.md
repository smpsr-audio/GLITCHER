# gLiTcHeR

![gLiTcHeR](Docs/gLiTcHeR-wordmark.png)

**gLiTcHeR** by SMPSR Audio is a beat-cutting and glitch effect for iPad, as a stand-alone app and as an
AUv3 plug-in for Logic Pro for iPad and GarageBand for iPad. Lemonyde look: near-black, cream, lemon.

Slice the incoming audio from 1/1 to 1/64, gate the slices with a 16-step pattern, and glitch them with
Beat Cut, Repeat, Stutter, Reverse, Roll, Shuffle, Tape Stop, Freeze or Random. Then bit-crush, decimate,
filter, pitch-shift and granulate the result.

## Layout of the repository

| Folder | What it is |
| --- | --- |
| `Engine/` | The audio engine: C++17, plain-C API, no dependencies. Used by both the app and the plug-in. |
| `Shared/` | SwiftUI interface (Slicer / Glitch / Sound views, wordmark, widgets, guide). Used by both. |
| `App/` | Stand-alone iPad app: sample import (WAV/AIFF/other formats AVFoundation reads), playback, asset catalog with app icon. |
| `AudioUnit/` | The AUv3 effect and its view controller (one file). |
| `Tests/` | 1,600+ automated checks of the audio engine. |
| `project.yml` | XcodeGen description; the Xcode project is generated in CI. |
| `codemagic.yaml`, `.github/workflows/` | Two builds each: compile check and unsigned IPA. |

## Building

**Codemagic**: add the repository, choose the `codemagic.yaml` configuration.
- `gLiTcHeR compile check` runs on every push: engine tests, then a simulator build of app and plug-in.
- `gLiTcHeR unsigned IPA` runs on pushes to `main` and produces `gLiTcHeR-unsigned.ipa`.

**GitHub Actions**: the same two jobs (`compile-check.yml`, `ios-build.yml`).

No signing, TestFlight or Apple account is set up. The unsigned IPA has to be re-signed (for example with
a sideloading tool) before it installs on a device.

Locally on a Mac: `brew install xcodegen && xcodegen generate`, open `GLITCHER.xcodeproj`.
Engine tests alone: `c++ -std=c++17 -O2 -IEngine Engine/GlitcherEngine.cpp Tests/engine_tests.cpp && ./a.out`.

## Plug-in identity

Audio Unit type `aufx`, subtype `Glch`, manufacturer `Smps`. Bundle IDs `audio.smpsr.glitcher` and
`audio.smpsr.glitcher.au`. Shown in hosts as "SMPSR Audio: gLiTcHeR". The Xcode targets keep their
internal names `GLITCHER` and `GLITCHERAudioUnit`.

## What is tested, and what is not

Honest status:
- **Tested**: the C++ engine, by 1,600+ automated checks (slicing, every mode, pattern gating, bit-crush, sample-rate
  hold, filters, pitch, granular, host sync, sampler, stability with random settings, odd sample rates).
  It also ran cleanly under AddressSanitizer and UBSan and compiles without warnings on g++ and clang++.
- **Not compiled yet**: the Swift code was written without a Swift compiler available. The first CI run is
  the first real compile; if it reports errors, send the log and they can be fixed quickly.
- **Not tested on a device**: AUv3 discovery in Logic Pro and GarageBand, host tempo behaviour,
  GarageBand resizing and real-time performance on an iPad have not been verified.

## Scope and limits

- Tempo detection works on loops and clearly rhythmic audio (it analyses the first 90 s and assumes the file starts on a bar). It has been tested on synthetic click tracks and the demo loop, not on a library of real music.
- Stand-alone app plays a loaded file or the built-in demo loop through the engine. It does not process live
  input; use the plug-in for that.
- Time signature is assumed to be 4/4.
- Reverse, Repeat and Shuffle use audio that already passed, so in the plug-in they act one slice
  (Shuffle: one bar) later than the source.
- The pitch shifter adds a few milliseconds of latency.

## Licence and origin

MIT, see `LICENSE`. The engine is original code written for this project. No code was copied from Livecut
(GPL), DaisySP or astralay, and none of them is included; the design follows the same ideas (slicing,
stutter, tape stop, SVF filter, bit-crush) using standard DSP techniques.
