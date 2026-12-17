import SwiftUI

/// Maps between unit pad coordinates and 24-bit RGB colors for the spatial Space theme picker.
///
/// Hue runs left to right (0...360°). The top half fades from a pale tint (saturation 0.2)
/// to the pure hue at the vertical midpoint; the bottom half darkens the pure hue down to
/// 25% brightness. This matches the Canvas field: a hue gradient with a white overlay on top
/// and a black overlay on the bottom.
public enum SpaceThemeColorPad {
    static let minSaturation: Double = 0.2
    static let minBrightness: Double = 0.25

    /// Color at a unit point (x, y in 0...1, y-down).
    public static func color(at point: CGPoint) -> UInt32 {
        let x = clampUnit(Double(point.x))
        let y = clampUnit(Double(point.y))
        let hue = x >= 1 ? 0 : x
        let saturation: Double
        let brightness: Double
        if y <= 0.5 {
            saturation = minSaturation + (1 - minSaturation) * (y / 0.5)
            brightness = 1
        } else {
            saturation = 1
            brightness = 1 - (1 - minBrightness) * ((y - 0.5) / 0.5)
        }
        return rgb(hue: hue, saturation: saturation, brightness: brightness)
    }

    /// Approximate unit point for an arbitrary color (exact for colors produced by `color(at:)`).
    public static func point(for rgb24: UInt32) -> CGPoint {
        let (hue, saturation, brightness) = hsb(rgb24)
        let y: Double
        if brightness >= 0.999 {
            y = 0.5 * clampUnit((saturation - minSaturation) / (1 - minSaturation))
        } else {
            y = 0.5 + 0.5 * clampUnit((1 - brightness) / (1 - minBrightness))
        }
        return CGPoint(x: hue, y: y)
    }

    /// Gradient angle (0...359, 0 = to the right, 90 = downwards) from stop 1 to stop 2,
    /// matching `SidebarTintEngine.gradientEndpoints(angleDegrees:)`.
    public static func angle(from start: CGPoint, to end: CGPoint, fallback: Int = 45) -> Int {
        let dx = Double(end.x - start.x)
        let dy = Double(end.y - start.y)
        guard dx * dx + dy * dy > 1e-8 else { return fallback }
        let degrees = (atan2(dy, dx) * 180 / .pi).rounded()
        return (Int(degrees) % 360 + 360) % 360
    }

    static func rgb(hue: Double, saturation: Double, brightness: Double) -> UInt32 {
        let h = (hue - floor(hue)) * 6
        let sector = Int(h) % 6
        let f = h - floor(h)
        let v = brightness
        let p = v * (1 - saturation)
        let q = v * (1 - saturation * f)
        let t = v * (1 - saturation * (1 - f))
        let (r, g, b): (Double, Double, Double)
        switch sector {
        case 0: (r, g, b) = (v, t, p)
        case 1: (r, g, b) = (q, v, p)
        case 2: (r, g, b) = (p, v, t)
        case 3: (r, g, b) = (p, q, v)
        case 4: (r, g, b) = (t, p, v)
        default: (r, g, b) = (v, p, q)
        }
        func channel(_ value: Double) -> UInt32 {
            UInt32(max(0, min(255, (value * 255).rounded())))
        }
        return (channel(r) << 16) | (channel(g) << 8) | channel(b)
    }

    static func hsb(_ rgb24: UInt32) -> (Double, Double, Double) {
        let r = Double((rgb24 >> 16) & 0xFF) / 255
        let g = Double((rgb24 >> 8) & 0xFF) / 255
        let b = Double(rgb24 & 0xFF) / 255
        let maxValue = max(r, g, b)
        let minValue = min(r, g, b)
        let delta = maxValue - minValue
        var hue: Double = 0
        if delta > 0 {
            if maxValue == r {
                hue = (g - b) / delta
            } else if maxValue == g {
                hue = 2 + (b - r) / delta
            } else {
                hue = 4 + (r - g) / delta
            }
            hue /= 6
            if hue < 0 { hue += 1 }
        }
        let saturation = maxValue > 0 ? delta / maxValue : 0
        return (hue, saturation, maxValue)
    }

    private static func clampUnit(_ value: Double) -> Double {
        min(1, max(0, value))
    }
}

/// Touch-draggable hue/lightness pad with one or two gradient stop handles.
struct SpaceThemeColorPadView: View {
    let draft: SpaceThemeDraft
    let update: ((inout SpaceThemeDraft) -> Void) -> Void

    private enum Stop { case first, second }

    @State private var activeStop: Stop?

