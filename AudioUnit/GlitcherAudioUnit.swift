import AudioToolbox
import AVFoundation
import CoreAudioKit
import SwiftUI

// gLiTcHeR AUv3 effect. The audio is processed by the shared C++ engine (Engine/GlitcherEngine.cpp).
// This file holds the Audio Unit and its view controller together so that exactly one
// GlitcherAudioUnitViewController exists in the extension.

/// Host transport information shared with the render block.
private final class HostInfo {
    var musical: AUHostMusicalContextBlock?
    var transport: AUHostTransportStateBlock?
    var lastBeat = -1.0
}

public final class GlitcherAudioUnit: AUAudioUnit {
    fileprivate let engine: OpaquePointer
    private let inBus: AUAudioUnitBus
    private let outBus: AUAudioUnitBus
    private var ins: AUAudioUnitBusArray!
    private var outs: AUAudioUnitBusArray!
    private var tree: AUParameterTree!
    private let hostInfo = HostInfo()
    private let presetList: [AUAudioUnitPreset]
    private var activePreset: AUAudioUnitPreset?
    private var idByAddress: [AUParameterAddress: String] = [:]
    private var parameterById: [String: AUParameter] = [:]
    private var observerToken: AUParameterObserverToken?
    fileprivate weak var viewController: GlitcherAudioUnitViewController?
    private weak var controlsRef: GLITCHERControls?

    public override init(componentDescription: AudioComponentDescription,
                         options: AudioComponentInstantiationOptions = []) throws {
        let eng: OpaquePointer = ge_create(44100)
        engine = eng
        let format = AVAudioFormat(standardFormatWithSampleRate: 44100, channels: 2)!
        inBus = try AUAudioUnitBus(format: format)
        outBus = try AUAudioUnitBus(format: format)
        presetList = GlitcherAudioUnit.makePresets()
        try super.init(componentDescription: componentDescription, options: options)

        ins = AUAudioUnitBusArray(audioUnit: self, busType: .input, busses: [inBus])
        outs = AUAudioUnitBusArray(audioUnit: self, busType: .output, busses: [outBus])

        var params: [AUParameter] = []
        for p in GLParams.all {
            var unit: AudioUnitParameterUnit = .generic
            var strings: [String]? = nil
            if p.kind == 1 {
                unit = .boolean
            } else if p.kind == 2 {
                unit = .indexed
                strings = p.strings
            } else if p.id == "cutoff" || p.id == "hpCutoff" {
                unit = .hertz
            }
            let ap = AUParameterTree.createParameter(
                withIdentifier: p.id,
                name: p.name,
                address: AUParameterAddress(p.index),
                min: p.min,
                max: p.max,
                unit: unit,
                unitName: nil,
                flags: [.flag_IsWritable, .flag_IsReadable],
                valueStrings: strings,
                dependentParameters: nil)
            ap.value = p.def
            params.append(ap)
            idByAddress[AUParameterAddress(p.index)] = p.id
            parameterById[p.id] = ap
        }
        let newTree = AUParameterTree.createTree(withChildren: params)
        tree = newTree
        parameterTree = newTree
        // Hosts write parameters here (UI, preset recall, automation that arrives as a value change)...
        newTree.implementorValueObserver = { param, value in
            ge_set_param(eng, Int32(param.address), value)
        }
        // ...and read them back from the engine, so values set by render-time automation stay consistent.
        newTree.implementorValueProvider = { param in
            return ge_get_param(eng, Int32(param.address))
        }
        for p in params {
            ge_set_param(eng, Int32(p.address), p.value)
        }
        // Opens with the default preset (Lo-Fi Shuffle); a host restoring saved state overrides it.
        let startIndex = GLITCHERControls.defaultPresetIndex
        applyFactoryPreset(startIndex)
        activePreset = presetList[startIndex]
    }

    deinit {
        if let token = observerToken { tree.removeParameterObserver(token) }
        ge_destroy(engine)
    }

    private static func makePresets() -> [AUAudioUnitPreset] {
        var list: [AUAudioUnitPreset] = []
        for (i, p) in GLPresets.all.enumerated() {
            let preset = AUAudioUnitPreset()
            preset.number = i
            preset.name = p.name
            list.append(preset)
        }
        return list
    }

    // MARK: buses and capabilities

    public override var inputBusses: AUAudioUnitBusArray { ins }
    public override var outputBusses: AUAudioUnitBusArray { outs }
    public override var canProcessInPlace: Bool { true }
    public override var channelCapabilities: [NSNumber]? { [2, 2, 1, 1] }
    public override var tailTime: TimeInterval { 3.0 }

