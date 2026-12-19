import SwiftUI

// Value formatters used by the sliders.
enum GLFormat {
    static func percent(_ v: Double) -> String { String(format: "%.0f%%", v * 100) }
    static func hz(_ v: Double) -> String {
        v >= 1000 ? String(format: "%.1f kHz", v / 1000) : String(format: "%.0f Hz", v)
    }
    static func semitones(_ v: Double) -> String {
        let r = Int(v.rounded())
        return r > 0 ? "+\(r) st" : "\(r) st"
    }
    static func ms(_ v: Double) -> String { String(format: "%.0f ms", v) }
    static func bits(_ crush: Double) -> String {
        let b = 1.0 + 15.0 * crush
        return String(format: "%.1f bit", b)
    }
    static func holdSamples(_ v: Double) -> String {
        v < 1.5 ? "off" : String(format: "1/%.0f", v)
    }
    static func gain(_ v: Double) -> String {
        if v < 0.001 { return "-inf dB" }
        return String(format: "%.1f dB", 20.0 * log10(v))
    }
    static func plain(_ v: Double) -> String { String(format: "%.2f", v) }
}

/// Horizontal drag slider. Double-tap resets to the default value.
struct GLBar: View {
    let title: String
    @Binding var value: Double
    var range: ClosedRange<Double> = 0...1
    var defaultValue: Double = 0
    var logarithmic = false
    var disabled = false
    var format: (Double) -> String = GLFormat.percent
    /// Touch start / end, so a host can record touch and latch automation.
    var onBegin: (() -> Void)? = nil
    var onEnd: (() -> Void)? = nil
    @State var dragging = false

    private func normalised(_ v: Double) -> Double {
        let lo = range.lowerBound
        let hi = range.upperBound
        if logarithmic && lo > 0 {
            let a = log(lo)
            let b = log(hi)
            let x = log(Swift.max(v, lo))
            return b > a ? (x - a) / (b - a) : 0
        }
        return hi > lo ? (v - lo) / (hi - lo) : 0
    }

    private func denormalised(_ n: Double) -> Double {
        let t = Swift.min(Swift.max(n, 0), 1)
        let lo = range.lowerBound
        let hi = range.upperBound
        if logarithmic && lo > 0 {
            return exp(log(lo) + t * (log(hi) - log(lo)))
        }
        return lo + t * (hi - lo)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack {
                Text(title.uppercased()).lmCaption(disabled ? LM.track : LM.muted)
                Spacer()
                Text(format(value))
                    .font(.system(size: 11, weight: .medium, design: .monospaced))
                    .foregroundColor(disabled ? LM.muted : LM.text)
            }
            GeometryReader { geo in
                let w = Swift.max(1, geo.size.width)
                let frac = CGFloat(Swift.min(Swift.max(normalised(value), 0), 1))
                ZStack(alignment: .leading) {
                    RoundedRectangle(cornerRadius: 3).fill(LM.track).frame(height: 6)
                    RoundedRectangle(cornerRadius: 3)
                        .fill(disabled ? LM.muted : LM.accent)
                        .frame(width: Swift.max(6, w * frac), height: 6)
                    Circle()
                        .fill(disabled ? LM.muted : LM.text)
                        .frame(width: 14, height: 14)
                        .offset(x: Swift.min(Swift.max(w * frac - 7, 0), w - 14))
                }
                .frame(maxHeight: .infinity)
                .contentShape(Rectangle())
                .gesture(
                    DragGesture(minimumDistance: 0)
                        .onChanged { g in
                            if disabled { return }
                            if !dragging {
                                dragging = true
                                onBegin?()
                            }
                            value = denormalised(Double(g.location.x / w))
                        }
                        .onEnded { _ in
                            if dragging {
                                dragging = false
                                onEnd?()
                            }
                        }
                )
                .simultaneousGesture(
                    TapGesture(count: 2).onEnded {
                        if !disabled {
                            onBegin?()
                            value = defaultValue
                            onEnd?()
                        }
                    }
                )
            }
            .frame(height: 22)
        }
        .opacity(disabled ? 0.6 : 1)
    }
}

/// Small on/off pill button.
struct GLPill: View {
    let title: String
    @Binding var isOn: Bool
    var body: some View {
        Button(action: { isOn.toggle() }) {
            Text(title.uppercased())
                .font(.system(size: 11, weight: .bold))
                .tracking(1.2)
                .foregroundColor(isOn ? LM.bg : LM.text)
                .padding(.horizontal, 12)
                .frame(minHeight: 30)
                .background(isOn ? LM.accent : Color.clear, in: RoundedRectangle(cornerRadius: 15))
                .overlay(RoundedRectangle(cornerRadius: 15).stroke(isOn ? Color.clear : LM.track, lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}

/// Small outlined action button.
struct GLAction: View {
    let title: String
    var filled = false
    let action: () -> Void
    var body: some View {
        Button(action: action) {
            Text(title.uppercased())
                .font(.system(size: 11, weight: .bold))
                .tracking(1.2)
                .foregroundColor(filled ? LM.bg : LM.text)
                .padding(.horizontal, 12)
                .frame(minHeight: 30)
                .background(filled ? LM.accent : Color.clear, in: RoundedRectangle(cornerRadius: 8))
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(filled ? Color.clear : LM.track, lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}

/// Section title with a hairline.
struct GLHeading: View {
    let text: String
    var body: some View {
        HStack(spacing: 8) {
            Text(text.uppercased()).lmCaption(LM.accent)
            Rectangle().fill(LM.line).frame(height: 1)
        }
    }
}
