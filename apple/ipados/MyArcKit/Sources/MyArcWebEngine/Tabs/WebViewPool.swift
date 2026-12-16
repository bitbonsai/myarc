import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage
import os
import UIKit

/// Composite key identifying a live tab inside a specific Profile.
public struct ProfileTabKey: Hashable, Sendable {
    public let profileID: UUID
    public let itemId: UInt64

    public init(profileID: UUID, itemId: UInt64) {
        self.profileID = profileID
        self.itemId = itemId
    }
}

/// Manages live `WebTabController` instances across Profiles with LRU memory
/// eviction, dormant presentation snapshots, and per-Profile Undo Close stacks.
@MainActor
public final class WebViewPool: ObservableObject {
    public static let defaultMaxLiveTabs = 16

    public var maxLiveTabs: Int {
        didSet {
            let clamped = max(1, maxLiveTabs)
            if clamped != maxLiveTabs {
                maxLiveTabs = clamped
                return
            }
            evictIfNeeded(critical: false)
        }
    }

    /// Tabs currently visible on screen (active tab + Split View partner).
    /// Visible tabs are never evicted; trimming runs whenever visibility changes.
    public var visibleTabKeys: Set<ProfileTabKey> = [] {
        didSet {
            for key in visibleTabKeys where liveTabs[key] != nil {
                touchLRU(key)
            }
            evictIfNeeded(critical: false)
        }
    }

    public var configurationCustomizers: [any WebTabConfigurationCustomizing]
    public var navigationInterceptors: [any WebTabNavigationIntercepting]

    @Published public private(set) var liveTabs: [ProfileTabKey: WebTabController] = [:]

    private var lruOrder: [ProfileTabKey] = []
    private var cachedPresentations: [ProfileTabKey: TabPresentation] = [:]
    private var monitoredFavoriteKeys: Set<ProfileTabKey> = []
    private var undoStacks: [UUID: UndoCloseStack] = [:]
    private let faviconFetcher: FaviconFetcher
    private let serializedEvictionTask = OSAllocatedUnfairLock<Task<Void, Never>?>(initialState: nil)
    private var activeEvictionIsCritical = false

    nonisolated(unsafe) private var memoryWarningObserver: NSObjectProtocol?

    public init(
        maxLiveTabs: Int = WebViewPool.defaultMaxLiveTabs,
        configurationCustomizers: [any WebTabConfigurationCustomizing] = [],
        navigationInterceptors: [any WebTabNavigationIntercepting] = [],
        faviconFetcher: FaviconFetcher = .shared
    ) {
        self.maxLiveTabs = max(1, maxLiveTabs)
        self.configurationCustomizers = configurationCustomizers
        self.navigationInterceptors = navigationInterceptors
        self.faviconFetcher = faviconFetcher

        self.memoryWarningObserver = NotificationCenter.default.addObserver(
            forName: UIApplication.didReceiveMemoryWarningNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            MainActor.assumeIsolated {
                self?.handleMemoryWarning()
            }
        }
    }

    deinit {
        if let observer = memoryWarningObserver {
            NotificationCenter.default.removeObserver(observer)
        }
        serializedEvictionTask.withLock { task in
            task?.cancel()
            task = nil
        }
    }

    // MARK: - Live tab lookup & hydration

