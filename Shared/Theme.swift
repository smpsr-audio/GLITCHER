import SwiftUI

// Lemonyde visual identity: near-black ground, warm cream ink, lemon-yellow accent.
// Type is the system font (SF), with the geometric stroke wordmark drawn in code.
enum LM {
    static let bg      = Color(hex: 0x111111)
    static let surface = Color(hex: 0x17171A)
    static let raised  = Color(hex: 0x252528)
    static let track   = Color(hex: 0x38383D)
    static let line    = Color(hex: 0x2E2D2A)
    static let text    = Color(hex: 0xF4F1EA)
    static let muted   = Color(hex: 0x8D8A82)
    static let accent  = Color(hex: 0xF5D90A)
}

extension LM {
    /// One colour per glitch effect, in engine mode order:
    /// Beat Cut, Repeat, Stutter, Reverse, Roll, Shuffle, Tape Stop, Freeze, Random.
    static let modeColors: [Color] = [
        Color(hex: 0xFF5C5C), Color(hex: 0xFF9F43), Color(hex: 0xF5D90A),
        Color(hex: 0xB6F23C), Color(hex: 0x34D399), Color(hex: 0x4DA3FF),
        Color(hex: 0xA78BFA), Color(hex: 0x67E8F9), Color(hex: 0xF472B6)
    ]
    /// Short labels for the step effect tags.
    static let modeTags: [String] = ["CUT", "REP", "STU", "REV", "ROL", "SHF", "TAP", "FRZ", "RND"]

    static func modeColor(_ mode: Int) -> Color {
        (mode >= 0 && mode < modeColors.count) ? modeColors[mode] : LM.muted
    }
    static func modeTag(_ mode: Int) -> String {
        (mode >= 0 && mode < modeTags.count) ? modeTags[mode] : ""
    }
}

extension Color {
    init(hex: UInt32) {
        self.init(.sRGB,
                  red: Double((hex >> 16) & 0xFF) / 255,
                  green: Double((hex >> 8) & 0xFF) / 255,
                  blue: Double(hex & 0xFF) / 255,
                  opacity: 1)
    }
}

extension Text {
    /// Small tracked label, used for section titles and credits.
    func lmCaption(_ color: Color = LM.muted) -> Text {
        self.font(.system(size: 10, weight: .semibold)).tracking(1.4).foregroundColor(color)
    }
}

extension View {
    /// Raised dark panel with a hairline border.
    func lmPanel(_ padding: CGFloat = 12) -> some View {
        self.padding(padding)
            .background(LM.surface, in: RoundedRectangle(cornerRadius: 10))
            .overlay(RoundedRectangle(cornerRadius: 10).stroke(LM.line, lineWidth: 1))
    }

    func lmCard() -> some View { lmPanel(20) }
}

struct LMButtonStyle: ButtonStyle {
    var filled = false
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.headline)
            .foregroundColor(filled ? LM.bg : LM.text)
            .padding(.horizontal, 18)
            .frame(maxWidth: filled ? .infinity : nil, minHeight: 48)
            .background(filled ? LM.accent : Color.clear, in: RoundedRectangle(cornerRadius: 10))
            .overlay(RoundedRectangle(cornerRadius: 10).stroke(filled ? Color.clear : LM.line, lineWidth: 1))
            .opacity(configuration.isPressed ? 0.75 : 1)
    }
}

// MARK: - Stroke wordmark: "gLiTcHeR"
// Same construction as the LEMONYDE logo: 10 unit strokes, uppercase cap height 100,
// lowercase x-height 57 (stroke centre-lines at y = 43 ... 95). Only the descender of the g
// goes below the baseline, so the wordmark is 125 units tall.

private struct WordmarkGlyph {
    let width: CGFloat
    let strokes: [(path: Path, accent: Bool)]
}

private func makePath(_ build: (inout Path) -> Void) -> Path {
    var p = Path()
    build(&p)
    return p
}

private func pt(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: x, y: y) }

/// Polyline approximation of an elliptical arc. Angles in degrees, 0 = right, 90 = down.
private func arc(_ p: inout Path, cx: CGFloat, cy: CGFloat, rx: CGFloat, ry: CGFloat,
                 from: Double, to: Double, move: Bool) {
    let n = 64
    for i in 0...n {
        let a = (from + (to - from) * Double(i) / Double(n)) * Double.pi / 180
        let point = CGPoint(x: cx + rx * CGFloat(cos(a)), y: cy + ry * CGFloat(sin(a)))
        if i == 0 && move { p.move(to: point) } else { p.addLine(to: point) }
    }
}