    private let padHeight: CGFloat = 180
    private let handleSize: CGFloat = 26

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            GeometryReader { geometry in
                let size = geometry.size
                let first = location(for: draft.color, in: size)
                let second = location(for: draft.color2, in: size)
                ZStack {
                    Canvas { context, canvasSize in
                        drawField(in: &context, size: canvasSize)
                        if draft.useGradient {
                            var line = Path()
                            line.move(to: first)
                            line.addLine(to: second)
                            context.stroke(
                                line, with: .color(.white.opacity(0.75)),
                                style: StrokeStyle(lineWidth: 2, lineCap: .round, dash: [4, 4]))
                        }
                    }
                    .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                    .overlay {
                        RoundedRectangle(cornerRadius: 14, style: .continuous)
                            .strokeBorder(Color.primary.opacity(0.12), lineWidth: 1)
                    }

                    handle(color: draft.color, label: "Color 1")
                        .position(first)
                    if draft.useGradient {
                        handle(color: draft.color2, label: "Color 2")
                            .position(second)
                    }
                }
                .contentShape(Rectangle())
                .onTapGesture(count: 2) { location in
                    toggleSecondStop(at: location, in: size)
                }
                .gesture(
                    DragGesture(minimumDistance: 0)
                        .onChanged { value in
                            if activeStop == nil {
                                activeStop = nearestStop(
                                    to: value.startLocation, first: first, second: second)
                            }
                            move(activeStop ?? .first, to: value.location, in: size)
                        }
                        .onEnded { _ in activeStop = nil })
            }
            .frame(height: padHeight)
            .accessibilityElement(children: .contain)
            .accessibilityLabel("Theme color pad")
            .accessibilityHint("Drag to pick a color. Double-tap to add or remove a second color.")

            HStack {
                Button {
                    toggleSecondStop(at: nil, in: nil)
                } label: {
                    Label(
                        draft.useGradient ? "Remove 2nd Color" : "Add 2nd Color",
                        systemImage: draft.useGradient ? "minus" : "plus")
                        .font(.caption.weight(.medium))
                        .padding(.horizontal, 12)
                        .padding(.vertical, 6)
                        .background(Color.primary.opacity(0.08), in: Capsule())
                }
                .buttonStyle(.plain)
                Spacer()
                if draft.useGradient {
                    Text("Angle: \(draft.angle)°")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
        }
    }

    private func handle(color: UInt32, label: String) -> some View {
        Circle()
            .fill(Color(rgb24: color))
            .frame(width: handleSize, height: handleSize)
            .overlay(Circle().strokeBorder(.white, lineWidth: 3))
            .shadow(color: .black.opacity(0.35), radius: 4, x: 0, y: 2)
            .accessibilityLabel(label)
            .allowsHitTesting(false)
    }

    private func drawField(in context: inout GraphicsContext, size: CGSize) {
        let rect = CGRect(origin: .zero, size: size)
        let hues = stride(from: 0.0, through: 1.0, by: 1.0 / 6.0).map {
            Color(rgb24: SpaceThemeColorPad.rgb(hue: $0, saturation: 1, brightness: 1))
        }
        context.fill(
            Path(rect),
            with: .linearGradient(
                Gradient(colors: hues), startPoint: CGPoint(x: 0, y: 0),
                endPoint: CGPoint(x: size.width, y: 0)))
        let whiteAlpha = 1 - SpaceThemeColorPad.minSaturation
        let blackAlpha = 1 - SpaceThemeColorPad.minBrightness
        context.fill(
            Path(rect),
            with: .linearGradient(
                Gradient(stops: [
                    .init(color: .white.opacity(whiteAlpha), location: 0),
                    .init(color: .white.opacity(0), location: 0.5),
                    .init(color: .black.opacity(0), location: 0.5),
                    .init(color: .black.opacity(blackAlpha), location: 1),
                ]),
                startPoint: CGPoint(x: 0, y: 0), endPoint: CGPoint(x: 0, y: size.height)))
    }

    private func location(for color: UInt32, in size: CGSize) -> CGPoint {
        let unit = SpaceThemeColorPad.point(for: color)
        return CGPoint(x: unit.x * size.width, y: unit.y * size.height)
    }

    private func unitPoint(_ location: CGPoint, in size: CGSize) -> CGPoint {
        CGPoint(
            x: min(1, max(0, location.x / max(1, size.width))),
            y: min(1, max(0, location.y / max(1, size.height))))
    }

    private func nearestStop(to point: CGPoint, first: CGPoint, second: CGPoint) -> Stop {
        guard draft.useGradient else { return .first }
        let d1 = hypot(point.x - first.x, point.y - first.y)
        let d2 = hypot(point.x - second.x, point.y - second.y)
        return d2 < d1 ? .second : .first
    }

    private func move(_ stop: Stop, to location: CGPoint, in size: CGSize) {
        let unit = unitPoint(location, in: size)
        let picked = SpaceThemeColorPad.color(at: unit)
        update { next in
            switch stop {
            case .first: next.color = picked
            case .second: next.color2 = picked
            }
            Self.syncAngle(&next, first: stop == .first ? unit : nil,
                           second: stop == .second ? unit : nil)
        }
    }

    private func toggleSecondStop(at location: CGPoint?, in size: CGSize?) {
        update { next in
            if next.useGradient {
                next.useGradient = false
                return
            }
            next.useGradient = true
            if let location, let size {
                let unit = unitPoint(location, in: size)
                next.color2 = SpaceThemeColorPad.color(at: unit)
                Self.syncAngle(&next, first: nil, second: unit)
            } else {
                Self.syncAngle(&next, first: nil, second: nil)
            }
        }
    }

    /// Derives the gradient angle from the stop positions, preferring exact touch locations.
    private static func syncAngle(_ draft: inout SpaceThemeDraft, first: CGPoint?, second: CGPoint?) {
        guard draft.useGradient else { return }
        let start = first ?? SpaceThemeColorPad.point(for: draft.color)
        let end = second ?? SpaceThemeColorPad.point(for: draft.color2)
        draft.angle = SpaceThemeColorPad.angle(from: start, to: end, fallback: draft.angle)
    }
}