    // MARK: resources

    public override func allocateRenderResources() throws {
        try super.allocateRenderResources()
        let rate = outBus.format.sampleRate
        ge_prepare(engine, rate > 1000 ? rate : 44100)
        hostInfo.musical = musicalContextBlock
        hostInfo.transport = transportStateBlock
        hostInfo.lastBeat = -1.0
    }

    public override func deallocateRenderResources() {
        super.deallocateRenderResources()
        hostInfo.musical = nil
        hostInfo.transport = nil
    }

    // MARK: render

    public override var internalRenderBlock: AUInternalRenderBlock {
        let eng = engine
        let host = hostInfo
        return { _, timestamp, frameCount, _, outputData, realtimeEventListHead, pullInputBlock in
            guard let pull = pullInputBlock else { return kAudioUnitErr_NoConnection }

            // Sample-scheduled automation from the host (Logic Pro, GarageBand) arrives as render events.
            // They are applied at the start of the block; the engine smooths every parameter.
            var node = realtimeEventListHead
            while let ev = node {
                let type = ev.pointee.head.eventType
                if type == .parameter || type == .parameterRamp {
                    let pe = ev.pointee.parameter
                    ge_set_param(eng, Int32(pe.parameterAddress), pe.value)
                }
                node = ev.pointee.head.next.map { UnsafePointer($0) }
            }

            var pullFlags = AudioUnitRenderActionFlags()
            let status = pull(&pullFlags, timestamp, frameCount, 0, outputData)
            if status != noErr { return status }

            // Host tempo, beat position and transport state.
            var hasTempo: Int32 = 0
            var hasBeat: Int32 = 0
            var tempo = 0.0
            var beat = 0.0
            if let context = host.musical {
                var t = 0.0
                var b = 0.0
                if context(&t, nil, nil, &b, nil, nil) {
                    if t > 0 {
                        tempo = t
                        hasTempo = 1
                    }
                    beat = b
                    hasBeat = 1
                }
            }
            var moving = false
            var haveTransport = false
            if let transport = host.transport {
                var flags = AUHostTransportStateFlags(rawValue: 0)
                if transport(&flags, nil, nil, nil) {
                    haveTransport = true
                    moving = flags.contains(.moving)
                }
            }
            if !haveTransport {
                moving = (hasBeat == 1) && abs(beat - host.lastBeat) > 1e-9
            }
            host.lastBeat = beat
            ge_set_host(eng, hasTempo, tempo, hasBeat, beat, moving ? 1 : 0)

            let buffers = UnsafeMutableAudioBufferListPointer(outputData)
            let n = Int32(frameCount)
            if buffers.count >= 2,
               let l = buffers[0].mData?.assumingMemoryBound(to: Float.self),
               let r = buffers[1].mData?.assumingMemoryBound(to: Float.self) {
                ge_process(eng, l, r, l, r, n)
            } else if buffers.count == 1, let d = buffers[0].mData {
                let p = d.assumingMemoryBound(to: Float.self)
                if buffers[0].mNumberChannels >= 2 {
                    ge_process_interleaved(eng, p, n)
                } else {
                    ge_process(eng, p, nil, p, nil, n)
                }
            }
            return noErr
        }
    }

    // MARK: state and presets

    public override var fullState: [String: Any]? {
        get {
            var state = super.fullState ?? [:]
            var values: [String: NSNumber] = [:]
            for p in tree.allParameters {
                values[p.identifier] = NSNumber(value: ge_get_param(engine, Int32(p.address)))
            }
            state["glitcherParams"] = values
            return state
        }
        set {
            super.fullState = newValue
            if let values = newValue?["glitcherParams"] as? [String: NSNumber] {
                for p in tree.allParameters {
                    if let v = values[p.identifier] { p.value = v.floatValue }
                }
            }
        }
    }

    public override var supportsUserPresets: Bool { true }

    public override var factoryPresets: [AUAudioUnitPreset]? { presetList }

    public override var currentPreset: AUAudioUnitPreset? {
        get { activePreset }
        set {
            guard let preset = newValue else {
                activePreset = nil
                return
            }
            if preset.number >= 0 {
                applyFactoryPreset(preset.number)
                activePreset = preset
            } else {
                do {
                    fullStateForDocument = try presetState(for: preset)
                    activePreset = preset
                } catch {
                    return   // Leave the current state alone if the user preset cannot be read.
                }
            }
            let shownName = preset.name
            DispatchQueue.main.async { [weak self] in
                self?.controlsRef?.presetNameFromHost(shownName)
            }
        }
    }