    /// Returns the live `WebTabController` for `(session.id, itemId)`, optionally
    /// hydrating a new `WKWebView` bound to `session.websiteDataStore`.
    @discardableResult
    public func liveTab(
        for itemId: UInt64,
        in session: ProfileSession,
        initialURL: URL? = nil,
        createIfNeeded: Bool = true
    ) -> WebTabController? {
        let key = ProfileTabKey(profileID: session.id, itemId: itemId)

        if let existing = liveTabs[key] {
            touchLRU(key)
            if let item = Self.findItem(itemId, in: session.sidebarSnapshot) {
                syncMetadata(for: existing, item: item, key: key, excluding: key)
            }
            return existing
        }

        guard createIfNeeded else {
            return nil
        }

        let item = Self.findItem(itemId, in: session.sidebarSnapshot)
        let placement = item?.placement ?? .temporary(spaceId: session.sidebarSnapshot.currentSpace.id)
        let canonicalURL = item?.canonicalUrl.flatMap(URL.init(string:))

        if let item, case .favorite = item.placement, item.unreadBadgeMode != .off {
            monitoredFavoriteKeys.insert(key)
        } else {
            monitoredFavoriteKeys.remove(key)
        }

        let seedPresentation: TabPresentation
        if let cached = cachedPresentations[key] {
            seedPresentation = cached
        } else if let item {
            seedPresentation = TabPresentation.dormant(for: item)
        } else {
            seedPresentation = TabPresentation(itemId: itemId)
        }

        let controller = WebTabController(
            profileSession: session,
            itemId: itemId,
            placement: placement,
            canonicalURL: canonicalURL,
            initialPresentation: seedPresentation,
            configurationCustomizers: configurationCustomizers,
            navigationInterceptors: navigationInterceptors,
            faviconFetcher: faviconFetcher
        )

        controller.onPresentationChange = { [weak self] updated in
            guard let self else { return }
            let previousAudible = self.cachedPresentations[key]?.isAudible ?? false
            self.cachedPresentations[key] = updated
            self.objectWillChange.send()
            if previousAudible && !updated.isAudible {
                self.evictIfNeeded(critical: false)
            }
        }

        liveTabs[key] = controller
        cachedPresentations[key] = controller.presentation
        touchLRU(key)

        if let urlToLoad = initialURL ?? seedPresentation.currentURL ?? canonicalURL {
            controller.load(urlToLoad)
        }

        // Never evict the tab currently being hydrated; allow temporary overflow
        // while another protected/visible tab is still completing handoff.
        evictIfNeeded(critical: false, excluding: key)
        return controller
    }

    /// Returns the live or dormant `TabPresentation` for an `ItemDTO`.
    public func presentation(for item: ItemDTO, in profileID: UUID) -> TabPresentation {
        let key = ProfileTabKey(profileID: profileID, itemId: item.id)
        if let live = liveTabs[key] {
            return live.presentation
        }
        if var cached = cachedPresentations[key] {
            cached.isLive = false
            if cached.title.isEmpty {
                cached.title = item.title.isEmpty ? item.name : item.title
            }
            return cached
        }
        return TabPresentation.dormant(for: item)
    }

    public func isTabLive(itemId: UInt64, profileID: UUID) -> Bool {
        liveTabs[ProfileTabKey(profileID: profileID, itemId: itemId)] != nil
    }

    /// Convenience helper for the shell to mark the active tab (and optional Split partner) visible.
    public func setVisibleTabs(_ itemIds: Set<UInt64>, in profileID: UUID) {
        visibleTabKeys = Set(itemIds.map { ProfileTabKey(profileID: profileID, itemId: $0) })
    }

    /// Updates monitored-Favorite protection for `item` and trims overflow if protection dropped.
    public func updateItemProtection(
        for item: ItemDTO,
        in profileID: UUID,
        excluding protectedKey: ProfileTabKey? = nil
    ) {
        let key = ProfileTabKey(profileID: profileID, itemId: item.id)
        let wasMonitored = monitoredFavoriteKeys.contains(key)
        if case .favorite = item.placement, item.unreadBadgeMode != .off {
            monitoredFavoriteKeys.insert(key)
        } else {
            monitoredFavoriteKeys.remove(key)
            if wasMonitored {
                evictIfNeeded(critical: false, excluding: protectedKey)
            }
        }
    }

    // MARK: - Closing & eviction

    public func closeLiveTab(itemId: UInt64, profileID: UUID) {
        let key = ProfileTabKey(profileID: profileID, itemId: itemId)
        if let controller = liveTabs.removeValue(forKey: key) {
            controller.onPresentationChange = nil
            controller.invalidate()
        }
        for interceptor in navigationInterceptors {
            interceptor.webTabDidClose(profileID: profileID, itemId: itemId)
        }
        lruOrder.removeAll { $0 == key }
        cachedPresentations.removeValue(forKey: key)
        monitoredFavoriteKeys.remove(key)
        visibleTabKeys.remove(key)
    }

