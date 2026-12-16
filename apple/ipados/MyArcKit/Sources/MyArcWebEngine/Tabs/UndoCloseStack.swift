import Foundation
import MyArcCoreFFI

/// Metadata recorded when a tab is closed so it can be restored via Cmd+Shift+T.
public struct ClosedTabEntry: Equatable, Sendable {
    public let spaceId: UInt64
    public let url: URL?
    public let title: String
    public let wasPinned: Bool
    public let folderId: UInt64?
    public let splitPartnerId: UInt64?
    public let splitSide: SplitSideDTO?
    public let closedAt: Date
    /// Original workspace item ID for saved items (Pins / Favorites) that survive `liveTabClosed`.
    public let savedItemId: UInt64?
    /// Original placement of the closed item.
    public let placement: PlacementDTO?

    public init(
        spaceId: UInt64,
        url: URL?,
        title: String,
        wasPinned: Bool = false,
        folderId: UInt64? = nil,
        splitPartnerId: UInt64? = nil,
        splitSide: SplitSideDTO? = nil,
        closedAt: Date = Date(),
        savedItemId: UInt64? = nil,
        placement: PlacementDTO? = nil
    ) {
        self.spaceId = spaceId
        self.url = url
        self.title = title
        self.wasPinned = wasPinned
        self.folderId = folderId
        self.splitPartnerId = splitPartnerId
        self.splitSide = splitSide
        self.closedAt = closedAt
        self.savedItemId = savedItemId
        self.placement = placement
    }
}

/// Bounded LIFO stack of recently closed tabs for a single Profile.
public struct UndoCloseStack: Equatable, Sendable {
    public static let defaultMaxEntries = 30

    public let maxEntries: Int
    private var entries: [ClosedTabEntry] = []

    public init(maxEntries: Int = defaultMaxEntries) {
        self.maxEntries = max(1, maxEntries)
    }

    public var count: Int { entries.count }
    public var isEmpty: Bool { entries.isEmpty }
    public var allEntries: [ClosedTabEntry] { entries }

    public mutating func push(_ entry: ClosedTabEntry) {
        entries.append(entry)
        if entries.count > maxEntries {
            entries.removeFirst(entries.count - maxEntries)
        }
    }

    @discardableResult
    public mutating func pop() -> ClosedTabEntry? {
        entries.popLast()
    }

    public func peek() -> ClosedTabEntry? {
        entries.last
    }

    public mutating func clear(forSpace spaceId: UInt64) {
        entries.removeAll { $0.spaceId == spaceId }
    }

    public mutating func clearAll() {
        entries.removeAll()
    }
}
