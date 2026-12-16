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

@MainActor
public final class BrowserViewModel: ObservableObject {
    public let registry: ProfileRegistry
    public let webPool: WebViewPool
    public var onTriggerSyncNow: (@MainActor () async -> Void)?

    @Published public var isSidebarVisible = true
    @Published public var isSidebarPeeking = false
    @Published public var isCommandBarPresented = false
    @Published public var commandBarInitialQuery = ""
    @Published public var isLibraryPresented = false
    @Published public var isSettingsPresented = false
    @Published public var activeToast: ToastMessage?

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
        webPool.objectWillChange.merge(with: registry.objectWillChange).sink { [weak self] in
            self?.objectWillChange.send()
        }.store(in: &changes)
        registry.$activeProfileID
            .compactMap { [weak registry] id in try? registry?.session(for: id) }
            .map { $0.$sidebarSnapshot }
            .switchToLatest()
            .sink { [weak self] _ in self?.objectWillChange.send() }
            .store(in: &changes)
        hydrateSelection()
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

    func updateWorkspace(_ change: () throws -> Void) {
        do {
            try change()
            try activeSession.refreshSnapshot()
            hydrateSelection()
            try activeSession.persistWorkspace()
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    public func selectItem(_ itemId: UInt64) {
        updateWorkspace {
            try activeSession.workspace.selectItemInItsSpace(windowId: windowId, itemId: itemId)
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
        updateWorkspace {
            try webPool.closeTabAndRecordUndo(item: item, in: activeSession)
        }
    }

    public func undoCloseTab() {
        guard !webPool.undoStack(for: activeSession.id).isEmpty else { return }
        updateWorkspace {
            _ = try webPool.undoClose(in: activeSession, windowId: windowId)
        }
    }

    public func toggleSidebar() {
        isSidebarPeeking = false
        isSidebarVisible.toggle()
    }

    public func switchSpace(to spaceId: UInt64, in profileID: UUID? = nil) {
        updateWorkspace {
            let target = try registry.session(for: profileID ?? activeSession.id)
            try target.workspace.selectSpace(windowId: target.windowId, spaceId: spaceId)
            if target.id != activeSession.id {
                _ = try registry.switchProfile(to: target.id)
            }
        }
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
