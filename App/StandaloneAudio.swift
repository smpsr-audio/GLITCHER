import SwiftUI
import AVFoundation

private enum ImportError: Error {
    case empty
    case unsupported
}

/// Stand-alone audio: plays a loaded sample (or the built-in demo loop) through the gLiTcHeR engine.
final class StandaloneAudio: ObservableObject, GLSamplerHost {
    let controls = GLITCHERControls()
    @Published var showImporter = false

    private let engine: OpaquePointer
    private let avEngine = AVAudioEngine()
    private var sourceNode: AVAudioSourceNode?
    private var sampleRate: Double = 48000

    init() {
        var rate = 48000.0
        let session = AVAudioSession.sharedInstance()
        do {
            try session.setCategory(.playback, mode: .default, options: [])
            try session.setActive(true)
            if session.sampleRate >= 8000 { rate = session.sampleRate }
        } catch {
            // The engine still runs; the status line tells the user.
        }
        let eng: OpaquePointer = ge_create(rate)
        engine = eng
        sampleRate = rate
        ge_prepare(eng, rate)
        ge_sampler_enable(eng, 1)

        controls.sampler = self
        controls.maxScale = 2
        controls.snapshotProvider = { glSnapshot(eng) }
        controls.onParameterChange = { id, value in
            if let p = GLParams.byId[id] {
                ge_set_param(eng, Int32(p.index), value)
            }
        }

        buildGraph(rate: rate)
        loadDemo()
        controls.applyPreset(GLITCHERControls.defaultPresetIndex)

        NotificationCenter.default.addObserver(
            forName: .AVAudioEngineConfigurationChange, object: avEngine, queue: .main) { [weak self] _ in
            self?.restartEngine()
        }
        NotificationCenter.default.addObserver(
            forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { [weak self] note in
            guard let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt,
                  let kind = AVAudioSession.InterruptionType(rawValue: raw) else { return }
            if kind == .ended { self?.restartEngine() }
        }
    }

    deinit {
        avEngine.stop()
        ge_destroy(engine)
    }

    // MARK: audio graph

    private func buildGraph(rate: Double) {
        let eng = engine
        guard let format = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2) else {
            controls.statusMessage = "AUDIO FORMAT ERROR"
            return
        }
        let node = AVAudioSourceNode(format: format) { _, _, frameCount, audioBufferList -> OSStatus in
            let abl = UnsafeMutableAudioBufferListPointer(audioBufferList)
            if abl.count >= 2,
               let l = abl[0].mData?.assumingMemoryBound(to: Float.self),
               let r = abl[1].mData?.assumingMemoryBound(to: Float.self) {
                ge_process_sampler(eng, l, r, Int32(frameCount))
            } else {
                for i in 0..<abl.count {
                    if let d = abl[i].mData { memset(d, 0, Int(abl[i].mDataByteSize)) }
                }
            }
            return noErr
        }
        sourceNode = node
        avEngine.attach(node)
        avEngine.connect(node, to: avEngine.mainMixerNode, format: format)
        startEngine()
    }

    private func startEngine() {
        if avEngine.isRunning { return }
        do {
            try avEngine.start()
        } catch {
            controls.statusMessage = "AUDIO ENGINE ERROR"
        }
    }

    private func restartEngine() {
        let session = AVAudioSession.sharedInstance()
        try? session.setActive(true)
        startEngine()
    }

    // MARK: GLSamplerHost

    func togglePlay() {
        if controls.samplePeaks.isEmpty { loadDemo() }
        startEngine()
        let playing = ge_sampler_is_playing(engine) != 0
        ge_sampler_play(engine, playing ? 0 : 1)
        controls.samplePlaying = !playing
    }

    func loadDemo() {
        if ge_load_demo(engine) != 0 {
            controls.statusMessage = "DEMO LOAD FAILED"
            return
        }
        controls.set("bpm", 120)
        controls.sampleBars = 2
        refreshSample(name: "Demo loop - 2 bars, 120 BPM")
    }

    func requestImport() {
        showImporter = true
    }

    func fitTempo(bars: Int) {
        let seconds = controls.sampleSeconds
        if seconds <= 0.05 || bars < 1 { return }
        let bpm = Swift.min(300.0, Swift.max(30.0, Double(bars) * 240.0 / seconds))
        controls.sampleBars = bars
        controls.set("bpm", bpm)
        controls.statusMessage = String(format: "TEMPO %.1f BPM", bpm)
        realign()
    }

