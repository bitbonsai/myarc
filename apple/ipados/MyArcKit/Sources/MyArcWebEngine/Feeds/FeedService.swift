import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage

public enum FeedServiceError: LocalizedError, Equatable, Sendable {
    case invalidFeedURL
    case invalidResponse
    case invalidRedirect
    case httpStatus(Int)
    case tooLarge
    case notAFeed
    case cacheMiss

    public var errorDescription: String? {
        switch self {
        case .invalidFeedURL:
            return "Feed addresses must be valid http:// or https:// URLs."
        case .invalidResponse:
            return "The feed server returned an invalid response."
        case .invalidRedirect:
            return "The feed server redirected to an unsupported address."
        case .httpStatus(let status):
            return "The feed server returned HTTP \(status)."
        case .tooLarge:
            return "The feed is larger than the 4 MB limit."
        case .notAFeed:
            return "This page is not a supported RSS, Atom, or JSON Feed."
        case .cacheMiss:
            return "No cached copy of this feed is available."
        }
    }
}

/// Validates a fetch or navigation target the same way the feed viewer and
/// browser shell do. Rejects non-HTTP(S), credentials, empty hosts and bad ports.
private final class FeedRedirectDelegate: NSObject, URLSessionTaskDelegate, @unchecked Sendable {
    static let maxRedirects = 5

    private let lock = NSLock()
    private var redirectCount = 0

    func urlSession(
        _ session: URLSession,
        task: URLSessionTask,
        willPerformHTTPRedirection response: HTTPURLResponse,
        newRequest request: URLRequest,
        completionHandler: @escaping (URLRequest?) -> Void
    ) {
        guard FeedService.isSafeHTTPURL(request.url) else {
            completionHandler(nil)
            return
        }
        lock.lock()
        redirectCount += 1
        let allowed = redirectCount <= Self.maxRedirects
        lock.unlock()
        completionHandler(allowed ? request : nil)
    }
}

/// Profile-scoped feed fetching, caching, rendering, background refresh, OPML
/// import/export and unread-count publishing.
@MainActor
public final class FeedService: ObservableObject {
    public static let maxFeedBytes = 4 * 1024 * 1024
    public static let refuseCookieBannersKey = "myarc.feeds.refuseCookieBanners"

    @Published public private(set) var unreadCountsByURL: [String: UInt32] = [:]

    public var refuseCookieBanners: Bool {
        didSet {
            UserDefaults.standard.set(refuseCookieBanners, forKey: Self.refuseCookieBannersKey)
        }
    }

    private struct Validator {
        var etag: String?
        var lastModified: String?
    }

    private struct WorkspaceFolder {
        let id: UInt64
        let spaceId: UInt64
        let parentId: UInt64?
        let name: String
        let items: [UInt64]
    }

    private struct WorkspacePin {
        let id: UInt64
        let spaceId: UInt64
        let canonicalUrl: String?
    }

    private struct WorkspaceLayout {
        let folders: [WorkspaceFolder]
        let pins: [WorkspacePin]
    }

    private let cacheRoot: URL?
    private let urlSession: URLSession
    private var validatorsByProfile: [UUID: [String: Validator]] = [:]
    private var unreadCountsByProfile: [UUID: [String: UInt32]] = [:]
    private var activeProfileID: UUID?

    public init(cacheRoot: URL? = nil, urlSession: URLSession? = nil) {
        self.cacheRoot = cacheRoot
        let defaults = UserDefaults.standard
        if defaults.object(forKey: Self.refuseCookieBannersKey) == nil {
            self.refuseCookieBanners = true
        } else {
            self.refuseCookieBanners = defaults.bool(forKey: Self.refuseCookieBannersKey)
        }
        if let urlSession {
            self.urlSession = urlSession
        } else {
            let configuration = URLSessionConfiguration.ephemeral
            configuration.timeoutIntervalForRequest = 15
            configuration.timeoutIntervalForResource = 15
            configuration.requestCachePolicy = .reloadIgnoringLocalCacheData
            configuration.httpCookieAcceptPolicy = .never
            configuration.httpShouldSetCookies = false
            self.urlSession = URLSession(configuration: configuration)
        }
    }

    public nonisolated static func isSafeHTTPURL(_ url: URL?) -> Bool {
        guard let url,
            let scheme = url.scheme?.lowercased(), scheme == "http" || scheme == "https",
            let host = url.host, !host.isEmpty, !host.hasPrefix("."), !host.hasSuffix("."),
            !host.contains(".."), url.user == nil, url.password == nil
        else { return false }
        let raw = url.absoluteString
        if raw.unicodeScalars.contains(where: { $0.value < 0x20 || $0.value == 0x7f }) {
            return false
        }
        return url.port.map { (1...65535).contains($0) } ?? true
    }

