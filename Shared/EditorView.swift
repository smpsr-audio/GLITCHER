import SwiftUI

// gLiTcHeR editor. Laid out on a fixed 760 x 520 canvas (+44 for the stand-alone transport strip)
// and scaled uniformly to whatever size the host or the iPad gives it. That is how the plug-in
// can be enlarged in GarageBand and Logic.

private let modeBlurbs: [String] = [
    "Plays the slice, or silences it. Classic beat chopping.",
    "Latches the previous slice and loops it.",
    "Repeats the start of the slice, faster with density.",
    "Plays the previous slice backwards.",
    "Accelerating repeats that roll into the next slice.",
    "Swaps slices around within the bar.",
    "Slows the audio to a stop with a tape-style drop.",
    "Holds a window of audio as a granular cloud.",
    "Picks a different effect for every hit."
]

struct GLITCHEREditor: View {
    @ObservedObject var controls: GLITCHERControls
    @State private var tab = 0
    @State private var showGuide = false

    private var baseSize: CGSize {
        CGSize(width: 760, height: controls.isStandalone ? 564 : 520)
    }

    var body: some View {
        GeometryReader { geo in
            let base = baseSize
            let fit = Swift.min(geo.size.width / base.width, geo.size.height / base.height)
            let scale = Swift.max(0.2, Swift.min(fit, controls.maxScale))
            EditorContent(controls: controls, tab: $tab, showGuide: $showGuide)
                .frame(width: base.width, height: base.height)
                .scaleEffect(scale, anchor: .center)
                .frame(width: geo.size.width, height: geo.size.height)
        }
        .background(LM.bg.ignoresSafeArea())
        .sheet(isPresented: $showGuide) {
            GuideView(onClose: { showGuide = false })
        }
    }
}

private struct EditorContent: View {
    @ObservedObject var controls: GLITCHERControls
    @Binding var tab: Int
    @Binding var showGuide: Bool
    private let poll = Timer.publish(every: 0.1, on: .main, in: .common).autoconnect()

    var body: some View {
        VStack(spacing: 10) {
            HeaderBar(controls: controls, showGuide: $showGuide)
            TabBar(tab: $tab)
            Group {
                if tab == 0 {
                    SlicerView(controls: controls)
                } else if tab == 1 {
                    GlitchView(controls: controls)
                } else {
                    SoundView(controls: controls)
                }
            }
            .frame(maxWidth: .infinity, minHeight: 362, maxHeight: 362, alignment: .top)
            FooterBar(controls: controls)
            if controls.isStandalone {
                TransportStrip(controls: controls)
            }
        }
        .padding(14)
        .background(LM.bg)
        .onReceive(poll) { _ in controls.pollEngine() }
    }
}

// MARK: - Header and tabs

private struct HeaderBar: View {
    @ObservedObject var controls: GLITCHERControls
    @Binding var showGuide: Bool
    @State var showSave = false
    @State var newName = ""

    private var presetLabel: String {
        controls.presetName + (controls.presetEdited ? " *" : "")
    }

    var body: some View {
        HStack(spacing: 12) {
            Wordmark().frame(height: 24)
            Text("BY SMPSR AUDIO").lmCaption()
            Spacer()
            Text("PRESET").lmCaption()
            Menu {
                Section("Factory") {
                    ForEach(0..<GLPresets.all.count, id: \.self) { i in
                        Button(GLPresets.all[i].name) { controls.applyPreset(i) }
                    }
                }
                if !controls.userPresetNames.isEmpty {
                    Section("User") {
                        ForEach(controls.userPresetNames, id: \.self) { name in
                            Button(name) { controls.loadUserPreset(name) }
                        }
                    }
                }
                Section {
                    if controls.presetIsUser {
                        Button("Save \"\(controls.presetName)\"") { controls.saveUserPreset(controls.presetName) }
                    }
                    Button("Save as new preset...") {
                        newName = ""
                        showSave = true
                    }
                    if !controls.userPresetNames.isEmpty {
                        Menu("Delete user preset") {
                            ForEach(controls.userPresetNames, id: \.self) { name in
                                Button(name, role: .destructive) { controls.deleteUserPreset(name) }
                            }
                        }
                    }
                }
            } label: {
                Text(presetLabel.uppercased())
                    .font(.system(size: 11, weight: .bold))
                    .tracking(1.2)
                    .foregroundColor(LM.accent)
                    .lineLimit(1)
                    .frame(minWidth: 150, maxWidth: 210)
                    .padding(.horizontal, 12)
                    .frame(minHeight: 30)
                    .overlay(RoundedRectangle(cornerRadius: 8).stroke(LM.track, lineWidth: 1))
            }
            GLAction(title: "Guide") { showGuide = true }
        }
        .frame(height: 30)
        .alert("Save preset", isPresented: $showSave) {
            TextField("Name", text: $newName)
            Button("Save") { controls.saveUserPreset(newName) }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("Saves the current settings (not tempo or host sync).")
        }
    }
}

