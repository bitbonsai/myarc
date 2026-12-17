import SwiftUI
import UIKit

public enum MyArcColors {
    public static let primary = Color(
        UIColor { traits in
            traits.userInterfaceStyle == .dark
                ? UIColor(red: 0x5E / 255.0, green: 0x94 / 255.0, blue: 1.0, alpha: 1.0)
                : UIColor(red: 0x03 / 255.0, green: 0x4B / 255.0, blue: 0xF4 / 255.0, alpha: 1.0)
        })
    public static let primaryHover = Color(
        UIColor { traits in
            traits.userInterfaceStyle == .dark
                ? UIColor(red: 0x78 / 255.0, green: 0xA7 / 255.0, blue: 1.0, alpha: 1.0)
                : UIColor(red: 0x03 / 255.0, green: 0x3D / 255.0, blue: 0xD0 / 255.0, alpha: 1.0)
        })
    public static let danger = Color(rgb24: 0xD73A31)
    public static let secondaryFillLight = Color(argb32: 0x0F182432)
    public static let secondaryHoverLight = Color(argb32: 0x1A182432)
    public static let secondaryTextLight = Color(rgb24: 0x182432)
    public static let secondaryFillDark = Color(argb32: 0x1AFFFFFF)
    public static let secondaryHoverDark = Color(argb32: 0x29FFFFFF)
    public static let secondaryTextDark = Color(rgb24: 0xECECEF)
    public static let quietTextLight = Color(rgb24: 0x54616D)
    public static let quietTextDark = Color(rgb24: 0xD2D9E1)
    public static let disabledOpacity: Double = Double(0x66) / 255.0
    public static let switchOn = primary
    public static let switchOffLight = Color(argb32: 0x29182432)
    public static let switchOffDark = Color(argb32: 0x33FFFFFF)
    public static let switchKnobOff = Color(rgb24: 0xD6D6DA)
}

public extension Color {
    init(rgb24: UInt32, alpha: Double = 1.0) {
        self.init(
            red: Double((rgb24 >> 16) & 0xFF) / 255.0,
            green: Double((rgb24 >> 8) & 0xFF) / 255.0,
            blue: Double(rgb24 & 0xFF) / 255.0,
            opacity: alpha)
    }

    init(argb32: UInt32) {
        self.init(
            rgb24: argb32 & 0xFFFFFF,
            alpha: Double((argb32 >> 24) & 0xFF) / 255.0)
    }
}