    public func setRefuseCookieBanners(_ enabled: Bool) {
        refuseCookieBanners = enabled
    }

    // MARK: - Profile state & unread counts

    public func activateProfile(_ profileID: UUID) {
        activeProfileID = profileID
        let counts = unreadCountsByProfile[profileID] ?? [:]
        if counts != unreadCountsByURL {
            unreadCountsByURL = counts
        }
    }

    public func refreshUnreadCounts(in session: ProfileSession) {
        guard let subscriptions = try? session.feeds.listSubscriptions() else { return }
        let next = Dictionary(
            uniqueKeysWithValues: subscriptions.map { ($0.feedUrl, $0.unreadCount) })
        unreadCountsByProfile[session.id] = next
        if activeProfileID == nil {
            activeProfileID = session.id
        }
        if activeProfileID == session.id && next != unreadCountsByURL {
            unreadCountsByURL = next
        }
    }

    public func unreadCount(for feedURL: String) -> UInt32 {
        if let exact = unreadCountsByURL[feedURL] { return exact }
        let target = Self.canonicalKey(feedURL)
        for (url, count) in unreadCountsByURL where Self.canonicalKey(url) == target {
            return count
        }
        return 0
    }

    public func isSubscribed(feedURL: URL, in session: ProfileSession) -> Bool {
        subscription(for: feedURL, in: session) != nil
    }

    // MARK: - Fetch & render

    public func fetchAndRender(
        feedURL: URL,
        in session: ProfileSession,
        commandToken: String
    ) async throws -> (feed: FeedDTO, html: String) {
        guard Self.isSafeHTTPURL(feedURL) else { throw FeedServiceError.invalidFeedURL }
        let urlString = feedURL.absoluteString
        let key = Self.canonicalKey(urlString)
        let feedCache = cache(for: session)
        let cached = feedCache.cachedBytes(for: urlString)
        let priorValidator = validator(for: urlString, in: session)
        let canUseConditional = cached != nil && priorValidator != nil

        var (data, http) = try await downloadFeed(
            feedURL: feedURL,
            validator: canUseConditional ? priorValidator : nil)

        if http.statusCode == 304 && cached == nil {
            // A server must not answer 304 without a conditional request, but
            // recover with one unconditional GET instead of failing forever.
            (data, http) = try await downloadFeed(feedURL: feedURL, validator: nil)
        }

        if http.statusCode == 304 || (200..<300).contains(http.statusCode) {
            updateValidator(profileID: session.id, key: key, response: http)
        }

        if http.statusCode == 304 {
            guard let cached else { throw FeedServiceError.cacheMiss }
            let rendered = try renderWithoutRecording(
                cached, requestURL: urlString, in: session, commandToken: commandToken)
            return (rendered.feed, rendered.html)
        }
        guard (200..<300).contains(http.statusCode) else {
            throw FeedServiceError.httpStatus(http.statusCode)
        }

        let contentType =
            http.value(forHTTPHeaderField: "Content-Type") ?? http.mimeType ?? ""
        guard
            try FeedsEngine.looksLikeFeed(
                contentType: contentType, prefix: Data(data.prefix(4096))) != nil
        else {
            throw FeedServiceError.notAFeed
        }

        if let cached, cached == data {
            let rendered = try renderWithoutRecording(
                data, requestURL: urlString, in: session, commandToken: commandToken)
            return (rendered.feed, rendered.html)
        }

        // Parse first so malformed responses never overwrite last-known-good
        // cache. Then write cache before persisting feeds or publishing counts.
        let rendered = try session.feeds.parseAndRender(
            data, requestUrl: urlString, options: renderOptions(commandToken),
            nowSecs: Self.nowSecs())
        _ = feedCache.storeBytes(data, for: urlString)
        if rendered.unreadCount != nil {
            try session.persistFeeds()
            refreshUnreadCounts(in: session)
        }
        return (rendered.feed, rendered.html)
    }

    public func renderCachedIfAvailable(
        feedURL: URL,
        in session: ProfileSession,
        commandToken: String
    ) -> (feed: FeedDTO, html: String)? {
        let urlString = feedURL.absoluteString
        guard let data = cache(for: session).cachedBytes(for: urlString) else { return nil }
        guard
            let rendered = try? renderWithoutRecording(
                data, requestURL: urlString, in: session, commandToken: commandToken)
        else { return nil }
        return (rendered.feed, rendered.html)
    }

