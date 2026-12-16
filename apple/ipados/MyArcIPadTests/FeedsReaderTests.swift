import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
@testable import MyArcWebEngine
import os
import XCTest

private final class StubFeedURLProtocol: URLProtocol {
    typealias Handler = @Sendable (URLRequest) -> (Int, [String: String], Data)?
    static let handler = OSAllocatedUnfairLock<Handler?>(initialState: nil)

    static func setHandler(_ next: Handler?) {
        handler.withLock { $0 = next }
    }

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }

    override func startLoading() {
        guard let url = request.url, let result = Self.handler.withLock({ $0 })?(request) else {
            client?.urlProtocol(self, didFailWithError: URLError(.badServerResponse))
            return
        }
        let (status, headers, body) = result
        var fields = headers
        fields["Content-Length"] = "\(body.count)"
        let response = HTTPURLResponse(
            url: url, statusCode: status, httpVersion: "HTTP/1.1", headerFields: fields)!
        client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: body)
        client?.urlProtocolDidFinishLoading(self)
    }

    override func stopLoading() {}
}

@MainActor
final class FeedsReaderTests: XCTestCase {
    private let feedURL = URL(string: "https://synthetic.example/rss.xml")!
    private let atomURL = URL(string: "https://atom.example/feed.xml")!

    private let syntheticRSS = """
        <?xml version="1.0" encoding="UTF-8"?>
        <rss version="2.0"><channel>
          <title>Synthetic RSS</title>
          <link>https://synthetic.example/</link>
          <description>Test feed</description>
          <item>
            <guid>one</guid>
            <title>First Post</title>
            <link>https://synthetic.example/1</link>
            <description>First summary</description>
          </item>
          <item>
            <guid>two</guid>
            <title>Second Post</title>
            <link>https://synthetic.example/2</link>
            <description>Second summary</description>
          </item>
        </channel></rss>
        """

    private let syntheticAtom = """
        <?xml version="1.0" encoding="utf-8"?>
        <feed xmlns="http://www.w3.org/2005/Atom">
          <title>Synthetic Atom</title>
          <link href="https://atom.example/" rel="alternate"/>
          <updated>2026-11-26T12:00:00Z</updated>
          <entry>
            <id>tag:atom.example,2026:1</id>
            <title>First Entry</title>
            <link href="https://atom.example/posts/1" rel="alternate"/>
            <published>2026-11-25T09:30:00Z</published>
            <content type="html">&lt;p&gt;Hello &lt;script&gt;alert(1)&lt;/script&gt;&lt;b&gt;world&lt;/b&gt;&lt;/p&gt;</content>
          </entry>
        </feed>
        """

    private func makeRoot() -> URL {
        let root = FileManager.default.temporaryDirectory
            .appendingPathComponent(UUID().uuidString, isDirectory: true)
        addTeardownBlock { try? FileManager.default.removeItem(at: root) }
        return root
    }

    private func makeSession(_ root: URL, name: String = "Profile") throws -> ProfileSession {
        try ProfileRegistry(rootURL: root.appendingPathComponent(name, isDirectory: true)).activeSession
    }

    private func makeStubURLSession() -> URLSession {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.protocolClasses = [StubFeedURLProtocol.self]
        return URLSession(configuration: configuration)
    }

    func testSubscribePersistsFolderPinAndUnreadCount() throws {
        let root = makeRoot()
        let session = try makeSession(root)
        let cacheRoot = root.appendingPathComponent("Cache", isDirectory: true)
        let service = FeedService(cacheRoot: cacheRoot)
        let cache = FeedBodyCache(rootURL: cacheRoot, profileID: session.id)
        XCTAssertTrue(cache.storeBytes(Data(syntheticRSS.utf8), for: feedURL.absoluteString))

        let spaceId = session.sidebarSnapshot.currentSpace.id
        try service.subscribe(
            feedURL: feedURL, title: "Synthetic RSS",
            siteURL: URL(string: "https://synthetic.example/"), in: session, spaceId: spaceId)

        let persisted = try String(contentsOf: session.feedsURL, encoding: .utf8)
        XCTAssertTrue(persisted.contains(feedURL.absoluteString))
        XCTAssertTrue(persisted.contains("Synthetic RSS"))

        let snapshot = try session.workspace.sidebarSnapshot(windowId: session.windowId)
        let folder = try XCTUnwrap(
            snapshot.folders.first { $0.name.caseInsensitiveCompare("RSS") == .orderedSame })
        XCTAssertTrue(folder.open)
        let pin = try XCTUnwrap(
            snapshot.pins.first { $0.canonicalUrl == feedURL.absoluteString })
        XCTAssertTrue(folder.items.contains(pin.id))
        XCTAssertEqual(service.unreadCountsByURL[feedURL.absoluteString], 2)

        // A second subscription reuses the same RSS folder and does not duplicate its pin.
        let secondURL = URL(string: "https://synthetic.example/other.xml")!
        try service.subscribe(
            feedURL: secondURL, title: "Other RSS", siteURL: nil, in: session, spaceId: spaceId)
        let updated = try session.workspace.sidebarSnapshot(windowId: session.windowId)
        let rssFolders = updated.folders.filter {
            $0.name.caseInsensitiveCompare("RSS") == .orderedSame
                || $0.name.caseInsensitiveCompare("Feeds") == .orderedSame
        }
        XCTAssertEqual(rssFolders.count, 1)
        XCTAssertEqual(rssFolders.first?.items.count, 2)
        XCTAssertEqual(
            updated.pins.filter { $0.canonicalUrl == feedURL.absoluteString }.count, 1)
    }