    public func evictTabs(forProfile profileID: UUID) {
        let keys = liveTabs.keys.filter { $0.profileID == profileID }
        for key in keys {
            evictTab(key)
        }
    }

    /// Responds to iOS memory warnings by evicting all non-visible, non-audible tabs
    /// (including monitored Favorites under critical pressure).
    public func handleMemoryWarning() {
        evictIfNeeded(critical: true)
    }

    // MARK: - Undo Close stack

    public func undoStack(for profileID: UUID) -> UndoCloseStack {
        undoStacks[profileID] ?? UndoCloseStack()
    }

    public func closeTabAndRecordUndo(
        item: ItemDTO,
        in session: ProfileSession,
        currentURL: URL? = nil,
        currentTitle: String? = nil,
        splitPartner: (itemId: UInt64, side: SplitSideDTO)? = nil
    ) throws {
        let key = ProfileTabKey(profileID: session.id, itemId: item.id)
        let snapshot = session.sidebarSnapshot

        let spaceId: UInt64
        let wasPinned: Bool
        let savedItemId: UInt64?
        switch item.placement {
        case .temporary(let id):
            spaceId = id
            wasPinned = false
            savedItemId = nil
        case .pin(let id):
            spaceId = id
            wasPinned = true
            savedItemId = item.id
        case .favorite:
            spaceId = snapshot.currentSpace.id
            wasPinned = false
            savedItemId = item.id
        }

        let folderId: UInt64? = wasPinned
            ? snapshot.folders.first(where: { $0.items.contains(item.id) })?.id
            : nil

        let livePresentation = liveTabs[key]?.presentation ?? cachedPresentations[key]
        let effectiveURL = currentURL
            ?? livePresentation?.currentURL
            ?? item.canonicalUrl.flatMap(URL.init(string:))
        let effectiveTitle = [
            currentTitle,
            livePresentation?.title,
            item.title,
            item.name,
        ]
        .compactMap { $0 }
        .first(where: { !$0.isEmpty }) ?? ""

        let entry = ClosedTabEntry(
            spaceId: spaceId,
            url: effectiveURL,
            title: effectiveTitle,
            wasPinned: wasPinned,
            folderId: folderId,
            splitPartnerId: splitPartner?.itemId,
            splitSide: splitPartner?.side,
            savedItemId: savedItemId,
            placement: item.placement
        )

        // Commit the close in Rust FIRST; if Rust rejects it, do not record undo or destroy the view.
        try session.workspace.liveTabClosed(itemId: item.id)
        try session.refreshSnapshot()

        var stack = undoStacks[session.id] ?? UndoCloseStack()
        stack.push(entry)
        undoStacks[session.id] = stack

        closeLiveTab(itemId: item.id, profileID: session.id)
    }

