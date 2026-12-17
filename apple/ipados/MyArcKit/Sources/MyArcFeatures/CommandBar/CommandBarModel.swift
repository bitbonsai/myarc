import Combine
import Foundation
import MyArcCoreFFI
import MyArcWebEngine
import UIKit

public enum CommandBarMode: Equatable, Sendable {
    /// Cmd+T: empty input, Enter opens a new tab.
    case newTab
    /// Cmd+L: prefilled with the selected tab's URL, Enter navigates the active tab.
    case editCurrentURL
}

public enum MyArcSearchEngine: String, CaseIterable, Identifiable, Sendable {
    case startpage = "startpage"
    case duckDuckGo = "duckduckgo"
    case google
    case kagi
    case brave
    case ecosia

    public static let defaultsKey = "myarc.searchEngine"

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

    public static func current(defaults: UserDefaults = .standard) -> MyArcSearchEngine {
        let raw = defaults.string(forKey: defaultsKey)
            ?? defaults.string(forKey: "myarc.defaultSearchEngine")
        let normalized = (raw ?? "")
            .lowercased()
            .filter { $0.isLetter || $0.isNumber }
        switch normalized {
        case "startpage": return .startpage
        case "google": return .google
        case "kagi": return .kagi
        case "brave", "bravesearch": return .brave
        case "ecosia": return .ecosia
        case "duckduckgo", "ddg": return .duckDuckGo
        default: return .startpage
        }
    }

    public func searchURL(for query: String) -> URL? {
        guard let encoded = query.addingPercentEncoding(withAllowedCharacters: .alphanumerics) else {
            return nil
        }
        return URL(string: searchTemplate.replacingOccurrences(of: "%s", with: encoded))
    }
}

public enum CommandBarResultItem: Identifiable, Equatable, Sendable {
    case navigateURL(url: URL, label: String)
    case searchWeb(query: String, engineName: String)
    case switchToTab(item: ItemDTO, spaceName: String, isLive: Bool)
    case action(CommandBarActionDTO)

    public var id: String {
        switch self {
        case .navigateURL(let url, _): return "url:\(url.absoluteString)"
        case .searchWeb(let query, let engine): return "search:\(engine):\(query)"
        case .switchToTab(let item, _, _): return "tab:\(item.id)"
        case .action(let action):
            return "action:\(action.action):\(action.command ?? ""):\(action.spaceId ?? 0):\(action.title)"
        }
    }

    public var title: String {
        switch self {
        case .navigateURL(_, let label):
            return label
        case .searchWeb(let query, _):
            return "Search for “\(query)”"
        case .switchToTab(let item, _, _):
            return Self.displayTitle(for: item)
        case .action(let action):
            return action.title
        }
    }

    public var subtitle: String {
        switch self {
        case .navigateURL(let url, _):
            return url.absoluteString
        case .searchWeb(_, let engineName):
            return "Search with \(engineName)"
        case .switchToTab(let item, let spaceName, let isLive):
            let host = item.canonicalUrl.flatMap(URL.init(string:))?.host
            let details = [spaceName, isLive ? "Open" : nil, host].compactMap { $0 }
            return details.joined(separator: " · ")
        case .action(let action):
            return action.action == "run" ? "Command" : "Action"
        }
    }

    public var shortcut: String? {
        guard case .action(let action) = self, !action.shortcut.isEmpty else { return nil }
        return action.shortcut
    }

