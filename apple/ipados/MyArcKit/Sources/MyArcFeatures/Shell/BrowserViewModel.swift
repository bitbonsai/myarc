import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine
import UIKit
import WebKit

public struct RecentTabSwitcherItem: Identifiable, Equatable, Sendable {
    public let id: UInt64
    public let title: String
    public let host: String
    public let url: URL?
    public let isLive: Bool

    public init(id: UInt64, title: String, host: String, url: URL?, isLive: Bool) {
        self.id = id
        self.title = title
        self.host = host
        self.url = url
        self.isLive = isLive
    }
}

public struct ToastMessage: Identifiable, Equatable, Sendable {
    public let id = UUID()
    public let text: String
    public let isError: Bool

    public init(text: String, isError: Bool = false) {
        self.text = text
        self.isError = isError
    }
}

public struct PeekSession: Identifiable, Equatable, Sendable {
    public let id: UUID
    public var url: URL
    public var sourceItemId: UInt64

    public init(id: UUID = UUID(), url: URL, sourceItemId: UInt64) {
        self.id = id
        self.url = url
        self.sourceItemId = sourceItemId
    }
}

public enum SearchEngine: String, CaseIterable, Identifiable, Sendable {
    case startpage = "startpage"
    case duckDuckGo = "duckduckgo"
    case google = "google"
    case kagi = "kagi"
    case brave = "brave"
    case ecosia = "ecosia"

    public var id: String { rawValue }

    public var displayName: String {
        switch self {
        case .startpage: return "Startpage"
        case .duckDuckGo: return "DuckDuckGo"
        case .google: return "Google"
        case .kagi: return "Kagi"
        case .brave: return "Brave Search"
        case .ecosia: return "Ecosia"
        }
    }

    public var searchTemplate: String {
        switch self {
        case .startpage: return "https://www.startpage.com/sp/search?query=%s"
        case .duckDuckGo: return "https://duckduckgo.com/?q=%s"
        case .google: return "https://www.google.com/search?q=%s"
        case .kagi: return "https://kagi.com/search?q=%s"
        case .brave: return "https://search.brave.com/search?q=%s"
        case .ecosia: return "https://www.ecosia.org/search?q=%s"
        }
    }
}

public enum AutoArchiveInterval: UInt64, CaseIterable, Identifiable, Sendable {
    case hours12 = 43_200
    case hours24 = 86_400
    case days7 = 604_800
    case days30 = 2_592_000

    public var id: UInt64 { rawValue }

    public var displayName: String {
        switch self {
        case .hours12: return "12 Hours"
        case .hours24: return "24 Hours"
        case .days7: return "7 Days"
        case .days30: return "30 Days"
        }
    }
}

@MainActor
public final class BrowserViewModel: ObservableObject {
    public let registry: ProfileRegistry
    public let webPool: WebViewPool
    public let contentBlocker: ContentBlockerService
    public let boostInjector: BoostInjector
    public let feedService: FeedService
    public let feedInterceptor: FeedNavigationInterceptor
    public let syncCoordinator: ICloudSyncCoordinator?
    public var onTriggerSyncNow: (@MainActor () async -> Void)?

    public static let searchEngineDefaultsKey = "myarc.searchEngine"
    public static let peekEnabledDefaultsKey = "myarc.peekEnabled"
    public static let peekShiftClickDefaultsKey = "myarc.peekShiftClickEnabled"

    @Published public var boostsKillSwitchEnabled: Bool {
        didSet {
            guard oldValue != boostsKillSwitchEnabled else { return }
            UserDefaults.standard.set(
                boostsKillSwitchEnabled, forKey: BoostInjector.killSwitchDefaultsKey)
            applyBoostsToLiveTabs()
        }
    }
    #if DEBUG
    @Published public var isSidebarVisible = !ProcessInfo.processInfo.arguments.contains("--myarc-collapse-sidebar")
    #else
    @Published public var isSidebarVisible = true
    #endif
    @Published public var isSidebarPeeking = false
    @Published public var isCommandBarPresented = false
    @Published public var commandBarInitialQuery = ""
    @Published public var commandBarMode: CommandBarMode = .newTab
    @Published public var commandBarRevision = 0
    @Published public var isRecentTabsSwitcherPresented = false
    @Published public private(set) var recentTabsSwitcherTargetId: UInt64?
    @Published public private(set) var recentTabsSwitcherItems: [RecentTabSwitcherItem] = []
    @Published public var isLibraryPresented = false
    @Published public var isSettingsPresented = false
    @Published public var miniPlayer = MiniPlayerState()
    @Published public var activeToast: ToastMessage?
    @Published public var activePeek: PeekSession?
    @Published public private(set) var lastClosedPeekURL: URL?
    @Published public private(set) var splitMetrics: [SplitDTO: SplitPaneMetrics] = [:]
    @Published public var peekSettings: PeekSettingsDTO {
        didSet {
            UserDefaults.standard.set(
                peekSettings.peekEnabled, forKey: Self.peekEnabledDefaultsKey)
            UserDefaults.standard.set(
                peekSettings.shiftClickEnabled, forKey: Self.peekShiftClickDefaultsKey)
        }
    }

    private var lastClosedPeekSourceItemId: UInt64?
    private var activePeekProfileID: UUID?
    private var lastClosedPeekProfileID: UUID?
    private var peekRouter: PeekNavigationRouter?

    private struct RecentTabOrder {
        static let depth = 5
        var ids: [UInt64] = []

        mutating func touch(_ id: UInt64) {
            ids.removeAll { $0 == id }
            ids.insert(id, at: 0)
            if ids.count > Self.depth { ids.removeLast(ids.count - Self.depth) }
        }
    }

    private struct RecentSpaceKey: Hashable {
        let profileID: UUID
        let spaceID: UInt64
    }

    private var recentTabsBySpace: [RecentSpaceKey: RecentTabOrder] = [:]
    private var recentSwitcherIds: [UInt64] = []
    private var recentSwitcherIndex = 0
    private var recentSwitcherCommitTask: Task<Void, Never>?