    @discardableResult
    public func undoClose(in session: ProfileSession, windowId: UInt64) throws -> UInt64? {
        let stack = undoStacks[session.id] ?? UndoCloseStack()
        // Peek first; only pop after all throwing workspace operations succeed.
        guard let entry = stack.peek() else {
            return nil
        }

        let restoredId: UInt64
        if let savedItemId = entry.savedItemId {
            // Saved items (Pins and Favorites) survive `liveTabClosed` in Rust.
            // Reselect and hydrate the surviving item without duplicating it or mutating its canonical URL/folder.
            if case .pin(let pinSpaceId) = entry.placement {
                try session.workspace.selectSpace(windowId: windowId, spaceId: pinSpaceId)
            }
            try session.workspace.selectItem(windowId: windowId, itemId: savedItemId)
            if let partnerId = entry.splitPartnerId, let side = entry.splitSide {
                _ = try session.workspace.reopenSplit(
                    leftItemId: savedItemId,
                    rightItemId: partnerId,
                    side: side
                )
            }
            try session.refreshSnapshot(windowId: windowId)
            restoredId = savedItemId

            // Hydrate or reuse the surviving saved item and explicitly navigate its WKWebView
            // to the recorded destination URL so presentation derives from WebKit.
            let wasAlreadyLive = liveTabs[ProfileTabKey(profileID: session.id, itemId: savedItemId)] != nil
            let hydrated = liveTab(
                for: savedItemId,
                in: session,
                initialURL: entry.url,
                createIfNeeded: true
            )
            if wasAlreadyLive, let hydrated, let destinationURL = entry.url,
                hydrated.webView.url != destinationURL
            {
                hydrated.load(destinationURL)
            }
        } else {
            // Temporary item: create, configure, and roll back if any step throws.
            let createdId = try session.workspace.addTemporaryItem(spaceId: entry.spaceId)
            do {
                if let url = entry.url {
                    _ = try session.workspace.setTemporaryPage(
                        itemId: createdId,
                        url: url.absoluteString,
                        title: entry.title
                    )
                } else if !entry.title.isEmpty {
                    _ = try session.workspace.setTitle(itemId: createdId, title: entry.title)
                }

                if let partnerId = entry.splitPartnerId, let side = entry.splitSide {
                    // In workspace_ffi, `leftItemId` is the reopened item and `rightItemId` is the partner.
                    // Rust returns `Ok(false)` for stale/missing partners and only throws on actual errors.
                    _ = try session.workspace.reopenSplit(
                        leftItemId: createdId,
                        rightItemId: partnerId,
                        side: side
                    )
                }

                try session.workspace.selectSpace(windowId: windowId, spaceId: entry.spaceId)
                try session.workspace.selectItem(windowId: windowId, itemId: createdId)
                try session.refreshSnapshot(windowId: windowId)
            } catch {
                try? session.workspace.liveTabClosed(itemId: createdId)
                try? session.refreshSnapshot(windowId: windowId)
                throw error
            }
            restoredId = createdId

            if let url = entry.url {
                let restoredPresentation = TabPresentation(
                    itemId: restoredId,
                    title: entry.title,
                    currentURL: url,
                    isLive: false,
                    titleBadge: (try? WorkspaceEngine.parseTitleBadge(entry.title)) ?? .none
                )
                cachedPresentations[ProfileTabKey(profileID: session.id, itemId: restoredId)] =
                    restoredPresentation
            }
        }

        // All workspace mutations succeeded — now pop the entry from the Undo stack.
        var updatedStack = undoStacks[session.id] ?? UndoCloseStack()
        _ = updatedStack.pop()
        undoStacks[session.id] = updatedStack

        return restoredId
    }

    // MARK: - Private LRU & eviction helpers

    private func touchLRU(_ key: ProfileTabKey) {
        if let idx = lruOrder.firstIndex(of: key) {
            lruOrder.remove(at: idx)
        }
        lruOrder.append(key)
    }

    private func evictIfNeeded(critical: Bool, excluding protectedKey: ProfileTabKey? = nil) {
        let targetLimit = critical ? 0 : maxLiveTabs
        guard liveTabs.count > targetLimit else { return }

        // Synchronously evict oldest-first blank tabs until we either meet the budget
        // or hit an eligible candidate with a committed document. Never skip past an
        // older committed candidate to evict a newer blank tab.
        while liveTabs.count > targetLimit {
            guard let oldestKey = nextEvictionCandidate(
                critical: critical,
                excluding: protectedKey,
                skipping: []
            ), let controller = liveTabs[oldestKey] else {
                return
            }

            if controller.hasCommittedDocument {
                scheduleSerializedEviction(critical: critical, excluding: protectedKey)
                return
            }

            if canEvict(oldestKey, critical: critical, excluding: protectedKey) {
                evictTab(oldestKey)
            } else {
                return
            }
        }
    }

    private func nextEvictionCandidate(
        critical: Bool,
        excluding protectedKey: ProfileTabKey?,
        skipping checkedProtected: Set<ObjectIdentifier>
    ) -> ProfileTabKey? {
        for key in lruOrder {
            if key == protectedKey || visibleTabKeys.contains(key) {
                continue
            }
            guard let controller = liveTabs[key] else { continue }
            if !critical && monitoredFavoriteKeys.contains(key) {
                continue
            }
            if checkedProtected.contains(ObjectIdentifier(controller)) {
                continue
            }
            if !controller.hasCommittedDocument && controller.presentation.isAudible {
                continue
            }
            return key
        }
        return nil
    }

