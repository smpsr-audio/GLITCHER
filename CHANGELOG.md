# Changelog

## 2.2
- Each glitch effect has its own colour on the Glitch page, the step pads, the slice letters and the status line.
- Per-step effects: every sequencer step can follow the main mode or use any other effect (16 new automatable
  parameters, `stepMode1`..`stepMode16`). Random FX / FX: main buttons. New factory preset "Step Mix".

## 2.1
- App icon is now an H with a yellow horizontal line.
- User presets: save, overwrite, delete; the header shows the current preset (star = edited). Opens with Lo-Fi Shuffle.
- Stand-alone: automatic tempo and bar detection (on load and with the Auto tempo button).
- Plug-in automation: host automation events are now applied in the render block, parameter reads come from the
  engine, the UI follows automation, and UI moves are sent as touch/release for Touch and Latch recording.

## 2.0 - gLiTcHeR
- Renamed and rebranded from GLITCHER to gLiTcHeR, with a new stroke wordmark and app icon.
- New C++ audio engine shared by the app and the plug-in (replaces the earlier Swift DSP).
- Beat Slicer, Glitch Engine and Sound views now drive real audio: slices 1/1-1/64, a working 16-step
  pattern, nine glitch modes, swing, feedback, bit-crush, sample-rate hold, resonant filters, pitch, granular, width.
- Host tempo and transport sync in the AUv3; factory presets; state saving; resizable interface.
- Stand-alone app: audio file import, real waveform, looping playback, demo loop, tempo fitting.
- Builds: Codemagic and GitHub Actions each have a compile check (with engine tests) and an unsigned IPA.
  The optional signed TestFlight workflow was removed.