    public var symbolName: String {
        switch self {
        case .navigateURL: return "globe"
        case .searchWeb: return "magnifyingglass"
        case .switchToTab(let item, _, _):
            switch item.placement {
            case .favorite: return "star.fill"
            case .pin: return "pin.fill"
            case .temporary: return "macwindow"
            }
        case .action(let action):
            switch action.action {
            case "pinTab", "unpinTab": return "pin"
            case "archiveTab": return "xmark"
            case "copyUrl": return "doc.on.doc"
            case "splitView", "splitTop", "splitLeft", "splitRight", "splitBottom", "expandSplit":
                return "rectangle.split.2x1"
            case "switchSpace": return "square.grid.2x2"
            case "run":
                switch action.command {
                case "toggleSidebar": return "sidebar.left"
                case "reload": return "arrow.clockwise"
                case "back": return "chevron.left"
                case "forward": return "chevron.right"
                case "settings": return "gearshape"
                case "openLibrary": return "books.vertical"
                case "reopenTab": return "arrow.uturn.backward"
                default: return "command"
                }
            default: return "command"
            }
        }
    }

    /// Lucide glyph for the result row, matching the sidebar and desktop command bar.
    public var lucideGlyph: LucideGlyph {
        switch self {
        case .navigateURL: return .globe
        case .searchWeb: return .search
        case .switchToTab(let item, _, _):
            switch item.placement {
            case .favorite: return .star
            case .pin: return .pin
            case .temporary: return .appWindow
            }
        case .action(let action):
            switch action.action {
            case "pinTab", "unpinTab": return .pin
            case "archiveTab": return .archive
            case "copyUrl": return .copy
            case "splitView", "splitTop", "splitLeft", "splitRight", "splitBottom", "expandSplit":
                return .columns2
            case "switchSpace": return .layoutGrid
            case "run":
                switch action.command {
                case "toggleSidebar": return .panelLeft
                case "reload": return .rotateCw
                case "back": return .chevronLeft
                case "forward": return .chevronRight
                case "settings": return .settings
                case "openLibrary": return .folderOpen
                case "reopenTab": return .undo2
                default: return .command
                }
            default: return .command
            }
        }
    }

    static func displayTitle(for item: ItemDTO) -> String {
        if !item.name.isEmpty { return item.name }
        if !item.title.isEmpty { return item.title }
        if let host = item.canonicalUrl.flatMap(URL.init(string:))?.host, !host.isEmpty {
            return host
        }
        return "New Tab"
    }
}

@MainActor
public final class CommandBarModel: ObservableObject {
    public let mode: CommandBarMode
    private let browser: BrowserViewModel

    @Published public var query: String {
        didSet {
            if query != oldValue { refresh() }
        }
    }
    @Published public private(set) var results: [CommandBarResultItem] = []
    @Published public var highlightedIndex: Int?

    public init(mode: CommandBarMode, query: String = "", browser: BrowserViewModel) {
        self.mode = mode
        self.browser = browser
        self.query = query
        refresh()
    }

    public var hintedText: String? {
        query.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            ? "Type a URL, search, or / for commands" : nil
    }

    public var highlightedResult: CommandBarResultItem? {
        guard let index = highlightedIndex, results.indices.contains(index) else { return nil }
        return results[index]
    }

    public func refresh() {
        results = Self.results(query: query, mode: mode, browser: browser)
        let isEmptyNewTab = mode == .newTab
            && query.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        if isEmptyNewTab || results.isEmpty {
            highlightedIndex = nil
        } else {
            highlightedIndex = 0
        }
    }

    public func moveHighlight(by delta: Int) {
        guard !results.isEmpty else {
            highlightedIndex = nil
            return
        }
        let count = results.count
        guard let current = highlightedIndex else {
            highlightedIndex = delta >= 0 ? 0 : count - 1
            return
        }
        let next = (current + delta) % count
        highlightedIndex = next < 0 ? next + count : next
    }

    public func setHighlighted(_ index: Int) {
        guard results.indices.contains(index) else { return }
        highlightedIndex = index
    }

    public func executeHighlighted() {
        guard let result = highlightedResult else { return }
        execute(result)
    }