    public func refreshSubscribedFeeds(in session: ProfileSession) async {
        let subscriptions = (try? session.feeds.listSubscriptions()) ?? []
        for subscription in subscriptions {
            guard !Task.isCancelled, let url = URL(string: subscription.feedUrl) else { continue }
            _ = try? await fetchAndRender(feedURL: url, in: session, commandToken: "")
        }
    }

    // MARK: - Subscriptions

    public func subscribe(
        feedURL: URL,
        title: String,
        siteURL: URL?,
        in session: ProfileSession,
        spaceId: UInt64
    ) throws {
        let urlString = feedURL.absoluteString
        let trimmedTitle = title.trimmingCharacters(in: .whitespacesAndNewlines)
        let resolvedTitle =
            trimmedTitle.isEmpty ? (feedURL.host ?? "Feed") : trimmedTitle
        _ = try session.feeds.subscribe(
            feedUrl: urlString, title: resolvedTitle, siteUrl: siteURL?.absoluteString,
            spaceId: spaceId)
        try session.persistFeeds()
        try ensureFeedPin(
            feedURL: feedURL, title: resolvedTitle, in: session, spaceId: spaceId)

        if let cached = cache(for: session).cachedBytes(for: urlString) {
            _ = try? session.feeds.parseAndRender(
                cached, requestUrl: urlString, options: renderOptions(""),
                nowSecs: Self.nowSecs())
            try? session.persistFeeds()
        }
        refreshUnreadCounts(in: session)
    }

    public func unsubscribe(feedURL: URL, in session: ProfileSession) throws {
        let urlString = feedURL.absoluteString
        let removed = try session.feeds.unsubscribeByUrl(feedUrl: urlString)
        guard removed else { return }
        try session.persistFeeds()
        try unpinFeed(feedURL: feedURL, in: session)
        refreshUnreadCounts(in: session)
    }

    @discardableResult
    public func markItemRead(
        feedURL: URL, itemID: String, in session: ProfileSession
    ) throws -> Bool {
        let changed = try session.feeds.markItemRead(
            feedUrl: feedURL.absoluteString, itemId: itemID)
        if changed {
            try session.persistFeeds()
            refreshUnreadCounts(in: session)
        }
        return changed
    }

    @discardableResult
    public func markItemUnread(
        feedURL: URL, itemID: String, in session: ProfileSession
    ) throws -> Bool {
        let changed = try session.feeds.markItemUnread(
            feedUrl: feedURL.absoluteString, itemId: itemID)
        if changed {
            try session.persistFeeds()
            refreshUnreadCounts(in: session)
        }
        return changed
    }

    @discardableResult
    public func markAllRead(feedURL: URL, in session: ProfileSession) throws -> Bool {
        let changed = try session.feeds.markAllReadByUrl(feedUrl: feedURL.absoluteString)
        if changed {
            try session.persistFeeds()
            refreshUnreadCounts(in: session)
        }
        return changed
    }

    @discardableResult
    public func setUnreadOnly(
        feedURL: URL, unreadOnly: Bool, in session: ProfileSession
    ) throws -> Bool {
        let changed = try session.feeds.setUnreadOnlyByUrl(
            feedUrl: feedURL.absoluteString, unreadOnly: unreadOnly)
        if changed { try session.persistFeeds() }
        return changed
    }

    // MARK: - OPML

    public func importOPML(
        _ data: Data, in session: ProfileSession, spaceId: UInt64
    ) throws -> Int {
        let entries = try FeedsEngine.parseOPML(data)
        var imported = 0
        for entry in entries {
            let siteURL = entry.siteUrl.flatMap(URL.init(string:))
            _ = try session.feeds.subscribe(
                feedUrl: entry.feedUrl, title: entry.title, siteUrl: siteURL?.absoluteString,
                spaceId: spaceId)
            try session.persistFeeds()
            if let feedURL = URL(string: entry.feedUrl) {
                try ensureFeedPin(
                    feedURL: feedURL, title: entry.title, in: session, spaceId: spaceId)
            }
            imported += 1
        }
        if imported > 0 {
            try session.refreshSnapshot()
        }
        refreshUnreadCounts(in: session)
        return imported
    }

    public func exportOPML(from session: ProfileSession) throws -> Data {
        Data(try session.feeds.exportOPML().utf8)
    }

    // MARK: - Download/render helpers

