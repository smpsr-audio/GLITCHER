# Changelog

## 2.0 - gLiTcHeR
- Renamed and rebranded from GLITCHER to gLiTcHeR, with a new stroke wordmark and app icon.
- New C++ audio engine shared by the app and the plug-in (replaces the earlier Swift DSP).
- Beat Slicer, Glitch Engine and Sound views now drive real audio: slices 1/1-1/64, a working 16-step
  pattern, nine glitch modes, swing, feedback, bit-crush, sample-rate hold, resonant filters, pitch, granular, width.
- Host tempo and transport sync in the AUv3; factory presets; state saving; resizable interface.
- Stand-alone app: audio file import, real waveform, looping playback, demo loop, tempo fitting.
- Builds: Codemagic and GitHub Actions each have a compile check (with engine tests) and an unsigned IPA.
  The optional signed TestFlight workflow was removed.
