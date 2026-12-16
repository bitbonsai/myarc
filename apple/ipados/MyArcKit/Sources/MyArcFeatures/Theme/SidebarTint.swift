import CoreGraphics
import Foundation
import MyArcCoreFFI
import SwiftUI

public struct RGBA8: Equatable, Sendable {
    public let r: UInt8
    public let g: UInt8
    public let b: UInt8
    public let a: UInt8

    public init(r: UInt8, g: UInt8, b: UInt8, a: UInt8) {
        self.r = r
        self.g = g
        self.b = b
        self.a = a
    }

    public init(argb32: UInt32) {
        self.init(
            r: UInt8((argb32 >> 16) & 0xFF),
            g: UInt8((argb32 >> 8) & 0xFF),
            b: UInt8(argb32 & 0xFF),
            a: UInt8((argb32 >> 24) & 0xFF))
    }

    public init(rgb24: UInt32, alpha: UInt8 = 255) {
        self.init(argb32: (UInt32(alpha) << 24) | (rgb24 & 0xFFFFFF))
    }

    public var color: Color {
        Color(
            red: Double(r) / 255.0,
            green: Double(g) / 255.0,
            blue: Double(b) / 255.0,
            opacity: Double(a) / 255.0)
    }

    var argb32: UInt32 {
        (UInt32(a) << 24) | (UInt32(r) << 16) | (UInt32(g) << 8) | UInt32(b)
    }
}

public struct SidebarTintResult: Equatable, Sendable {
    public let start: RGBA8
    public let end: RGBA8
    public let startPoint: UnitPoint
    public let endPoint: UnitPoint
    public let grain: Int

    public init(
        start: RGBA8, end: RGBA8, startPoint: UnitPoint, endPoint: UnitPoint, grain: Int
    ) {
        self.start = start
        self.end = end
        self.startPoint = startPoint
        self.endPoint = endPoint
        self.grain = grain
    }
}

public enum SidebarTintEngine {
    public static let themePresets: [UInt32] = [
        0xF3EAE4, 0xF29BBB, 0xA6729E, 0xF25E6C, 0xFF8657,
        0xF8D558, 0x33E895, 0x6DBAD9, 0x666789,
    ]

    public static func gradientEndpoints(angleDegrees: Int?) -> (UnitPoint, UnitPoint) {
        guard let angleDegrees else {
            return (UnitPoint(x: 0, y: 0), UnitPoint(x: 1, y: 1))
        }
        let turned = ((angleDegrees % 360) + 360) % 360
        let radians = Double(turned) * Double.pi / 180.0
        let dx = CGFloat(cos(radians) * 0.5)
        let dy = CGFloat(sin(radians) * 0.5)
        return (
            UnitPoint(x: 0.5 - dx, y: 0.5 - dy),
            UnitPoint(x: 0.5 + dx, y: 0.5 + dy)
        )
    }

    public static func tint(
        dark: Bool,
        theme: SpaceThemeDTO?,
        color2: UInt32?,
        grain: Int,
        angleDegrees: Int?,
        isAgentDefault: Bool = false,
        isPrivate: Bool = false,
        solid: Bool = false
    ) -> SidebarTintResult {
        let (startPoint, endPoint) = gradientEndpoints(angleDegrees: angleDegrees)
        let clampedGrain = min(100, max(0, grain))

        func result(_ start: UInt32, _ end: UInt32) -> SidebarTintResult {
            SidebarTintResult(
                start: RGBA8(argb32: start),
                end: RGBA8(argb32: end),
                startPoint: startPoint,
                endPoint: endPoint,
                grain: clampedGrain)
        }

        if isPrivate {
            let smoked = RGBA8(
                rgb24: 0x0F1012, alpha: solid ? 255 : 204)
            return SidebarTintResult(
                start: smoked, end: smoked,
                startPoint: startPoint, endPoint: endPoint,
                grain: clampedGrain)
        }

        if isAgentDefault {
            if dark {
                return solid
                    ? result(0xF21D1F24, 0xF226282F)
                    : result(0xD916181D, 0xD9202229)
            }
            return result(0xA6E4E5E9, 0xA6ECEEF2)
        }

        guard let theme else {
            if dark {
                return solid
                    ? result(0xF2151228, 0xF2261229)
                    : result(0xD90F0D26, 0xD9230D27)
            }
            return result(0xA6E3E0F2, 0xA6F0E6F0)
        }

        let clampedOpacity = min(100, max(0, Int(theme.opacity)))
        let alpha = UInt8((solid ? 230 : 170) * clampedOpacity / 100)
        let base = RGBA8(rgb24: dark ? 0x000000 : 0xFFFFFF)
        let start = alphaBlend(RGBA8(rgb24: theme.color), base, 0.40)
        let endColor = RGBA8(rgb24: color2 ?? theme.color)
        let end = alphaBlend(endColor, base, dark ? 0.55 : 0.60)
        return SidebarTintResult(
            start: RGBA8(r: start.r, g: start.g, b: start.b, a: alpha),
            end: RGBA8(r: end.r, g: end.g, b: end.b, a: alpha),
            startPoint: startPoint,
            endPoint: endPoint,
            grain: clampedGrain)
    }

