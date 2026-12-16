import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage
import UIKit
import WebKit

/// The actions the rendered feed viewer can send over its tokenized fragment.
public enum FeedViewerCommand: Equatable, Sendable {
    case subscribe
    case unsubscribe
    case markAllRead
    case markRead(String)
    case markUnread(String)
    case setUnreadOnly(Bool)
    case copyURL
    case feedBack
    case refuseCookieBanners(Bool)
    case refresh

    public init?(fragment: String?, commandToken: String) {
        guard let raw = fragment, !commandToken.isEmpty else { return nil }
        var text = raw
        if text.hasPrefix("#") { text.removeFirst() }
        let prefix = "myarc-" + commandToken + "-"
        guard text.hasPrefix(prefix) else { return nil }
        let payload = String(text.dropFirst(prefix.count))
        switch payload {
        case "subscribe":
            self = .subscribe
        case "unsubscribe":
            self = .unsubscribe
        case "mark-all-read", "mark_all_read":
            self = .markAllRead
        case "copy-url":
            self = .copyURL
        case "feed-back":
            self = .feedBack
        case "refresh":
            self = .refresh
        case "only-unread:1":
            self = .setUnreadOnly(true)
        case "only-unread:0":
            self = .setUnreadOnly(false)
        case "refuse-cookies:1":
            self = .refuseCookieBanners(true)
        case "refuse-cookies:0":
            self = .refuseCookieBanners(false)
        default:
            if payload.hasPrefix("read:") {
                let rawID = String(payload.dropFirst("read:".count))
                let itemID = rawID.removingPercentEncoding ?? rawID
                guard !itemID.isEmpty else { return nil }
                self = .markRead(itemID)
            } else if payload.hasPrefix("unread:") {
                let rawID = String(payload.dropFirst("unread:".count))
                let itemID = rawID.removingPercentEncoding ?? rawID
                guard !itemID.isEmpty else { return nil }
                self = .markUnread(itemID)
            } else {
                return nil
            }
        }
    }
}

