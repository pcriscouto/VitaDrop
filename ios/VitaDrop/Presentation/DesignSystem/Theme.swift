import SwiftUI

/// Tokens from the approved mockup (mockup/style.css).
enum Vita {
    static let ink = Color(red: 0.965, green: 0.973, blue: 1.0)
    static let muted = Color(red: 0.627, green: 0.655, blue: 0.710)
    static let back = Color(red: 0.031, green: 0.055, blue: 0.102)
    static let panel = Color(red: 0.078, green: 0.090, blue: 0.114)
    static let line = Color.white.opacity(0.08)
    static let aqua = Color(red: 0.302, green: 0.933, blue: 0.863)
    static let selected = Color(red: 0.090, green: 0.204, blue: 0.204)
    static let warn = Color(red: 1.0, green: 0.722, blue: 0.424)
    static let onAqua = Color(red: 0.03, green: 0.10, blue: 0.13)
}

/// The VitaDrop chevron mark, drawn as a vector so it stays crisp at any size.
struct VitaLogo: View {
    var size: CGFloat = 22
    var body: some View {
        Canvas { context, canvas in
            let w = canvas.width, h = canvas.height
            var outer = Path()
            outer.move(to: CGPoint(x: w * 0.08, y: h * 0.12))
            outer.addLine(to: CGPoint(x: w * 0.5, y: h * 0.9))
            outer.addLine(to: CGPoint(x: w * 0.92, y: h * 0.12))
            context.stroke(outer, with: .color(Vita.aqua),
                           style: StrokeStyle(lineWidth: w * 0.2, lineCap: .round, lineJoin: .round))
            var inner = Path()
            inner.move(to: CGPoint(x: w * 0.36, y: h * 0.12))
            inner.addLine(to: CGPoint(x: w * 0.5, y: h * 0.42))
            inner.addLine(to: CGPoint(x: w * 0.64, y: h * 0.12))
            context.stroke(inner, with: .color(Vita.aqua.opacity(0.55)),
                           style: StrokeStyle(lineWidth: w * 0.09, lineCap: .round, lineJoin: .round))
        }
        .frame(width: size, height: size * 0.92)
        .accessibilityHidden(true)
    }
}

struct VitaWordmark: View {
    var body: some View {
        HStack(spacing: 7) {
            VitaLogo(size: 22)
            Text("VitaDrop").font(.system(size: 19, weight: .heavy)).foregroundStyle(Vita.ink)
        }
        .accessibilityElement(children: .combine)
        .accessibilityLabel("VitaDrop")
    }
}

/// Aqua progress bar with a soft glow, as on both devices in the mockup.
struct VitaProgressBar: View {
    let value: Double
    var tint: Color = Vita.aqua
    var body: some View {
        GeometryReader { geometry in
            let width = max(0, min(1, value)) * geometry.size.width
            ZStack(alignment: .leading) {
                Capsule().fill(.white.opacity(0.1))
                Capsule().fill(tint)
                    .frame(width: value > 0 ? max(8, width) : 0)
                    .shadow(color: tint.opacity(0.55), radius: 6)
            }
        }
        .frame(height: 8)
        .animation(.smooth(duration: 0.35), value: value)
        .accessibilityElement()
        .accessibilityLabel("Progresso da transferência")
        .accessibilityValue(Text(value, format: .percent.precision(.fractionLength(0))))
    }
}

struct VitaCard<Content: View>: View {
    @ViewBuilder var content: Content
    var body: some View {
        VStack(alignment: .leading, spacing: 16) { content }
            .padding(22)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(Vita.panel.opacity(0.92), in: RoundedRectangle(cornerRadius: 26, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 26, style: .continuous).stroke(Vita.line))
    }
}

struct VitaChip: View {
    let text: String
    var online = true
    var body: some View {
        HStack(spacing: 7) {
            Circle().fill(online ? Vita.aqua : Vita.muted).frame(width: 7, height: 7)
                .shadow(color: online ? Vita.aqua : .clear, radius: 4)
            Text(text).font(.footnote.weight(.semibold)).foregroundStyle(Vita.ink)
        }
        .padding(.horizontal, 12).padding(.vertical, 7)
        .background(.ultraThinMaterial, in: Capsule())
        .overlay(Capsule().stroke(Vita.line))
    }
}

struct VitaPrimaryButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var isEnabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.headline)
            .foregroundStyle(Vita.onAqua)
            .padding(.horizontal, 20)
            .padding(.vertical, 14)
            .frame(maxWidth: .infinity, minHeight: 50)
            .background(Vita.aqua, in: Capsule())
            .shadow(color: Vita.aqua.opacity(isEnabled ? 0.35 : 0), radius: 14, y: 4)
            .opacity(isEnabled ? (configuration.isPressed ? 0.78 : 1) : 0.4)
            .scaleEffect(configuration.isPressed ? 0.98 : 1)
            .animation(.snappy(duration: 0.15), value: configuration.isPressed)
    }
}

struct VitaSecondaryButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var isEnabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.headline)
            .foregroundStyle(Vita.ink)
            .padding(.horizontal, 18)
            .padding(.vertical, 13)
            .frame(maxWidth: .infinity, minHeight: 48)
            .background(.white.opacity(configuration.isPressed ? 0.14 : 0.08), in: Capsule())
            .overlay(Capsule().stroke(Vita.line))
            .opacity(isEnabled ? 1 : 0.4)
    }
}

extension View {
    /// Shared look for every sheet: dark surface, aqua accents, list chrome hidden.
    func vitaSurface() -> some View {
        self
            .scrollContentBackground(.hidden)
            .background(Vita.back.ignoresSafeArea())
            .preferredColorScheme(.dark)
            .tint(Vita.aqua)
            .toolbarBackground(Vita.back, for: .navigationBar)
    }
}

extension QueueState {
    var symbol: String {
        switch self {
        case .waiting: "clock"
        case .sending: "arrow.up.circle.fill"
        case .verified: "checkmark.seal.fill"
        case .identical: "equal.circle.fill"
        case .pending: "exclamationmark.circle.fill"
        case .skipped: "arrow.uturn.right.circle"
        case .failed: "xmark.octagon.fill"
        }
    }
    var color: Color {
        switch self {
        case .verified, .identical, .sending: Vita.aqua
        case .pending, .failed: Vita.warn
        case .waiting, .skipped: Vita.muted
        }
    }
}