    public func execute(_ result: CommandBarResultItem) {
        defer { browser.closeCommandBar() }
        switch result {
        case .navigateURL(let url, _):
            navigate(to: url)
        case .searchWeb(let query, _):
            guard let url = MyArcSearchEngine.current().searchURL(for: query) else { return }
            navigate(to: url)
        case .switchToTab(let item, _, _):
            browser.revealItem(item.id)
        case .action(let action):
            perform(action)
        }
    }

    private func navigate(to url: URL) {
        if mode == .editCurrentURL, browser.activeTabController != nil {
            browser.navigateSelectedOrNewTab(to: url)
        } else {
            browser.openURLInNewTab(url)
        }
    }

    private func perform(_ action: CommandBarActionDTO) {
        switch action.action {
        case "pinTab":
            if let item = browser.selectedItem { browser.pinTodayToSpace(item) }
        case "unpinTab":
            if let item = browser.selectedItem { browser.unsavePinToToday(item) }
        case "archiveTab":
            if let id = browser.selectedItem?.id { browser.closeItem(id) }
        case "copyUrl":
            browser.copyCurrentURL()
        case "favoriteTab":
            if let item = browser.selectedItem { browser.addToFavorites(item) }
        case "splitView":
            browser.openNewTabInSplit()
        case "expandSplit":
            browser.toggleExpandFocusedSplit()
        case "switchSpace":
            if let spaceId = action.spaceId { browser.switchSpace(to: spaceId) }
        case "resetTab":
            if let item = browser.selectedItem { browser.resetToSavedURL(item) }
        case "replacePinnedUrl":
            if let item = browser.selectedItem { browser.replacePinnedURLWithCurrent(item) }
        case "togglePinsCollapsed":
            browser.setPinsCollapsed(!browser.snapshot.pinsCollapsed)
        case "run":
            if let command = action.command { perform(command: command) }
        default:
            break
        }
    }

    private func perform(command: String) {
        switch command {
        case "nextSpace": browser.cycleSpace(forward: true)
        case "previousSpace": browser.cycleSpace(forward: false)
        case "duplicateTab":
            if let item = browser.selectedItem { browser.duplicateTab(item) }
        case "reopenTab": browser.undoCloseTab()
        case "reload": browser.reloadOrStop()
        case "back": browser.goBack()
        case "forward": browser.goForward()
        case "toggleSidebar": browser.toggleSidebar()
        case "settings", "siteSearchSettings": browser.isSettingsPresented = true
        case "openLibrary": browser.isLibraryPresented = true
        case "copyUrl": browser.copyCurrentURL()
        case "copyUrlMarkdown":
            if let url = browser.currentPageURL() {
                let title = browser.activeTabController?.presentation.title ?? ""
                browser.copyToPasteboard("[\(title)](\(url.absoluteString))")
            }
        case "copyUrlQuote":
            if let url = browser.currentPageURL() {
                let title = browser.activeTabController?.presentation.title ?? ""
                browser.copyToPasteboard("> \(title)\n\(url.absoluteString)")
            }
        case "collapseAllFolders":
            for folder in browser.snapshot.folders where folder.open {
                browser.setFolderOpen(folder.id, open: false)
            }
        case "privacyPolicy":
            if let url = URL(string: "https://myarc.dev/privacy") { browser.openURLInNewTab(url) }
        case "releaseNotes":
            if let url = URL(string: "https://myarc.dev/changelog") { browser.openURLInNewTab(url) }
        case "reportBug":
            if let url = URL(string: "https://github.com/bitbonsai/myarc/issues") {
                browser.openURLInNewTab(url)
            }
        case "removeSplitView":
            if let selected = browser.selectedItem, let split = browser.activeSplit,
                split.contains(selected.id)
            {
                _ = browser.separateSplit(for: selected.id)
            } else if let split = browser.activeSplit {
                _ = browser.separateSplit(for: split)
            }
        default:
            break
        }
    }
}

public extension CommandBarModel {
    static let supportedActions: Set<String> = [
        "pinTab", "unpinTab", "archiveTab", "copyUrl", "favoriteTab",
        "splitView", "expandSplit", "switchSpace", "resetTab", "replacePinnedUrl",
        "togglePinsCollapsed",
    ]