    /// Detects the tempo of the loaded audio and sets tempo and bar count.
    func autoTempo() {
        var bpm = 0.0
        var bars: Int32 = 0
        if ge_detect_tempo(engine, &bpm, &bars) == 0 {
            controls.sampleBars = Int(bars)
            controls.set("bpm", bpm)
            controls.statusMessage = String(format: "AUTO TEMPO %.1f BPM, %d BARS", bpm, Int(bars))
            realign()
        } else {
            controls.statusMessage = "NO CLEAR TEMPO FOUND"
        }
    }

    /// Restarts playback from bar 1 so the slices line up with the new tempo.
    private func realign() {
        if ge_sampler_is_playing(engine) != 0 {
            ge_sampler_play(engine, 0)
            ge_sampler_play(engine, 1)
        }
    }

    // MARK: sample loading

    private func refreshSample(name: String) {
        let frames = Double(ge_sample_frames(engine))
        let rate = ge_sample_rate(engine)
        controls.sampleSeconds = rate > 0 ? frames / rate : 0
        controls.sampleName = name
        var peaks = [Float](repeating: 0, count: 600)
        let status = peaks.withUnsafeMutableBufferPointer { buf -> Int32 in
            return ge_sample_peaks(engine, 600, buf.baseAddress)
        }
        controls.samplePeaks = (status == 0) ? peaks : []
        // A fresh sample restarts from bar 1 while it is playing.
        controls.samplePlaying = ge_sampler_is_playing(engine) != 0
    }

    /// Chooses the bar count (1, 2, 4, 8, 16) that puts the loop's tempo closest to 120 BPM.
    private func suggestBars(seconds: Double) -> Int {
        var best = 2
        var bestDistance = Double.infinity
        for bars in [1, 2, 4, 8, 16] {
            let bpm = Double(bars) * 240.0 / seconds
            if bpm < 60 || bpm > 200 { continue }
            let d = abs(bpm - 120)
            if d < bestDistance {
                bestDistance = d
                best = bars
            }
        }
        return best
    }

    func importFile(_ result: Result<[URL], Error>) {
        guard case .success(let urls) = result, let url = urls.first else { return }
        controls.statusMessage = "LOADING"
        let name = url.deletingPathExtension().lastPathComponent
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            do {
                let file = try AVAudioFile(forReading: url)
                let format = file.processingFormat
                let limit = AVAudioFramePosition(format.sampleRate * 360.0)
                let frames = Swift.min(file.length, limit)
                if frames < 2 { throw ImportError.empty }
                guard let buffer = AVAudioPCMBuffer(pcmFormat: format,
                                                    frameCapacity: AVAudioFrameCount(frames)) else {
                    throw ImportError.unsupported
                }
                try file.read(into: buffer, frameCount: AVAudioFrameCount(frames))
                let n = Int(buffer.frameLength)
                guard n >= 2, let channels = buffer.floatChannelData else { throw ImportError.unsupported }
                let left = Array(UnsafeBufferPointer(start: channels[0], count: n))
                var right = left
                if format.channelCount > 1 {
                    right = Array(UnsafeBufferPointer(start: channels[1], count: n))
                }
                let fileRate = format.sampleRate
                DispatchQueue.main.async {
                    self?.finishImport(left: left, right: right, rate: fileRate, name: name)
                }
            } catch {
                DispatchQueue.main.async {
                    self?.controls.statusMessage = "CAN'T READ THAT FILE"
                }
            }
        }
    }

    private func finishImport(left: [Float], right: [Float], rate: Double, name: String) {
        let n = Swift.min(left.count, right.count)
        let status = left.withUnsafeBufferPointer { lp -> Int32 in
            return right.withUnsafeBufferPointer { rp -> Int32 in
                return ge_load_sample(engine, lp.baseAddress, rp.baseAddress, Int64(n), rate)
            }
        }
        if status != 0 {
            controls.statusMessage = "FILE TOO LONG OR EMPTY"
            return
        }
        let seconds = Double(n) / rate
        refreshSample(name: name)
        var bpm = 0.0
        var bars: Int32 = 0
        if ge_detect_tempo(engine, &bpm, &bars) == 0 {
            autoTempo()
        } else {
            controls.sampleBars = suggestBars(seconds: seconds)
            fitTempo(bars: controls.sampleBars)
        }
    }
}
