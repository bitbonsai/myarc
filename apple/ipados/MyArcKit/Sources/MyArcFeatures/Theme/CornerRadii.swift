import CoreGraphics

public enum MyArcRadii {
    public static let pageCard: CGFloat = 12
    public static let sheet: CGFloat = 16
    public static let popover: CGFloat = 15
    public static let favoriteTile: CGFloat = 12
    public static let sidebarRow: CGFloat = 8
    public static let badgePill: CGFloat = 9

    public static func concentric(outer: CGFloat, inset: CGFloat) -> CGFloat {
        max(0, outer - inset)
    }
}
