import SwiftUI

/// Lucide 1.61.0 glyphs matching myArc's desktop `browser/foundation/icons.h`.
public enum LucideGlyph: Sendable {
    case panelLeft
    case chevronLeft
    case chevronRight
    case rotateCw
    case x
    case slidersHorizontal
    case search
    case plus
    case archive
    case copy
    case folder
    case folderOpen
    case rss
    case trash
    case pin
}

public struct LucideIcon: View {
    public let glyph: LucideGlyph
    public let size: CGFloat
    public let strokeWidth: CGFloat

    public init(_ glyph: LucideGlyph, size: CGFloat = 16, strokeWidth: CGFloat = 2.0) {
        self.glyph = glyph
        self.size = size
        self.strokeWidth = strokeWidth
    }

    public var body: some View {
        LucideGlyphShape(glyph: glyph)
            .stroke(style: StrokeStyle(
                lineWidth: strokeWidth * size / 24, lineCap: .round, lineJoin: .round))
            .frame(width: size, height: size)
    }
}

private struct LucideGlyphShape: Shape {
    let glyph: LucideGlyph

    func path(in rect: CGRect) -> Path {
        let side = min(rect.width, rect.height)
        let scale = side / 24
        let transform = CGAffineTransform(
            a: scale, b: 0, c: 0, d: scale,
            tx: rect.minX + (rect.width - side) / 2,
            ty: rect.minY + (rect.height - side) / 2)
        return Self.path(for: glyph).applying(transform)
    }