    private func downloadFeed(
        feedURL: URL,
        validator: Validator?
    ) async throws -> (data: Data, response: HTTPURLResponse) {
        guard Self.isSafeHTTPURL(feedURL) else { throw FeedServiceError.invalidFeedURL }
        var request = URLRequest(url: feedURL)
        request.httpMethod = "GET"
        request.timeoutInterval = 15
        request.setValue(
            "application/rss+xml, application/atom+xml, application/feed+json, "
                + "application/xml;q=0.9, text/xml;q=0.9, */*;q=0.8",
            forHTTPHeaderField: "Accept")
        if let etag = validator?.etag {
            request.setValue(etag, forHTTPHeaderField: "If-None-Match")
        }
        if let lastModified = validator?.lastModified {
            request.setValue(lastModified, forHTTPHeaderField: "If-Modified-Since")
        }

        let delegate = FeedRedirectDelegate()
        let (bytes, response) = try await urlSession.bytes(for: request, delegate: delegate)
        guard let http = response as? HTTPURLResponse else {
            throw FeedServiceError.invalidResponse
        }
        guard let finalURL = http.url, Self.isSafeHTTPURL(finalURL) else {
            throw FeedServiceError.invalidRedirect
        }
        if http.statusCode == 304 {
            return (Data(), http)
        }
        guard (200..<300).contains(http.statusCode) else {
            throw FeedServiceError.httpStatus(http.statusCode)
        }
        if http.expectedContentLength > Int64(Self.maxFeedBytes) {
            throw FeedServiceError.tooLarge
        }

        var data = Data()
        if http.expectedContentLength > 0 {
            data.reserveCapacity(
                min(Int(http.expectedContentLength), Self.maxFeedBytes))
        }
        for try await byte in bytes {
            data.append(byte)
            if data.count > Self.maxFeedBytes {
                throw FeedServiceError.tooLarge
            }
        }
        return (data, http)
    }

    private func renderWithoutRecording(
        _ data: Data,
        requestURL: String,
        in session: ProfileSession,
        commandToken: String
    ) throws -> RenderedFeedDTO {
        let snapshot = try session.feeds.encodeJSON()
        let scratch = try FeedsEngine(json: snapshot)
        return try scratch.parseAndRender(
            data, requestUrl: requestURL, options: renderOptions(commandToken),
            nowSecs: Self.nowSecs())
    }

    private func cache(for session: ProfileSession) -> FeedBodyCache {
        FeedBodyCache(rootURL: cacheRoot, profileID: session.id)
    }

    private func renderOptions(_ commandToken: String) -> RenderOptionsDTO {
        RenderOptionsDTO(
            showSubscribeSlot: true,
            commandToken: commandToken,
            refuseCookieBanners: refuseCookieBanners)
    }

    private func subscription(
        for feedURL: URL, in session: ProfileSession
    ) -> SubscriptionDTO? {
        guard let subscriptions = try? session.feeds.listSubscriptions() else { return nil }
        let target = Self.canonicalKey(feedURL.absoluteString)
        return subscriptions.first { Self.canonicalKey($0.feedUrl) == target }
    }

    private func validator(for rawURL: String, in session: ProfileSession) -> Validator? {
        let key = Self.canonicalKey(rawURL)
        if let existing = validatorsByProfile[session.id]?[key] { return existing }
        guard let snapshot = try? session.feeds.encodeJSON(),
            let object = try? JSONSerialization.jsonObject(with: Data(snapshot.utf8)),
            let root = object as? [String: Any],
            let subscriptions = root["subscriptions"] as? [[String: Any]]
        else { return nil }
        for item in subscriptions {
            guard let feedURL = item["feed_url"] as? String,
                Self.canonicalKey(feedURL) == key
            else { continue }
            let found = Validator(
                etag: item["etag"] as? String,
                lastModified: item["last_modified"] as? String)
            validatorsByProfile[session.id, default: [:]][key] = found
            return found
        }
        return nil
    }

    private func updateValidator(profileID: UUID, key: String, response: HTTPURLResponse) {
        var current = validatorsByProfile[profileID]?[key] ?? Validator()
        if let etag = response.value(forHTTPHeaderField: "ETag") {
            current.etag = etag
        }
        if let lastModified = response.value(forHTTPHeaderField: "Last-Modified") {
            current.lastModified = lastModified
        }
        validatorsByProfile[profileID, default: [:]][key] = current
    }

