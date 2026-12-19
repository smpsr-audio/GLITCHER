import SwiftUI

private func kindLetter(_ k: Int32) -> String {
    switch k {
    case 1: return "C"   // beat cut
    case 2: return "R"   // repeat
    case 3: return "S"   // stutter
    case 4: return "V"   // reverse
    case 5: return "L"   // roll
    case 6: return "H"   // shuffle
    case 7: return "T"   // tape stop
    case 8: return "F"   // freeze
    default: return ""
    }
}

/// Real-time display, redrawn about 30 times per second.
/// Stand-alone: the loaded sample's waveform with the slice grid and the playhead.
/// Plug-in: the last bar of incoming (cream) and processed (yellow) audio.
struct WaveformView: View {
    @ObservedObject var controls: GLITCHERControls

    var body: some View {
        TimelineView(.periodic(from: Date(), by: 1.0 / 30.0)) { timeline in
            WaveformCanvas(snap: controls.snapshot(),
                           date: timeline.date,
                           peaks: controls.samplePeaks,
                           bars: controls.sampleBars,
                           division: Int(controls.value("division").rounded()),
                           standalone: controls.isStandalone)
        }
    }
}

struct WaveformCanvas: View {
    let snap: LiveSnapshot
    let date: Date
    let peaks: [Float]
    let bars: Int
    let division: Int
    let standalone: Bool

    var body: some View {
        Canvas { context, size in
            draw(context, size)
        }
        .background(LM.bg)
        .clipShape(RoundedRectangle(cornerRadius: 8))
        .overlay(RoundedRectangle(cornerRadius: 8).stroke(LM.line, lineWidth: 1))
    }

    private func label(_ ctx: GraphicsContext, _ text: String, _ at: CGPoint, _ color: Color, _ size: CGFloat) {
        let t = Text(text).font(.system(size: size, weight: .bold)).foregroundColor(color)
        ctx.draw(t, at: at, anchor: .center)
    }

    private func drawGrid(_ ctx: GraphicsContext, _ size: CGSize, perBar n: Int, total: Int) {
        let w = size.width
        let h = size.height
        let stride = (w / CGFloat(Swift.max(total, 1)) < 3) ? Swift.max(1, n / 8) : 1
        var s = 0
        while s <= total {
            let x = CGFloat(s) / CGFloat(Swift.max(total, 1)) * w
            var p = Path()
            p.move(to: CGPoint(x: x, y: 0))
            p.addLine(to: CGPoint(x: x, y: h))
            let barLine = (s % Swift.max(n, 1)) == 0
            ctx.stroke(p, with: .color(barLine ? LM.track : LM.line), lineWidth: barLine ? 1.5 : 1)
            s += stride
        }
    }

    private func draw(_ ctx: GraphicsContext, _ size: CGSize) {
        let w = size.width
        let h = size.height
        let mid = h / 2
        let n = 1 << Swift.min(Swift.max(division, 0), 6)

        if standalone {
            let nBars = Swift.max(1, bars)
            let total = n * nBars
            if peaks.isEmpty {
                label(ctx, "LOAD AUDIO OR PLAY THE DEMO LOOP", CGPoint(x: w / 2, y: mid), LM.muted, 11)
                return
            }
            // sample waveform
            var wave = Path()
            let count = peaks.count
            let colW = Swift.max(1, w / CGFloat(count) - 0.5)
            for i in 0..<count {
                let x = (CGFloat(i) + 0.5) / CGFloat(count) * w
                let amp = CGFloat(Swift.min(Swift.max(peaks[i], 0), 1)) * (mid - 6)
                wave.addRect(CGRect(x: x - colW / 2, y: mid - Swift.max(amp, 0.5),
                                    width: colW, height: Swift.max(amp, 0.5) * 2))
            }
            ctx.fill(wave, with: .color(LM.text.opacity(0.55)))

            // current slice highlight
            let pos = Swift.min(Swift.max(snap.samplePos, 0), 0.999999)
            if snap.playing {
                let idx = Int(pos * Double(total))
                let x0 = CGFloat(idx) / CGFloat(total) * w
                let sw = w / CGFloat(total)
                ctx.fill(Path(CGRect(x: x0, y: 0, width: sw, height: h)),
                         with: .color(LM.accent.opacity(0.18)))
            }
            drawGrid(ctx, size, perBar: n, total: total)

            // event letters for the bar being played
            let bar = Swift.min(Int(pos * Double(nBars)), nBars - 1)
            if w / CGFloat(total) >= 9 {
                for k in 0..<Swift.min(n, 64) {
                    let letter = kindLetter(snap.kinds[k])
                    if letter.isEmpty { continue }
                    let x = (CGFloat(bar * n + k) + 0.5) / CGFloat(total) * w
                    label(ctx, letter, CGPoint(x: x, y: 10), LM.modeColor(Int(snap.kinds[k]) - 1), 10)
                }
            }
            // playhead
            if snap.playing {
                let x = CGFloat(pos) * w
                var p = Path()
                p.move(to: CGPoint(x: x, y: 0))
                p.addLine(to: CGPoint(x: x, y: h))
                ctx.stroke(p, with: .color(LM.accent), lineWidth: 2)
            }
        } else {
            // plug-in: last bar of input and output
            var any: Float = 0
            for i in 0..<64 { any = Swift.max(any, snap.scopeIn[i], snap.scopeOut[i]) }
            if any < 0.0005 {
                label(ctx, "WAITING FOR AUDIO", CGPoint(x: w / 2, y: mid), LM.muted, 11)
                drawGrid(ctx, size, perBar: n, total: n)
                return
            }
            let slices = Swift.max(1, Swift.min(snap.slices, 64))
            let idx = Swift.min(Swift.max(snap.slice, 0), slices - 1)
            ctx.fill(Path(CGRect(x: CGFloat(idx) / CGFloat(slices) * w, y: 0,
                                 width: w / CGFloat(slices), height: h)),
                     with: .color(LM.accent.opacity(0.14)))
            let binW = w / 64
            var inPath = Path()
            var outPath = Path()
            for i in 0..<64 {
                let x = CGFloat(i) * binW
                let a = CGFloat(Swift.min(snap.scopeIn[i], 1)) * (mid - 6)
                let b = CGFloat(Swift.min(snap.scopeOut[i], 1)) * (mid - 6)
                inPath.addRect(CGRect(x: x + 0.5, y: mid - Swift.max(a, 0.5),
                                      width: Swift.max(1, binW - 1), height: Swift.max(a, 0.5) * 2))
                outPath.addRect(CGRect(x: x + 1.5, y: mid - Swift.max(b, 0.5),
                                       width: Swift.max(1, binW - 3), height: Swift.max(b, 0.5) * 2))
            }
            ctx.fill(inPath, with: .color(LM.text.opacity(0.35)))
            ctx.fill(outPath, with: .color(LM.accent.opacity(0.9)))
            drawGrid(ctx, size, perBar: slices, total: slices)
            if w / CGFloat(slices) >= 9 {
                for k in 0..<slices {
                    let letter = kindLetter(snap.kinds[k])
                    if letter.isEmpty { continue }
                    let x = (CGFloat(k) + 0.5) / CGFloat(slices) * w
                    label(ctx, letter, CGPoint(x: x, y: 10), LM.modeColor(Int(snap.kinds[k]) - 1), 10)
                }
            }
        }
    }
}