    private static func path(for glyph: LucideGlyph) -> Path {
        var path = Path()
        switch glyph {
        case .panelLeft:
            path = roundedRect(x: 3, y: 3, width: 18, height: 18, radius: 2)
            path.move(9, 3)
            path.line(9, 21)
        case .chevronLeft:
            path.move(15, 18)
            path.line(9, 12)
            path.line(15, 6)
        case .chevronRight:
            path.move(9, 18)
            path.line(15, 12)
            path.line(9, 6)
        case .rotateCw:
            path.move(21, 12)
            path.arc(center: CGPoint(x: 12, y: 12), radius: 9, startDegrees: 0, endDegrees: 270)
            path.cubic(
                to: CGPoint(x: 18.74, y: 5.74),
                control1: CGPoint(x: 14.52, y: 3),
                control2: CGPoint(x: 16.93, y: 4))
            path.line(21, 8)
            path.move(21, 3)
            path.line(21, 8)
            path.line(16, 8)
        case .x:
            path.move(18, 6)
            path.line(6, 18)
            path.move(6, 6)
            path.line(18, 18)
        case .slidersHorizontal:
            path.move(21, 4)
            path.line(14, 4)
            path.move(10, 4)
            path.line(3, 4)
            path.move(21, 12)
            path.line(12, 12)
            path.move(8, 12)
            path.line(3, 12)
            path.move(21, 20)
            path.line(16, 20)
            path.move(12, 20)
            path.line(3, 20)
            path.move(14, 2)
            path.line(14, 6)
            path.move(8, 10)
            path.line(8, 14)
            path.move(16, 18)
            path.line(16, 22)
        case .search:
            path.addEllipse(in: CGRect(x: 3, y: 3, width: 16, height: 16))
            path.move(21, 21)
            path.line(16.66, 16.66)
        case .plus:
            path.move(5, 12)
            path.line(19, 12)
            path.move(12, 5)
            path.line(12, 19)
        case .archive:
            path.addPath(roundedRect(x: 2, y: 3, width: 20, height: 5, radius: 1))
            path.move(4, 8)
            path.line(4, 19)
            path.arc(center: CGPoint(x: 6, y: 19), radius: 2, startDegrees: 180, endDegrees: 90)
            path.line(18, 21)
            path.arc(center: CGPoint(x: 18, y: 19), radius: 2, startDegrees: 90, endDegrees: 0)
            path.line(20, 8)
            path.move(10, 12)
            path.line(14, 12)
        case .copy:
            path.addPath(roundedRect(x: 8, y: 8, width: 14, height: 14, radius: 2))
            path.move(4, 16)
            path.cubic(
                to: CGPoint(x: 2, y: 14),
                control1: CGPoint(x: 2.9, y: 16),
                control2: CGPoint(x: 2, y: 15.1))
            path.line(2, 4)
            path.cubic(
                to: CGPoint(x: 4, y: 2),
                control1: CGPoint(x: 2, y: 2.9),
                control2: CGPoint(x: 2.9, y: 2))
            path.line(14, 2)
            path.cubic(
                to: CGPoint(x: 16, y: 4),
                control1: CGPoint(x: 15.1, y: 2),
                control2: CGPoint(x: 16, y: 2.9))
        case .folder:
            path.move(20, 20)
            path.arc(center: CGPoint(x: 20, y: 18), radius: 2, startDegrees: 90, endDegrees: 0)
            path.line(22, 8)
            path.arc(center: CGPoint(x: 20, y: 8), radius: 2, startDegrees: 0, endDegrees: -90)
            path.line(12.1, 6)
            path.cubic(
                to: CGPoint(x: 10.41, y: 5.1),
                control1: CGPoint(x: 11.55, y: 6),
                control2: CGPoint(x: 10.85, y: 5.65))
            path.line(9.6, 3.9)
            path.cubic(
                to: CGPoint(x: 7.93, y: 3),
                control1: CGPoint(x: 9.25, y: 3.35),
                control2: CGPoint(x: 8.5, y: 3))
            path.line(4, 3)
            path.arc(center: CGPoint(x: 4, y: 5), radius: 2, startDegrees: -90, endDegrees: -180)
            path.line(2, 18)
            path.arc(center: CGPoint(x: 4, y: 18), radius: 2, startDegrees: 180, endDegrees: 90)
            path.close()
        case .folderOpen:
            path.move(6, 14)
            path.line(7.5, 11.1)
            path.cubic(
                to: CGPoint(x: 9.24, y: 10),
                control1: CGPoint(x: 7.68, y: 10.65),
                control2: CGPoint(x: 8.4, y: 10))
            path.line(20, 10)
            path.cubic(
                to: CGPoint(x: 21.94, y: 12.5),
                control1: CGPoint(x: 21.1, y: 10),
                control2: CGPoint(x: 22.2, y: 11.1))
            path.line(20.4, 18.5)
            path.cubic(
                to: CGPoint(x: 18.45, y: 20),
                control1: CGPoint(x: 20.2, y: 19.45),
                control2: CGPoint(x: 19.4, y: 20))
            path.line(4, 20)
            path.cubic(
                to: CGPoint(x: 2, y: 18),
                control1: CGPoint(x: 2.9, y: 20),
                control2: CGPoint(x: 2, y: 19.1))
            path.line(2, 5)
            path.cubic(
                to: CGPoint(x: 4, y: 3),
                control1: CGPoint(x: 2, y: 3.9),
                control2: CGPoint(x: 2.9, y: 3))
            path.line(7.9, 3)
            path.cubic(
                to: CGPoint(x: 9.59, y: 3.9),
                control1: CGPoint(x: 8.5, y: 3),
                control2: CGPoint(x: 9.2, y: 3.35))
            path.line(10.4, 5.1)
            path.cubic(
                to: CGPoint(x: 12.07, y: 6),
                control1: CGPoint(x: 10.75, y: 5.6),
                control2: CGPoint(x: 11.4, y: 6))
            path.line(18, 6)
            path.cubic(
                to: CGPoint(x: 20, y: 8),
                control1: CGPoint(x: 19.1, y: 6),
                control2: CGPoint(x: 20, y: 6.9))
            path.line(20, 10)
        case .rss:
            path.move(4, 11)
            path.arc(center: CGPoint(x: 4, y: 20), radius: 9, startDegrees: -90, endDegrees: 0)
            path.move(4, 4)
            path.arc(center: CGPoint(x: 4, y: 20), radius: 16, startDegrees: -90, endDegrees: 0)
            path.addPath(Path(ellipseIn: CGRect(x: 3.5, y: 17.5, width: 3, height: 3)))
        case .trash:
            path.move(3, 6)
            path.line(21, 6)
            path.move(8, 6)
            path.line(8, 4)
            path.arc(center: CGPoint(x: 9, y: 4), radius: 1, startDegrees: 180, endDegrees: 270)
            path.line(15, 3)
            path.arc(center: CGPoint(x: 15, y: 4), radius: 1, startDegrees: 270, endDegrees: 360)
            path.line(16, 6)
            path.move(19, 6)
            path.line(18, 19)
            path.arc(center: CGPoint(x: 16, y: 19), radius: 2, startDegrees: 0, endDegrees: 90)
            path.line(8, 21)
            path.arc(center: CGPoint(x: 8, y: 19), radius: 2, startDegrees: 90, endDegrees: 180)
            path.line(5, 6)
            path.move(10, 11)
            path.line(10, 17)
            path.move(14, 11)
            path.line(14, 17)
        case .pin:
            path.move(12, 17)
            path.line(12, 22)
            path.move(9, 10.76)
            path.cubic(
                to: CGPoint(x: 7.89, y: 12.55),
                control1: CGPoint(x: 9, y: 11.5),
                control2: CGPoint(x: 8.45, y: 12.05))
            path.line(6.11, 13.45)
            path.cubic(
                to: CGPoint(x: 5, y: 15.24),
                control1: CGPoint(x: 5.55, y: 13.75),
                control2: CGPoint(x: 5, y: 14.45))
            path.line(5, 16)
            path.cubic(
                to: CGPoint(x: 6, y: 17),
                control1: CGPoint(x: 5, y: 16.55),
                control2: CGPoint(x: 5.45, y: 17))
            path.line(18, 17)
            path.cubic(
                to: CGPoint(x: 19, y: 16),
                control1: CGPoint(x: 18.55, y: 17),
                control2: CGPoint(x: 19, y: 16.55))
            path.line(19, 15.24)
            path.cubic(
                to: CGPoint(x: 17.89, y: 13.45),
                control1: CGPoint(x: 19, y: 14.45),
                control2: CGPoint(x: 18.45, y: 13.75))
            path.line(16.11, 12.55)
            path.cubic(
                to: CGPoint(x: 15, y: 10.76),
                control1: CGPoint(x: 15.55, y: 12.05),
                control2: CGPoint(x: 15, y: 11.5))
            path.line(15, 7)
            path.cubic(
                to: CGPoint(x: 16, y: 6),
                control1: CGPoint(x: 15, y: 6.45),
                control2: CGPoint(x: 15.45, y: 6))
            path.arc(center: CGPoint(x: 16, y: 4), radius: 2, startDegrees: 90, endDegrees: -90)
            path.line(8, 2)
            path.arc(center: CGPoint(x: 8, y: 4), radius: 2, startDegrees: -90, endDegrees: -270)
            path.arc(center: CGPoint(x: 8, y: 7), radius: 1, startDegrees: -90, endDegrees: 0)
            path.line(9, 10.76)
            path.close()
        }
        return path
    }