    public var activeSession: ProfileSession { registry.activeSession }
    public var windowId: UInt64 { activeSession.windowId }
    public var snapshot: SidebarSnapshotDTO { activeSession.sidebarSnapshot }
    public var selectedItem: ItemDTO? { snapshot.selectedItemId.flatMap(item) }
    public var activeTabController: WebTabController? {
        guard let id = snapshot.selectedItemId else { return nil }
        return webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: id)]
    }
    public var activeDiscoveredFeeds: [DiscoveredFeedDTO] {
        guard let id = snapshot.selectedItemId else { return [] }
        return feedInterceptor.discoveredFeeds[
            ProfileTabKey(profileID: activeSession.id, itemId: id)] ?? []
    }

    public var activeSplit: SplitDTO? {
        guard let id = snapshot.selectedItemId else { return nil }
        return snapshot.splits.first { $0.contains(id) }
    }

    public func metrics(for split: SplitDTO) -> SplitPaneMetrics {
        if let stored = splitMetrics[split] { return stored }
        var defaults = SplitPaneMetrics()
        if snapshot.selectedItemId == split.right { defaults.focusedPane = 1 }
        return defaults
    }

    public var focusedSplitPane: Int {
        guard let split = activeSplit else { return 0 }
        return metrics(for: split).focusedPane
    }

    public var focusedSplitSide: SplitSideDTO {
        focusedSplitPane == 0 ? .left : .right
    }

    public func setSplitRatio(_ ratio: CGFloat, for split: SplitDTO) {
        var metrics = metrics(for: split)
        let finite = ratio.isFinite ? ratio : 0.5
        metrics.ratio = min(max(finite, 0.2), 0.8)
        splitMetrics[split] = metrics
    }

    public func resetSplitRatio(for split: SplitDTO) {
        var metrics = metrics(for: split)
        metrics.ratio = 0.5
        splitMetrics[split] = metrics
    }

    private var changes = Set<AnyCancellable>()

    public init(
        registry: ProfileRegistry,
        webPool explicitPool: WebViewPool? = nil,
        syncCoordinator: ICloudSyncCoordinator? = nil
    ) {
        let webPool = explicitPool ?? WebViewPool()
        let service = FeedService()
        let interceptor = FeedNavigationInterceptor(feedService: service)
        self.registry = registry
        self.webPool = webPool
        self.syncCoordinator = syncCoordinator
        self.peekSettings = PeekSettingsDTO(
            peekEnabled: UserDefaults.standard.object(forKey: Self.peekEnabledDefaultsKey) as? Bool
                ?? true,
            shiftClickEnabled: UserDefaults.standard.object(forKey: Self.peekShiftClickDefaultsKey)
                as? Bool ?? true)
        self.feedService = service
        self.feedInterceptor = interceptor
        let blocker = ContentBlockerService()
        blocker.webPool = webPool
        blocker.sessionProvider = { [weak registry] id in 
            guard let registry else { return nil }
            return try? registry.session(for: id)
        }
        self.contentBlocker = blocker
        self.boostInjector = BoostInjector(registry: registry)
        self.boostsKillSwitchEnabled = UserDefaults.standard.bool(
            forKey: BoostInjector.killSwitchDefaultsKey)
        if !webPool.configurationCustomizers.contains(where: { $0 === blocker }) {
            webPool.configurationCustomizers.append(blocker)
        }
        if !webPool.configurationCustomizers.contains(where: {
            ($0 as AnyObject) === (boostInjector as AnyObject)
        }) {
            webPool.configurationCustomizers.append(boostInjector)
        }
        if !webPool.navigationInterceptors.contains(where: {
            ($0 as AnyObject) === (boostInjector as AnyObject)
        }) {
            webPool.navigationInterceptors.append(boostInjector)
        }
        interceptor.sessionProvider = { [weak registry] id in
            guard let registry else { return nil }
            return try? registry.session(for: id)
        }
        interceptor.activeSpaceIdProvider = { [weak self] profileID in
            guard let self, let session = try? self.registry.session(for: profileID) else {
                return nil
            }
            return session.sidebarSnapshot.currentSpace.id
        }
        interceptor.onOpenArticle = { [weak self] controller, url, subscribed in
            guard let self else { return }
            guard subscribed else {
                self.openURLInNewTab(url)
                return
            }
            if !self.openFeedArticleInSplit(url, fromFeedItemId: controller.itemId) {
                self.openURLInNewTab(url)
            }
        }
        interceptor.onShowToast = { [weak self] text, isError in
            self?.showToast(text, isError: isError)
        }
        webPool.navigationInterceptors.removeAll { $0 is FeedNavigationInterceptor }
        webPool.navigationInterceptors.insert(interceptor, at: 0)
        webPool.objectWillChange.merge(with: registry.objectWillChange)
            .merge(with: contentBlocker.objectWillChange)
            .merge(with: feedService.objectWillChange)
            .merge(with: feedInterceptor.objectWillChange).sink { [weak self] in
                self?.objectWillChange.send()
            }.store(in: &changes)
        registry.$activeProfileID
            .compactMap { [weak registry] id in try? registry?.session(for: id) }
            .map { $0.$sidebarSnapshot }
            .switchToLatest()
            .sink { [weak self] _ in self?.objectWillChange.send() }
            .store(in: &changes)
        registry.$activeProfileID
            .compactMap { [weak registry] id -> ProfileSession? in
                guard let registry else { return nil }
                return try? registry.session(for: id)
            }
            .sink { [weak self] session in
                self?.feedService.activateProfile(session.id)
                self?.feedService.refreshUnreadCounts(in: session)
            }
            .store(in: &changes)
        registry.$activeProfileID
            .dropFirst()
            .sink { [weak self] _ in self?.clearPeekStateForContextChange() }
            .store(in: &changes)
        ensurePeekRouterRegistered()
        hydrateSelection()
        prepareContentBlocker(for: activeSession)
        feedService.activateProfile(activeSession.id)
        feedService.refreshUnreadCounts(in: activeSession)
    }

    public var searchEngine: SearchEngine {
        get {
            SearchEngine(rawValue: UserDefaults.standard.string(forKey: Self.searchEngineDefaultsKey) ?? "")
                ?? .startpage
        }
        set {
            UserDefaults.standard.set(newValue.rawValue, forKey: Self.searchEngineDefaultsKey)
            objectWillChange.send()
        }
    }

    public var searchTemplate: String { searchEngine.searchTemplate }

    public func resolveInput(_ raw: String) -> URL? {
        Self.resolveUserInput(raw, searchTemplate: searchTemplate)
    }

    public func setPeekSettings(peekEnabled: Bool? = nil, shiftClickEnabled: Bool? = nil) {
        let current = peekSettings
        peekSettings = PeekSettingsDTO(
            peekEnabled: peekEnabled ?? current.peekEnabled,
            shiftClickEnabled: shiftClickEnabled ?? current.shiftClickEnabled)
    }

    public func triggerSyncNow() async {
        if let onTriggerSyncNow {
            await onTriggerSyncNow()
        } else if let syncCoordinator {
            await syncCoordinator.syncNow()
        }
    }

    private func prepareContentBlocker(for session: ProfileSession) {
        let blocker = contentBlocker
        Task { @MainActor [weak blocker] in
            await blocker?.prepare(for: session)
        }
    }

    func ensurePeekRouterRegistered() {
        let update: (PeekNavigationRouter) -> Void = { [weak self] router in
            guard let self else { return }
            router.settingsProvider = { [weak self] in self?.peekSettings ?? .init() }
            router.activeProfileIDProvider = { [weak self] in self?.activeSession.id }
            router.onOpenInNewTab = { [weak self] url in self?.openURLInNewTab(url) }
            router.onOpenInPeek = { [weak self] url, sourceItemId in
                self?.openPeek(url: url, fromItemId: sourceItemId)
            }
        }
        if let existing = webPool.navigationInterceptors.compactMap({ $0 as? PeekNavigationRouter }).first {
            update(existing)
            peekRouter = existing
            return
        }
        let router = PeekNavigationRouter(settingsProvider: { [weak self] in self?.peekSettings ?? .init() })
        update(router)
        peekRouter = router
        webPool.navigationInterceptors.append(router)
    }

    func item(_ id: UInt64) -> ItemDTO? {
        let sidebar = snapshot
        for items in [sidebar.temporary, sidebar.favorites, sidebar.spacePins, sidebar.pins] {
            if let item = items.first(where: { $0.id == id }) { return item }
        }
        return nil
    }

    private func hydrateSelection() {
        var visible = Set<UInt64>()
        if let id = selectedItem?.id { visible.insert(id) }
        if let split = activeSplit {
            visible.insert(split.left)
            visible.insert(split.right)
        }
        webPool.setVisibleTabs(visible, in: activeSession.id)
        for id in visible {
            webPool.liveTab(for: id, in: activeSession)
        }
        syncRecentTabs()
    }

    private func syncRecentTabs() {
        let snap = snapshot
        let key = RecentSpaceKey(profileID: activeSession.id, spaceID: snap.currentSpace.id)
        let validIds = Set(
            snap.temporary.map(\.id) + snap.favorites.map(\.id) + snap.pins.map(\.id))
        if var order = recentTabsBySpace[key] {
            order.ids.removeAll { !validIds.contains($0) }
            if order.ids.isEmpty {
                recentTabsBySpace.removeValue(forKey: key)
            } else {
                recentTabsBySpace[key] = order
            }
        }
        if let id = snap.selectedItemId, validIds.contains(id) {
            var order = recentTabsBySpace[key] ?? RecentTabOrder()
            order.touch(id)
            recentTabsBySpace[key] = order
        }
    }

    private func forgetRecentTab(_ id: UInt64) {
        let profileID = activeSession.id
        for key in Array(recentTabsBySpace.keys) where key.profileID == profileID {
            guard var order = recentTabsBySpace[key] else { continue }
            order.ids.removeAll { $0 == id }
            if order.ids.isEmpty {
                recentTabsBySpace.removeValue(forKey: key)
            } else {
                recentTabsBySpace[key] = order
            }
        }
    }

    @discardableResult
    func updateWorkspace(_ change: () throws -> Void) -> Bool {
        do {
            try change()
            try activeSession.refreshSnapshot()
            hydrateSelection()
            try activeSession.persistWorkspace()
            return true
        } catch {
            showToast(error.localizedDescription, isError: true)
            return false
        }
    }

    public func selectItem(_ itemId: UInt64) {
        let selected = updateWorkspace {
            try activeSession.workspace.selectItemInItsSpace(windowId: windowId, itemId: itemId)
        }
        if selected, let split = snapshot.splits.first(where: { $0.contains(itemId) }),
            let side = split.side(of: itemId)
        {
            var metrics = metrics(for: split)
            metrics.focusedPane = side.paneIndex
            splitMetrics[split] = metrics
        }
    }

    @discardableResult
    public func focusSplitPane(_ pane: Int, for split: SplitDTO) -> Bool {
        focusSplitPane(pane == 1 ? .right : .left, for: split)
    }

    @discardableResult
    public func focusSplitPane(_ side: SplitSideDTO, for split: SplitDTO) -> Bool {
        guard snapshot.splits.contains(split), item(split.left) != nil, item(split.right) != nil else {
            return false
        }
        var metrics = metrics(for: split)
        metrics.focusedPane = side.paneIndex
        splitMetrics[split] = metrics
        let target = split.item(for: side)
        if snapshot.selectedItemId != target {
            selectItem(target)
        }
        return true
    }

    public func resetItemToCanonical(_ itemId: UInt64) {
        guard let item = item(itemId), let raw = item.canonicalUrl, let url = URL(string: raw)
        else { return }
        if let tab = webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: itemId)] {
            feedInterceptor.prepareForNormalNavigation(tab)
            tab.resetToCanonicalURL(url)
        } else {
            selectItem(itemId)
            if let tab = webPool.liveTabs[
                ProfileTabKey(profileID: activeSession.id, itemId: itemId)
            ] {
                feedInterceptor.prepareForNormalNavigation(tab)
                tab.resetToCanonicalURL(url)
            }
        }
    }

    public func setUnreadBadgeMode(_ itemId: UInt64, mode: UnreadBadgeModeDTO) {
        guard updateWorkspace({ _ = try activeSession.workspace.setUnreadBadgeMode(itemId: itemId, mode: mode) })
        else { return }
        if let updated = item(itemId) {
            webPool.updateItemProtection(for: updated, in: activeSession.id)
        }
    }

    public func renameItem(_ itemId: UInt64, name: String) {
        updateWorkspace { _ = try activeSession.workspace.renameItem(itemId: itemId, name: name) }
    }

    public func removeSavedItem(_ itemId: UInt64) {
        guard updateWorkspace({ try activeSession.workspace.removeSavedItem(itemId: itemId) }) else { return }
        webPool.closeLiveTab(itemId: itemId, profileID: activeSession.id)
    }

    public func moveItemBefore(_ itemId: UInt64, beforeItemId: UInt64?) {
        updateWorkspace {
            try activeSession.workspace.moveItemBefore(itemId: itemId, beforeItemId: beforeItemId)
        }
    }

    public func setPlacement(_ itemId: UInt64, placement: PlacementDTO) {
        guard
            updateWorkspace({
                try activeSession.workspace.setPlacement(itemId: itemId, placement: placement)
            })
        else { return }
        if let updated = item(itemId) {
            webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: itemId)]?
                .updateItemMetadata(canonicalURL: updated.canonicalUrl.flatMap(URL.init(string:)), placement: placement)
            webPool.updateItemProtection(for: updated, in: activeSession.id)
        }
    }

    public func openURLInNewTab(_ url: URL) {
        guard Self.isWebURL(url) else { return }
        updateWorkspace {
            let workspace = activeSession.workspace
            let id = try workspace.addTemporaryItem(spaceId: snapshot.currentSpace.id)
            do {
                _ = try workspace.setTemporaryPage(itemId: id, url: url.absoluteString, title: "")
                try workspace.selectItem(windowId: windowId, itemId: id)
            } catch {
                try? workspace.liveTabClosed(itemId: id)
                throw error
            }
        }
    }

    public func navigateSelectedOrNewTab(to url: URL) {
        guard Self.isWebURL(url) else { return }
        if let tab = activeTabController {
            feedInterceptor.prepareForNormalNavigation(tab)
            tab.load(url)
        } else {
            openURLInNewTab(url)
        }
    }

    @discardableResult
    public func openFeedArticleInSplit(
        _ articleURL: URL, fromFeedItemId feedItemId: UInt64
    ) -> Bool {
        guard Self.isWebURL(articleURL) else { return false }
        let workspace = activeSession.workspace
        let spaceId = snapshot.currentSpace.id
        if let split = snapshot.splits.first(where: {
            $0.left == feedItemId || $0.right == feedItemId
        }) {
            let partner = split.left == feedItemId ? split.right : split.left
            if let partnerItem = item(partner), case .temporary = partnerItem.placement {
                let partnerKey = ProfileTabKey(profileID: activeSession.id, itemId: partner)
                let wasLive = webPool.liveTabs[partnerKey] != nil
                let succeeded = updateWorkspace {
                    _ = try workspace.setTemporaryPage(
                        itemId: partner, url: articleURL.absoluteString, title: "")
                    try workspace.selectItem(windowId: windowId, itemId: partner)
                }
                if succeeded {
                    if wasLive {
                        if let tab = webPool.liveTab(
                            for: partner, in: activeSession, createIfNeeded: false)
                        {
                            feedInterceptor.prepareForNormalNavigation(tab)
                            tab.load(articleURL)
                        }
                    } else if webPool.liveTabs[partnerKey] == nil {
                        webPool.liveTab(
                            for: partner, in: activeSession, initialURL: articleURL)
                    }
                    return true
                }
                return false
            }
        }
        return updateWorkspace {
            let articleId = try workspace.addTemporaryItem(spaceId: spaceId)
            do {
                _ = try workspace.setTemporaryPage(
                    itemId: articleId, url: articleURL.absoluteString, title: "")
                _ = try workspace.createSplit(leftItemId: feedItemId, rightItemId: articleId)
                try workspace.selectItem(windowId: windowId, itemId: articleId)
            } catch {
                try? workspace.liveTabClosed(itemId: articleId)
                throw error
            }
        }
    }

    public func refreshSubscribedFeedsInBackground() async {
        await feedService.refreshSubscribedFeeds(in: activeSession)
    }

    public func isFeedSubscribed(_ feedURL: String) -> Bool {
        guard let url = URL(string: feedURL) else { return false }
        return feedService.isSubscribed(feedURL: url, in: activeSession)
    }

    public func openDiscoveredFeed(_ feed: DiscoveredFeedDTO) {
        guard let url = URL(string: feed.url), Self.isWebURL(url) else { return }
        if let tab = activeTabController {
            feedInterceptor.prepareForNormalNavigation(tab)
            tab.load(url)
        } else {
            openURLInNewTab(url)
        }
    }

    public func toggleFeedSubscription(_ feed: DiscoveredFeedDTO) {
        guard let url = URL(string: feed.url), Self.isWebURL(url) else { return }
        do {
            if feedService.isSubscribed(feedURL: url, in: activeSession) {
                try feedService.unsubscribe(feedURL: url, in: activeSession)
                showToast("Unsubscribed")
            } else {
                let trimmed = feed.title?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
                let title = trimmed.isEmpty ? (url.host ?? "Feed") : trimmed
                let siteURL = activeTabController?.webView.url
                    ?? activeTabController?.presentation.currentURL
                try feedService.subscribe(
                    feedURL: url, title: title, siteURL: siteURL, in: activeSession,
                    spaceId: snapshot.currentSpace.id)
                showToast("Subscribed to \(title)")
            }
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func closeItem(_ itemId: UInt64) {
        guard let item = item(itemId) else { return }
        let split = snapshot.splits.first(where: { $0.contains(itemId) })
        let shouldSelectPartner = split != nil && activeSplit == split
        let splitPartner: (itemId: UInt64, side: SplitSideDTO)? = split.flatMap { split in
            guard let side = split.side(of: itemId), let partner = split.partner(of: itemId) else {
                return nil
            }
            return (partner, side)
        }
        let partnerId = splitPartner?.itemId
        let closed = updateWorkspace {
            try webPool.closeTabAndRecordUndo(
                item: item, in: activeSession, splitPartner: splitPartner)
            if shouldSelectPartner, let partnerId, self.item(partnerId) != nil {
                try activeSession.workspace.selectItemInItsSpace(
                    windowId: self.windowId, itemId: partnerId)
            }
        }
        if closed {
            if let split { splitMetrics.removeValue(forKey: split) }
            forgetRecentTab(itemId)
            lastClosedPeekURL = nil
            lastClosedPeekSourceItemId = nil
        }
    }

    public func undoCloseTab() {
        if activePeek == nil, lastClosedPeekURL != nil {
            reopenLastClosedPeek()
            return
        }
        guard !webPool.undoStack(for: activeSession.id).isEmpty else { return }
        updateWorkspace {
            _ = try webPool.undoClose(in: activeSession, windowId: windowId)
        }
    }

    public func openPeek(url: URL, fromItemId: UInt64) {
        guard Self.isWebURL(url) else { return }
        lastClosedPeekURL = nil
        lastClosedPeekSourceItemId = nil
        lastClosedPeekProfileID = nil
        activePeekProfileID = activeSession.id
        activePeek = PeekSession(url: url, sourceItemId: fromItemId)
    }

    public func updatePeekURL(_ url: URL?) {
        guard let url, Self.isWebURL(url) else { return }
        activePeek?.url = url
    }

    public func dismissPeek() {
        guard let peek = activePeek else { return }
        lastClosedPeekURL = peek.url
        lastClosedPeekSourceItemId = peek.sourceItemId
        lastClosedPeekProfileID = activePeekProfileID ?? activeSession.id
        activePeekProfileID = nil
        activePeek = nil
        if snapshot.selectedItemId != peek.sourceItemId, item(peek.sourceItemId) != nil {
            selectItem(peek.sourceItemId)
        }
    }

    @discardableResult
    public func reopenLastClosedPeek() -> Bool {
        guard let url = lastClosedPeekURL else { return false }
        guard lastClosedPeekProfileID == nil || lastClosedPeekProfileID == activeSession.id else {
            lastClosedPeekURL = nil
            lastClosedPeekSourceItemId = nil
            lastClosedPeekProfileID = nil
            return false
        }
        let sourceItemId = lastClosedPeekSourceItemId ?? 0
        lastClosedPeekURL = nil
        lastClosedPeekSourceItemId = nil
        lastClosedPeekProfileID = nil
        activePeekProfileID = activeSession.id
        activePeek = PeekSession(url: url, sourceItemId: sourceItemId)
        return true
    }

    @discardableResult
    public func expandPeekToTab() -> Bool {
        guard let peek = activePeek else { return false }
        let expanded = updateWorkspace {
            let workspace = activeSession.workspace
            let id = try workspace.addTemporaryItem(spaceId: snapshot.currentSpace.id)
            do {
                _ = try workspace.setTemporaryPage(
                    itemId: id, url: peek.url.absoluteString, title: "")
                try workspace.selectItem(windowId: windowId, itemId: id)
            } catch {
                try? workspace.liveTabClosed(itemId: id)
                throw error
            }
        }
        if expanded {
            clearPeekStateForContextChange()
        }
        return expanded
    }

    @discardableResult
    public func expandPeekToSplit() -> Bool {
        guard let peek = activePeek else { return false }
        var createdSplit: SplitDTO?
        let expanded = updateWorkspace {
            let workspace = activeSession.workspace
            let spaceId = snapshot.currentSpace.id
            var createdIds: [UInt64] = []

            func addTemporary(url: URL, title: String) throws -> UInt64 {
                let id = try workspace.addTemporaryItem(spaceId: spaceId)
                createdIds.append(id)
                _ = try workspace.setTemporaryPage(
                    itemId: id, url: url.absoluteString, title: title)
                return id
            }

            let source = item(peek.sourceItemId)
            let sourcePresentation = source.flatMap {
                webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: $0.id)]?.presentation
            }
            let sourceURL = sourcePresentation?.currentURL
                ?? source?.canonicalUrl.flatMap(URL.init(string:))
            let sourceTitle = sourcePresentation?.title.isEmpty == false
                ? sourcePresentation?.title ?? ""
                : (source?.title.isEmpty == false ? source?.title ?? "" : source?.name ?? "")

            do {
                let sourceTempId: UInt64
                if let source, case .temporary(let sourceSpace) = source.placement,
                    sourceSpace == spaceId,
                    !snapshot.splits.contains(where: { $0.left == source.id || $0.right == source.id })
                {
                    sourceTempId = source.id
                } else if let sourceURL {
                    sourceTempId = try addTemporary(url: sourceURL, title: sourceTitle)
                } else if let selected = selectedItem, case .temporary = selected.placement,
                    !snapshot.splits.contains(where: { $0.left == selected.id || $0.right == selected.id })
                {
                    sourceTempId = selected.id
                } else {
                    throw NSError(
                        domain: "myarc.peek", code: 1,
                        userInfo: [NSLocalizedDescriptionKey: "No Today tab available to split beside."])
                }

                let peekId = try addTemporary(url: peek.url, title: "")
                guard try workspace.createSplit(leftItemId: sourceTempId, rightItemId: peekId) else {
                    throw NSError(
                        domain: "myarc.peek", code: 2,
                        userInfo: [NSLocalizedDescriptionKey: "Cannot open this Peek in Split View."])
                }
                createdSplit = SplitDTO(left: sourceTempId, right: peekId)
                try workspace.selectItem(windowId: windowId, itemId: peekId)
            } catch {
                for id in createdIds.reversed() {
                    try? workspace.liveTabClosed(itemId: id)
                }
                throw error
            }
        }
        if expanded {
            if let createdSplit {
                var metrics = metrics(for: createdSplit)
                metrics.focusedPane = 1
                splitMetrics[createdSplit] = metrics
            }
            clearPeekStateForContextChange()
        }
        return expanded
    }

    @discardableResult
    public func createSplit(with itemId: UInt64) -> Bool {
        guard let target = item(itemId) else { return false }
        var touchedMetrics: (split: SplitDTO, metrics: SplitPaneMetrics)?
        let created = updateWorkspace {
            let workspace = activeSession.workspace
            let sidebar = snapshot
            let spaceId = sidebar.currentSpace.id
            var createdTemporary: [UInt64] = []

            func addBlankTemporary() throws -> UInt64 {
                let id = try workspace.addTemporaryItem(spaceId: spaceId)
                createdTemporary.append(id)
                return id
            }

            let selected = selectedItem
            let leftId: UInt64
            let rightId: UInt64
            if let selected, selected.id != itemId {
                leftId = selected.id
                rightId = itemId
            } else if selected?.id == itemId {
                leftId = itemId
                rightId = try addBlankTemporary()
            } else {
                leftId = try addBlankTemporary()
                rightId = itemId
            }

            do {
                _ = try workspace.createSplit(leftItemId: leftId, rightItemId: rightId)
                let split = SplitDTO(left: leftId, right: rightId)
                var metrics = SplitPaneMetrics()
                if sidebar.selectedItemId == rightId { metrics.focusedPane = 1 }
                touchedMetrics = (split, metrics)
                if sidebar.selectedItemId != leftId && sidebar.selectedItemId != rightId {
                    try workspace.selectItemInItsSpace(windowId: windowId, itemId: leftId)
                }
            } catch {
                for id in createdTemporary.reversed() {
                    try? workspace.liveTabClosed(itemId: id)
                }
                throw error
            }
        }
        if created, let touchedMetrics {
            splitMetrics[touchedMetrics.split] = splitMetrics[touchedMetrics.split] ?? touchedMetrics.metrics
        }
        return created && item(target.id) != nil
    }

    @discardableResult
    public func openNewTabInSplit() -> Bool {
        var newRightId: UInt64?
        let created = updateWorkspace {
            let workspace = activeSession.workspace
            let sidebar = snapshot
            let spaceId = sidebar.currentSpace.id
            var createdTemporary: [UInt64] = []

            func addBlankTemporary() throws -> UInt64 {
                let id = try workspace.addTemporaryItem(spaceId: spaceId)
                createdTemporary.append(id)
                return id
            }

            do {
                let selected = selectedItem
                let anchorId: UInt64
                if let selected {
                    if case .temporary = selected.placement,
                        !sidebar.splits.contains(where: { $0.contains(selected.id) })
                    {
                        anchorId = selected.id
                    } else if sidebar.splits.contains(where: { $0.contains(selected.id) }) {
                        throw NSError(
                            domain: "myarc.split", code: 1,
                            userInfo: [NSLocalizedDescriptionKey: "Separate the current split before opening a new tab in Split View."])
                    } else {
                        throw NSError(
                            domain: "myarc.split", code: 1,
                            userInfo: [NSLocalizedDescriptionKey: "Select a Today tab before opening a new tab in Split View."])
                    }
                } else {
                    anchorId = try addBlankTemporary()
                }

                let rightId = try addBlankTemporary()
                guard try workspace.createSplit(leftItemId: anchorId, rightItemId: rightId) else {
                    throw NSError(
                        domain: "myarc.split", code: 2,
                        userInfo: [NSLocalizedDescriptionKey: "Cannot open a new tab in Split View."])
                }
                try workspace.selectItemInItsSpace(windowId: windowId, itemId: rightId)
                newRightId = rightId
            } catch {
                for id in createdTemporary.reversed() {
                    try? workspace.liveTabClosed(itemId: id)
                }
                throw error
            }
        }
        if created, let newRightId, let split = snapshot.splits.first(where: { $0.contains(newRightId) }) {
            var metrics = metrics(for: split)
            metrics.focusedPane = 1
            splitMetrics[split] = metrics
        }
        return created
    }

    @discardableResult
    public func createSplit(with item: ItemDTO) -> Bool {
        createSplit(with: item.id)
    }

    @discardableResult
    public func separateSplit(for itemId: UInt64) -> Bool {
        let existing = snapshot.splits.first(where: { $0.contains(itemId) })
        var removed: SplitDTO?
        let separated = updateWorkspace {
            removed = try activeSession.workspace.separateSplit(itemId: itemId)
        }
        if separated {
            if let existing { splitMetrics.removeValue(forKey: existing) }
            if let removed { splitMetrics.removeValue(forKey: removed) }
            return removed != nil || existing != nil
        }
        return false
    }

    @discardableResult
    public func separateSplit(for split: SplitDTO) -> Bool {
        separateSplit(for: split.left)
    }

    @discardableResult
    public func swapSplit(for itemId: UInt64) -> Bool {
        let existing = snapshot.splits.first(where: { $0.contains(itemId) })
        var swapped: SplitDTO?
        let swappedOK = updateWorkspace {
            swapped = try activeSession.workspace.swapSplit(itemId: itemId)
        }
        guard swappedOK, let swapped else { return false }
        if let existing {
            var metrics = splitMetrics.removeValue(forKey: existing) ?? metrics(for: existing)
            metrics.focusedPane = 1 - (metrics.focusedPane == 1 ? 1 : 0)
            metrics.ratio = 1 - metrics.ratio
            splitMetrics[swapped] = metrics
        }
        return true
    }

    @discardableResult
    public func swapSplit(for split: SplitDTO) -> Bool {
        swapSplit(for: split.left)
    }

    @discardableResult
    public func toggleExpandFocusedSplit() -> Bool {
        guard let split = activeSplit else { return false }
        return toggleExpandFocusedSplit(for: split)
    }

    @discardableResult
    public func toggleExpandFocusedSplit(for split: SplitDTO) -> Bool {
        guard snapshot.splits.contains(split) else { return false }
        var metrics = metrics(for: split)
        metrics.focusedPane = metrics.focusedPane == 1 ? 1 : 0
        let ratio = WorkspaceEngine.splitExpandRatio(
            currentRatio: Double(metrics.ratio),
            focusedPane: UInt32(metrics.focusedPane)
        )
        metrics.ratio = CGFloat(ratio)
        splitMetrics[split] = metrics
        return true
    }

    public func toggleSidebar() {
        isSidebarPeeking = false
        isSidebarVisible.toggle()
    }

    public func switchSpace(to spaceId: UInt64, in profileID: UUID? = nil) {
        cancelRecentTabSwitcher()
        var switchedSession: ProfileSession?
        let didUpdate = updateWorkspace {
            let target = try registry.session(for: profileID ?? activeSession.id)
            try target.workspace.selectSpace(windowId: target.windowId, spaceId: spaceId)
            if target.id != activeSession.id {
                _ = try registry.switchProfile(to: target.id)
            }
            switchedSession = target
        }
        if didUpdate {
            if let switchedSession {
                prepareContentBlocker(for: switchedSession)
            }
            clearPeekStateForContextChange()
        }
    }

    @discardableResult
    public func cycleSpace(forward: Bool) -> Bool {
        let spaces = snapshot.spaces
        guard spaces.count > 1,
            let index = spaces.firstIndex(where: { $0.id == snapshot.currentSpace.id })
        else { return false }
        let next = (index + (forward ? 1 : -1) + spaces.count) % spaces.count
        switchSpace(to: spaces[next].id)
        return true
    }

    @discardableResult
    public func createSpace(
        name: String, icon: SpaceIconDTO? = nil, theme: SpaceThemeDTO? = nil,
        color2: UInt32? = nil, grain: UInt8 = 0, angle: UInt16? = nil,
        in profileID: UUID? = nil
    ) -> UInt64? {
        do {
            let target = try registry.session(for: profileID ?? activeSession.id)
            let id = try target.workspace.createSpace(name: name, icon: icon, theme: theme)
            if theme != nil && (color2 != nil || grain != 0 || angle != nil) {
                _ = try target.workspace.setSpaceTheme(
                    spaceId: id, color: theme?.color, opacity: theme?.opacity,
                    color2: color2, grain: grain, angle: angle)
            }
            try target.refreshSnapshot()
            try target.persistWorkspace()
            switchSpace(to: id, in: target.id)
            return id
        } catch {
            showToast(error.localizedDescription, isError: true)
            return nil
        }
    }

    @discardableResult
    public func setSpaceTheme(
        spaceId: UInt64, state: SpaceThemeDraft, in profileID: UUID? = nil
    ) -> Bool {
        do {
            let target = try registry.session(for: profileID ?? activeSession.id)
            _ = try target.workspace.setSpaceTheme(
                spaceId: spaceId, color: state.color, opacity: UInt8(clamping: state.opacity),
                color2: state.useGradient ? state.color2 : nil,
                grain: UInt8(clamping: state.grain),
                angle: state.useGradient
                    ? UInt16(clamping: ((state.angle % 360) + 360) % 360) : nil)
            try target.refreshSnapshot()
            try target.persistWorkspace()
            if target.id == activeSession.id { hydrateSelection() } else { objectWillChange.send() }
            return true
        } catch {
            showToast(error.localizedDescription, isError: true)
            return false
        }
    }

    @discardableResult
    public func resetSpaceTheme(spaceId: UInt64, in profileID: UUID? = nil) -> Bool {
        do {
            let target = try registry.session(for: profileID ?? activeSession.id)
            _ = try target.workspace.setSpaceTheme(spaceId: spaceId)
            try target.refreshSnapshot()
            try target.persistWorkspace()
            if target.id == activeSession.id { hydrateSelection() } else { objectWillChange.send() }
            return true
        } catch {
            showToast(error.localizedDescription, isError: true)
            return false
        }
    }

    public func renameSpace(_ spaceId: UInt64, to name: String, in profileID: UUID? = nil) {
        do {
            let target = try registry.session(for: profileID ?? activeSession.id)
            try target.workspace.renameSpace(spaceId: spaceId, name: name)
            try target.refreshSnapshot()
            try target.persistWorkspace()
            if target.id == activeSession.id { hydrateSelection() } else { objectWillChange.send() }
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    @discardableResult
    public func deleteSpace(_ spaceId: UInt64, in profileID: UUID? = nil) -> Bool {
        do {
            let target = try registry.session(for: profileID ?? activeSession.id)
            let spaces = try target.workspace.sidebarSnapshot(windowId: target.windowId).spaces
            guard spaces.count > 1 else {
                showToast("The last Space in a Profile cannot be deleted.", isError: true)
                return false
            }
            let deletion = try target.workspace.deleteSpace(spaceId: spaceId, archiveAtSecs: nil)
            for itemId in deletion.removedItems {
                webPool.closeLiveTab(itemId: itemId, profileID: target.id)
            }
            try target.refreshSnapshot()
            try target.persistWorkspace()
            if target.id == activeSession.id { hydrateSelection() } else { objectWillChange.send() }
            return true
        } catch {
            showToast(error.localizedDescription, isError: true)
            return false
        }
    }

    public func moveSpace(_ spaceId: UInt64, left: Bool, in profileID: UUID? = nil) {
        do {
            let target = try registry.session(for: profileID ?? activeSession.id)
            let spaces = try target.workspace.sidebarSnapshot(windowId: target.windowId).spaces
            guard let index = spaces.firstIndex(where: { $0.id == spaceId }) else { return }
            if left {
                guard index > 0 else { return }
                try target.workspace.moveSpaceBefore(
                    spaceId: spaceId, beforeSpaceId: spaces[index - 1].id)
            } else {
                guard index + 1 < spaces.count else { return }
                let before: UInt64? = index + 2 < spaces.count ? spaces[index + 2].id : nil
                try target.workspace.moveSpaceBefore(spaceId: spaceId, beforeSpaceId: before)
            }
            try target.refreshSnapshot()
            try target.persistWorkspace()
            if target.id == activeSession.id { hydrateSelection() } else { objectWillChange.send() }
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func createFolder(named name: String) {
        updateWorkspace {
            _ = try activeSession.workspace.createFolder(
                spaceId: snapshot.currentSpace.id, name: name)
        }
    }

    @discardableResult
    public func reopenArchivedTab(_ tab: ArchivedTabDTO) -> UInt64? {
        let spaces = snapshot.spaces
        let fallbackSpace = snapshot.currentSpace.id
        var reopened: UInt64?
        let ok = updateWorkspace {
            let workspace = activeSession.workspace
            let spaceId = spaces.contains(where: { $0.id == tab.spaceId }) ? tab.spaceId : fallbackSpace
            let id = try workspace.addTemporaryItem(spaceId: spaceId)
            do {
                try workspace.selectSpace(windowId: windowId, spaceId: spaceId)
                _ = try workspace.setTemporaryPage(itemId: id, url: tab.url, title: tab.title)
                try workspace.selectItem(windowId: windowId, itemId: id)
                _ = try workspace.removeArchivedTab(itemId: tab.id)
            } catch {
                try? workspace.liveTabClosed(itemId: id)
                throw error
            }
            reopened = id
        }
        return ok ? reopened : nil
    }

    public func clearArchivedTabs() {
        _ = updateWorkspace { _ = try activeSession.workspace.clearArchivedTabs() }
    }

    public func currentArchiveIntervalSeconds() -> UInt64 {
        guard let json = try? activeSession.workspace.encodeJSON(),
            let root = (try? JSONSerialization.jsonObject(with: Data(json.utf8))) as? [String: Any]
        else { return AutoArchiveInterval.hours12.rawValue }
        if let number = root["archive_interval_secs"] as? NSNumber {
            return number.uint64Value
        }
        if let text = root["archive_interval_secs"] as? String, let value = UInt64(text) {
            return value
        }
        return AutoArchiveInterval.hours12.rawValue
    }

    @discardableResult
    public func setArchiveInterval(seconds: UInt64) -> Bool {
        updateWorkspace { try activeSession.workspace.setArchiveInterval(seconds: seconds) }
    }

    @discardableResult
    public func importArcSidebar(_ data: Data, intoNewProfile: Bool) async throws
        -> ArcImportApplyResultDTO
    {
        do {
            if !intoNewProfile {
                let result = try ImportEngine.apply(
                    data, to: activeSession.workspace, isNewProfile: false)
                try activeSession.refreshSnapshot()
                hydrateSelection()
                try activeSession.persistWorkspace()
                return result
            }
            let session = try registry.createProfile(name: "Arc Import")
            do {
                let result = try ImportEngine.apply(data, to: session.workspace, isNewProfile: true)
                try session.refreshSnapshot()
                try session.persistWorkspace()
                _ = try registry.switchProfile(to: session.id)
                hydrateSelection()
                clearPeekStateForContextChange()
                prepareContentBlocker(for: session)
                feedService.activateProfile(session.id)
                feedService.refreshUnreadCounts(in: session)
                return result
            } catch {
                try? await registry.deleteProfile(session.id)
                throw error
            }
        } catch {
            showToast(error.localizedDescription, isError: true)
            throw error
        }
    }

    @discardableResult
    public func createProfile(named name: String) -> ProfileRecord? {
        do {
            let session = try registry.createProfile(name: name)
            prepareContentBlocker(for: session)
            return session.record
        } catch {
            showToast(error.localizedDescription, isError: true)
            return nil
        }
    }

    public func renameProfile(_ id: UUID, to name: String) {
        do {
            try registry.renameProfile(id, to: name)
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func switchProfile(to id: UUID) {
        cancelRecentTabSwitcher()
        do {
            _ = try registry.switchProfile(to: id)
            hydrateSelection()
            clearPeekStateForContextChange()
            prepareContentBlocker(for: activeSession)
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func deleteProfile(_ id: UUID) async {
        cancelRecentTabSwitcher()
        let affectsPeek =
            id == activeSession.id || activePeekProfileID == id || lastClosedPeekProfileID == id
        let canDelete =
            registry.profiles.count > 1 && registry.profiles.contains(where: { $0.id == id })
        if canDelete {
            if registry.activeProfileID == id { webPool.visibleTabKeys = [] }
            webPool.evictTabs(forProfile: id)
        }
        do {
            try await registry.deleteProfile(id)
            await contentBlocker.deleteProfile(id)
            hydrateSelection()
            if affectsPeek { clearPeekStateForContextChange() }
        } catch {
            hydrateSelection()
            showToast(error.localizedDescription, isError: true)
        }
    }

    private func clearPeekStateForContextChange() {
        activePeek = nil
        lastClosedPeekURL = nil
        lastClosedPeekSourceItemId = nil
        activePeekProfileID = nil
        lastClosedPeekProfileID = nil
    }

    // MARK: - Boosts & Site Controls

    public var currentSiteURL: URL? {
        if let url = activeTabController?.presentation.currentURL { return url }
        return selectedItem?.canonicalUrl.flatMap(URL.init(string:))
    }

    public var currentBoostOrigin: String? {
        BoostInjector.canonicalOrigin(for: currentSiteURL)
    }

    public var currentSiteHost: String? {
        guard let url = currentSiteURL, let host = url.host, !host.isEmpty else { return nil }
        return host
    }

    public var boostsGloballyEnabled: Bool {
        let rustEnabled = (try? activeSession.boosts.list())?.globalEnabled ?? false
        return !boostsKillSwitchEnabled && rustEnabled
    }

    public func boostsForCurrentOrigin() -> (globalEnabled: Bool, boosts: [BoostDTO]) {
        guard let list = try? activeSession.boosts.list() else { return (false, []) }
        guard let origin = currentBoostOrigin else { return (list.globalEnabled, []) }
        let matching = list.boosts.filter { boost in
            boost.origins.contains { allowed in
                BoostInjector.origin(
                    allowed, matchesPage: origin, includeSubdomains: boost.includeSubdomains)
            }
        }
        return (list.globalEnabled, matching)
    }

    public func boost(id: UInt64) -> BoostDTO? {
        (try? activeSession.boosts.list())?.boosts.first(where: { $0.id == id })
    }

    @discardableResult
    public func createBoostForCurrentOrigin() -> UInt64? {
        guard let origin = currentBoostOrigin else {
            showToast("Open an HTTP(S) page to create a Boost.", isError: true)
            return nil
        }
        let host = currentSiteHost ?? origin
        let base = host.count > 100 ? "Site" : host
        do {
            let id = try activeSession.boosts.create(name: "\(base) Boost", origins: [origin])
            try activeSession.persistBoosts()
            objectWillChange.send()
            applyBoostsToLiveTabs()
            return id
        } catch {
            showToast(error.localizedDescription, isError: true)
            return nil
        }
    }

    public func setBoostEnabled(boostId: UInt64, enabled: Bool) {
        do {
            _ = try activeSession.boosts.setEnabled(boostId: boostId, enabled: enabled)
            try activeSession.persistBoosts()
            objectWillChange.send()
            applyBoostsToLiveTabs()
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func deleteBoost(boostId: UInt64) {
        do {
            try activeSession.boosts.delete(boostId: boostId)
            try activeSession.persistBoosts()
            boostsDidChange()
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func setBoostsKillSwitch(_ enabled: Bool) {
        setBoostsGloballyEnabled(!enabled)
    }

    public func setBoostsGloballyEnabled(_ enabled: Bool) {
        boostsKillSwitchEnabled = !enabled
        do {
            _ = try activeSession.boosts.setGlobalEnabled(enabled: enabled)
            try activeSession.persistBoosts()
            boostsDidChange()
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func boostsDidChange() {
        objectWillChange.send()
        applyBoostsToLiveTabs()
    }

    public func applyBoostsToLiveTabs() {
        let injector = boostInjector
        let registry = self.registry
        let tabs = Array(webPool.liveTabs.values)
        for tab in tabs {
            guard let session = try? registry.session(for: tab.profileID) else { continue }
            Task { @MainActor in
                await injector.applyCurrentBoosts(to: tab, in: session)
            }
        }
    }

    // MARK: - Per-site blocker hook (wired to ContentBlockerService)

    public func isBlockerEnabled(forHost host: String) -> Bool {
        contentBlocker.isBlockingEnabled(forHost: host, in: activeSession)
    }

    public func setBlockerEnabled(_ enabled: Bool, forHost host: String) {
        let session = activeSession
        Task { @MainActor [weak self] in
            guard let self else { return }
            do {
                try await self.contentBlocker.setBlockingEnabled(enabled, forHost: host, in: session)
            } catch {
                self.showToast(error.localizedDescription, isError: true)
            }
        }
    }

    // MARK: - Site data clearing (Profile-scoped, host-scoped)

    private func normalizedDomain(_ value: String) -> String {
        var domain = value.lowercased()
        while domain.hasPrefix(".") { domain.removeFirst() }
        return domain
    }

    private func domainMatchesSite(_ domain: String, site: String) -> Bool {
        domain == site || domain.hasSuffix("." + site)
    }

    public func clearCookiesForSite(_ url: URL) async {
        var host = url.host?.lowercased() ?? ""
        while host.hasSuffix(".") { host.removeLast() }
        guard !host.isEmpty else { return }
        let site = RegistrableDomain.siteKey(for: url)
        let store = activeSession.websiteDataStore
        let types: Set<String> = [WKWebsiteDataTypeCookies]
        let records = await store.dataRecords(ofTypes: types)
        let matching = records.filter { record in
            let domain = normalizedDomain(record.displayName)
            return domain == host || domainMatchesSite(domain, site: site.isEmpty ? host : site)
        }
        if !matching.isEmpty {
            await withCheckedContinuation { (continuation: CheckedContinuation<Void, Never>) in
                store.removeData(ofTypes: types, for: matching) {
                    continuation.resume()
                }
            }
        }
        showToast("Cleared cookies for \(host)")
    }

    public func clearCacheForSite(_ url: URL) async {
        var host = url.host?.lowercased() ?? ""
        while host.hasSuffix(".") { host.removeLast() }
        guard !host.isEmpty else { return }
        let site = RegistrableDomain.siteKey(for: url)
        let store = activeSession.websiteDataStore
        let types: Set<String> = [
            WKWebsiteDataTypeDiskCache, WKWebsiteDataTypeMemoryCache, WKWebsiteDataTypeFetchCache,
        ]
        let records = await store.dataRecords(ofTypes: types)
        let matching = records.filter { record in
            let domain = normalizedDomain(record.displayName)
            return domain == host || (!site.isEmpty && domainMatchesSite(domain, site: site))
        }
        if !matching.isEmpty {
            await withCheckedContinuation { (continuation: CheckedContinuation<Void, Never>) in
                store.removeData(ofTypes: types, for: matching) {
                    continuation.resume()
                }
            }
        }
        showToast("Cleared cache for \(host)")
    }

    public func goBack() { activeTabController?.goBack() }
    public func goForward() { activeTabController?.goForward() }

    public func reloadOrStop() {
        guard let tab = activeTabController else { return }
        if tab.presentation.isLoading {
            tab.stopLoading()
        } else if feedInterceptor.isShowingFeed(tab) {
            feedInterceptor.reloadFeed(tab)
        } else {
            tab.reload()
        }
    }

    public func showToast(_ text: String, isError: Bool = false) {
        activeToast = ToastMessage(text: text, isError: isError)
    }

    // MARK: - Command Bar & hardware shortcuts

    public func openCommandBar(mode: CommandBarMode) {
        cancelRecentTabSwitcher()
        commandBarMode = mode
        switch mode {
        case .newTab:
            commandBarInitialQuery = ""
        case .editCurrentURL:
            commandBarInitialQuery = currentPageURL()?.absoluteString ?? ""
        }
        commandBarRevision &+= 1
        isCommandBarPresented = true
    }

    public func closeCommandBar() {
        isCommandBarPresented = false
        commandBarInitialQuery = ""
    }

    public func commandBarResults(query: String, mode: CommandBarMode) -> [CommandBarResultItem] {
        CommandBarModel.results(query: query, mode: mode, browser: self)
    }

    public func executeCommandBarResult(_ result: CommandBarResultItem) {
        let model = CommandBarModel(mode: commandBarMode, query: "", browser: self)
        model.execute(result)
    }

    public func currentPageURL() -> URL? {
        activeTabController?.presentation.currentURL
            ?? selectedItem?.canonicalUrl.flatMap(URL.init(string:))
    }

    public func copyToPasteboard(_ text: String) {
        UIPasteboard.general.string = text
    }

    public func copyCurrentURL() {
        guard let url = currentPageURL() else {
            showToast("No URL to copy", isError: true)
            return
        }
        UIPasteboard.general.string = url.absoluteString
        showToast("URL copied")
    }

    public func spaceName(for item: ItemDTO) -> String {
        switch item.placement {
        case .favorite:
            return snapshot.currentSpace.name
        case .pin(let spaceId), .temporary(let spaceId):
            return snapshot.spaces.first { $0.id == spaceId }?.name ?? snapshot.currentSpace.name
        }
    }

    public func revealItem(_ itemId: UInt64) {
        guard let target = item(itemId) else { return }
        switch target.placement {
        case .pin(let spaceId), .temporary(let spaceId):
            if spaceId != snapshot.currentSpace.id { switchSpace(to: spaceId) }
        case .favorite:
            break
        }
        guard item(itemId) != nil else { return }
        selectItem(itemId)
        isSidebarPeeking = false
    }

    // MARK: - Recent tabs switcher

    public func recentTabIds(in spaceId: UInt64? = nil, profileID: UUID? = nil) -> [UInt64] {
        let key = RecentSpaceKey(
            profileID: profileID ?? activeSession.id,
            spaceID: spaceId ?? snapshot.currentSpace.id)
        return recentTabsBySpace[key]?.ids ?? []
    }

    public func cycleRecentTab(step: Int) {
        if isCommandBarPresented { closeCommandBar() }
        let window = recentTabIds().filter { item($0) != nil }
        guard window.count >= 2 else {
            if isRecentTabsSwitcherPresented { cancelRecentTabSwitcher() }
            return
        }
        if !isRecentTabsSwitcherPresented {
            recentSwitcherIds = Array(window.prefix(5))
            recentSwitcherIndex = 0
            isRecentTabsSwitcherPresented = true
        } else {
            recentSwitcherIds = recentSwitcherIds.filter { item($0) != nil }
            guard recentSwitcherIds.count >= 2 else {
                cancelRecentTabSwitcher()
                return
            }
            if let current = recentTabsSwitcherTargetId,
                let index = recentSwitcherIds.firstIndex(of: current)
            {
                recentSwitcherIndex = index
            } else {
                recentSwitcherIndex = min(recentSwitcherIndex, recentSwitcherIds.count - 1)
            }
        }
        let count = recentSwitcherIds.count
        recentSwitcherIndex = ((recentSwitcherIndex + step) % count + count) % count
        recentTabsSwitcherTargetId = recentSwitcherIds[recentSwitcherIndex]
        recentTabsSwitcherItems = recentSwitcherIds.compactMap { recentSwitcherItem(for: $0) }
        scheduleRecentSwitcherCommit()
    }

    public func commitRecentTabSwitcher() {
        guard isRecentTabsSwitcherPresented, let target = recentTabsSwitcherTargetId else {
            cancelRecentTabSwitcher()
            return
        }
        recentSwitcherCommitTask?.cancel()
        recentSwitcherCommitTask = nil
        isRecentTabsSwitcherPresented = false
        recentTabsSwitcherTargetId = nil
        recentTabsSwitcherItems = []
        recentSwitcherIds = []
        recentSwitcherIndex = 0
        guard let targetItem = item(target) else { return }
        if case .pin(let spaceId) = targetItem.placement, spaceId != snapshot.currentSpace.id {
            switchSpace(to: spaceId)
        }
        selectItem(target)
        isSidebarPeeking = false
    }

    public func selectRecentTab(id: UInt64) {
        guard isRecentTabsSwitcherPresented, let index = recentSwitcherIds.firstIndex(of: id) else {
            return
        }
        recentSwitcherIndex = index
        recentTabsSwitcherTargetId = id
        commitRecentTabSwitcher()
    }

    public func cancelRecentTabSwitcher() {
        recentSwitcherCommitTask?.cancel()
        recentSwitcherCommitTask = nil
        isRecentTabsSwitcherPresented = false
        recentTabsSwitcherTargetId = nil
        recentTabsSwitcherItems = []
        recentSwitcherIds = []
        recentSwitcherIndex = 0
    }

    private func scheduleRecentSwitcherCommit() {
        recentSwitcherCommitTask?.cancel()
        recentSwitcherCommitTask = Task { @MainActor [weak self] in
            do { try await Task.sleep(for: .milliseconds(1200)) } catch { return }
            guard !Task.isCancelled else { return }
            self?.commitRecentTabSwitcher()
        }
    }

    private func recentSwitcherItem(for id: UInt64) -> RecentTabSwitcherItem? {
        guard let item = item(id) else { return nil }
        let presentation = webPool.presentation(for: item, in: activeSession.id)
        let title: String
        if !item.name.isEmpty {
            title = item.name
        } else if !presentation.title.isEmpty {
            title = presentation.title
        } else if !item.title.isEmpty {
            title = item.title
        } else if let host = (presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:)))?.host,
            !host.isEmpty
        {
            title = host
        } else {
            title = "New Tab"
        }
        let url = presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:))
        let host = url?.host?.isEmpty == false ? url!.host! : (url?.absoluteString ?? "")
        return RecentTabSwitcherItem(
            id: id, title: title, host: host, url: url,
            isLive: webPool.isTabLive(itemId: id, profileID: activeSession.id))
    }

    public func perform(_ command: BrowserKeyCommand) {
        switch command {
        case .newTab:
            openCommandBar(mode: .newTab)
        case .focusAddressBar:
            openCommandBar(mode: .editCurrentURL)
        case .closeTab:
            if let id = selectedItem?.id { closeItem(id) }
        case .reopenClosedTab:
            undoCloseTab()
        case .toggleSidebar:
            toggleSidebar()
        case .togglePin:
            guard let item = selectedItem else { return }
            switch item.placement {
            case .temporary: pinTodayToSpace(item)
            case .pin: unsavePinToToday(item)
            case .favorite: break
            }
        case .clearUnpinnedTabs:
            clearUnpinned()
        case .copyCurrentURL:
            copyCurrentURL()
        case .reload:
            reloadOrStop()
        case .back:
            goBack()
        case .forward:
            goForward()
        case .nextRecentTab:
            cycleRecentTab(step: 1)
        case .previousRecentTab:
            cycleRecentTab(step: -1)
        case .nextSpace:
            _ = cycleSpace(forward: true)
        case .previousSpace:
            _ = cycleSpace(forward: false)
        case .addSplitView:
            _ = openNewTabInSplit()
        case .toggleExpandSplit:
            _ = toggleExpandFocusedSplit()
        case .selectFavorite(let index):
            let favorites = snapshot.favorites
            guard favorites.indices.contains(index - 1) else { return }
            revealItem(favorites[index - 1].id)
        case .selectSpace(let index):
            let spaces = snapshot.spaces
            guard spaces.indices.contains(index - 1) else { return }
            switchSpace(to: spaces[index - 1].id)
        case .openSettings:
            isSettingsPresented = true
        case .escape:
            dismissTransientUI()
        case .commitRecentTab:
            commitRecentTabSwitcher()
        }
    }

    public func dismissTransientUI() {
        if isCommandBarPresented {
            closeCommandBar()
        } else if isRecentTabsSwitcherPresented {
            cancelRecentTabSwitcher()
        } else if activePeek != nil {
            dismissPeek()
        }
    }

    public func blockerLevel(forHost host: String, in session: ProfileSession? = nil) -> Int32 {
        contentBlocker.blockingLevel(forHost: host, in: session ?? activeSession)
    }

    private static func isWebURL(_ url: URL) -> Bool {
        guard let scheme = url.scheme?.lowercased(), scheme == "http" || scheme == "https",
            let host = url.host, !host.isEmpty, !host.hasPrefix("."), !host.hasSuffix("."),
            !host.contains(".."), url.user == nil, url.password == nil
        else { return false }
        return url.port.map { (1...65535).contains($0) } ?? true
    }

    public static func resolveUserInput(_ raw: String, searchTemplate: String) -> URL? {
        let input = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !input.isEmpty else { return nil }
        if let url = URL(string: input), isWebURL(url) { return url }
        let scheme = URLComponents(string: input)?.scheme?.lowercased()
        if let colon = input.firstIndex(of: ":") {
            let prefix = input[..<colon].filter { !$0.isWhitespace }.lowercased()
            switch prefix {
            case "javascript", "data", "vbscript", "file", "blob", "about", "http", "https", "ftp", "mailto":
                return nil
            default: break
            }
        }

        let hasWhitespace = input.contains(where: \.isWhitespace)
        if !hasWhitespace,
            let url = URL(string: "https://" + input), isWebURL(url),
            let host = url.host, host.contains(".") || host == "localhost" || host.contains(":")
        {
            return url
        }
        guard scheme == nil || hasWhitespace || scheme == "define" || scheme == "site",
            let query = input.addingPercentEncoding(withAllowedCharacters: .alphanumerics),
            let url = URL(string: searchTemplate.replacingOccurrences(of: "%s", with: query)
                .replacingOccurrences(of: "{query}", with: query)),
            isWebURL(url)
        else { return nil }
        return url
    }
}

extension BrowserViewModel: ContentBlockerControlling {
    public var isGlobalBlockingEnabled: Bool { contentBlocker.isGlobalBlockingEnabled }

    public func isBlockingEnabled(forHost host: String, in session: ProfileSession) -> Bool {
        contentBlocker.isBlockingEnabled(forHost: host, in: session)
    }

    public func blockingLevel(forHost host: String, in session: ProfileSession) -> Int32 {
        contentBlocker.blockingLevel(forHost: host, in: session)
    }

    public func setBlockingEnabled(_ enabled: Bool, forHost host: String, in session: ProfileSession) async throws {
        try await contentBlocker.setBlockingEnabled(enabled, forHost: host, in: session)
    }

    public func setGlobalBlockingEnabled(_ enabled: Bool, in session: ProfileSession) async throws {
        try await contentBlocker.setGlobalBlockingEnabled(enabled, in: session)
    }
}
