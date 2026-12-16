import CoreGraphics
import MyArcCoreFFI

public struct SplitPaneMetrics: Equatable, Sendable {
    public var ratio: CGFloat
    public var focusedPane: Int

    public static let minPaneWidth: CGFloat = 280
    public static let dividerWidth: CGFloat = 8

    public init(ratio: CGFloat = 0.5, focusedPane: Int = 0) {
        self.ratio = ratio
        self.focusedPane = focusedPane
    }

    /// Clamps `ratio` so neither side falls below `minPaneWidth` and both stay
    /// within 20...80 percent whenever the width allows it.
    public func clampedRatio(for totalWidth: CGFloat) -> CGFloat {
        let available = totalWidth - Self.dividerWidth
        guard available > 0, ratio.isFinite else { return 0.5 }
        let minimum = max(0.2, Self.minPaneWidth / available)
        let maximum = min(0.8, 1 - Self.minPaneWidth / available)
        guard minimum <= maximum else { return 0.5 }
        return min(max(ratio, minimum), maximum)
    }
}

public extension SplitSideDTO {
    var paneIndex: Int { self == .left ? 0 : 1 }
    var opposite: SplitSideDTO { self == .left ? .right : .left }
}

public extension SplitDTO {
    func contains(_ itemId: UInt64) -> Bool {
        left == itemId || right == itemId
    }

    func side(of itemId: UInt64) -> SplitSideDTO? {
        if left == itemId { return .left }
        if right == itemId { return .right }
        return nil
    }

    func item(for side: SplitSideDTO) -> UInt64 {
        side == .left ? left : right
    }

    func partner(of itemId: UInt64) -> UInt64? {
        guard let side = side(of: itemId) else { return nil }
        return item(for: side.opposite)
    }

    var swapped: SplitDTO {
        SplitDTO(left: right, right: left)
    }
}
