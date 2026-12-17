import SwiftUI

/// Lucide 1.61.0 glyphs matching myArc's desktop `browser/foundation/icons.h`.
public enum LucideGlyph: Sendable, Hashable, CaseIterable {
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
    case globe
    case star
    case command
    case columns2
    case layoutGrid
    case settings
    case undo2
    case sparkles
    case paintbrush
    case rocket
    case appWindow
    case play
    case pause
    case volume2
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
        case .globe:
            path.addEllipse(in: CGRect(x: 2, y: 2, width: 20, height: 20))
            path.move(12, 2)
            path.svgArc(12, 22, radius: 14.5, largeArc: false, sweep: false)
            path.svgArc(12, 2, radius: 14.5, largeArc: false, sweep: false)
            path.move(2, 12)
            path.line(22, 12)
        case .star:
            path.move(11.525, 2.295)
            path.svgArc(12.475, 2.295, radius: 0.53, largeArc: false, sweep: true)
            path.line(14.785, 6.974)
            path.svgArc(16.38, 8.134, radius: 2.123, largeArc: false, sweep: false)
            path.line(21.546, 8.89)
            path.svgArc(21.84, 9.794, radius: 0.53, largeArc: false, sweep: true)
            path.line(18.104, 13.432)
            path.svgArc(17.493, 15.31, radius: 2.123, largeArc: false, sweep: false)
            path.line(18.375, 20.45)
            path.svgArc(17.604, 21.01, radius: 0.53, largeArc: false, sweep: true)
            path.line(12.986, 18.582)
            path.svgArc(11.013, 18.582, radius: 2.122, largeArc: false, sweep: false)
            path.line(6.396, 21.01)
            path.svgArc(5.626, 20.45, radius: 0.53, largeArc: false, sweep: true)
            path.line(6.507, 15.311)
            path.svgArc(5.896, 13.432, radius: 2.122, largeArc: false, sweep: false)
            path.line(2.16, 9.795)
            path.svgArc(2.454, 8.889, radius: 0.53, largeArc: false, sweep: true)
            path.line(7.619, 8.134)
            path.svgArc(9.216, 6.974, radius: 2.122, largeArc: false, sweep: false)
            path.close()
        case .command:
            path.move(15, 6)
            path.line(15, 18)
            path.svgArc(18, 15, radius: 3, largeArc: true, sweep: false)
            path.line(6, 15)
            path.svgArc(9, 18, radius: 3, largeArc: true, sweep: false)
            path.line(9, 6)
            path.svgArc(6, 9, radius: 3, largeArc: true, sweep: false)
            path.line(18, 9)
            path.svgArc(15, 6, radius: 3, largeArc: true, sweep: false)
        case .columns2:
            path = roundedRect(x: 3, y: 3, width: 18, height: 18, radius: 2)
            path.move(12, 3)
            path.line(12, 21)
        case .layoutGrid:
            path.addPath(roundedRect(x: 3, y: 3, width: 7, height: 7, radius: 1))
            path.addPath(roundedRect(x: 14, y: 3, width: 7, height: 7, radius: 1))
            path.addPath(roundedRect(x: 14, y: 14, width: 7, height: 7, radius: 1))
            path.addPath(roundedRect(x: 3, y: 14, width: 7, height: 7, radius: 1))
        case .settings:
            let points: [(CGFloat, CGFloat)] = [
                (14.33, 4.136), (17.649, 6.051), (19.979, 10.084), (19.979, 13.915),
                (17.649, 17.948), (14.33, 19.863), (9.671, 19.863), (6.351, 17.948),
                (4.021, 13.915), (4.021, 10.084), (6.35, 6.051), (9.669, 4.136),
            ]
            path.move(9.671, 4.136)
            for (index, point) in points.enumerated() {
                path.svgArc(
                    point.0, point.1, radius: 2.34, largeArc: false, sweep: index % 2 == 0)
            }
            path.close()
            path.addEllipse(in: CGRect(x: 9, y: 9, width: 6, height: 6))
        case .undo2:
            path.move(9, 14)
            path.line(4, 9)
            path.line(9, 4)
            path.move(4, 9)
            path.line(14.5, 9)
            path.svgArc(20, 14.5, radius: 5.5, largeArc: false, sweep: true)
            path.svgArc(14.5, 20, radius: 5.5, largeArc: false, sweep: true)
            path.line(11, 20)
        case .sparkles:
            path.move(9.937, 15.5)
            path.svgArc(8.5, 14.063, radius: 2, largeArc: false, sweep: false)
            path.line(2.365, 12.481)
            path.svgArc(2.365, 11.519, radius: 0.5, largeArc: false, sweep: true)
            path.line(8.5, 9.937)
            path.svgArc(9.937, 8.5, radius: 2, largeArc: false, sweep: false)
            path.line(11.519, 2.365)
            path.svgArc(12.481, 2.365, radius: 0.5, largeArc: false, sweep: true)
            path.line(14.063, 8.5)
            path.svgArc(15.5, 9.937, radius: 2, largeArc: false, sweep: false)
            path.line(21.635, 11.519)
            path.svgArc(21.635, 12.481, radius: 0.5, largeArc: false, sweep: true)
            path.line(15.5, 14.063)
            path.svgArc(14.063, 15.5, radius: 2, largeArc: false, sweep: false)
            path.line(12.481, 21.635)
            path.svgArc(11.519, 21.635, radius: 0.5, largeArc: false, sweep: true)
            path.close()
            path.move(20, 3)
            path.line(20, 7)
            path.move(22, 5)
            path.line(18, 5)
            path.move(4, 17)
            path.line(4, 19)
            path.move(5, 18)
            path.line(3, 18)
        case .paintbrush:
            path.move(14.622, 17.897)
            path.line(3.942, 14.984)
            path.move(18.376, 2.622)
            path.svgArc(21.378, 5.624, radius: 1, largeArc: true, sweep: true)
            path.line(17.36, 9.643)
            path.svgArc(17.36, 10.35, radius: 0.5, largeArc: false, sweep: false)
            path.line(18.304, 11.294)
            path.svgArc(18.304, 14.702, radius: 2.41, largeArc: false, sweep: true)
            path.line(17.36, 15.646)
            path.svgArc(16.653, 15.646, radius: 0.5, largeArc: false, sweep: true)
            path.line(8.354, 7.348)
            path.svgArc(8.354, 6.641, radius: 0.5, largeArc: false, sweep: true)
            path.line(9.298, 5.697)
            path.svgArc(12.706, 5.697, radius: 2.41, largeArc: false, sweep: true)
            path.line(13.65, 6.641)
            path.svgArc(14.357, 6.641, radius: 0.5, largeArc: false, sweep: false)
            path.close()
            path.move(9, 8)
            path.cubic(
                to: CGPoint(x: 2.417, y: 11.948),
                control1: CGPoint(x: 7.196, y: 10.71),
                control2: CGPoint(x: 5.03, y: 11.46))
            path.svgArc(2.115, 12.767, radius: 0.507, largeArc: false, sweep: false)
            path.line(9.435, 21.65)
            path.svgArc(10.62, 21.854, radius: 1, largeArc: false, sweep: false)
            path.cubic(
                to: CGPoint(x: 16, y: 15),
                control1: CGPoint(x: 12.735, y: 20.405),
                control2: CGPoint(x: 16, y: 16.792))
        case .rocket:
            path.move(4.5, 16.5)
            path.cubic(
                to: CGPoint(x: 2.5, y: 21.5),
                control1: CGPoint(x: 3, y: 17.76),
                control2: CGPoint(x: 2.5, y: 21.5))
            path.cubic(
                to: CGPoint(x: 7.5, y: 19.5),
                control1: CGPoint(x: 2.5, y: 21.5),
                control2: CGPoint(x: 6.24, y: 21))
            path.cubic(
                to: CGPoint(x: 7.41, y: 16.59),
                control1: CGPoint(x: 8.21, y: 18.66),
                control2: CGPoint(x: 8.2, y: 17.37))
            path.svgArc(4.5, 16.5, radius: 2.18, largeArc: false, sweep: false)
            path.close()
            path.move(12, 15)
            path.line(9, 12)
            path.svgArc(11, 8.05, radius: 22, largeArc: false, sweep: true)
            path.svgArc(22, 2, radius: 12.88, largeArc: false, sweep: true)
            path.cubic(
                to: CGPoint(x: 16, y: 13),
                control1: CGPoint(x: 22, y: 4.72),
                control2: CGPoint(x: 21.22, y: 9.5))
            path.svgArc(12, 15, radius: 22.35, largeArc: false, sweep: true)
            path.close()
            path.move(9, 12)
            path.line(4, 12)
            path.cubic(
                to: CGPoint(x: 6, y: 8),
                control1: CGPoint(x: 4, y: 12),
                control2: CGPoint(x: 4.55, y: 8.97))
            path.cubic(
                to: CGPoint(x: 11, y: 8),
                control1: CGPoint(x: 7.62, y: 6.92),
                control2: CGPoint(x: 11, y: 8))
            path.move(12, 15)
            path.line(12, 20)
            path.cubic(
                to: CGPoint(x: 16, y: 18),
                control1: CGPoint(x: 12, y: 20),
                control2: CGPoint(x: 15.03, y: 19.45))
            path.cubic(
                to: CGPoint(x: 16, y: 13),
                control1: CGPoint(x: 17.08, y: 16.38),
                control2: CGPoint(x: 16, y: 13))
        case .appWindow:
            path = roundedRect(x: 2, y: 4, width: 20, height: 16, radius: 2)
            path.move(10, 4)
            path.line(10, 8)
            path.move(2, 8)
            path.line(22, 8)
            path.move(6, 4)
            path.line(6, 8)
        case .play:
            path.move(5, 5)
            path.svgArc(8.008, 3.272, radius: 2, largeArc: false, sweep: true)
            path.line(20.005, 10.27)
            path.svgArc(20.008, 13.728, radius: 2, largeArc: false, sweep: true)
            path.line(8.008, 20.728)
            path.svgArc(5, 19, radius: 2, largeArc: false, sweep: true)
            path.close()
        case .pause:
            path = roundedRect(x: 14, y: 3, width: 5, height: 18, radius: 1)
            path.addPath(roundedRect(x: 5, y: 3, width: 5, height: 18, radius: 1))
        case .volume2:
            path.move(11, 4.702)
            path.svgArc(9.797, 4.204, radius: 0.705, largeArc: false, sweep: false)
            path.line(6.413, 7.587)
            path.svgArc(5.416, 8, radius: 1.4, largeArc: false, sweep: true)
            path.line(3, 8)
            path.svgArc(2, 9, radius: 1, largeArc: false, sweep: false)
            path.line(2, 15)
            path.svgArc(3, 16, radius: 1, largeArc: false, sweep: false)
            path.line(5.416, 16)
            path.svgArc(6.413, 16.413, radius: 1.4, largeArc: false, sweep: true)
            path.line(9.796, 19.797)
            path.svgArc(11, 19.298, radius: 0.705, largeArc: false, sweep: false)
            path.close()
            path.move(16, 9)
            path.svgArc(16, 15, radius: 5, largeArc: false, sweep: true)
            path.move(19.364, 18.364)
            path.svgArc(19.364, 5.636, radius: 9, largeArc: false, sweep: false)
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

