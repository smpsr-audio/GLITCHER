import SwiftUI
import Combine

/// Implemented by the stand-alone app. Nil inside the AUv3.
protocol GLSamplerHost: AnyObject {
    func togglePlay()
    func loadDemo()
    func requestImport()
    func fitTempo(bars: Int)
}

struct GLPreset {
    let name: String
    let values: [String: Double]
}

enum GLPresets {
    static let all: [GLPreset] = [
        GLPreset(name: "Init", values: [:]),
        GLPreset(name: "Beat Cutter", values: [
            "mode": 0, "division": 3, "probability": 0.6, "density": 0.7]),
        GLPreset(name: "Stutter Machine", values: [
            "mode": 2, "division": 4, "probability": 0.55, "density": 0.8]),
        GLPreset(name: "Roll Fill", values: [
            "mode": 4, "division": 3, "probability": 0.5, "density": 0.6, "feedback": 0.2]),
        GLPreset(name: "Reverse Wash", values: [
            "mode": 3, "division": 2, "probability": 0.5, "feedback": 0.3, "grain": 0.3, "cutoff": 9000]),
        GLPreset(name: "Tape Stop Drop", values: [
            "mode": 6, "division": 2, "probability": 0.35]),
        GLPreset(name: "Freeze Cloud", values: [
            "mode": 7, "division": 1, "probability": 0.4, "grain": 0.5, "grainSize": 120,
            "width": 1.4, "hpCutoff": 150]),
        GLPreset(name: "Lo-Fi Shuffle", values: [
            "mode": 5, "division": 4, "probability": 0.7, "density": 0.8, "crush": 0.45,
            "rateReduce": 3, "cutoff": 7000]),
        GLPreset(name: "Chaos", values: [
            "mode": 8, "division": 4, "probability": 0.8, "density": 1, "feedback": 0.35,
            "grain": 0.25, "crush": 0.8]),
    ]
}

/// Parameter state shared by the stand-alone editor and the AUv3 editor.
/// Every UI change is forwarded through `onParameterChange` (AU parameter tree or engine).
final class GLITCHERControls: ObservableObject {
    @Published private(set) var values: [String: Double] = [:]

    var onParameterChange: ((String, Float) -> Void)?
    var snapshotProvider: (() -> LiveSnapshot)?
    /// Largest scale factor the editor may enlarge itself to.
    var maxScale: CGFloat = 3

    // Stand-alone extras (unused in the AUv3)
    weak var sampler: GLSamplerHost?
    @Published var sampleName = ""
    @Published var samplePeaks: [Float] = []
    @Published var sampleSeconds = 0.0
    @Published var sampleBars = 2
    @Published var samplePlaying = false
    @Published var statusMessage = ""

    var isStandalone: Bool { sampler != nil }

    init() {
        var initial: [String: Double] = [:]
        for p in GLParams.all { initial[p.id] = Double(p.def) }
        values = initial
    }

    // MARK: values

    func value(_ id: String) -> Double {
        if let v = values[id] { return v }
        return Double(GLParams.byId[id]?.def ?? 0)
    }

    /// UI-originated change: updates the model and forwards it.
    func set(_ id: String, _ newValue: Double) {
        guard let p = GLParams.byId[id] else { return }
        let c = Swift.min(Swift.max(newValue, Double(p.min)), Double(p.max))
        if values[id] != c { values[id] = c }
        onParameterChange?(id, Float(c))
    }

    /// Host-originated change (automation, preset): updates the model only.
    func applyFromHost(_ id: String, _ newValue: Double) {
        if values[id] != newValue { values[id] = newValue }
    }

    func binding(_ id: String) -> Binding<Double> {
        Binding<Double>(get: { self.value(id) }, set: { self.set(id, $0) })
    }

    func snapshot() -> LiveSnapshot {
        if let provider = snapshotProvider { return provider() }
        return LiveSnapshot()
    }

    /// True when the step highlight should follow the engine (always in the plug-in, only while playing stand-alone).
    func isRunning(_ s: LiveSnapshot) -> Bool { isStandalone ? s.playing : true }

    // MARK: pattern

    func stepOn(_ i: Int) -> Bool { value(GLParams.stepIds[i]) > 0.5 }

    func toggleStep(_ i: Int) { set(GLParams.stepIds[i], stepOn(i) ? 0 : 1) }

    func setAllSteps(_ on: Bool) {
        for i in 0..<16 { set(GLParams.stepIds[i], on ? 1 : 0) }
    }

    func randomizePattern() {
        var any = false
        for i in 0..<16 {
            let on = Double.random(in: 0..<1) < 0.55
            if on { any = true }
            set(GLParams.stepIds[i], on ? 1 : 0)
        }
        if !any { set(GLParams.stepIds[0], 1) }
    }

    /// Randomises mode, probability, density and the pattern.
    func surprise() {
        set("mode", Double(Int.random(in: 0..<9)))
        set("probability", Double.random(in: 0.3...0.9))
        set("density", Double.random(in: 0.2...1.0))
        randomizePattern()
    }

    // MARK: presets

    func applyPreset(_ index: Int) {
        guard index >= 0 && index < GLPresets.all.count else { return }
        for p in GLParams.all where p.id != "sync" && p.id != "bpm" {
            set(p.id, Double(p.def))
        }
        for (key, v) in GLPresets.all[index].values { set(key, v) }
    }

    // MARK: names

    func modeName(_ i: Int) -> String {
        let names = GLParams.modeNames
        return (i >= 0 && i < names.count) ? names[i] : ""
    }
}