/// Intercepts top-level feed responses, renders them with the Rust viewer
/// bridge on a synthetic reserved origin, and routes tokenized viewer commands.
@MainActor
public final class FeedNavigationInterceptor: ObservableObject, WebTabNavigationIntercepting,
    @unchecked Sendable
{
    public static let viewerHost = "myarc-feed.invalid"
    public static let viewerBaseURL = URL(string: "https://\(viewerHost)/")!

    public let feedService: FeedService

    @Published public private(set) var discoveredFeeds: [ProfileTabKey: [DiscoveredFeedDTO]] = [:]

    public var sessionProvider: @MainActor (UUID) -> ProfileSession? = { _ in nil }
    public var activeSpaceIdProvider: @MainActor (UUID) -> UInt64? = { _ in nil }
    public var onOpenArticle: @MainActor (WebTabController, URL, Bool) -> Void = { _, _, _ in }
    public var onShowToast: @MainActor (String, Bool) -> Void = { _, _ in }

    private struct TabFeedState {
        var commandToken: String
        var feedURL: URL
        var feedTitle: String
        var feedDTO: FeedDTO?
        var awaitingViewerDocument: Bool
        var refreshTask: Task<Void, Never>?
    }

    private var tabStates: [ProfileTabKey: TabFeedState] = [:]
    private var passThrough: [ProfileTabKey: URL] = [:]
    private var navigationGenerations: [ProfileTabKey: UUID] = [:]

    public init(feedService: FeedService) {
        self.feedService = feedService
    }

    public static func verifyCommand(
        fragment: String?, commandToken: String
    ) -> FeedViewerCommand? {
        FeedViewerCommand(fragment: fragment, commandToken: commandToken)
    }

    public static func shouldInterceptFeedResponse(mimeType rawMime: String, url: URL) -> Bool {
        guard FeedService.isSafeHTTPURL(url) else { return false }
        let mime = normalizedMIME(rawMime)
        if mime == "text/html" || mime == "application/xhtml+xml" { return false }
        if isStrongFeedMIME(mime) || isSniffableFeedMIME(mime) { return true }
        if (mime.isEmpty || mime == "text/plain") && looksLikeFeedURL(url) { return true }
        return false
    }

    public func discoveredFeeds(for controller: WebTabController) -> [DiscoveredFeedDTO] {
        discoveredFeeds[Self.key(for: controller)] ?? []
    }

    public func isShowingFeed(_ controller: WebTabController) -> Bool {
        tabStates[Self.key(for: controller)] != nil
    }

    /// Call before a user-initiated address-bar navigation so a normal load is
    /// not mistaken for an article click inside the feed viewer.
    public func prepareForNormalNavigation(_ controller: WebTabController) {
        let key = Self.key(for: controller)
        tabStates[key]?.refreshTask?.cancel()
        tabStates.removeValue(forKey: key)
        passThrough.removeValue(forKey: key)
    }

    public func reloadFeed(_ controller: WebTabController) {
        let key = Self.key(for: controller)
        guard let state = tabStates[key] else { return }
        startFeedLoad(
            controller: controller, feedURL: state.feedURL,
            commandToken: Self.makeToken(), allowPassThrough: false)
    }

    public func webTabDidClose(profileID: UUID, itemId: UInt64) {
        let key = ProfileTabKey(profileID: profileID, itemId: itemId)
        tabStates[key]?.refreshTask?.cancel()
        tabStates.removeValue(forKey: key)
        passThrough.removeValue(forKey: key)
        navigationGenerations.removeValue(forKey: key)
        discoveredFeeds.removeValue(forKey: key)
    }

    // MARK: - Navigation decisions

    public func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationAction: WKNavigationAction
    ) -> WKNavigationActionPolicy? {
        let key = Self.key(for: controller)
        guard let url = navigationAction.request.url else { return nil }

        if FeedService.isSafeHTTPURL(url), let skip = passThrough[key],
            Self.sameURL(skip, url)
        {
            return nil
        }

        guard let state = tabStates[key] else { return nil }
        let targetMain = navigationAction.targetFrame?.isMainFrame == true
        let sourceMain = navigationAction.sourceFrame.isMainFrame

        if state.awaitingViewerDocument,
            url.absoluteString == "about:blank"
                || (url.scheme?.lowercased() == "https"
                    && url.host?.lowercased() == Self.viewerHost
                    && url.path == "/" && url.query == nil
                    && url.fragment(percentEncoded: true) == nil)
        {
            return nil
        }

        if url.host?.lowercased() == Self.viewerHost {
            // After commit, only tokenized commands may navigate to the
            // synthetic viewer origin; every other such navigation is cancelled.
            if url.scheme?.lowercased() == "https",
                url.path == "/", url.query == nil,
                targetMain && sourceMain,
                let fragment = url.fragment(percentEncoded: true),
                fragment.hasPrefix("myarc-") || fragment.hasPrefix("#myarc-"),
                !state.commandToken.isEmpty,
                let command = FeedViewerCommand(
                    fragment: fragment, commandToken: state.commandToken)
            {
                execute(command, controller: controller, state: state)
            }
            return .cancel
        }

        // While viewer mode is active, cancel non-HTTP(S) schemes outright.
        guard FeedService.isSafeHTTPURL(url) else { return .cancel }

        if targetMain {
            if Self.sameURL(url, state.feedURL) { return nil }
            handleArticleURL(url, controller: controller, state: state)
            return .cancel
        }
        // Popup / new-window style article links still route as articles.
        handleArticleURL(url, controller: controller, state: state)
        return .cancel
    }

    public func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationResponse: WKNavigationResponse
    ) -> WKNavigationResponsePolicy? {
        guard navigationResponse.isForMainFrame,
            let response = navigationResponse.response as? HTTPURLResponse,
            let url = response.url, FeedService.isSafeHTTPURL(url)
        else { return nil }

        let key = Self.key(for: controller)
        if let skip = passThrough[key], Self.sameURL(skip, url) {
            passThrough.removeValue(forKey: key)
            return nil
        }

        let rawMime = response.value(forHTTPHeaderField: "Content-Type") ?? response.mimeType ?? ""
        guard Self.shouldInterceptFeedResponse(mimeType: rawMime, url: url) else {
            return nil
        }
        let strongMime = Self.isStrongFeedMIME(Self.normalizedMIME(rawMime))
        startFeedLoad(
            controller: controller, feedURL: url, commandToken: Self.makeToken(),
            allowPassThrough: !strongMime)
        return .cancel
    }

    public func webTab(
        _ controller: WebTabController,
        handleNewWindow navigationAction: WKNavigationAction
    ) -> Bool {
        let key = Self.key(for: controller)
        guard let state = tabStates[key] else { return false }
        guard let url = navigationAction.request.url, FeedService.isSafeHTTPURL(url) else {
            return true
        }
        handleArticleURL(url, controller: controller, state: state)
        return true
    }

    public func webTab(_ controller: WebTabController, didCommit url: URL?) {
        let key = Self.key(for: controller)
        navigationGenerations[key] = UUID()
        passThrough.removeValue(forKey: key)
        guard let url else { return }
        let wasAwaitingViewerDocument = tabStates[key]?.awaitingViewerDocument == true
        if wasAwaitingViewerDocument {
            tabStates[key]?.awaitingViewerDocument = false
        }
        if url.host?.lowercased() == Self.viewerHost
            || (wasAwaitingViewerDocument && url.absoluteString == "about:blank")
        {
            return
        }
        if FeedService.isSafeHTTPURL(url) {
            tabStates[key]?.refreshTask?.cancel()
            tabStates.removeValue(forKey: key)
            discoveredFeeds.removeValue(forKey: key)
        }
    }

    public func webTab(_ controller: WebTabController, didFinish url: URL?) {
        guard let url = controller.webView.url ?? url,
            FeedService.isSafeHTTPURL(url),
            url.host?.lowercased() != Self.viewerHost
        else { return }
        let key = Self.key(for: controller)
        guard tabStates[key] == nil else { return }
        let generation = UUID()
        navigationGenerations[key] = generation
        let script = """
            const head = document.head;
            return head ? head.outerHTML : '';
            """
        Task { @MainActor [weak self, weak controller] in
            guard let self, let controller else { return }
            let html = (try? await controller.evaluateInPreviewWorld(script)) as? String ?? ""
            guard !Task.isCancelled, self.navigationGenerations[key] == generation,
                controller.webView.url == url
            else { return }
            let feeds =
                (try? FeedsEngine.discoverHTML(Data(html.utf8), pageUrl: url.absoluteString))
                ?? []
            if feeds.isEmpty {
                self.discoveredFeeds.removeValue(forKey: key)
            } else {
                self.discoveredFeeds[key] = feeds
            }
        }
    }

    // MARK: - Feed loading

    private func startFeedLoad(
        controller: WebTabController,
        feedURL: URL,
        commandToken: String,
        allowPassThrough: Bool
    ) {
        let key = Self.key(for: controller)
        tabStates[key]?.refreshTask?.cancel()
        tabStates[key] = TabFeedState(
            commandToken: commandToken,
            feedURL: feedURL,
            feedTitle: feedURL.host ?? "Feed",
            feedDTO: nil,
            awaitingViewerDocument: false,
            refreshTask: nil)
        discoveredFeeds.removeValue(forKey: key)

        guard let session = sessionProvider(controller.profileID) else {
            if allowPassThrough {
                passThroughAndLoad(controller: controller, key: key, feedURL: feedURL)
            } else {
                onShowToast("Workspace unavailable", true)
            }
            return
        }

        if feedService.isSubscribed(feedURL: feedURL, in: session),
            let cached = feedService.renderCachedIfAvailable(
                feedURL: feedURL, in: session, commandToken: commandToken)
        {
            tabStates[key]?.feedDTO = cached.feed
            tabStates[key]?.feedTitle = cached.feed.title
            loadViewerHTML(
                cached.html, controller: controller, key: key, feedURL: feedURL)
            let task = Task { @MainActor [weak self, weak controller] in
                guard let self, let controller else { return }
                await self.refreshFeedInBackground(
                    controller: controller, feedURL: feedURL,
                    commandToken: commandToken, shownHTML: cached.html)
            }
            tabStates[key]?.refreshTask = task
            return
        }

        let task = Task { @MainActor [weak self, weak controller] in
            guard let self, let controller else { return }
            await self.loadFeedFresh(
                controller: controller, feedURL: feedURL,
                commandToken: commandToken, allowPassThrough: allowPassThrough)
        }
        tabStates[key]?.refreshTask = task
    }

    private func loadFeedFresh(
        controller: WebTabController,
        feedURL: URL,
        commandToken: String,
        allowPassThrough: Bool
    ) async {
        let key = Self.key(for: controller)
        guard let session = sessionProvider(controller.profileID) else { return }
        do {
            let rendered = try await feedService.fetchAndRender(
                feedURL: feedURL, in: session, commandToken: commandToken)
            guard !Task.isCancelled, tabStates[key]?.commandToken == commandToken else { return }
            tabStates[key]?.feedDTO = rendered.feed
            tabStates[key]?.feedTitle = rendered.feed.title
            loadViewerHTML(
                rendered.html, controller: controller, key: key, feedURL: feedURL)
        } catch {
            guard !Task.isCancelled else { return }
            if allowPassThrough {
                passThroughAndLoad(controller: controller, key: key, feedURL: feedURL)
                return
            }
            if let fallback = feedService.renderCachedIfAvailable(
                feedURL: feedURL, in: session, commandToken: commandToken)
            {
                tabStates[key]?.feedDTO = fallback.feed
                tabStates[key]?.feedTitle = fallback.feed.title
                loadViewerHTML(
                    fallback.html, controller: controller, key: key, feedURL: feedURL)
            } else {
                onShowToast(error.localizedDescription, true)
            }
        }
    }

    private func refreshFeedInBackground(
        controller: WebTabController,
        feedURL: URL,
        commandToken: String,
        shownHTML: String
    ) async {
        let key = Self.key(for: controller)
        guard let session = sessionProvider(controller.profileID) else { return }
        guard
            let rendered = try? await feedService.fetchAndRender(
                feedURL: feedURL, in: session, commandToken: commandToken)
        else { return }
        guard !Task.isCancelled, tabStates[key]?.commandToken == commandToken else { return }
        tabStates[key]?.feedDTO = rendered.feed
        tabStates[key]?.feedTitle = rendered.feed.title
        if rendered.html != shownHTML {
            loadViewerHTML(
                rendered.html, controller: controller, key: key, feedURL: feedURL)
        }
    }

    private func loadViewerHTML(
        _ html: String, controller: WebTabController, key: ProfileTabKey,
        feedURL: URL? = nil
    ) {
        if let feedURL {
            controller.syntheticViewerURL = feedURL
        }
        tabStates[key]?.awaitingViewerDocument = true
        _ = controller.loadHTMLString(html, baseURL: Self.viewerBaseURL)
    }

    private func passThroughAndLoad(
        controller: WebTabController, key: ProfileTabKey, feedURL: URL
    ) {
        passThrough[key] = feedURL
        tabStates[key]?.refreshTask = nil
        tabStates.removeValue(forKey: key)
        controller.syntheticViewerURL = nil
        controller.load(feedURL)
    }

    // MARK: - Viewer commands

    private func handleArticleURL(
        _ url: URL,
        controller: WebTabController,
        state: TabFeedState
    ) {
        let session = sessionProvider(controller.profileID)
        let subscribed =
            session.map { feedService.isSubscribed(feedURL: state.feedURL, in: $0) } ?? false
        if subscribed, let session, let feed = state.feedDTO,
            let item = feed.items.first(where: { Self.itemLink($0.link, matches: url) })
        {
            _ = try? feedService.markItemRead(
                feedURL: state.feedURL, itemID: item.id, in: session)
        }
        onOpenArticle(controller, url, subscribed)
    }

    private func execute(
        _ command: FeedViewerCommand,
        controller: WebTabController,
        state: TabFeedState
    ) {
        let key = Self.key(for: controller)
        let feedURL = state.feedURL
        let session = sessionProvider(controller.profileID)

        switch command {
        case .subscribe:
            guard let session else { return }
            let spaceId =
                activeSpaceIdProvider(controller.profileID)
                ?? session.sidebarSnapshot.currentSpace.id
            let title =
                (state.feedDTO?.title.isEmpty == false ? state.feedDTO?.title : state.feedTitle)
                ?? feedURL.host ?? "Feed"
            let siteURL = state.feedDTO?.siteUrl.flatMap(URL.init(string:))
            do {
                try feedService.subscribe(
                    feedURL: feedURL, title: title, siteURL: siteURL, in: session,
                    spaceId: spaceId)
                tabStates[key]?.feedTitle = title
                onShowToast("Subscribed to \(title)", false)
            } catch {
                onShowToast(error.localizedDescription, true)
            }
        case .unsubscribe:
            guard let session else { return }
            do {
                try feedService.unsubscribe(feedURL: feedURL, in: session)
                onShowToast("Unsubscribed", false)
            } catch {
                onShowToast(error.localizedDescription, true)
            }
        case .markAllRead:
            guard let session else { return }
            _ = try? feedService.markAllRead(feedURL: feedURL, in: session)
        case .markRead(let itemID):
            guard let session else { return }
            _ = try? feedService.markItemRead(
                feedURL: feedURL, itemID: itemID, in: session)
        case .markUnread(let itemID):
            guard let session else { return }
            _ = try? feedService.markItemUnread(
                feedURL: feedURL, itemID: itemID, in: session)
        case .setUnreadOnly(let unreadOnly):
            guard let session else { return }
            _ = try? feedService.setUnreadOnly(
                feedURL: feedURL, unreadOnly: unreadOnly, in: session)
        case .copyURL:
            UIPasteboard.general.string = feedURL.absoluteString
            onShowToast("Feed URL copied", false)
        case .feedBack:
            controller.goBack()
        case .refuseCookieBanners(let refuse):
            feedService.setRefuseCookieBanners(refuse)
        case .refresh:
            startFeedLoad(
                controller: controller, feedURL: feedURL,
                commandToken: Self.makeToken(), allowPassThrough: false)
        }
    }

    // MARK: - Helpers

    private static func key(for controller: WebTabController) -> ProfileTabKey {
        ProfileTabKey(profileID: controller.profileID, itemId: controller.itemId)
    }

    private static func makeToken() -> String {
        var rng = SystemRandomNumberGenerator()
        var bytes = [UInt8](repeating: 0, count: 16)
        for index in bytes.indices {
            bytes[index] = UInt8.random(in: 0...255, using: &rng)
        }
        return bytes.map { String(format: "%02x", $0) }.joined()
    }

    private static func sameURL(_ lhs: URL, _ rhs: URL) -> Bool {
        lhs.absoluteString == rhs.absoluteString
    }

    private static func itemLink(_ link: String?, matches url: URL) -> Bool {
        guard let link, let candidate = URL(string: link) else { return false }
        return sameURL(candidate, url)
    }

    private static func normalizedMIME(_ rawMime: String) -> String {
        rawMime.split(separator: ";").first.map {
            String($0).trimmingCharacters(in: .whitespaces).lowercased()
        } ?? ""
    }

    private static func isStrongFeedMIME(_ mime: String) -> Bool {
        switch mime {
        case "application/rss+xml", "application/atom+xml", "application/rdf+xml",
            "text/rss+xml", "text/atom+xml", "application/feed+json":
            return true
        default:
            return false
        }
    }

    private static func isSniffableFeedMIME(_ mime: String) -> Bool {
        switch mime {
        case "application/xml", "text/xml", "application/json", "text/json",
            "application/x-rss+xml", "application/x-atom+xml":
            return true
        default:
            return false
        }
    }

    private static func looksLikeFeedURL(_ url: URL) -> Bool {
        let path = url.path.lowercased()
        let ext = url.pathExtension.lowercased()
        if ["xml", "json", "rss", "atom", "rdf"].contains(ext) { return true }
        return path.contains("/feed") || path.contains("/rss") || path.contains("/atom")
            || path.hasSuffix("/.rss") || path.hasSuffix("/.atom")
    }
}
