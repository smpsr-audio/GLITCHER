import SwiftUI
import Combine

/// Implemented by the stand-alone app. Nil inside the AUv3.
protocol GLSamplerHost: AnyObject {
    func togglePlay()
    func loadDemo()
    func requestImport()
    func fitTempo(bars: Int)
    func autoTempo()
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
        GLPreset(name: "Step Mix", values: [
            "mode": 0, "division": 4, "probability": 0.8, "density": 0.6,
            "stepMode3": 3, "stepMode5": 4, "stepMode7": 2, "stepMode9": 5,
            "stepMode11": 3, "stepMode13": 4, "stepMode15": 5]),
        GLPreset(name: "Chaos", values: [
            "mode": 8, "division": 4, "probability": 0.8, "density": 1, "feedback": 0.35,
            "grain": 0.25, "crush": 0.8]),
    ]
}

enum GLGesture {
    case begin
    case end
}

/// Parameter state shared by the stand-alone editor and the AUv3 editor.
/// Every UI change is forwarded through `onParameterChange` (AU parameter tree or engine).
final class GLITCHERControls: ObservableObject {
    @Published private(set) var values: [String: Double] = [:]

    /// The preset that is selected when the app or plug-in opens.
    static let defaultPresetIndex = 7   // Lo-Fi Shuffle

    var onParameterChange: ((String, Float) -> Void)?
    /// Touch begin / end of a control, so hosts can record "touch" and "latch" automation.
    var onGesture: ((String, GLGesture) -> Void)?
    /// Plug-in: reads the engine's current value of a parameter, so automation shows up in the UI.
    var engineValue: ((Int) -> Float)?
    /// Plug-in: tells the Audio Unit which factory preset the UI selected.
    var onFactoryPresetSelected: ((Int) -> Void)?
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

    // Presets
    @Published private(set) var presetName = "Init"
    @Published private(set) var presetIsUser = false
    @Published private(set) var presetEdited = false
    @Published private(set) var userPresetNames: [String] = []
    private var userPresets: [String: [String: Double]] = [:]
    private var applyingPreset = false
    private static let storeKey = "glitcher.userPresets.v1"

    var isStandalone: Bool { sampler != nil }

    init() {
        var initial: [String: Double] = [:]
        for p in GLParams.all { initial[p.id] = Double(p.def) }
        values = initial
        loadUserPresets()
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
        if !applyingPreset && !presetEdited && id != "bpm" && id != "sync" { presetEdited = true }
        onParameterChange?(id, Float(c))
    }

    func beginGesture(_ id: String) { onGesture?(id, .begin) }
    func endGesture(_ id: String) { onGesture?(id, .end) }

    /// A discrete change (button, toggle) sent to the host as a short touch.
    func tap(_ id: String, _ newValue: Double) {
        beginGesture(id)
        set(id, newValue)
        endGesture(id)
    }

    /// Copies host-side changes (automation) from the engine into the UI. Call from the main thread.
    func pollEngine() {
        guard let read = engineValue else { return }
        var next = values
        var changed = false
        for p in GLParams.all {
            let v = Double(read(p.index))
            let cur = next[p.id] ?? Double(p.def)
            if abs(v - cur) > 1e-4 * Double(p.max - p.min) {
                next[p.id] = v
                changed = true
            }
        }
        if changed { values = next }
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

    /// Effect chosen for a step: 0 = follow the Mode on page 2, 1... = mode index + 1.
    func stepModeSelection(_ i: Int) -> Int { Int(value(GLParams.stepModeIds[i]).rounded()) }

    /// The effect (mode index 0...8) that step `i` will actually use.
    func effectiveMode(_ i: Int) -> Int {
        let sel = stepModeSelection(i)
        return sel == 0 ? Int(value("mode").rounded()) : sel - 1
    }

    func setStepMode(_ i: Int, _ selection: Int) { tap(GLParams.stepModeIds[i], Double(selection)) }

    func resetStepModes() {
        for i in 0..<16 { set(GLParams.stepModeIds[i], 0) }
    }

    func randomizeStepModes() {
        for i in 0..<16 { set(GLParams.stepModeIds[i], Double(Int.random(in: 1...8))) }
    }

    func toggleStep(_ i: Int) { tap(GLParams.stepIds[i], stepOn(i) ? 0 : 1) }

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

    private func resetForPreset() {
        for p in GLParams.all where p.id != "sync" && p.id != "bpm" {
            set(p.id, Double(p.def))
        }
    }

    func applyPreset(_ index: Int) {
        guard index >= 0 && index < GLPresets.all.count else { return }
        applyingPreset = true
        resetForPreset()
        for (key, v) in GLPresets.all[index].values { set(key, v) }
        applyingPreset = false
        presetName = GLPresets.all[index].name
        presetIsUser = false
        presetEdited = false
        onFactoryPresetSelected?(index)
    }

    /// Preset change made by the host (plug-in preset menu): only the displayed name changes.
    func presetNameFromHost(_ name: String) {
        presetName = name
        presetIsUser = false
        presetEdited = false
    }

    func saveUserPreset(_ rawName: String) {
        var name = rawName.trimmingCharacters(in: .whitespacesAndNewlines)
        if name.count > 40 { name = String(name.prefix(40)) }
        if name.isEmpty { return }
        var dict: [String: Double] = [:]
        for p in GLParams.all where p.id != "sync" && p.id != "bpm" {
            dict[p.id] = value(p.id)
        }
        userPresets[name] = dict
        persistUserPresets()
        presetName = name
        presetIsUser = true
        presetEdited = false
    }

    func loadUserPreset(_ name: String) {
        guard let dict = userPresets[name] else { return }
        applyingPreset = true
        resetForPreset()
        for (key, v) in dict { set(key, v) }
        applyingPreset = false
        presetName = name
        presetIsUser = true
        presetEdited = false
    }

    func deleteUserPreset(_ name: String) {
        userPresets.removeValue(forKey: name)
        persistUserPresets()
        if presetName == name && presetIsUser {
            presetIsUser = false
            presetEdited = true
        }
    }

    private func refreshUserPresetNames() {
        userPresetNames = userPresets.keys.sorted {
            $0.localizedCaseInsensitiveCompare($1) == .orderedAscending
        }
    }

    private func loadUserPresets() {
        if let data = UserDefaults.standard.data(forKey: GLITCHERControls.storeKey),
           let dict = try? JSONDecoder().decode([String: [String: Double]].self, from: data) {
            userPresets = dict
        }
        refreshUserPresetNames()
    }

    private func persistUserPresets() {
        if let data = try? JSONEncoder().encode(userPresets) {
            UserDefaults.standard.set(data, forKey: GLITCHERControls.storeKey)
        }
        refreshUserPresetNames()
    }

    // MARK: names

    func modeName(_ i: Int) -> String {
        let names = GLParams.modeNames
        return (i >= 0 && i < names.count) ? names[i] : ""
    }
}