private struct TabBar: View {
    @Binding var tab: Int
    private let titles = ["01  SLICER", "02  GLITCH", "03  SOUND"]

    var body: some View {
        HStack(spacing: 24) {
            ForEach(0..<3, id: \.self) { i in
                Button(action: { tab = i }) {
                    VStack(spacing: 5) {
                        Text(titles[i])
                            .font(.system(size: 12, weight: .bold))
                            .tracking(1.6)
                            .foregroundColor(tab == i ? LM.text : LM.muted)
                        Rectangle()
                            .fill(tab == i ? LM.accent : Color.clear)
                            .frame(height: 2)
                    }
                    .frame(minWidth: 96)
                }
                .buttonStyle(.plain)
            }
            Spacer()
        }
        .frame(height: 28)
    }
}

// MARK: - Shared slider helper

private func glBar(_ controls: GLITCHERControls, _ id: String, _ title: String,
                   log: Bool = false, disabled: Bool = false,
                   format: @escaping (Double) -> String = GLFormat.percent) -> GLBar {
    let p = GLParams.byId[id]
    let lo = Double(p?.min ?? 0)
    let hi = Double(p?.max ?? 1)
    return GLBar(title: title,
                 value: controls.binding(id),
                 range: lo...hi,
                 defaultValue: Double(p?.def ?? 0),
                 logarithmic: log,
                 disabled: disabled,
                 format: format,
                 onBegin: { controls.beginGesture(id) },
                 onEnd: { controls.endGesture(id) })
}

// MARK: - 01 Slicer

private struct SlicerView: View {
    @ObservedObject var controls: GLITCHERControls

    private var synced: Bool { controls.value("sync") > 0.5 && !controls.isStandalone }

    var body: some View {
        VStack(spacing: 12) {
            WaveformView(controls: controls)
                .frame(height: 114)

            HStack(alignment: .center, spacing: 20) {
                if synced {
                    HostTempo(controls: controls)
                        .frame(width: 250, alignment: .leading)
                } else {
                    glBar(controls, "bpm", "Tempo", format: { String(format: "%.1f BPM", $0) })
                        .frame(width: 250)
                }
                if !controls.isStandalone {
                    GLPill(title: "Host sync", isOn: Binding<Bool>(
                        get: { controls.value("sync") > 0.5 },
                        set: { controls.tap("sync", $0 ? 1 : 0) }))
                }
                glBar(controls, "swing", "Swing")
                    .frame(maxWidth: .infinity)
            }

            VStack(alignment: .leading, spacing: 6) {
                GLHeading(text: "Slice length")
                HStack(spacing: 6) {
                    ForEach(0..<GLParams.divisionNames.count, id: \.self) { i in
                        DivisionButton(controls: controls, index: i)
                    }
                }
            }

            VStack(alignment: .leading, spacing: 6) {
                HStack {
                    GLHeading(text: "Pattern")
                    GLAction(title: "Randomise") { controls.randomizePattern() }
                    GLAction(title: "All on") { controls.setAllSteps(true) }
                    GLAction(title: "Clear") { controls.setAllSteps(false) }
                    GLAction(title: "Random FX") { controls.randomizeStepModes() }
                    GLAction(title: "FX: main") { controls.resetStepModes() }
                }
                StepRow(controls: controls)
            }
        }
    }
}

