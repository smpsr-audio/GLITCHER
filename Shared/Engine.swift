import Foundation

// Swift side of the C++ engine: parameter metadata and a snapshot of live display data.
// The C engine is the single source of truth for parameter ids, ranges and defaults.

struct GLParam {
    let index: Int
    let id: String
    let name: String
    let min: Float
    let max: Float
    let def: Float
    let kind: Int          // 0 continuous, 1 toggle, 2 indexed
    let strings: [String]?
}

enum GLParams {
    static let all: [GLParam] = {
        var list: [GLParam] = []
        let count = Int(ge_param_count())
        for i in 0..<count {
            var info = GParamInfo()
            if ge_param_info(Int32(i), &info) != 0 { continue }
            var strings: [String]? = nil
            if let table = info.valueStrings, info.valueStringCount > 0 {
                var names: [String] = []
                for j in 0..<Int(info.valueStringCount) {
                    if let cstr = table[j] { names.append(String(cString: cstr)) }
                }
                strings = names
            }
            list.append(GLParam(index: i,
                                id: String(cString: info.identifier),
                                name: String(cString: info.name),
                                min: info.minValue,
                                max: info.maxValue,
                                def: info.defaultValue,
                                kind: Int(info.kind),
                                strings: strings))
        }
        return list
    }()

    static let byId: [String: GLParam] = {
        var map: [String: GLParam] = [:]
        for p in all { map[p.id] = p }
        return map
    }()

    static let stepIds: [String] = (1...16).map { "step\($0)" }
    static let stepModeIds: [String] = (1...16).map { "stepMode\($0)" }

    static var modeNames: [String] { byId["mode"]?.strings ?? [] }
    static var divisionNames: [String] { byId["division"]?.strings ?? [] }
}

/// Live values for the displays. Polled about 30 times per second.
struct LiveSnapshot {
    var tempo = 120.0
    var beat = 0.0
    var slice = 0
    var slices = 8
    var step = 0
    var kind = 0
    var synced = false
    var inLevel: Float = 0
    var outLevel: Float = 0
    var samplePos = 0.0
    var playing = false
    var scopeIn = [Float](repeating: 0, count: 64)
    var scopeOut = [Float](repeating: 0, count: 64)
    var kinds = [Int32](repeating: 0, count: 64)
}

func glSnapshot(_ engine: OpaquePointer) -> LiveSnapshot {
    var snap = LiveSnapshot()
    var st = GStatus()
    ge_get_status(engine, &st)
    snap.tempo = st.tempo
    snap.beat = st.beat
    snap.slice = Int(st.sliceIndex)
    snap.slices = Int(st.slices)
    snap.step = Int(st.step)
    snap.kind = Int(st.eventKind)
    snap.synced = st.hostSynced != 0
    snap.inLevel = st.inLevel
    snap.outLevel = st.outLevel
    snap.samplePos = st.samplePos
    snap.playing = st.samplerPlaying != 0

    var a = [Float](repeating: 0, count: 64)
    var b = [Float](repeating: 0, count: 64)
    var k = [Int32](repeating: 0, count: 64)
    a.withUnsafeMutableBufferPointer { ap in
        b.withUnsafeMutableBufferPointer { bp in
            k.withUnsafeMutableBufferPointer { kp in
                ge_get_scope(engine, ap.baseAddress, bp.baseAddress, kp.baseAddress)
            }
        }
    }
    snap.scopeIn = a
    snap.scopeOut = b
    snap.kinds = k
    return snap
}