    func testMalformedResponsePreservesCachedFeed() async throws {
        let root = makeRoot()
        let session = try makeSession(root)
        let cacheRoot = root.appendingPathComponent("Cache", isDirectory: true)
        let cache = FeedBodyCache(rootURL: cacheRoot, profileID: session.id)
        let good = Data(syntheticRSS.utf8)
        XCTAssertTrue(cache.storeBytes(good, for: feedURL.absoluteString))

        let malformed = Data(
            "<rss version=\"2.0\"><channel><!-- unterminated comment".utf8)
        StubFeedURLProtocol.setHandler { _ in
            (200, ["Content-Type": "application/rss+xml"], malformed)
        }
        defer { StubFeedURLProtocol.setHandler(nil) }
        let service = FeedService(cacheRoot: cacheRoot, urlSession: makeStubURLSession())

        do {
            _ = try await service.fetchAndRender(
                feedURL: feedURL, in: session, commandToken: "token")
            XCTFail("Malformed feed should throw")
        } catch {
            // Expected parse failure; cache must retain the last-known-good body.
        }
        XCTAssertEqual(cache.cachedBytes(for: feedURL.absoluteString), good)
    }

    func testUnchangedBytesPreserveCacheAndFeedStore() async throws {
        let root = makeRoot()
        let session = try makeSession(root)
        let cacheRoot = root.appendingPathComponent("Cache", isDirectory: true)
        let cache = FeedBodyCache(rootURL: cacheRoot, profileID: session.id)
        let rss = Data(syntheticRSS.utf8)
        XCTAssertTrue(cache.storeBytes(rss, for: feedURL.absoluteString))

        StubFeedURLProtocol.setHandler { _ in
            (200, ["Content-Type": "application/rss+xml"], rss)
        }
        defer { StubFeedURLProtocol.setHandler(nil) }
        let service = FeedService(cacheRoot: cacheRoot, urlSession: makeStubURLSession())
        try service.subscribe(
            feedURL: feedURL, title: "Synthetic RSS", siteURL: nil, in: session,
            spaceId: session.sidebarSnapshot.currentSpace.id)

        let before = try XCTUnwrap(try session.feeds.listSubscriptions().first)
        let feedPersists = OSAllocatedUnfairLock(initialState: 0)
        session.onDidPersist = { _, kind, _ in
            if kind == .feeds { feedPersists.withLock { $0 += 1 } }
        }
        try await Task.sleep(for: .seconds(1.05))

        let rendered = try await service.fetchAndRender(
            feedURL: feedURL, in: session, commandToken: "token")
        XCTAssertEqual(rendered.feed.title, before.title)
        XCTAssertEqual(feedPersists.withLock { $0 }, 0)
        let after = try XCTUnwrap(try session.feeds.listSubscriptions().first)
        XCTAssertEqual(after.lastFetchedSecs, before.lastFetchedSecs)
        XCTAssertEqual(after.unreadCount, before.unreadCount)
        XCTAssertEqual(cache.cachedBytes(for: feedURL.absoluteString), rss)
    }