    private func workspaceLayout(in session: ProfileSession) throws -> WorkspaceLayout {
        let json = try session.workspace.encodeJSON()
        guard let object = try JSONSerialization.jsonObject(with: Data(json.utf8)) as? [String: Any]
        else { return WorkspaceLayout(folders: [], pins: []) }

        func id(_ value: Any?) -> UInt64? {
            if let text = value as? String { return UInt64(text) }
            if let number = value as? NSNumber { return number.uint64Value }
            return nil
        }

        var folders: [WorkspaceFolder] = []
        if let rawFolders = object["folders"] as? [[String: Any]] {
            for raw in rawFolders {
                guard let folderId = id(raw["id"]), let spaceId = id(raw["space_id"]),
                    let name = raw["name"] as? String
                else { continue }
                let items = (raw["items"] as? [Any]).map { values in
                    values.compactMap { id($0) }
                } ?? []
                folders.append(
                    WorkspaceFolder(
                        id: folderId, spaceId: spaceId, parentId: id(raw["parent_id"]),
                        name: name, items: items))
            }
        }

        var pins: [WorkspacePin] = []
        if let rawItems = object["items"] as? [[String: Any]] {
            for raw in rawItems {
                let placement = (raw["placement"] as? NSNumber)?.intValue
                    ?? Int((raw["placement"] as? String) ?? "")
                guard placement == 1, let itemId = id(raw["id"]),
                    let spaceId = id(raw["owner_id"])
                else { continue }
                let hasURL = (raw["has_url"] as? Bool) ?? false
                let canonical = hasURL ? raw["canonical_url"] as? String : nil
                pins.append(
                    WorkspacePin(id: itemId, spaceId: spaceId, canonicalUrl: canonical))
            }
        }
        return WorkspaceLayout(folders: folders, pins: pins)
    }

    private func ensureFeedPin(
        feedURL: URL, title: String, in session: ProfileSession, spaceId: UInt64
    ) throws {
        let layout = try workspaceLayout(in: session)
        let spaceFolders = layout.folders.filter { $0.spaceId == spaceId }
        let topLevelRSS = spaceFolders.first {
            Self.isRSSFolderName($0.name) && $0.parentId == nil
        }
        let anyRSS = spaceFolders.first { Self.isRSSFolderName($0.name) }
        let folderId: UInt64
        if let existing = topLevelRSS ?? anyRSS {
            folderId = existing.id
            _ = try? session.workspace.setFolderOpen(folderId: folderId, open: true)
        } else {
            folderId = try session.workspace.createFolder(
                spaceId: spaceId, parentId: nil, name: "RSS")
            _ = try? session.workspace.setFolderOpen(folderId: folderId, open: true)
        }

        let target = Self.canonicalKey(feedURL.absoluteString)
        let existingPin = layout.pins.first { item in
            guard item.spaceId == spaceId, let raw = item.canonicalUrl else { return false }
            return Self.canonicalKey(raw) == target
        }
        if let existingPin {
            try session.workspace.movePinToFolder(itemId: existingPin.id, folderId: folderId)
        } else {
            let pinId = try session.workspace.addPinUrl(
                spaceId: spaceId, url: feedURL.absoluteString, title: title)
            do {
                try session.workspace.movePinToFolder(itemId: pinId, folderId: folderId)
            } catch {
                try? session.workspace.removeSavedItem(itemId: pinId)
                throw error
            }
        }
        try session.refreshSnapshot()
        try session.persistWorkspace()
    }

    private func unpinFeed(feedURL: URL, in session: ProfileSession) throws {
        let layout = try workspaceLayout(in: session)
        let target = Self.canonicalKey(feedURL.absoluteString)
        guard
            let pin = layout.pins.first(where: { item in
                guard let raw = item.canonicalUrl else { return false }
                return Self.canonicalKey(raw) == target
            }),
            layout.folders.contains(where: { folder in
                folder.spaceId == pin.spaceId && Self.isRSSFolderName(folder.name)
                    && folder.items.contains(pin.id)
            })
        else { return }
        try session.workspace.unsaveItem(
            itemId: pin.id, keepLiveTab: true, liveSpaceId: pin.spaceId)
        try session.refreshSnapshot()
        try session.persistWorkspace()
    }

    private static func isRSSFolderName(_ name: String) -> Bool {
        name.caseInsensitiveCompare("RSS") == .orderedSame
            || name.caseInsensitiveCompare("Feeds") == .orderedSame
    }

    private static func canonicalKey(_ raw: String) -> String {
        guard var components = URLComponents(string: raw) else { return raw }
        components.fragment = nil
        components.scheme = components.scheme?.lowercased()
        components.host = components.host?.lowercased()
        return components.string ?? raw
    }

    private static func nowSecs() -> UInt64 {
        UInt64(max(0, Date().timeIntervalSince1970))
    }
}
