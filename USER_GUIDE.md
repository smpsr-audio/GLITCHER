# gLiTcHeR user guide

## How it works
gLiTcHeR keeps the last 16 seconds of the audio passing through it. A beat clock divides each bar into slices
(1/1 to 1/64). At the start of every slice:
1. the 16-step pattern says whether this slice is allowed to glitch (lit step) or must pass clean (dark step),
2. **Probability** decides whether an allowed slice does glitch,
3. the chosen mode plays for that slice, with a very short cross-fade at each change.

## Views
**01 Slicer**: waveform and slice grid, tempo (taken from the host when Host sync is on), Swing, slice length
buttons, 16-step pattern with Randomise / All on / Clear. A yellow outline marks the current step. Letters above
the slices show what played: C cut, R repeat, S stutter, V reverse, L roll, H shuffle, T tape stop, F freeze.

**02 Glitch**: choose a mode, then Probability, Density, Feedback, Freeze and Surprise me.

| Mode | Effect |
| --- | --- |
| Beat Cut | Mutes the slice. |
| Repeat | Loops the previous slice. |
| Stutter | Repeats the start of the slice; Density sets the speed. |
| Reverse | Plays the previous slice backwards. |
| Roll | Repeats that speed up. |
| Shuffle | Re-orders the slices of the previous bar. |
| Tape Stop | The audio slows to a halt. |
| Freeze | Holds a window of audio as a granular cloud. |
| Random | A different effect on each hit. |

**03 Sound**: Dry/wet, Output level, Bit depth, Sample-rate hold, Low-pass, High-pass, Resonance, Stereo width,
Pitch (±12 semitones), Granular amount and Grain size.

Drag a slider to set it; double-tap to reset it. Presets: Init, Beat Cutter, Stutter Machine, Roll Fill,
Reverse Wash, Tape Stop Drop, Freeze Cloud, Lo-Fi Shuffle, Chaos.

## Stand-alone app
1. Press **Load audio** and choose a file, or press **Demo**.
2. Choose the number of bars the file contains and press **Fit tempo**. The app suggests a bar count and sets the
   tempo for you when loading.
3. Press **Play**. The file loops and is glitched live.

## In Logic Pro or GarageBand for iPad
Open the app once, then add "SMPSR Audio: gLiTcHeR" as an Audio Unit effect. With **Host sync** on, slices follow
the host tempo and playhead; with it off, the Tempo setting is used. All controls are automatable. In GarageBand
drag the lower right corner of the plug-in to enlarge it; the interface scales to fit.