private let wordmarkHeight: CGFloat = 125

private func glyph(_ ch: Character) -> WordmarkGlyph? {
    switch ch {
    case "g":
        let bowl = makePath { p in
            arc(&p, cx: 32, cy: 69, rx: 27, ry: 26, from: 0, to: 360, move: true)
        }
        let tail = makePath { p in
            p.move(to: pt(59, 43))
            p.addLine(to: pt(59, 108))
            arc(&p, cx: 33, cy: 108, rx: 26, ry: 12, from: 0, to: 105, move: false)
        }
        return WordmarkGlyph(width: 64, strokes: [(bowl, false), (tail, false)])
    case "L":
        let p = makePath { p in
            p.move(to: pt(5, 0)); p.addLine(to: pt(5, 95)); p.addLine(to: pt(60, 95))
        }
        return WordmarkGlyph(width: 65, strokes: [(p, false)])
    case "i":
        let stem = makePath { p in p.move(to: pt(5, 43)); p.addLine(to: pt(5, 100)) }
        let dot = makePath { p in p.move(to: pt(5, 8)); p.addLine(to: pt(5, 20)) }
        return WordmarkGlyph(width: 10, strokes: [(stem, false), (dot, false)])
    case "T":
        let p = makePath { p in
            p.move(to: pt(0, 5)); p.addLine(to: pt(70, 5))
            p.move(to: pt(35, 5)); p.addLine(to: pt(35, 100))
        }
        return WordmarkGlyph(width: 70, strokes: [(p, false)])
    case "c":
        let p = makePath { p in
            arc(&p, cx: 33, cy: 69, rx: 28, ry: 26, from: 320, to: 40, move: true)
        }
        return WordmarkGlyph(width: 60, strokes: [(p, false)])
    case "H":
        let stems = makePath { p in
            p.move(to: pt(5, 0)); p.addLine(to: pt(5, 100))
            p.move(to: pt(65, 0)); p.addLine(to: pt(65, 100))
        }
        let bar = makePath { p in p.move(to: pt(5, 50)); p.addLine(to: pt(65, 50)) }
        return WordmarkGlyph(width: 70, strokes: [(stems, false), (bar, true)])   // yellow crossbar
    case "e":
        let p = makePath { p in
            arc(&p, cx: 33, cy: 69, rx: 28, ry: 26, from: 40, to: 360, move: true)
            p.addLine(to: pt(5, 69))
        }
        return WordmarkGlyph(width: 66, strokes: [(p, false)])
    case "R":
        let p = makePath { p in
            p.move(to: pt(5, 0)); p.addLine(to: pt(5, 100))
            p.move(to: pt(5, 5)); p.addLine(to: pt(35, 5))
            arc(&p, cx: 35, cy: 30, rx: 30, ry: 25, from: 270, to: 450, move: false)
            p.addLine(to: pt(5, 55))
            p.move(to: pt(35, 55)); p.addLine(to: pt(65, 100))
        }
        return WordmarkGlyph(width: 70, strokes: [(p, false)])
    default:
        return nil
    }
}

struct Wordmark: View {
    var text = "gLiTcHeR"
    var ink: Color = LM.text
    var accent: Color = LM.accent
    private static let gap: CGFloat = 25

    private var glyphs: [WordmarkGlyph] { text.compactMap { glyph($0) } }

    private var totalWidth: CGFloat {
        let g = glyphs
        let sum = g.reduce(CGFloat(0)) { $0 + $1.width }
        return sum + Wordmark.gap * CGFloat(max(0, g.count - 1))
    }

    var body: some View {
        let g = glyphs
        let total = max(1, totalWidth)
        let inkColor = ink
        let accentColor = accent
        Canvas { context, size in
            let s = size.width / total
            context.scaleBy(x: s, y: s)
            var x: CGFloat = 0
            for gl in g {
                for stroke in gl.strokes {
                    context.stroke(stroke.path.offsetBy(dx: x, dy: 0),
                                   with: .color(stroke.accent ? accentColor : inkColor),
                                   style: StrokeStyle(lineWidth: 10, lineCap: .butt, lineJoin: .miter))
                }
                x += gl.width + Wordmark.gap
            }
        }
        .aspectRatio(total / wordmarkHeight, contentMode: .fit)
        .accessibilityLabel(text)
    }
}
