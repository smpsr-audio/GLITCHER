import SwiftUI

private struct GuideSection: View {
    let title: String
    let text: String
    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(title.uppercased()).lmCaption(LM.accent)
            Text(text)
                .font(.body)
                .foregroundColor(LM.text)
                .fixedSize(horizontal: false, vertical: true)
        }
    }
}

/// In-app guide, shared by the stand-alone app and the AUv3 plug-in.
struct GuideView: View {
    var onClose: () -> Void = {}

    var body: some View {
        ZStack {
            LM.bg.ignoresSafeArea()
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    HStack {
                        Wordmark().frame(height: 34)
                        Spacer()
                        GLAction(title: "Close", filled: true) { onClose() }
                    }
                    Text("BY SMPSR AUDIO").lmCaption()

                    GuideSection(title: "What it does",
                                 text: "gLiTcHeR records the audio passing through it and re-cuts it in time with the beat. Each bar is divided into slices (1/1 to 1/64). On every slice the 16-step pattern decides whether the slice may be glitched, and Probability decides whether it is. The chosen effect then plays for that slice.")

                    GuideSection(title: "01 Slicer",
                                 text: "Shows the audio and the slice grid. Pick the slice length, set Swing, and edit the 16 steps: a lit step allows a glitch, a dark step passes the audio through clean. Randomise, All on and Clear help build patterns. A white outline follows the current step. Each step takes the colour of its effect. Under every step a small tag shows its effect: MAIN follows the mode chosen on page 2, or tap the tag to give that step its own effect (cut, repeat, stutter, reverse, roll, shuffle, tape stop, freeze or random). Random FX gives every step a random effect and FX: main sets them all back. Letters above the slices show what was played, in the effect's colour: C cut, R repeat, S stutter, V reverse, L roll, H shuffle, T tape stop, F freeze.")

                    GuideSection(title: "02 Glitch",
                                 text: "Choose the main effect from nine modes, each with its own colour: Beat Cut, Repeat, Stutter, Reverse, Roll, Shuffle, Tape Stop, Freeze or Random. Probability is how often a permitted step glitches. Density sets how fast stutters and rolls retrigger. Feedback recirculates the glitched audio. Freeze holds the audio as a granular cloud for as long as it is on. Surprise me randomises mode, chance and pattern.")

                    GuideSection(title: "03 Sound",
                                 text: "Dry / wet and Output level. Bit depth and Sample-rate hold are real bit-crushing and sample-and-hold decimation. Low-pass and High-pass are resonant filters, with Resonance and Stereo width. Pitch shifts the glitched audio by up to one octave either way, and Granular adds a cloud of short grains (Grain size sets their length).")

                    GuideSection(title: "Presets",
                                 text: "The PRESET button shows the current preset; a star means you have changed it since. Choose a factory or user preset from the menu. Save as new preset stores the current settings (not tempo or Host sync) under a name you type. Save overwrites the selected user preset, and Delete user preset removes one. The app and the plug-in each keep their own list of user presets. gLiTcHeR opens with Lo-Fi Shuffle.")

                    GuideSection(title: "Using it as a plug-in (Logic Pro, GarageBand)",
                                 text: "Open the app once so iPadOS registers the plug-in. In Logic Pro or GarageBand for iPad, add gLiTcHeR as an Audio Unit effect on a track. With Host sync on, the slices follow the host tempo and playhead. Turn it off to run on the Tempo setting. Drag the lower right corner of the plug-in window in GarageBand to enlarge it; the interface scales to fit. All controls are exposed as host parameters, so they can be automated. Moving a control in the plug-in is reported to the host as a touch, so Touch and Latch automation recording work.")

                    GuideSection(title: "Using the stand-alone app",
                                 text: "Press Load audio and pick a WAV or AIFF file (or press Demo for the built-in drum loop), then press Play. The file loops. On loading, the app listens to the audio and sets the tempo and bar count itself. Press Auto tempo to run the detection again, or choose the number of bars yourself and press Fit tempo to match the tempo to the loop. Detection works best on loops and clearly rhythmic material; check that the slice grid lines up with the beats. Drag a slider to change it, double-tap it to reset.")

                    GuideSection(title: "Good to know",
                                 text: "The effect assumes 4/4. In the plug-in, Reverse, Repeat and Shuffle work on audio that has already passed, so they affect the music one slice (or one bar for Shuffle) after it played. The pitch shifter adds a few milliseconds of delay. The stand-alone app plays loaded audio; it does not process live input.")

                    GuideSection(title: "Developer", text: "SMPSR Audio")
                }
                .padding(24)
                .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
    }
}