    private func applyFactoryPreset(_ index: Int) {
        guard index >= 0 && index < GLPresets.all.count else { return }
        var values: [String: Double] = [:]
        for p in GLParams.all where p.id != "sync" && p.id != "bpm" {
            values[p.id] = Double(p.def)
        }
        for (key, v) in GLPresets.all[index].values { values[key] = v }
        for p in tree.allParameters {
            if let v = values[p.identifier] { p.value = AUValue(v) }
        }
    }

    // MARK: resizing (GarageBand, Logic)

    public override func supportedViewConfigurations(
        _ availableViewConfigurations: [AUAudioUnitViewConfiguration]) -> IndexSet {
        return IndexSet(integersIn: 0..<availableViewConfigurations.count)
    }

    public override func select(_ viewConfiguration: AUAudioUnitViewConfiguration) {
        DispatchQueue.main.async { [weak self] in
            self?.viewController?.apply(viewConfiguration)
        }
    }

    // MARK: editor binding

    /// Connects the editor's control model to the parameter tree and the engine's display data.
    fileprivate func attach(_ controls: GLITCHERControls) {
        if let token = observerToken {
            tree.removeParameterObserver(token)
            observerToken = nil
        }
        for p in tree.allParameters {
            controls.applyFromHost(p.identifier, Double(p.value))
        }
        let eng = engine
        controls.snapshotProvider = { glSnapshot(eng) }
        controls.engineValue = { index in ge_get_param(eng, Int32(index)) }
        controlsRef = controls
        controls.presetNameFromHost(activePreset?.name ?? "Init")
        controls.onFactoryPresetSelected = { [weak self] index in
            guard let self = self, index >= 0 && index < self.presetList.count else { return }
            self.activePreset = self.presetList[index]
        }

        let idMap = idByAddress
        let token = tree.token(byAddingParameterObserver: { [weak controls] address, value in
            guard let id = idMap[address] else { return }
            DispatchQueue.main.async {
                controls?.applyFromHost(id, Double(value))
            }
        })
        observerToken = token

        controls.onParameterChange = { [weak self] id, value in
            guard let self = self,
                  let parameter = self.parameterById[id],
                  let token = self.observerToken else { return }
            parameter.setValue(value, originator: token)
        }

        // Touch / release, so Logic's Touch and Latch automation modes can record UI moves.
        controls.onGesture = { [weak self] id, event in
            guard let self = self,
                  let parameter = self.parameterById[id],
                  let token = self.observerToken else { return }
            let kind: AUParameterAutomationEventType = (event == .begin) ? .touch : .release
            parameter.setValue(parameter.value, originator: token, atHostTime: 0, eventType: kind)
        }
    }
}

public final class GlitcherAudioUnitViewController: AUViewController, AUAudioUnitFactory {
    private var audioUnit: GlitcherAudioUnit?
    private let controls = GLITCHERControls()
    private var hosting: UIHostingController<GLITCHEREditor>?
    private var boundUnit: GlitcherAudioUnit?

    public func createAudioUnit(with componentDescription: AudioComponentDescription) throws -> AUAudioUnit {
        let unit = try GlitcherAudioUnit(componentDescription: componentDescription, options: [])
        unit.viewController = self
        audioUnit = unit
        DispatchQueue.main.async { [weak self] in
            self?.bindIfReady()
        }
        return unit
    }

    public override func viewDidLoad() {
        super.viewDidLoad()
        preferredContentSize = CGSize(width: 640, height: 440)
        view.backgroundColor = UIColor(LM.bg)
        controls.maxScale = 3

        let host = UIHostingController(rootView: GLITCHEREditor(controls: controls))
        host.view.backgroundColor = UIColor(LM.bg)
        addChild(host)
        host.view.frame = view.bounds
        host.view.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        view.addSubview(host.view)
        host.didMove(toParent: self)
        hosting = host

        bindIfReady()
    }

    private func bindIfReady() {
        guard let unit = audioUnit else { return }
        if boundUnit === unit { return }
        unit.attach(controls)
        boundUnit = unit
    }

    fileprivate func apply(_ configuration: AUAudioUnitViewConfiguration) {
        // The editor scales itself to the size the host gives it. Follow the host's suggestion
        // when it names a size, so GarageBand's enlarged view uses the extra space.
        if configuration.width > 100 && configuration.height > 100 {
            preferredContentSize = CGSize(width: configuration.width, height: configuration.height)
        }
    }
}
