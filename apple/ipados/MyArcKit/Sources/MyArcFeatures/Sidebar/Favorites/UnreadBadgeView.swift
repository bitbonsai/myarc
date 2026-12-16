import MyArcCoreFFI
import SwiftUI

public enum ResolvedUnreadBadge: Equatable, Sendable {
    case none
    case dot
    case count(String)
}

public func resolveUnreadBadge(
    mode: UnreadBadgeModeDTO,
    titleBadge: TitleBadgeDTO,
    domUnreadCount: UInt32
) -> ResolvedUnreadBadge {
    guard mode != .off else { return .none }

    enum Signal {
        case none
        case dot
        case count(UInt32)
    }

    let signal: Signal
    if domUnreadCount > 0 {
        signal = .count(domUnreadCount)
    } else {
        switch titleBadge {
        case .none:
            signal = .none
        case .dot:
            signal = .dot
        case .count(let count):
            signal = count > 0 ? .count(count) : .none
        }
    }

    switch signal {
    case .none:
        return .none
    case .dot:
        return .dot
    case .count(let count):
        switch mode {
        case .dot:
            return .dot
        case .off:
            return .none
        case .count:
            return .count(count > 99 ? "99+" : "\(count)")
        }
    }
}

public struct UnreadBadgeView: View {
    public let badge: ResolvedUnreadBadge

    public init(badge: ResolvedUnreadBadge) {
        self.badge = badge
    }

    public var body: some View {
        switch badge {
        case .none:
            EmptyView()
        case .count(let text):
            Text(text)
                .font(.system(size: 10, weight: .bold, design: .rounded))
                .foregroundStyle(.white)
                .monospacedDigit()
                .padding(.horizontal, 4)
                .frame(minWidth: 18, minHeight: 16)
                .background(MyArcColors.danger, in: Capsule())
                .overlay(Capsule().strokeBorder(.white.opacity(0.28), lineWidth: 0.5))
                .fixedSize()
                .accessibilityLabel("\(text) unread")
        case .dot:
            Circle()
                .fill(MyArcColors.danger)
                .frame(width: 8, height: 8)
                .overlay(Circle().strokeBorder(.white.opacity(0.55), lineWidth: 1))
                .accessibilityLabel("Unread")
        }
    }
}