private struct HostTempo: View {
    @ObservedObject var controls: GLITCHERControls
    var body: some View {
        TimelineView(.periodic(from: Date(), by: 0.2)) { _ in
            let snap = controls.snapshot()
            VStack(alignment: .leading, spacing: 3) {
                Text("TEMPO (FROM HOST)").lmCaption()
                Text(String(format: "%.1f BPM", snap.tempo))
                    .font(.system(size: 20, weight: .semibold, design: .monospaced))
                    .foregroundColor(LM.text)
            }
        }
    }
}

private struct DivisionButton: View {
    @ObservedObject var controls: GLITCHERControls
    let index: Int

    var body: some View {
        let selected = Int(controls.value("division").rounded()) == index
        Button(action: { controls.tap("division", Double(index)) }) {
            Text(GLParams.divisionNames[index])
                .font(.system(size: 13, weight: .bold, design: .monospaced))
                .foregroundColor(selected ? LM.bg : LM.text)
                .frame(maxWidth: .infinity, minHeight: 32)
                .background(selected ? LM.accent : Color.clear, in: RoundedRectangle(cornerRadius: 8))
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(selected ? Color.clear : LM.track, lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}

private struct StepRow: View {
    @ObservedObject var controls: GLITCHERControls

    var body: some View {
        TimelineView(.periodic(from: Date(), by: 1.0 / 15.0)) { _ in
            let snap = controls.snapshot()
            let active = snap.step
            HStack(spacing: 5) {
                ForEach(0..<16, id: \.self) { i in
                    StepCell(controls: controls,
                             index: i,
                             current: i == active && controls.isRunning(snap))
                }
            }
        }
    }
}

/// One pattern step: the pad switches the step on or off and takes the colour of its effect;
/// the tag underneath opens a menu to choose a different effect for this step.
private struct StepCell: View {
    @ObservedObject var controls: GLITCHERControls
    let index: Int
    let current: Bool

    var body: some View {
        let on = controls.stepOn(index)
        let sel = controls.stepModeSelection(index)
        let color = LM.modeColor(controls.effectiveMode(index))
        VStack(spacing: 3) {
            Button(action: { controls.toggleStep(index) }) {
                RoundedRectangle(cornerRadius: 6)
                    .fill(on ? color : LM.raised)
                    .frame(height: 34)
                    .overlay(RoundedRectangle(cornerRadius: 6)
                        .stroke(on ? Color.clear : color.opacity(0.45), lineWidth: 1.5))
                    .overlay(RoundedRectangle(cornerRadius: 6)
                        .stroke(current ? LM.text : Color.clear, lineWidth: 3))
            }
            .buttonStyle(.plain)

            Menu {
                Button("Main (follow Mode)") { controls.setStepMode(index, 0) }
                ForEach(0..<GLParams.modeNames.count, id: \.self) { m in
                    Button(GLParams.modeNames[m]) { controls.setStepMode(index, m + 1) }
                }
            } label: {
                Text(sel == 0 ? "MAIN" : LM.modeTag(sel - 1))
                    .font(.system(size: 9, weight: .bold))
                    .tracking(0.4)
                    .foregroundColor(sel == 0 ? LM.muted : color)
                    .frame(maxWidth: .infinity, minHeight: 20)
                    .background(LM.surface, in: RoundedRectangle(cornerRadius: 4))
                    .overlay(RoundedRectangle(cornerRadius: 4)
                        .stroke(sel == 0 ? LM.line : color.opacity(0.7), lineWidth: 1))
            }

            Text("\(index + 1)")
                .font(.system(size: 9, weight: .semibold))
                .foregroundColor(index % 4 == 0 ? LM.accent : LM.muted)
        }
        .frame(maxWidth: .infinity)
    }
}

// MARK: - 02 Glitch

private struct GlitchView: View {
    @ObservedObject var controls: GLITCHERControls

    var body: some View {
        HStack(alignment: .top, spacing: 20) {
            VStack(alignment: .leading, spacing: 10) {
                GLHeading(text: "Mode")
                let columns = [GridItem(.flexible(), spacing: 8),
                               GridItem(.flexible(), spacing: 8),
                               GridItem(.flexible(), spacing: 8)]
                LazyVGrid(columns: columns, spacing: 8) {
                    ForEach(0..<GLParams.modeNames.count, id: \.self) { i in
                        ModeButton(controls: controls, index: i)
                    }
                }
                Text(modeBlurb(Int(controls.value("mode").rounded())))
                    .font(.system(size: 13))
                    .foregroundColor(LM.modeColor(Int(controls.value("mode").rounded())))
                    .fixedSize(horizontal: false, vertical: true)
                Text("Steps set to MAIN on page 1 use this effect. Each step can be given its own effect there.")
                    .font(.system(size: 11))
                    .foregroundColor(LM.muted)
                    .fixedSize(horizontal: false, vertical: true)
                Spacer(minLength: 0)
            }
            .frame(width: 400)

            VStack(alignment: .leading, spacing: 16) {
                GLHeading(text: "Chance")
                glBar(controls, "probability", "Probability")
                glBar(controls, "density", "Density")
                glBar(controls, "feedback", "Feedback")
                HStack(spacing: 10) {
                    GLPill(title: "Freeze", isOn: Binding<Bool>(
                        get: { controls.value("freeze") > 0.5 },
                        set: { controls.tap("freeze", $0 ? 1 : 0) }))
                    GLAction(title: "Surprise me", filled: true) { controls.surprise() }
                }
                Spacer(minLength: 0)
            }
            .frame(maxWidth: .infinity)
        }
    }

    private func modeBlurb(_ i: Int) -> String {
        (i >= 0 && i < modeBlurbs.count) ? modeBlurbs[i] : ""
    }
}

private struct ModeButton: View {
    @ObservedObject var controls: GLITCHERControls
    let index: Int

    var body: some View {
        let selected = Int(controls.value("mode").rounded()) == index
        let color = LM.modeColor(index)
        Button(action: { controls.tap("mode", Double(index)) }) {
            VStack(spacing: 4) {
                Text(String(format: "%02d", index + 1))
                    .font(.system(size: 10, weight: .semibold, design: .monospaced))
                    .foregroundColor(selected ? LM.bg : color.opacity(0.7))
                Text(GLParams.modeNames[index].uppercased())
                    .font(.system(size: 12, weight: .bold))
                    .tracking(1)
                    .foregroundColor(selected ? LM.bg : color)
            }
            .frame(maxWidth: .infinity, minHeight: 64)
            .background(selected ? color : LM.surface, in: RoundedRectangle(cornerRadius: 10))
            .overlay(RoundedRectangle(cornerRadius: 10).stroke(selected ? Color.clear : color.opacity(0.35), lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}

// MARK: - 03 Sound

private struct SoundView: View {
    @ObservedObject var controls: GLITCHERControls

    var body: some View {
        HStack(alignment: .top, spacing: 20) {
            VStack(alignment: .leading, spacing: 14) {
                GLHeading(text: "Output")
                glBar(controls, "mix", "Dry / wet")
                glBar(controls, "output", "Output level", format: GLFormat.gain)
                GLHeading(text: "Lo-fi")
                glBar(controls, "crush", "Bit depth", format: GLFormat.bits)
                glBar(controls, "rateReduce", "Sample-rate hold", log: true, format: GLFormat.holdSamples)
                Spacer(minLength: 0)
            }
            .frame(maxWidth: .infinity)

            VStack(alignment: .leading, spacing: 14) {
                GLHeading(text: "Filter")
                glBar(controls, "cutoff", "Low-pass", log: true, format: GLFormat.hz)
                glBar(controls, "hpCutoff", "High-pass", log: true, format: GLFormat.hz)
                glBar(controls, "resonance", "Resonance")
                glBar(controls, "width", "Stereo width")
                Spacer(minLength: 0)
            }
            .frame(maxWidth: .infinity)

            VStack(alignment: .leading, spacing: 14) {
                GLHeading(text: "Pitch and grains")
                glBar(controls, "pitch", "Pitch", format: GLFormat.semitones)
                glBar(controls, "grain", "Granular")
                glBar(controls, "grainSize", "Grain size", format: GLFormat.ms)
                Spacer(minLength: 0)
            }
            .frame(maxWidth: .infinity)
        }
    }
}

// MARK: - Footer and transport

private struct Meter: View {
    let label: String
    let level: Float

    var body: some View {
        HStack(spacing: 6) {
            Text(label).lmCaption()
            GeometryReader { geo in
                let f = CGFloat(Swift.min(Swift.max(level, 0), 1))
                ZStack(alignment: .leading) {
                    RoundedRectangle(cornerRadius: 2).fill(LM.track)
                    RoundedRectangle(cornerRadius: 2)
                        .fill(level > 0.98 ? Color.red : LM.accent)
                        .frame(width: geo.size.width * f)
                }
            }
            .frame(width: 70, height: 5)
        }
    }
}

private struct FooterBar: View {
    @ObservedObject var controls: GLITCHERControls

    var body: some View {
        TimelineView(.periodic(from: Date(), by: 0.1)) { _ in
            let snap = controls.snapshot()
            HStack(spacing: 16) {
                Text(String(format: "%.1f BPM", snap.tempo))
                    .font(.system(size: 11, weight: .semibold, design: .monospaced))
                    .foregroundColor(LM.text)
                Text(controls.isStandalone ? "INTERNAL CLOCK" : (snap.synced ? "HOST SYNC" : "FREE RUN"))
                    .lmCaption(snap.synced ? LM.accent : LM.muted)
                Text(eventName(snap.kind).uppercased()).lmCaption(snap.kind == 0 ? LM.muted : LM.modeColor(snap.kind - 1))
                Spacer()
                if !controls.statusMessage.isEmpty {
                    Text(controls.statusMessage).lmCaption(LM.accent)
                }
                Meter(label: "IN", level: snap.inLevel)
                Meter(label: "OUT", level: snap.outLevel)
            }
        }
        .frame(height: 22)
    }

    private func eventName(_ kind: Int) -> String {
        if kind <= 0 { return "clean" }
        let names = GLParams.modeNames
        return kind - 1 < names.count ? names[kind - 1] : ""
    }
}

private struct TransportStrip: View {
    @ObservedObject var controls: GLITCHERControls

    var body: some View {
        HStack(spacing: 10) {
            GLAction(title: controls.samplePlaying ? "Stop" : "Play", filled: !controls.samplePlaying) {
                controls.sampler?.togglePlay()
            }
            Text(controls.sampleName.isEmpty ? "No audio loaded" : controls.sampleName)
                .font(.system(size: 12, weight: .medium))
                .foregroundColor(LM.text)
                .lineLimit(1)
                .frame(maxWidth: .infinity, alignment: .leading)
            Menu {
                ForEach([1, 2, 4, 8, 16], id: \.self) { b in
                    Button("\(b) bar" + (b == 1 ? "" : "s")) { controls.sampleBars = b }
                }
            } label: {
                Text("\(controls.sampleBars) BAR" + (controls.sampleBars == 1 ? "" : "S"))
                    .lmCaption(LM.text)
                    .padding(.horizontal, 12)
                    .frame(minHeight: 30)
                    .overlay(RoundedRectangle(cornerRadius: 8).stroke(LM.track, lineWidth: 1))
            }
            GLAction(title: "Auto tempo") { controls.sampler?.autoTempo() }
            GLAction(title: "Fit tempo") { controls.sampler?.fitTempo(bars: controls.sampleBars) }
            GLAction(title: "Demo") { controls.sampler?.loadDemo() }
            GLAction(title: "Load audio", filled: true) { controls.sampler?.requestImport() }
        }
        .frame(height: 44)
    }
}
