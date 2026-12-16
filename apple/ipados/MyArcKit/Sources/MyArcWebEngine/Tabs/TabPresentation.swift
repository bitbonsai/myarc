import Foundation
import MyArcCoreFFI

/// Live or dormant UI presentation state for a single workspace tab item.
public struct TabPresentation: Equatable, Sendable {
    public var itemId: UInt64
    public var title: String
    public var currentURL: URL?
    public var isLive: Bool
    public var isLoading: Bool
    public var estimatedProgress: Double
    public var canGoBack: Bool
    public var canGoForward: Bool
    public var isAudible: Bool
    public var isMuted: Bool
    public var navigatedAwayFromCanonical: Bool
    public var titleBadge: TitleBadgeDTO
    public var domUnreadCount: UInt32 // Populated by HEY poller in t012
    public var faviconURL: URL?

    public init(
        itemId: UInt64,
        title: String = "",
        currentURL: URL? = nil,
        isLive: Bool = false,
        isLoading: Bool = false,
        estimatedProgress: Double = 0,
        canGoBack: Bool = false,
        canGoForward: Bool = false,
        isAudible: Bool = false,
        isMuted: Bool = false,
        navigatedAwayFromCanonical: Bool = false,
        titleBadge: TitleBadgeDTO = .none,
        domUnreadCount: UInt32 = 0,
        faviconURL: URL? = nil
    ) {
        self.itemId = itemId
        self.title = title
        self.currentURL = currentURL
        self.isLive = isLive
        self.isLoading = isLoading
        self.estimatedProgress = estimatedProgress
        self.canGoBack = canGoBack
        self.canGoForward = canGoForward
        self.isAudible = isAudible
        self.isMuted = isMuted
        self.navigatedAwayFromCanonical = navigatedAwayFromCanonical
        self.titleBadge = titleBadge
        self.domUnreadCount = domUnreadCount
        self.faviconURL = faviconURL
    }

    /// Builds a dormant presentation snapshot directly from a workspace `ItemDTO`.
    public static func dormant(for item: ItemDTO) -> TabPresentation {
        let displayTitle = item.title.isEmpty ? item.name : item.title
        let url = item.canonicalUrl.flatMap(URL.init(string:))
        let badge = (try? WorkspaceEngine.parseTitleBadge(item.title)) ?? .none
        return TabPresentation(
            itemId: item.id,
            title: displayTitle,
            currentURL: url,
            isLive: false,
            isLoading: false,
            estimatedProgress: 0,
            canGoBack: false,
            canGoForward: false,
            isAudible: false,
            isMuted: false,
            navigatedAwayFromCanonical: false,
            titleBadge: badge,
            domUnreadCount: 0,
            faviconURL: nil
        )
    }
}