    static let supportedCommands: Set<String> = [
        "nextSpace", "previousSpace", "duplicateTab", "reopenTab", "reload", "back", "forward",
        "toggleSidebar", "settings", "siteSearchSettings", "openLibrary", "copyUrl",
        "copyUrlMarkdown", "copyUrlQuote", "collapseAllFolders", "privacyPolicy",
        "releaseNotes", "reportBug", "removeSplitView",
    ]

    static func results(
        query: String, mode: CommandBarMode, browser: BrowserViewModel
    ) -> [CommandBarResultItem] {
        let trimmed = query.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.isEmpty {
            if mode == .newTab {
                let quick = quickActionResults(browser: browser)
                let recents = emptyQueryResults(browser: browser)
                if !quick.isEmpty {
                    return Array(quick.prefix(5)) + Array(recents.prefix(2))
                }
            }
            return emptyQueryResults(browser: browser)
        }
        if trimmed.hasPrefix("/") {
            return actionResults(query: query, browser: browser)
        }
        var results: [CommandBarResultItem] = []
        results.append(contentsOf: actionResults(query: query, browser: browser))
        let direct = directURL(for: trimmed)
        if let direct {
            let label = direct.host?.isEmpty == false ? direct.host! : direct.absoluteString
            results.append(.navigateURL(url: direct, label: label))
        }
        results.append(contentsOf: tabResults(query: trimmed, browser: browser))
        if direct == nil {
            let engine = MyArcSearchEngine.current()
            results.append(.searchWeb(query: trimmed, engineName: engine.displayName))
        }
        return results
    }

    private static func quickActionResults(browser: BrowserViewModel) -> [CommandBarResultItem] {
        let all = actionResults(query: "/", browser: browser)
        let preferredActions: Set<String> = [
            "pinTab", "unpinTab", "archiveTab", "copyUrl", "favoriteTab", "splitView",
            "expandSplit", "resetTab", "replacePinnedUrl", "togglePinsCollapsed", "switchSpace",
        ]
        let preferredCommands: Set<String> = [
            "toggleSidebar", "openLibrary", "nextSpace", "previousSpace", "reopenTab",
            "reload", "back", "forward", "settings", "siteSearchSettings",
        ]
        let preferred = all.filter { item in
            guard case .action(let action) = item else { return false }
            if action.action == "run" {
                return preferredCommands.contains(action.command ?? "")
            }
            return preferredActions.contains(action.action)
        }
        let remaining = all.filter { !preferred.contains($0) }
        return Array((preferred + remaining).prefix(5))
    }

    private static func emptyQueryResults(browser: BrowserViewModel) -> [CommandBarResultItem] {
        var seen = Set<UInt64>()
        var results: [CommandBarResultItem] = []
        func append(_ item: ItemDTO) {
            guard results.count < 5, seen.insert(item.id).inserted else { return }
            let spaceName = browser.spaceName(for: item)
            let isLive = browser.webPool.isTabLive(itemId: item.id, profileID: browser.activeSession.id)
            results.append(.switchToTab(item: item, spaceName: spaceName, isLive: isLive))
        }
        for id in browser.recentTabIds() {
            if let item = browser.item(id) { append(item) }
        }
        for item in browser.snapshot.favorites { append(item) }
        for item in browser.snapshot.pins { append(item) }
        return results
    }