    func testFeedSniffingNeverInterceptsHTML() throws {
        let htmlFeedURL = URL(string: "https://linkedin.com/feed/")!
        let feedFileURL = URL(string: "https://example.test/rss.xml")!
        let plainURL = URL(string: "https://example.test/notes")!
        XCTAssertFalse(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "text/html; charset=utf-8", url: htmlFeedURL))
        XCTAssertFalse(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "text/html", url: feedFileURL))
        XCTAssertFalse(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "application/xhtml+xml", url: htmlFeedURL))
        XCTAssertTrue(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "application/rss+xml", url: htmlFeedURL))
        XCTAssertTrue(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "application/atom+xml", url: plainURL))
        XCTAssertTrue(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "application/feed+json", url: plainURL))
        XCTAssertTrue(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "application/xml", url: plainURL))
        XCTAssertTrue(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "text/plain", url: feedFileURL))
        XCTAssertFalse(
            FeedNavigationInterceptor.shouldInterceptFeedResponse(
                mimeType: "text/plain", url: plainURL))
    }

    func testFeedBodyCacheSkipsIdenticalBytes() throws {
        let root = makeRoot()
        let cache = FeedBodyCache(
            rootURL: root.appendingPathComponent("Cache", isDirectory: true),
            profileID: UUID())
        let url = "https://cache.example/feed.xml"
        let first = Data("<rss/>".utf8)
        let second = Data("<rss><channel/></rss>".utf8)

        XCTAssertNil(cache.cachedBytes(for: url))
        XCTAssertTrue(cache.storeBytes(first, for: url))
        XCTAssertEqual(cache.cachedBytes(for: url), first)
        XCTAssertFalse(cache.storeBytes(first, for: url))
        XCTAssertTrue(cache.storeBytes(second, for: url))
        XCTAssertEqual(cache.cachedBytes(for: url), second)
    }

    func testAtomRenderIncludesTokenAndSanitizesContent() throws {
        let root = makeRoot()
        let session = try makeSession(root)
        let token = "0123456789abcdef0123456789abcdef"
        let rendered = try session.feeds.parseAndRender(
            Data(syntheticAtom.utf8),
            requestUrl: atomURL.absoluteString,
            options: RenderOptionsDTO(
                showSubscribeSlot: true, commandToken: token, refuseCookieBanners: true),
            nowSecs: 10)

        XCTAssertTrue(rendered.html.lowercased().contains("<!doctype html>"))
        XCTAssertTrue(rendered.html.contains("data-token=\"\(token)\">"))
        XCTAssertTrue(rendered.html.contains("First Entry"))
        // The raw source view keeps the escaped original, so check only the
        // sanitized item content rendered inside .prose.
        let proseStart = try XCTUnwrap(
            rendered.html.range(of: "<div class=\"prose\">"))
        let proseTail = rendered.html[proseStart.upperBound...]
        let proseEnd = try XCTUnwrap(
            proseTail.range(of: "<div class=\"content-fade\""))
        let prose = String(proseTail[..<proseEnd.lowerBound])
        XCTAssertTrue(prose.contains("<b>world</b>"))
        XCTAssertFalse(prose.contains("<script"))
        XCTAssertFalse(prose.contains("alert(1)"))
        XCTAssertFalse(rendered.html.contains("<script>alert(1)</script>"))
    }

    func testTokenizedCommandsRejectWrongTokens() {
        let token = "0123456789abcdef0123456789abcdef"
        XCTAssertNil(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "mark-all-read", commandToken: token))
        XCTAssertNil(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-deadbeef-subscribe", commandToken: token))
        XCTAssertNil(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-\(token)-subscribe", commandToken: ""))
        XCTAssertNil(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-\(token)-not-a-command", commandToken: token))

        XCTAssertEqual(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-\(token)-mark_all_read", commandToken: token), .markAllRead)
        XCTAssertEqual(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-\(token)-mark-all-read", commandToken: token), .markAllRead)
        XCTAssertEqual(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-\(token)-subscribe", commandToken: token), .subscribe)
        XCTAssertEqual(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "#myarc-\(token)-read:item%201", commandToken: token),
            .markRead("item 1"))
        XCTAssertEqual(
            FeedNavigationInterceptor.verifyCommand(
                fragment: "myarc-\(token)-only-unread:1", commandToken: token),
            .setUnreadOnly(true))
    }

    func testOPMLImportExportRoundTrip() throws {
        let root = makeRoot()
        let source = try makeSession(root, name: "Source")
        let service = FeedService(cacheRoot: root.appendingPathComponent("SourceCache"))
        let one = URL(string: "https://one.example/rss.xml")!
        let two = URL(string: "https://two.example/atom.xml")!
        let spaceId = source.sidebarSnapshot.currentSpace.id
        try service.subscribe(
            feedURL: one, title: "One Feed", siteURL: URL(string: "https://one.example/"),
            in: source, spaceId: spaceId)
        try service.subscribe(
            feedURL: two, title: "Two Feed", siteURL: URL(string: "https://two.example/"),
            in: source, spaceId: spaceId)

        let exported = try service.exportOPML(from: source)
        XCTAssertTrue(String(decoding: exported, as: UTF8.self).contains("<opml"))

        let destination = try makeSession(root, name: "Destination")
        let destinationService = FeedService(
            cacheRoot: root.appendingPathComponent("DestinationCache"))
        let destinationSpace = destination.sidebarSnapshot.currentSpace.id
        let count = try destinationService.importOPML(
            exported, in: destination, spaceId: destinationSpace)
        XCTAssertEqual(count, 2)

        let imported = try destination.feeds.listSubscriptions()
        XCTAssertEqual(
            Set(imported.map(\.feedUrl)), Set([one.absoluteString, two.absoluteString]))
        XCTAssertEqual(Set(imported.map(\.title)), Set(["One Feed", "Two Feed"]))
        XCTAssertEqual(
            destination.sidebarSnapshot.folders.first {
                $0.name.caseInsensitiveCompare("RSS") == .orderedSame
            }?.items.count, 2)
    }
}