    /// Cached 128x128 monochrome noise CGImage matching xorshift32 in sidebar_tint.cc.
    public static func grainTileImage(dark: Bool) -> CGImage {
        dark ? darkGrainTile : lightGrainTile
    }

    private static let darkGrainTile = makeGrainTile(dark: true)
    private static let lightGrainTile = makeGrainTile(dark: false)

    private static func makeGrainTile(dark: Bool) -> CGImage {
        let size = 128
        var bytes = [UInt8](repeating: 32, count: size * size * 4)
        // Premultiplied RGBA for ARGB(40, white) or ARGB(30, black).
        let alpha: UInt8 = dark ? 40 : 30
        var state = UInt32(0x9E3779B9) ^ (dark ? UInt32(0x51ED270B) : UInt32(0x2545F491))
        var offset = 0
        for _ in 0..<(size * size) {
            state ^= state << 13
            state ^= state >> 17
            state ^= state << 5
            if state & 3 == 0 {
                let value: UInt8 = dark ? alpha : 0
                bytes[offset] = value
                bytes[offset + 1] = value
                bytes[offset + 2] = value
                bytes[offset + 3] = alpha
            } else {
                bytes[offset] = 0
                bytes[offset + 1] = 0
                bytes[offset + 2] = 0
                bytes[offset + 3] = 0
            }
            offset += 4
        }
        let data = Data(bytes) as CFData
        let provider = CGDataProvider(data: data)!
        return CGImage(
            width: size,
            height: size,
            bitsPerComponent: 8,
            bitsPerPixel: 32,
            bytesPerRow: size * 4,
            space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
            provider: provider,
            decode: nil,
            shouldInterpolate: false,
            intent: .defaultIntent)!
    }

    private static func alphaBlend(_ fg: RGBA8, _ bg: RGBA8, _ factor: Double) -> RGBA8 {
        func channel(_ f: UInt8, _ b: UInt8) -> UInt8 {
            UInt8(clamping: Int((Double(f) * factor + Double(b) * (1 - factor)).rounded()))
        }
        return RGBA8(
            r: channel(fg.r, bg.r),
            g: channel(fg.g, bg.g),
            b: channel(fg.b, bg.b),
            a: channel(fg.a, bg.a))
    }
}

/// Reusable SwiftUI background view rendering the gradient + optional tiled grain.
public struct SpaceThemeBackgroundView: View {
    public let tint: SidebarTintResult

    public init(tint: SidebarTintResult) {
        self.tint = tint
    }

    public var body: some View {
        ZStack {
            LinearGradient(
                colors: [tint.start.color, tint.end.color],
                startPoint: tint.startPoint,
                endPoint: tint.endPoint)
            if tint.grain > 0 {
                let dark = tint.start.r < 128 && tint.start.g < 128 && tint.start.b < 128
                let alpha = min(100, max(0, tint.grain)) * (255 * 12 / 100) / 100
                Image(decorative: SidebarTintEngine.grainTileImage(dark: dark), scale: 1)
                    .resizable(resizingMode: .tile)
                    .opacity(Double(alpha) / 255.0)
            }
        }
    }
}