    private static func actionResults(
        query: String, browser: BrowserViewModel
    ) -> [CommandBarResultItem] {
        let snapshot = browser.snapshot
        let selected = browser.selectedItem
        let selectedKind: SelectedDTO
        switch selected?.placement {
        case .temporary: selectedKind = .today
        case .pin: selectedKind = .pin
        case .favorite: selectedKind = .favorite
        case nil: selectedKind = .nothing
        }
        let presentation = selected.flatMap {
            browser.webPool.liveTabs[ProfileTabKey(profileID: browser.activeSession.id, itemId: $0.id)]?
                .presentation
        }
        let liveURL = presentation?.currentURL ?? browser.activeTabController?.presentation.currentURL
        let canonicalURL = selected?.canonicalUrl.flatMap(URL.init(string:))
        let navigatedAway: Bool = {
            guard let liveURL, let canonicalURL else { return false }
            return !WebTabController.urlsMatchCanonical(live: liveURL, canonical: canonicalURL)
        }()
        let context = CommandBarContextDTO(
            selected: selectedKind,
            hasPage: browser.activeTabController != nil,
            inSplit: browser.activeSplit != nil,
            navigatedAway: navigatedAway,
            pinsCollapsed: snapshot.pinsCollapsed,
            dark: UITraitCollection.current.userInterfaceStyle == .dark
        )
        let spaces = snapshot.spaces.map { SpaceNameDTO(id: $0.id, name: $0.name) }
        guard
            let actions = try? WorkspaceEngine.commandBarActions(
                query: query,
                context: context,
                spaces: spaces,
                currentSpaceId: snapshot.currentSpace.id
            )
        else { return [] }
        return actions
            .filter { isSupported($0) }
            .map { .action($0) }
    }

    private static func isSupported(_ action: CommandBarActionDTO) -> Bool {
        if action.action == "run" {
            guard let command = action.command else { return false }
            return supportedCommands.contains(command)
        }
        return supportedActions.contains(action.action)
    }

    private static func tabResults(
        query: String, browser: BrowserViewModel
    ) -> [CommandBarResultItem] {
        let snapshot = browser.snapshot
        var items: [ItemDTO] = []
        var seen = Set<UInt64>()
        for list in [snapshot.temporary, snapshot.pins, snapshot.favorites, snapshot.spacePins] {
            for item in list where seen.insert(item.id).inserted {
                items.append(item)
            }
        }
        let needle = query.lowercased()
        var results: [CommandBarResultItem] = []
        for item in items {
            var haystacks = [item.name, item.title, item.canonicalUrl ?? ""]
            let presentation = browser.webPool.presentation(for: item, in: browser.activeSession.id)
            haystacks.append(presentation.title)
            if let url = presentation.currentURL { haystacks.append(url.absoluteString) }
            guard haystacks.contains(where: { $0.lowercased().contains(needle) }) else { continue }
            let spaceName = browser.spaceName(for: item)
            let isLive = browser.webPool.isTabLive(itemId: item.id, profileID: browser.activeSession.id)
            results.append(.switchToTab(item: item, spaceName: spaceName, isLive: isLive))
        }
        return results
    }

    private static func directURL(for input: String) -> URL? {
        guard !input.contains(where: \.isWhitespace) else { return nil }
        func isValidWebURL(_ url: URL) -> Bool {
            guard let scheme = url.scheme?.lowercased(), scheme == "http" || scheme == "https",
                let host = url.host, !host.isEmpty, !host.hasPrefix("."), !host.hasSuffix("."),
                !host.contains(".."), url.user == nil, url.password == nil
            else { return false }
            return url.port.map { (1...65535).contains($0) } ?? true
        }
        if let url = URL(string: input), isValidWebURL(url) {
            return url
        }
        if let colon = input.firstIndex(of: ":") {
            let prefix = input[..<colon].lowercased()
            if ["javascript", "data", "vbscript", "file", "blob", "about", "mailto", "ftp"]
                .contains(prefix)
            {
                return nil
            }
        }
        guard let url = URL(string: "https://" + input), isValidWebURL(url),
            let host = url.host, host.contains(".") || host == "localhost" || host.contains(":")
        else { return nil }
        return url
    }

    static func tabItem(for id: UInt64, browser: BrowserViewModel) -> ItemDTO? {
        browser.item(id)
    }
}