    /// Adds an SVG-style circular arc (`A r r 0 largeArc sweep x y`) from the current point.
    mutating func svgArc(
        _ x: CGFloat, _ y: CGFloat, radius: CGFloat, largeArc: Bool, sweep: Bool
    ) {
        guard let start = currentPoint else { return }
        let end = CGPoint(x: x, y: y)
        let dx = end.x - start.x
        let dy = end.y - start.y
        let distance = hypot(dx, dy)
        guard distance > 0.0001 else { return }
        let r = max(radius, distance / 2)
        let offset = sqrt(max(0, r * r - distance * distance / 4))
        let mid = CGPoint(x: (start.x + end.x) / 2, y: (start.y + end.y) / 2)
        let normal = CGPoint(x: -dy / distance, y: dx / distance)
        for sign in [CGFloat(1), CGFloat(-1)] {
            let center = CGPoint(x: mid.x + normal.x * offset * sign, y: mid.y + normal.y * offset * sign)
            let a0 = atan2(start.y - center.y, start.x - center.x) * 180 / .pi
            let a1 = atan2(end.y - center.y, end.x - center.x) * 180 / .pi
            var delta = a1 - a0
            if sweep {
                while delta <= 0 { delta += 360 }
            } else {
                while delta >= 0 { delta -= 360 }
            }
            if (abs(delta) > 180) == largeArc || offset < 0.0001 {
                arc(center: center, radius: r, startDegrees: a0, endDegrees: a0 + delta)
                return
            }
        }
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
