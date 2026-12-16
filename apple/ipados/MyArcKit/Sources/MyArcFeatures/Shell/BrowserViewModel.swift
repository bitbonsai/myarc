import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine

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

@MainActor
public final class BrowserViewModel: ObservableObject {
    public let registry: ProfileRegistry
    public let webPool: WebViewPool
    public let contentBlocker: ContentBlockerService
    public var onTriggerSyncNow: (@MainActor () async -> Void)?

    @Published public var isSidebarVisible = true
    @Published public var isSidebarPeeking = false
    @Published public var isCommandBarPresented = false
    @Published public var commandBarInitialQuery = ""
    @Published public var isLibraryPresented = false
    @Published public var isSettingsPresented = false
    @Published public var activeToast: ToastMessage?
    @Published public var activePeek: PeekSession?
    @Published public private(set) var lastClosedPeekURL: URL?
    public var peekSettings = PeekSettingsDTO()

    private var lastClosedPeekSourceItemId: UInt64?
    private var activePeekProfileID: UUID?
    private var lastClosedPeekProfileID: UUID?
    private var peekRouter: PeekNavigationRouter?

    public var activeSession: ProfileSession { registry.activeSession }
    public var windowId: UInt64 { activeSession.windowId }
    public var snapshot: SidebarSnapshotDTO { activeSession.sidebarSnapshot }
    public var selectedItem: ItemDTO? { snapshot.selectedItemId.flatMap(item) }
    public var activeTabController: WebTabController? {
        guard let id = snapshot.selectedItemId else { return nil }
        return webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: id)]
    }

    private var changes = Set<AnyCancellable>()

    public init(registry: ProfileRegistry, webPool: WebViewPool = WebViewPool()) {
        self.registry = registry
        self.webPool = webPool
        let blocker = ContentBlockerService()
        blocker.webPool = webPool
        blocker.sessionProvider = { [weak registry] id in try? registry?.session(for: id) }
        self.contentBlocker = blocker
        if !webPool.configurationCustomizers.contains(where: { $0 === blocker }) {
            webPool.configurationCustomizers.append(blocker)
        }
        webPool.objectWillChange.merge(with: registry.objectWillChange)
            .merge(with: contentBlocker.objectWillChange).sink { [weak self] in
                self?.objectWillChange.send()
            }.store(in: &changes)
        registry.$activeProfileID
            .compactMap { [weak registry] id in try? registry?.session(for: id) }
            .map { $0.$sidebarSnapshot }
            .switchToLatest()
            .sink { [weak self] _ in self?.objectWillChange.send() }
            .store(in: &changes)
        registry.$activeProfileID
            .dropFirst()
            .sink { [weak self] _ in self?.clearPeekStateForContextChange() }
            .store(in: &changes)
        ensurePeekRouterRegistered()
        hydrateSelection()
        prepareContentBlocker(for: activeSession)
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
        let id = selectedItem?.id
        webPool.setVisibleTabs(id.map { [$0] } ?? [], in: activeSession.id)
        if let id { webPool.liveTab(for: id, in: activeSession) }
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
        updateWorkspace {
            try activeSession.workspace.selectItemInItsSpace(windowId: windowId, itemId: itemId)
        }
    }

    public func resetItemToCanonical(_ itemId: UInt64) {
        guard let item = item(itemId), let raw = item.canonicalUrl, let url = URL(string: raw)
        else { return }
        if let tab = webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: itemId)] {
            tab.resetToCanonicalURL(url)
        } else {
            selectItem(itemId)
            webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: itemId)]?
                .resetToCanonicalURL(url)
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
            tab.load(url)
        } else {
            openURLInNewTab(url)
        }
    }

    public func closeItem(_ itemId: UInt64) {
        guard let item = item(itemId) else { return }
        let closed = updateWorkspace {
            try webPool.closeTabAndRecordUndo(item: item, in: activeSession)
        }
        if closed {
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
                try workspace.selectItem(windowId: windowId, itemId: peekId)
            } catch {
                for id in createdIds.reversed() {
                    try? workspace.liveTabClosed(itemId: id)
                }
                throw error
            }
        }
        if expanded {
            clearPeekStateForContextChange()
        }
        return expanded
    }

    public func toggleSidebar() {
        isSidebarPeeking = false
        isSidebarVisible.toggle()
    }

    public func switchSpace(to spaceId: UInt64, in profileID: UUID? = nil) {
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

    public func goBack() { activeTabController?.goBack() }
    public func goForward() { activeTabController?.goForward() }

    public func reloadOrStop() {
        guard let tab = activeTabController else { return }
        if tab.presentation.isLoading { tab.stopLoading() } else { tab.reload() }
    }

    public func showToast(_ text: String, isError: Bool = false) {
        activeToast = ToastMessage(text: text, isError: isError)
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