    private static func roundedRect(
        x: CGFloat, y: CGFloat, width: CGFloat, height: CGFloat, radius: CGFloat
    ) -> Path {
        Path(
            roundedRect: CGRect(x: x, y: y, width: width, height: height),
            cornerRadius: radius)
    }
}

private extension Path {
    mutating func move(_ x: CGFloat, _ y: CGFloat) {
        move(to: CGPoint(x: x, y: y))
    }

    mutating func line(_ x: CGFloat, _ y: CGFloat) {
        addLine(to: CGPoint(x: x, y: y))
    }

    mutating func cubic(to point: CGPoint, control1: CGPoint, control2: CGPoint) {
        addCurve(to: point, control1: control1, control2: control2)
    }

    mutating func close() {
        closeSubpath()
    }

    /// Adds circular arc segments in y-down coordinates, where positive angles run clockwise.
    mutating func arc(
        center: CGPoint, radius: CGFloat, startDegrees: CGFloat, endDegrees: CGFloat
    ) {
        let total = endDegrees - startDegrees
        guard abs(total) > 0.0001 else { return }
        let segments = max(1, Int(ceil(abs(total) / 90)))
        let step = total / CGFloat(segments)
        var current = startDegrees

        func point(at degrees: CGFloat) -> CGPoint {
            let radians = Double(degrees) * .pi / 180
            return CGPoint(
                x: center.x + radius * CGFloat(cos(radians)),
                y: center.y + radius * CGFloat(sin(radians)))
        }

        for _ in 0..<segments {
            let next = current + step
            let start = point(at: current)
            let end = point(at: next)
            let startRadians = Double(current) * .pi / 180
            let endRadians = Double(next) * .pi / 180
            let delta = Double(step) * .pi / 180
            let handle = CGFloat(4.0 / 3.0 * tan(delta / 4.0)) * radius
            let startTangent = CGPoint(
                x: CGFloat(-sin(startRadians)), y: CGFloat(cos(startRadians)))
            let endTangent = CGPoint(
                x: CGFloat(-sin(endRadians)), y: CGFloat(cos(endRadians)))
            addCurve(
                to: end,
                control1: CGPoint(
                    x: start.x + startTangent.x * handle,
                    y: start.y + startTangent.y * handle),
                control2: CGPoint(
                    x: end.x - endTangent.x * handle,
                    y: end.y - endTangent.y * handle))
            current = next
        }
    }
}