    private func scheduleSerializedEviction(critical: Bool, excluding protectedKey: ProfileTabKey?) {
        let effectiveCritical = critical || activeEvictionIsCritical
        activeEvictionIsCritical = effectiveCritical

        let task = Task<Void, Never> { @MainActor [weak self] in
            guard let self else { return }
            await self.runSerializedEviction(
                critical: effectiveCritical,
                excluding: protectedKey
            )
            if !Task.isCancelled {
                self.activeEvictionIsCritical = false
            }
        }
        serializedEvictionTask.withLock { existing in
            existing?.cancel()
            existing = task
        }
    }

    private func runSerializedEviction(critical: Bool, excluding protectedKey: ProfileTabKey?) async {
        var checkedProtected: Set<ObjectIdentifier> = []

        while !Task.isCancelled {
            let targetLimit = critical ? 0 : maxLiveTabs
            guard liveTabs.count > targetLimit else { break }

            guard let key = nextEvictionCandidate(
                critical: critical,
                excluding: protectedKey,
                skipping: checkedProtected
            ), let controller = liveTabs[key] else {
                break
            }

            if !controller.hasCommittedDocument {
                if canEvict(key, critical: critical, excluding: protectedKey) {
                    evictTab(key)
                } else {
                    checkedProtected.insert(ObjectIdentifier(controller))
                }
                continue
            }

            // Await the oldest eligible committed tab's WebKit playback state before
            // moving on to any newer candidate.
            let playing = await controller.refreshMediaPlaybackState()
            guard !Task.isCancelled else { return }

            // Recheck tab identity, budget, recency, and protection after awaiting.
            guard liveTabs[key] === controller else { continue }
            guard liveTabs.count > (critical ? 0 : maxLiveTabs) else { break }

            // If this tab became newer than another eligible candidate while awaiting,
            // restart selection from the oldest eligible tab.
            let currentOldest = nextEvictionCandidate(
                critical: critical,
                excluding: protectedKey,
                skipping: checkedProtected
            )
            guard currentOldest == key else { continue }

            if playing || !canEvict(key, critical: critical, excluding: protectedKey) {
                checkedProtected.insert(ObjectIdentifier(controller))
                continue
            }

            evictTab(key)
        }
    }

    private func canEvict(
        _ key: ProfileTabKey,
        critical: Bool,
        excluding protectedKey: ProfileTabKey?
    ) -> Bool {
        if key == protectedKey {
            return false
        }
        if visibleTabKeys.contains(key) {
            return false
        }
        guard let controller = liveTabs[key] else {
            return false
        }
        if controller.presentation.isAudible {
            return false
        }
        if !critical && monitoredFavoriteKeys.contains(key) {
            return false
        }
        return true
    }

    private func evictTab(_ key: ProfileTabKey) {
        guard let controller = liveTabs.removeValue(forKey: key) else {
            lruOrder.removeAll { $0 == key }
            return
        }
        var snapshot = controller.presentation
        snapshot.isLive = false
        snapshot.isLoading = false
        snapshot.estimatedProgress = 0
        cachedPresentations[key] = snapshot

        controller.onPresentationChange = nil
        controller.invalidate()
        for interceptor in navigationInterceptors {
            interceptor.webTabDidClose(profileID: key.profileID, itemId: key.itemId)
        }
        lruOrder.removeAll { $0 == key }
    }

    private func syncMetadata(
        for controller: WebTabController,
        item: ItemDTO,
        key: ProfileTabKey,
        excluding protectedKey: ProfileTabKey? = nil
    ) {
        let canonical = item.canonicalUrl.flatMap(URL.init(string:))
        controller.updateItemMetadata(canonicalURL: canonical, placement: item.placement)
        updateItemProtection(for: item, in: key.profileID, excluding: protectedKey)
    }

    private static func findItem(_ itemId: UInt64, in snapshot: SidebarSnapshotDTO) -> ItemDTO? {
        if let found = snapshot.temporary.first(where: { $0.id == itemId }) { return found }
        if let found = snapshot.pins.first(where: { $0.id == itemId }) { return found }
        if let found = snapshot.spacePins.first(where: { $0.id == itemId }) { return found }
        if let found = snapshot.favorites.first(where: { $0.id == itemId }) { return found }
        return nil
    }
}
