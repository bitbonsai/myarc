import MyArcCoreFFI
import MyArcStorage
@testable import MyArcWebEngine
import Network
import os
import UIKit
import WebKit
import XCTest

// MARK: - Test doubles

private final class StubFaviconURLProtocol: URLProtocol {
    static let handlerLock = OSAllocatedUnfairLock<(@Sendable (URLRequest) -> (Int, Data)?)?>(
        initialState: nil
    )

    static func makeTinyPNG() -> Data {
        let renderer = UIGraphicsImageRenderer(size: CGSize(width: 2, height: 2))
        return renderer.pngData { ctx in
            UIColor.systemBlue.setFill()
            ctx.fill(CGRect(x: 0, y: 0, width: 2, height: 2))
        }
    }

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }

    override func startLoading() {
        let handler = Self.handlerLock.withLock { $0 }
        guard let url = request.url, let result = handler?(request) else {
            client?.urlProtocol(self, didFailWithError: URLError(.notConnectedToInternet))
            return
        }
        let response = HTTPURLResponse(
            url: url,
            statusCode: result.0,
            httpVersion: "HTTP/1.1",
            headerFields: ["Content-Type": "image/png"]
        )!
        client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: result.1)
        client?.urlProtocolDidFinishLoading(self)
    }

    override func stopLoading() {}
}

private final class StubResponseInterceptor: WebTabNavigationIntercepting, @unchecked Sendable {
    var responsePolicy: WKNavigationResponsePolicy?
    var receivedMIMETypes: [String?] = []
    var committedURLs: [URL?] = []

    @MainActor
    func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationResponse: WKNavigationResponse
    ) -> WKNavigationResponsePolicy? {
        receivedMIMETypes.append(navigationResponse.response.mimeType)
        return responsePolicy
    }

    @MainActor
    func webTab(_ controller: WebTabController, didCommit url: URL?) {
        committedURLs.append(url)
    }
}

@MainActor
private final class HijackingCustomizer: WebTabConfigurationCustomizing {
    var invoked = false

    func customize(
        configuration: WKWebViewConfiguration,
        userContentController: WKUserContentController,
        profileID: UUID,
        itemId: UInt64
    ) {
        invoked = true
        // Attempt to replace both store and content controller; WebTabController must reassert them.
        configuration.websiteDataStore = .default()
        configuration.userContentController = WKUserContentController()
    }
}

private final class TestFeedSchemeHandler: NSObject, WKURLSchemeHandler {
    func webView(_ webView: WKWebView, start urlSchemeTask: any WKURLSchemeTask) {
        guard let url = urlSchemeTask.request.url else { return }
        let isFeed = url.path.hasSuffix(".xml")
        let mime = isFeed ? "application/rss+xml" : "text/html"
        let body = isFeed
            ? "<rss version=\"2.0\"><channel><title>Feed</title></channel></rss>"
            : "<html><head><title>Allowed Page</title></head><body>ok</body></html>"
        let data = Data(body.utf8)
        let response = URLResponse(
            url: url,
            mimeType: mime,
            expectedContentLength: data.count,
            textEncodingName: "utf-8"
        )
        urlSchemeTask.didReceive(response)
        urlSchemeTask.didReceive(data)
        urlSchemeTask.didFinish()
    }

    func webView(_ webView: WKWebView, stop urlSchemeTask: any WKURLSchemeTask) {}
}

@MainActor
private final class TestSchemeCustomizer: WebTabConfigurationCustomizing {
    private let handler = TestFeedSchemeHandler()

    func customize(
        configuration: WKWebViewConfiguration,
        userContentController: WKUserContentController,
        profileID: UUID,
        itemId: UInt64
    ) {
        configuration.setURLSchemeHandler(handler, forURLScheme: "myarc-test")
    }
}

@MainActor
private final class AutoplayMediaCustomizer: WebTabConfigurationCustomizing {
    func customize(
        configuration: WKWebViewConfiguration,
        userContentController: WKUserContentController,
        profileID: UUID,
        itemId: UInt64
    ) {
        configuration.mediaTypesRequiringUserActionForPlayback = []
    }
}

/// Minimal loopback HTTP server for deterministic, offline-safe `http://127.0.0.1:<port>` WKWebView tests.
private final class LocalLoopbackHTTPServer: @unchecked Sendable {
    private let listener: NWListener
    private let queue = DispatchQueue(label: "myarc.tests.loopback-http")
    let port: UInt16

    init() throws {
        let params = NWParameters.tcp
        params.requiredLocalEndpoint = NWEndpoint.hostPort(host: .ipv4(.loopback), port: .any)
        let listener = try NWListener(using: params)
        self.listener = listener

        let ready = DispatchSemaphore(value: 0)
        let boundPortLock = OSAllocatedUnfairLock<UInt16>(initialState: 0)
        listener.stateUpdateHandler = { state in
            switch state {
            case .ready:
                let resolved = listener.port?.rawValue ?? 0
                boundPortLock.withLock { $0 = resolved }
                ready.signal()
            case .failed, .cancelled:
                ready.signal()
            default:
                break
            }
        }
        listener.newConnectionHandler = { [queue] connection in
            connection.start(queue: queue)
            connection.receive(minimumIncompleteLength: 1, maximumLength: 4096) { data, _, _, _ in
                let req = data.flatMap { String(data: $0, encoding: .utf8) } ?? ""
                let firstLine = req.split(separator: "\r\n").first ?? ""
                let path = firstLine.split(separator: " ").dropFirst().first.map(String.init) ?? "/"
                let body = "<html><head><title>Page \(path)</title></head><body>\(path)</body></html>"
                let response =
                    "HTTP/1.1 200 OK\r\n"
                    + "Content-Type: text/html; charset=utf-8\r\n"
                    + "Content-Length: \(body.utf8.count)\r\n"
                    + "Connection: close\r\n\r\n"
                    + body
                connection.send(
                    content: Data(response.utf8),
                    completion: .contentProcessed { _ in connection.cancel() }
                )
            }
        }
        listener.start(queue: queue)
        _ = ready.wait(timeout: .now() + 5)
        let boundPort = boundPortLock.withLock { $0 }
        guard boundPort != 0 else {
            listener.cancel()
            throw URLError(.cannotConnectToHost)
        }
        self.port = boundPort
    }

    func url(path: String) -> URL {
        URL(string: "http://127.0.0.1:\(port)\(path)")!
    }

    func stop() {
        listener.cancel()
    }
}

/// Generates a minimal valid silent PCM WAV (2 seconds, 8 kHz, 8-bit mono) for real WebKit audio tests.
private func makeSilentWAVBase64(durationSeconds: Int = 2) -> String {
    let sampleRate: UInt32 = 8_000
    let numSamples = sampleRate * UInt32(durationSeconds)
    let dataSize = numSamples
    let chunkSize = 36 + dataSize

    var data = Data()
    data.append(contentsOf: "RIFF".utf8)
    data.append(contentsOf: withUnsafeBytes(of: chunkSize.littleEndian) { Array($0) })
    data.append(contentsOf: "WAVE".utf8)
    data.append(contentsOf: "fmt ".utf8)
    data.append(contentsOf: withUnsafeBytes(of: UInt32(16).littleEndian) { Array($0) })
    data.append(contentsOf: withUnsafeBytes(of: UInt16(1).littleEndian) { Array($0) }) // PCM
    data.append(contentsOf: withUnsafeBytes(of: UInt16(1).littleEndian) { Array($0) }) // Mono
    data.append(contentsOf: withUnsafeBytes(of: sampleRate.littleEndian) { Array($0) })
    data.append(contentsOf: withUnsafeBytes(of: sampleRate.littleEndian) { Array($0) }) // ByteRate
    data.append(contentsOf: withUnsafeBytes(of: UInt16(1).littleEndian) { Array($0) }) // BlockAlign
    data.append(contentsOf: withUnsafeBytes(of: UInt16(8).littleEndian) { Array($0) }) // BitsPerSample
    data.append(contentsOf: "data".utf8)
    data.append(contentsOf: withUnsafeBytes(of: dataSize.littleEndian) { Array($0) })
    data.append(Data(repeating: 0x80, count: Int(dataSize))) // 0x80 = silence in 8-bit unsigned PCM
    return data.base64EncodedString()
}

// MARK: - WebViewPoolTests

@MainActor
final class WebViewPoolTests: XCTestCase {
    private func makeRoot() -> URL {
        FileManager.default.temporaryDirectory
            .appendingPathComponent("myarc-webview-pool-tests-\(UUID().uuidString)", isDirectory: true)
    }

    private func cleanup(_ root: URL) {
        try? FileManager.default.removeItem(at: root)
    }

    private func makeStubFaviconSession() -> URLSession {
        let config = URLSessionConfiguration.ephemeral
        config.protocolClasses = [StubFaviconURLProtocol.self]
        return URLSession(configuration: config)
    }

    private func waitUntil(
        timeout: TimeInterval = 5.0,
        pollNanoseconds: UInt64 = 25_000_000,
        _ condition: @escaping @MainActor () async -> Bool
    ) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if await condition() {
                return true
            }
            try? await Task.sleep(nanoseconds: pollNanoseconds)
        }
        return await condition()
    }

    // 1. Distinct ProfileSession websiteDataStore identifiers & customizer reassertion.
    func testTwoProfilesGetDistinctWebsiteDataStoreIdentifiersAndReassertIsolation() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personal = registry.activeSession
        let work = try registry.createProfile(name: "Work")

        let personalSpace = personal.sidebarSnapshot.currentSpace.id
        let workSpace = work.sidebarSnapshot.currentSpace.id
        let personalItem = try personal.workspace.addTemporaryItem(spaceId: personalSpace)
        let workItem = try work.workspace.addTemporaryItem(spaceId: workSpace)
        try personal.refreshSnapshot()
        try work.refreshSnapshot()

        let customizer = HijackingCustomizer()
        let pool = WebViewPool(configurationCustomizers: [customizer])
        let personalTab = try XCTUnwrap(
            pool.liveTab(for: personalItem, in: personal, initialURL: nil, createIfNeeded: true)
        )
        let workTab = try XCTUnwrap(
            pool.liveTab(for: workItem, in: work, initialURL: nil, createIfNeeded: true)
        )

        XCTAssertTrue(customizer.invoked)
        XCTAssertEqual(
            personalTab.webView.configuration.websiteDataStore.identifier,
            personal.id
        )
        XCTAssertEqual(
            workTab.webView.configuration.websiteDataStore.identifier,
            work.id
        )
        XCTAssertNotEqual(
            personalTab.webView.configuration.websiteDataStore.identifier,
            workTab.webView.configuration.websiteDataStore.identifier
        )
        XCTAssertTrue(
            personalTab.webView.configuration.userContentController
                === personalTab.userContentController
        )
        XCTAssertEqual(
            personalTab.webView.configuration.defaultWebpagePreferences.preferredContentMode,
            .desktop
        )
        XCTAssertTrue(personalTab.webView.configuration.allowsInlineMediaPlayback)
        XCTAssertTrue(personalTab.webView.configuration.allowsPictureInPictureMediaPlayback)
    }

    // 2. Loading local HTML updates presentation.title and parses titleBadge via Rust.
    func testLoadHTMLStringUpdatesTitleAndTitleBadge() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let itemId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool()
        let tab = try XCTUnwrap(
            pool.liveTab(for: itemId, in: session, initialURL: nil, createIfNeeded: true)
        )

        tab.loadHTMLString(
            "<title>Inbox (7) - Gmail</title>",
            baseURL: URL(string: "https://mail.google.com")
        )

        let updated = await waitUntil {
            tab.presentation.title == "Inbox (7) - Gmail"
                && tab.presentation.titleBadge == .count(7)
        }
        XCTAssertTrue(updated, "Expected title and badge to update; got \(tab.presentation)")
        XCTAssertEqual(tab.presentation.title, "Inbox (7) - Gmail")
        XCTAssertEqual(tab.presentation.titleBadge, .count(7))

        let evaluated = try await tab.evaluateInPreviewWorld("return document.title;")
        XCTAssertEqual(evaluated as? String, "Inbox (7) - Gmail")
    }

    // 3. Exceeding maxLiveTabs evicts LRU non-visible tab while preserving active tab.
    func testExceedingMaxLiveTabsEvictsLRUNonVisibleWhilePreservingActive() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id

        let item1 = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let item2 = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let item3 = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool(maxLiveTabs: 2)

        let tab1 = try XCTUnwrap(
            pool.liveTab(for: item1, in: session, initialURL: nil, createIfNeeded: true)
        )
        tab1.loadHTMLString("<title>Active Tab</title>", baseURL: URL(string: "https://one.example"))
        pool.setVisibleTabs([item1], in: session.id)

        _ = try XCTUnwrap(
            pool.liveTab(for: item2, in: session, initialURL: nil, createIfNeeded: true)
        )
        XCTAssertEqual(pool.liveTabs.count, 2)

        _ = try XCTUnwrap(
            pool.liveTab(for: item3, in: session, initialURL: nil, createIfNeeded: true)
        )

        XCTAssertEqual(pool.liveTabs.count, 2)
        XCTAssertTrue(pool.isTabLive(itemId: item1, profileID: session.id))
        XCTAssertFalse(pool.isTabLive(itemId: item2, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: item3, profileID: session.id))

        let item2DTO = try XCTUnwrap(session.sidebarSnapshot.temporary.first(where: { $0.id == item2 }))
        let dormantPresentation = pool.presentation(for: item2DTO, in: session.id)
        XCTAssertFalse(dormantPresentation.isLive)
    }

    // 3b. Blocking Issue 4: maxLiveTabs = 1 handoff, Split View protection, and monitored Favorite protection.
    func testMaxLiveTabsOneHandoffSplitAndMonitoredFavoriteProtection() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let profileId = session.sidebarSnapshot.currentSpace.profileId

        let itemA = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let itemB = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let itemC = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let favItem = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.workspace.setPlacement(
            itemId: favItem,
            placement: .favorite(profileId: profileId),
            canonicalUrl: "https://mail.example.com"
        )
        _ = try session.workspace.setUnreadBadgeMode(itemId: favItem, mode: .count)
        try session.refreshSnapshot()

        // Limit 1 with A visible: hydrating B must NOT evict B; overflow trims when visibility hands off to B.
        let pool = WebViewPool(maxLiveTabs: 1)
        _ = try XCTUnwrap(pool.liveTab(for: itemA, in: session, initialURL: nil, createIfNeeded: true))
        pool.setVisibleTabs([itemA], in: session.id)

        let tabB = try XCTUnwrap(
            pool.liveTab(for: itemB, in: session, initialURL: nil, createIfNeeded: true)
        )
        XCTAssertTrue(tabB.presentation.isLive)
        XCTAssertTrue(pool.isTabLive(itemId: itemA, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: itemB, profileID: session.id))
        XCTAssertEqual(pool.liveTabs.count, 2)

        // Complete handoff to B -> A is trimmed immediately.
        pool.setVisibleTabs([itemB], in: session.id)
        XCTAssertEqual(pool.liveTabs.count, 1)
        XCTAssertFalse(pool.isTabLive(itemId: itemA, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: itemB, profileID: session.id))

        // Split View protection (B + C visible) + monitored Favorite protection under normal pressure.
        pool.maxLiveTabs = 2
        _ = try XCTUnwrap(pool.liveTab(for: itemC, in: session, initialURL: nil, createIfNeeded: true))
        pool.setVisibleTabs([itemB, itemC], in: session.id)
        _ = try XCTUnwrap(pool.liveTab(for: favItem, in: session, initialURL: nil, createIfNeeded: true))
        XCTAssertTrue(pool.isTabLive(itemId: itemB, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: itemC, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: favItem, profileID: session.id))

        // Under critical memory warning, monitored Favorite is evicted while Split View tabs stay live.
        pool.handleMemoryWarning()
        XCTAssertTrue(pool.isTabLive(itemId: itemB, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: itemC, profileID: session.id))
        XCTAssertFalse(pool.isTabLive(itemId: favItem, profileID: session.id))
    }

    // 4. UndoCloseStack LIFO, 30-entry cap, and undoClose restoring temporary tab into its Space.
    func testUndoCloseStackLIFOCapAndRestore() throws {
        var stack = UndoCloseStack()
        XCTAssertEqual(stack.maxEntries, 30)

        for i in 1 ... 35 {
            stack.push(
                ClosedTabEntry(
                    spaceId: 1,
                    url: URL(string: "https://example.com/\(i)"),
                    title: "Tab \(i)"
                )
            )
        }
        XCTAssertEqual(stack.count, 30)
        XCTAssertEqual(stack.peek()?.title, "Tab 35")
        XCTAssertEqual(stack.pop()?.title, "Tab 35")
        XCTAssertEqual(stack.pop()?.title, "Tab 34")
        XCTAssertEqual(stack.count, 28)

        var lastPopped: ClosedTabEntry?
        while let entry = stack.pop() {
            lastPopped = entry
        }
        XCTAssertEqual(lastPopped?.title, "Tab 6")
        XCTAssertTrue(stack.isEmpty)

        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let targetSpace = try session.workspace.createSpace(name: "Research")
        try session.workspace.selectSpace(windowId: session.windowId, spaceId: targetSpace)
        let tempId = try session.workspace.addTemporaryItem(spaceId: targetSpace)
        let targetURL = try XCTUnwrap(URL(string: "https://docs.swift.org/swift-book/"))
        _ = try session.workspace.setTemporaryPage(
            itemId: tempId,
            url: targetURL.absoluteString,
            title: "The Swift Programming Language"
        )
        try session.refreshSnapshot()

        let tempItem = try XCTUnwrap(
            session.sidebarSnapshot.temporary.first(where: { $0.id == tempId })
        )

        let pool = WebViewPool()
        _ = pool.liveTab(for: tempId, in: session, initialURL: nil, createIfNeeded: true)

        try pool.closeTabAndRecordUndo(
            item: tempItem,
            in: session,
            currentURL: targetURL,
            currentTitle: "The Swift Programming Language",
            splitPartner: nil
        )
        XCTAssertFalse(pool.isTabLive(itemId: tempId, profileID: session.id))
        XCTAssertFalse(session.sidebarSnapshot.temporary.contains(where: { $0.id == tempId }))
        XCTAssertEqual(pool.undoStack(for: session.id).count, 1)

        try session.workspace.selectSpace(windowId: session.windowId, spaceId: 1)
        try session.refreshSnapshot()

        let restoredId = try XCTUnwrap(try pool.undoClose(in: session, windowId: session.windowId))
        XCTAssertEqual(session.sidebarSnapshot.currentSpace.id, targetSpace)
        XCTAssertEqual(session.sidebarSnapshot.selectedItemId, restoredId)

        let restoredItem = try XCTUnwrap(
            session.sidebarSnapshot.temporary.first(where: { $0.id == restoredId })
        )
        XCTAssertEqual(restoredItem.placement, .temporary(spaceId: targetSpace))
        XCTAssertEqual(restoredItem.canonicalUrl, targetURL.absoluteString)
        XCTAssertEqual(restoredItem.title, "The Swift Programming Language")
    }

    // 4b. Blocking Issues 1 & 2: Undo close for saved Pin (preserving canonical URL & folder)
    // and saved Favorite (no Temporary duplicate), plus atomic rollback on failure.
    func testUndoClosePreservesSavedPinAndFavoriteAndIsAtomicOnFailure() async throws {
        let root = makeRoot()
        let server = try LocalLoopbackHTTPServer()
        defer {
            server.stop()
            cleanup(root)
        }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let profileId = session.sidebarSnapshot.currentSpace.profileId

        // Pin inside a folder.
        let folderId = try session.workspace.createFolder(spaceId: spaceId, name: "Docs")
        let canonicalPinURL = server.url(path: "/pin/home").absoluteString
        let pinId = try session.workspace.addPinUrl(
            spaceId: spaceId,
            url: canonicalPinURL,
            title: "myarc"
        )
        try session.workspace.movePinToFolder(itemId: pinId, folderId: folderId)

        // Favorite.
        let canonicalFavURL = server.url(path: "/fav/inbox").absoluteString
        let favId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.workspace.setPlacement(
            itemId: favId,
            placement: .favorite(profileId: profileId),
            canonicalUrl: canonicalFavURL
        )
        try session.refreshSnapshot()

        let pinDTO = try XCTUnwrap(
            session.sidebarSnapshot.spacePins.first(where: { $0.id == pinId })
        )
        let favDTO = try XCTUnwrap(
            session.sidebarSnapshot.favorites.first(where: { $0.id == favId })
        )

        let pool = WebViewPool()
        _ = pool.liveTab(for: pinId, in: session, initialURL: nil, createIfNeeded: true)
        _ = pool.liveTab(for: favId, in: session, initialURL: nil, createIfNeeded: true)

        let awayPinURL = server.url(path: "/pin/pulls")
        let awayFavURL = server.url(path: "/fav/sent")

        try pool.closeTabAndRecordUndo(
            item: pinDTO,
            in: session,
            currentURL: awayPinURL,
            currentTitle: "Pull Requests · myarc",
            splitPartner: nil
        )
        try pool.closeTabAndRecordUndo(
            item: favDTO,
            in: session,
            currentURL: awayFavURL,
            currentTitle: "Sent Mail - Gmail",
            splitPartner: nil
        )
        XCTAssertEqual(pool.undoStack(for: session.id).count, 2)

        // Undo Favorite first (LIFO): must reselect & hydrate existing Favorite, NOT create a Temporary.
        let restoredFavId = try XCTUnwrap(try pool.undoClose(in: session, windowId: session.windowId))
        XCTAssertEqual(restoredFavId, favId)
        XCTAssertTrue(session.sidebarSnapshot.temporary.isEmpty)
        XCTAssertEqual(session.sidebarSnapshot.favorites.count, 1)
        XCTAssertEqual(session.sidebarSnapshot.favorites[0].canonicalUrl, canonicalFavURL)
        XCTAssertEqual(session.sidebarSnapshot.selectedItemId, favId)
        XCTAssertTrue(pool.isTabLive(itemId: favId, profileID: session.id))
        let hydratedFav = try XCTUnwrap(pool.liveTab(for: favId, in: session, createIfNeeded: false))
        let favCommitted = await waitUntil {
            hydratedFav.webView.url == awayFavURL && hydratedFav.presentation.currentURL == awayFavURL
        }
        XCTAssertTrue(favCommitted)
        XCTAssertTrue(hydratedFav.presentation.navigatedAwayFromCanonical)

        // Undo Pin next: must reselect & hydrate existing Pin without duplicating or losing folder/canonical URL.
        let restoredPinId = try XCTUnwrap(try pool.undoClose(in: session, windowId: session.windowId))
        XCTAssertEqual(restoredPinId, pinId)
        XCTAssertEqual(session.sidebarSnapshot.spacePins.count, 1)
        XCTAssertEqual(session.sidebarSnapshot.spacePins[0].canonicalUrl, canonicalPinURL)
        XCTAssertEqual(
            session.sidebarSnapshot.folders.first(where: { $0.id == folderId })?.items,
            [pinId]
        )
        XCTAssertEqual(session.sidebarSnapshot.selectedItemId, pinId)
        let hydratedPin = try XCTUnwrap(pool.liveTab(for: pinId, in: session, createIfNeeded: false))
        let pinCommitted = await waitUntil {
            hydratedPin.webView.url == awayPinURL && hydratedPin.presentation.currentURL == awayPinURL
        }
        XCTAssertTrue(pinCommitted)
        XCTAssertTrue(hydratedPin.presentation.navigatedAwayFromCanonical)

        // Atomic close failure: bogus item ID rejected by Rust must not record undo or touch stack.
        let bogusJSON = """
        {"id":999999,"placement":{"kind":"temporary","spaceId":\(spaceId)},"canonicalUrl":"https://example.com","title":"Ghost","name":"","unreadBadgeMode":"off","lastViewedSecs":0}
        """
        let bogusItem = try JSONDecoder().decode(ItemDTO.self, from: Data(bogusJSON.utf8))
        XCTAssertThrowsError(
            try pool.closeTabAndRecordUndo(item: bogusItem, in: session)
        )
        XCTAssertTrue(pool.undoStack(for: session.id).isEmpty)

        // Atomic undo rollback: closing a tab from a Space that is later deleted leaves undo entry intact
        // and creates no stray Temporary item when undoClose throws.
        let tempSpace = try session.workspace.createSpace(name: "Ephemeral")
        let tempItemId = try session.workspace.addTemporaryItem(spaceId: tempSpace)
        try session.workspace.selectSpace(windowId: session.windowId, spaceId: tempSpace)
        try session.refreshSnapshot()
        let tempItemDTO = try XCTUnwrap(
            session.sidebarSnapshot.temporary.first(where: { $0.id == tempItemId })
        )
        try pool.closeTabAndRecordUndo(
            item: tempItemDTO,
            in: session,
            currentURL: URL(string: "https://example.com/ephemeral"),
            currentTitle: "Ephemeral"
        )
        _ = try session.workspace.deleteSpace(spaceId: tempSpace)
        try session.refreshSnapshot()

        XCTAssertThrowsError(try pool.undoClose(in: session, windowId: session.windowId))
        XCTAssertEqual(pool.undoStack(for: session.id).count, 1)
        XCTAssertTrue(session.sidebarSnapshot.temporary.isEmpty)
    }

    // 4c. Regression #1: Closing a Pin at an away URL, manually reopening it at canonical URL,
    // then undoing must navigate the already-live WKWebView to the recorded away URL.
    func testSavedPinUndoNavigatesAlreadyLiveWebViewToAwayURL() async throws {
        let root = makeRoot()
        let server = try LocalLoopbackHTTPServer()
        defer {
            server.stop()
            cleanup(root)
        }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let canonicalURL = server.url(path: "/pin/canonical")
        let awayURL = server.url(path: "/pin/away")

        let pinId = try session.workspace.addPinUrl(
            spaceId: spaceId,
            url: canonicalURL.absoluteString,
            title: "Pin"
        )
        try session.refreshSnapshot()
        let pinDTO = try XCTUnwrap(
            session.sidebarSnapshot.spacePins.first(where: { $0.id == pinId })
        )

        let pool = WebViewPool()
        try pool.closeTabAndRecordUndo(
            item: pinDTO,
            in: session,
            currentURL: awayURL,
            currentTitle: "Away Page",
            splitPartner: nil
        )

        // Manually reopen the Pin at its canonical URL so it is already live before undoClose.
        let livePin = try XCTUnwrap(
            pool.liveTab(for: pinId, in: session, initialURL: canonicalURL, createIfNeeded: true)
        )
        let atCanonical = await waitUntil {
            livePin.webView.url == canonicalURL && !livePin.presentation.isLoading
        }
        XCTAssertTrue(atCanonical)
        XCTAssertFalse(livePin.presentation.navigatedAwayFromCanonical)

        // Undo must navigate the existing live WKWebView itself to `awayURL`.
        let restoredId = try XCTUnwrap(try pool.undoClose(in: session, windowId: session.windowId))
        XCTAssertEqual(restoredId, pinId)
        let navigatedToAway = await waitUntil {
            livePin.webView.url == awayURL
                && livePin.presentation.currentURL == awayURL
                && livePin.presentation.navigatedAwayFromCanonical
        }
        XCTAssertTrue(
            navigatedToAway,
            "Expected existing WKWebView to commit \(awayURL); got webView.url=\(String(describing: livePin.webView.url))"
        )
    }

    // 4d. Regression #4: Existing monitored Favorite whose monitoring is disabled before requesting it
    // must NOT be evicted during liveTab(for:) metadata sync; it trims only on visibility handoff.
    func testExistingMonitoredFavoriteHandoffWhenMonitoringDisabled() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let profileId = session.sidebarSnapshot.currentSpace.profileId

        let itemA = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let favItem = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.workspace.setPlacement(
            itemId: favItem,
            placement: .favorite(profileId: profileId),
            canonicalUrl: "https://mail.example.com"
        )
        _ = try session.workspace.setUnreadBadgeMode(itemId: favItem, mode: .count)
        try session.refreshSnapshot()

        let pool = WebViewPool(maxLiveTabs: 1)
        _ = try XCTUnwrap(pool.liveTab(for: itemA, in: session, initialURL: nil, createIfNeeded: true))
        pool.setVisibleTabs([itemA], in: session.id)
        _ = try XCTUnwrap(pool.liveTab(for: favItem, in: session, initialURL: nil, createIfNeeded: true))
        XCTAssertTrue(pool.isTabLive(itemId: itemA, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: favItem, profileID: session.id))

        // Disable monitoring and refresh snapshot, then request the Favorite.
        _ = try session.workspace.setUnreadBadgeMode(itemId: favItem, mode: .off)
        try session.refreshSnapshot()

        let requestedFav = try XCTUnwrap(
            pool.liveTab(for: favItem, in: session, initialURL: nil, createIfNeeded: true)
        )
        XCTAssertTrue(requestedFav.presentation.isLive)
        XCTAssertTrue(pool.isTabLive(itemId: favItem, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: itemA, profileID: session.id))

        // Visibility handoff to favItem now trims itemA.
        pool.setVisibleTabs([favItem], in: session.id)
        XCTAssertEqual(pool.liveTabs.count, 1)
        XCTAssertFalse(pool.isTabLive(itemId: itemA, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: favItem, profileID: session.id))
    }

    // 5. navigatedAwayFromCanonical flips to true when a Pin's live URL differs from canonicalUrl.
    func testNavigatedAwayFromCanonicalFlipsTrueForPin() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let canonical = "https://github.com/bitbonsai/myarc"
        let pinId = try session.workspace.addPinUrl(
            spaceId: spaceId,
            url: canonical,
            title: "myarc"
        )
        try session.refreshSnapshot()

        let pool = WebViewPool()
        let tab = try XCTUnwrap(
            pool.liveTab(for: pinId, in: session, initialURL: nil, createIfNeeded: true)
        )

        tab.loadHTMLString("<title>myarc</title>", baseURL: URL(string: canonical))
        let settledAtCanonical = await waitUntil {
            tab.presentation.currentURL?.absoluteString == canonical
        }
        XCTAssertTrue(settledAtCanonical)
        XCTAssertFalse(tab.presentation.navigatedAwayFromCanonical)

        let awayURL = try XCTUnwrap(URL(string: "https://github.com/bitbonsai/myarc/issues"))
        tab.loadHTMLString("<title>Issues · myarc</title>", baseURL: awayURL)
        let flippedAway = await waitUntil {
            tab.presentation.currentURL == awayURL && tab.presentation.navigatedAwayFromCanonical
        }
        XCTAssertTrue(
            flippedAway,
            "Expected navigatedAwayFromCanonical == true; got \(tab.presentation)"
        )
    }

    // 6. Blocking Issue 3: Real WebKit media playback start/stop protects tab under normal & critical pressure.
    func testMediaPlaybackProtectsTabUnderNormalAndCriticalPressure() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let mediaItem = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let otherItem = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool(
            maxLiveTabs: 1,
            configurationCustomizers: [AutoplayMediaCustomizer()]
        )
        let mediaTab = try XCTUnwrap(
            pool.liveTab(for: mediaItem, in: session, initialURL: nil, createIfNeeded: true)
        )

        // Attach webView to the test host window so iOS Simulator WebKit allows real media playback.
        let hostWindow = UIApplication.shared.connectedScenes
            .compactMap { $0 as? UIWindowScene }
            .flatMap(\.windows)
            .first
        mediaTab.webView.frame = CGRect(x: 0, y: 0, width: 320, height: 240)
        hostWindow?.addSubview(mediaTab.webView)
        defer { mediaTab.webView.removeFromSuperview() }

        let wavBase64 = makeSilentWAVBase64(durationSeconds: 5)
        mediaTab.loadHTMLString(
            """
            <html><body>
              <audio id="a" loop preload="auto" src="data:audio/wav;base64,\(wavBase64)"></audio>
            </body></html>
            """,
            baseURL: URL(string: "https://music.example.com")
        )

        let loaded = await waitUntil {
            mediaTab.presentation.currentURL?.host == "music.example.com" && !mediaTab.presentation.isLoading
        }
        XCTAssertTrue(loaded)

        // Trigger real playback without blocking indefinitely on the JS promise.
        _ = try? await mediaTab.webView.evaluateJavaScript(
            "void document.getElementById('a').play().catch(() => {});"
        )
        let becameAudible = await waitUntil { mediaTab.presentation.isAudible }
        XCTAssertTrue(becameAudible, "Expected real audio playback to mark tab audible")

        // Also confirm public WebKit requestMediaPlaybackState() keeps it audible while playing.
        await mediaTab.refreshMediaPlaybackState()
        XCTAssertTrue(mediaTab.presentation.isAudible)

        // Hydrating another tab exceeds maxLiveTabs (1), but playing tab must survive.
        _ = try XCTUnwrap(
            pool.liveTab(for: otherItem, in: session, initialURL: nil, createIfNeeded: true)
        )
        pool.setVisibleTabs([otherItem], in: session.id)
        XCTAssertTrue(pool.isTabLive(itemId: mediaItem, profileID: session.id))

        // Critical memory warning must still protect playing media tab.
        pool.handleMemoryWarning()
        XCTAssertTrue(pool.isTabLive(itemId: mediaItem, profileID: session.id))
        XCTAssertTrue(pool.isTabLive(itemId: otherItem, profileID: session.id))

        // Pausing real playback clears isAudible and trims the overflow tab.
        _ = try? await mediaTab.webView.evaluateJavaScript("document.getElementById('a').pause();")
        let evictedAfterStop = await waitUntil {
            !pool.isTabLive(itemId: mediaItem, profileID: session.id)
        }
        XCTAssertTrue(evictedAfterStop)
    }

    // 6b. Regression #3: Detached `new Audio(...)` player (not in DOM) is protected under both
    // normal and critical pressure via WKWebView.requestMediaPlaybackState(), and evicted after pause.
    func testDetachedAudioPlaybackProtectedAndEvictedAfterPause() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let detachedItem = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let otherItem = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool(
            maxLiveTabs: 1,
            configurationCustomizers: [AutoplayMediaCustomizer()]
        )
        let tab = try XCTUnwrap(
            pool.liveTab(for: detachedItem, in: session, initialURL: nil, createIfNeeded: true)
        )

        let hostWindow = UIApplication.shared.connectedScenes
            .compactMap { $0 as? UIWindowScene }
            .flatMap(\.windows)
            .first
        tab.webView.frame = CGRect(x: 0, y: 0, width: 320, height: 240)
        hostWindow?.addSubview(tab.webView)
        defer { tab.webView.removeFromSuperview() }

        let wavBase64 = makeSilentWAVBase64(durationSeconds: 5)
        tab.loadHTMLString(
            """
            <html><body>
              <script>
                window.detachedPlayer = new Audio("data:audio/wav;base64,\(wavBase64)");
                window.detachedPlayer.loop = true;
              </script>
            </body></html>
            """,
            baseURL: URL(string: "https://detached-audio.example.com")
        )
        let loaded = await waitUntil {
            tab.presentation.currentURL?.host == "detached-audio.example.com" && !tab.presentation.isLoading
        }
        XCTAssertTrue(loaded)

        // Start detached audio (not in DOM, so document event listeners never fire).
        _ = try? await tab.webView.evaluateJavaScript(
            "void window.detachedPlayer.play().catch(() => {});"
        )
        let webkitReportsPlaying = await waitUntil {
            let state = await tab.webView.requestMediaPlaybackState()
            return state == .playing
        }
        XCTAssertTrue(webkitReportsPlaying, "WebKit should report .playing for detached Audio")
        // Verify DOM listeners indeed missed it before eviction check runs.
        XCTAssertFalse(tab.presentation.isAudible)

        // Normal pressure overflow: eviction check queries WebKit and protects the tab.
        _ = try XCTUnwrap(
            pool.liveTab(for: otherItem, in: session, initialURL: nil, createIfNeeded: true)
        )
        pool.setVisibleTabs([otherItem], in: session.id)
        let detectedAudible = await waitUntil { tab.presentation.isAudible }
        XCTAssertTrue(detectedAudible)
        XCTAssertTrue(pool.isTabLive(itemId: detachedItem, profileID: session.id))

        // Critical memory warning must also keep detached playing tab alive.
        pool.handleMemoryWarning()
        try? await Task.sleep(nanoseconds: 200_000_000)
        XCTAssertTrue(pool.isTabLive(itemId: detachedItem, profileID: session.id))

        // Pause detached player -> normal pressure trims it automatically.
        _ = try? await tab.webView.evaluateJavaScript("window.detachedPlayer.pause();")
        let evictedNormal = await waitUntil {
            !pool.isTabLive(itemId: detachedItem, profileID: session.id)
        }
        XCTAssertTrue(evictedNormal)

        // Verify critical memory warning also evicts a paused detached player when maxLiveTabs allows it.
        pool.maxLiveTabs = 4
        let tab2 = try XCTUnwrap(
            pool.liveTab(for: detachedItem, in: session, initialURL: nil, createIfNeeded: true)
        )
        tab2.webView.frame = CGRect(x: 0, y: 0, width: 320, height: 240)
        hostWindow?.addSubview(tab2.webView)
        defer { tab2.webView.removeFromSuperview() }
        tab2.loadHTMLString(
            """
            <html><body>
              <script>
                window.detachedPlayer = new Audio("data:audio/wav;base64,\(wavBase64)");
                window.detachedPlayer.loop = true;
              </script>
            </body></html>
            """,
            baseURL: URL(string: "https://detached-audio-2.example.com")
        )
        let loaded2 = await waitUntil {
            tab2.presentation.currentURL?.host == "detached-audio-2.example.com"
                && !tab2.presentation.isLoading
        }
        XCTAssertTrue(loaded2)
        _ = try? await tab2.webView.evaluateJavaScript(
            "void window.detachedPlayer.play().catch(() => {});"
        )
        let playing2 = await waitUntil {
            await tab2.webView.requestMediaPlaybackState() == .playing
        }
        XCTAssertTrue(playing2)
        pool.handleMemoryWarning()
        let detected2 = await waitUntil { tab2.presentation.isAudible }
        XCTAssertTrue(detected2)
        XCTAssertTrue(pool.isTabLive(itemId: detachedItem, profileID: session.id))

        _ = try? await tab2.webView.evaluateJavaScript("window.detachedPlayer.pause();")
        let paused2 = await waitUntil {
            await tab2.webView.requestMediaPlaybackState() != .playing
        }
        XCTAssertTrue(paused2)
        pool.handleMemoryWarning()
        let evictedCritical = await waitUntil {
            !pool.isTabLive(itemId: detachedItem, profileID: session.id)
        }
        XCTAssertTrue(evictedCritical)
    }

    // 6c. Regression #3 (strict LRU ordering): limit 2, older committed A, newer blank B, request C.
    // When A is silent -> A alone is evicted (B and C stay live).
    // When A plays detached audio -> B alone is evicted (A and C stay live).
    func testNormalPressureEvictionPreservesStrictLRUOrderWithCommittedAndBlankTabs() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id

        let hostWindow = UIApplication.shared.connectedScenes
            .compactMap { $0 as? UIWindowScene }
            .flatMap(\.windows)
            .first
        let wavBase64 = makeSilentWAVBase64(durationSeconds: 5)

        // Case 1: Older committed A is silent, newer B is blank, open C -> A alone is evicted.
        do {
            let itemA = try session.workspace.addTemporaryItem(spaceId: spaceId)
            let itemB = try session.workspace.addTemporaryItem(spaceId: spaceId)
            let itemC = try session.workspace.addTemporaryItem(spaceId: spaceId)
            try session.refreshSnapshot()

            let pool = WebViewPool(maxLiveTabs: 2)
            let tabA = try XCTUnwrap(
                pool.liveTab(for: itemA, in: session, initialURL: nil, createIfNeeded: true)
            )
            tabA.loadHTMLString(
                "<html><head><title>Silent A</title></head><body>quiet</body></html>",
                baseURL: URL(string: "https://silent-a.example.com")
            )
            let loadedA = await waitUntil {
                tabA.presentation.currentURL?.host == "silent-a.example.com"
                    && !tabA.presentation.isLoading
            }
            XCTAssertTrue(loadedA)

            // B is newer than A and blank (no committed document).
            _ = try XCTUnwrap(
                pool.liveTab(for: itemB, in: session, initialURL: nil, createIfNeeded: true)
            )

            // Opening C exceeds limit 2: must await A's check and evict A alone, NOT B.
            _ = try XCTUnwrap(
                pool.liveTab(for: itemC, in: session, initialURL: nil, createIfNeeded: true)
            )

            let evictedA = await waitUntil {
                !pool.isTabLive(itemId: itemA, profileID: session.id)
            }
            XCTAssertTrue(evictedA, "Expected older silent committed tab A to be evicted")
            XCTAssertTrue(pool.isTabLive(itemId: itemB, profileID: session.id))
            XCTAssertTrue(pool.isTabLive(itemId: itemC, profileID: session.id))
            XCTAssertEqual(pool.liveTabs.count, 2)
        }

        // Case 2: Older committed A plays detached audio, newer B is blank, open C -> B alone is evicted.
        do {
            let itemA = try session.workspace.addTemporaryItem(spaceId: spaceId)
            let itemB = try session.workspace.addTemporaryItem(spaceId: spaceId)
            let itemC = try session.workspace.addTemporaryItem(spaceId: spaceId)
            try session.refreshSnapshot()

            let pool = WebViewPool(
                maxLiveTabs: 2,
                configurationCustomizers: [AutoplayMediaCustomizer()]
            )
            let tabA = try XCTUnwrap(
                pool.liveTab(for: itemA, in: session, initialURL: nil, createIfNeeded: true)
            )
            tabA.webView.frame = CGRect(x: 0, y: 0, width: 320, height: 240)
            hostWindow?.addSubview(tabA.webView)
            defer { tabA.webView.removeFromSuperview() }

            tabA.loadHTMLString(
                """
                <html><body>
                  <script>
                    window.detachedPlayer = new Audio("data:audio/wav;base64,\(wavBase64)");
                    window.detachedPlayer.loop = true;
                  </script>
                </body></html>
                """,
                baseURL: URL(string: "https://playing-a.example.com")
            )
            let loadedA = await waitUntil {
                tabA.presentation.currentURL?.host == "playing-a.example.com"
                    && !tabA.presentation.isLoading
            }
            XCTAssertTrue(loadedA)

            _ = try? await tabA.webView.evaluateJavaScript(
                "void window.detachedPlayer.play().catch(() => {});"
            )
            let playingA = await waitUntil {
                await tabA.webView.requestMediaPlaybackState() == .playing
            }
            XCTAssertTrue(playingA)

            // B is newer than A and blank.
            _ = try XCTUnwrap(
                pool.liveTab(for: itemB, in: session, initialURL: nil, createIfNeeded: true)
            )

            // Opening C checks A first (protected because playing), then evicts B alone.
            _ = try XCTUnwrap(
                pool.liveTab(for: itemC, in: session, initialURL: nil, createIfNeeded: true)
            )

            let evictedB = await waitUntil {
                !pool.isTabLive(itemId: itemB, profileID: session.id)
            }
            XCTAssertTrue(evictedB, "Expected newer blank tab B to be evicted while A plays audio")
            XCTAssertTrue(pool.isTabLive(itemId: itemA, profileID: session.id))
            XCTAssertTrue(pool.isTabLive(itemId: itemC, profileID: session.id))
            XCTAssertEqual(pool.liveTabs.count, 2)
        }
    }

    // 7. Blocking Issue 5: WKNavigationResponse interceptor cancellation & fallback with real WebKit responses.
    func testNavigationResponseInterceptionCancelAndFallback() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let itemId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let interceptor = StubResponseInterceptor()
        let pool = WebViewPool(
            configurationCustomizers: [TestSchemeCustomizer()],
            navigationInterceptors: [interceptor]
        )
        let tab = try XCTUnwrap(
            pool.liveTab(for: itemId, in: session, initialURL: nil, createIfNeeded: true)
        )

        // Cancellation path: interceptor returns .cancel for RSS XML response.
        interceptor.responsePolicy = .cancel
        let feedURL = try XCTUnwrap(URL(string: "myarc-test://blog/feed.xml"))
        tab.load(feedURL)

        let interceptedCancel = await waitUntil {
            interceptor.receivedMIMETypes.count == 1 && !tab.presentation.isLoading
        }
        XCTAssertTrue(interceptedCancel)
        XCTAssertEqual(interceptor.receivedMIMETypes, ["application/rss+xml"])
        XCTAssertTrue(interceptor.committedURLs.isEmpty)
        XCTAssertNotEqual(tab.presentation.currentURL, feedURL)

        // Fallback path: interceptor returns nil -> defaults to .allow and page finishes loading.
        interceptor.responsePolicy = nil
        let htmlURL = try XCTUnwrap(URL(string: "myarc-test://blog/index.html"))
        tab.load(htmlURL)

        let allowedLoaded = await waitUntil {
            interceptor.receivedMIMETypes.count == 2 && tab.presentation.title == "Allowed Page"
        }
        XCTAssertTrue(allowedLoaded)
        XCTAssertEqual(interceptor.receivedMIMETypes, ["application/rss+xml", "text/html"])
        XCTAssertEqual(interceptor.committedURLs, [htmlURL])
    }

    // 8. Blocking Issue 6 + Profile-partitioned cache: link icon discovery, priority over cached fallback,
    // clearing on offline navigation, and per-Profile cache isolation.
    func testFaviconLinkDiscoveryPriorityOfflineClearAndProfilePartitioning() async throws {
        let root = makeRoot()
        defer {
            StubFaviconURLProtocol.handlerLock.withLock { $0 = nil }
            cleanup(root)
        }

        let pngData = StubFaviconURLProtocol.makeTinyPNG()
        let cacheDir = root.appendingPathComponent("favicons", isDirectory: true)
        let fetcher = FaviconFetcher(cacheDirectory: cacheDir, session: makeStubFaviconSession())

        let profileA = UUID()
        let profileB = UUID()
        let pageURL = try XCTUnwrap(URL(string: "https://site.example/articles"))
        let defaultIconURL = try XCTUnwrap(URL(string: "https://site.example/favicon.ico"))
        let explicitIconURL = try XCTUnwrap(URL(string: "https://site.example/assets/brand.png"))

        // Step A: Cache default /favicon.ico under profileA.
        StubFaviconURLProtocol.handlerLock.withLock { handler in
            handler = { req in
                if req.url == defaultIconURL || req.url == explicitIconURL {
                    return (200, pngData)
                }
                return nil
            }
        }
        let defaultResult = await fetcher.fetch(for: pageURL, linkIconURL: nil, profileID: profileA)
        XCTAssertEqual(defaultResult, .imageData(pngData, sourceURL: defaultIconURL))

        // Step B: An uncached explicit <link rel="icon"> must beat the cached /favicon.ico fallback!
        let explicitResult = await fetcher.fetch(
            for: pageURL,
            linkIconURL: explicitIconURL,
            profileID: profileA
        )
        XCTAssertEqual(explicitResult, .imageData(pngData, sourceURL: explicitIconURL))

        // Step C: Go offline -> profileA hits its cache, profileB must NOT see profileA's cached icon!
        StubFaviconURLProtocol.handlerLock.withLock { $0 = nil }
        let profileACached = await fetcher.fetch(
            for: pageURL,
            linkIconURL: explicitIconURL,
            profileID: profileA
        )
        XCTAssertEqual(profileACached, .imageData(pngData, sourceURL: explicitIconURL))
        let profileBMiss = await fetcher.fetch(
            for: pageURL,
            linkIconURL: explicitIconURL,
            profileID: profileB
        )
        XCTAssertEqual(profileBMiss, .monogram("S"))

        // Step D: End-to-end WebTabController discovers <link rel="icon"> on an icon-only page,
        // and clears faviconURL when navigating to an offline site.
        let iconOnlyURL = try XCTUnwrap(URL(string: "https://icon-only.example/custom.png"))
        StubFaviconURLProtocol.handlerLock.withLock { handler in
            handler = { req in
                req.url == iconOnlyURL ? (200, pngData) : nil
            }
        }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let itemId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool(faviconFetcher: fetcher)
        let tab = try XCTUnwrap(
            pool.liveTab(for: itemId, in: session, initialURL: nil, createIfNeeded: true)
        )

        tab.loadHTMLString(
            """
            <html><head>
              <title>Icon Page</title>
              <link rel="icon" href="/custom.png">
            </head><body>ok</body></html>
            """,
            baseURL: URL(string: "https://icon-only.example/")
        )

        let discovered = await waitUntil { tab.presentation.faviconURL == iconOnlyURL }
        XCTAssertTrue(discovered, "Expected discovered link icon; got \(String(describing: tab.presentation.faviconURL))")

        // Navigate to an offline page -> old favicon must be cleared, not retained!
        tab.loadHTMLString(
            "<html><head><title>Offline Page</title></head><body>offline</body></html>",
            baseURL: URL(string: "https://offline.example/")
        )

        let cleared = await waitUntil {
            tab.presentation.title == "Offline Page" && tab.presentation.faviconURL == nil
        }
        XCTAssertTrue(cleared, "Expected faviconURL to clear on offline navigation; got \(tab.presentation)")
    }

    // 9. Weak-reference deallocation test with pending debounced title and favicon work.
    func testWebTabControllerDeallocatesCleanlyWithPendingWork() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let itemId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool()
        weak var weakController: WebTabController?

        do {
            let tab = try XCTUnwrap(
                pool.liveTab(for: itemId, in: session, initialURL: nil, createIfNeeded: true)
            )
            weakController = tab
            tab.loadHTMLString(
                "<title>Pending Title Persist</title>",
                baseURL: URL(string: "https://dealloc.example/")
            )
            let gotTitle = await waitUntil { tab.presentation.title == "Pending Title Persist" }
            XCTAssertTrue(gotTitle)
            // Close immediately while debounced title persist & favicon tasks may still be pending.
            pool.closeLiveTab(itemId: itemId, profileID: session.id)
        }

        let deallocated = await waitUntil { weakController == nil }
        XCTAssertTrue(deallocated, "WebTabController should deallocate with zero retain cycles")
    }

    // Bonus: FaviconFetcher monogram fallback & UndoClose split restoration.
    func testFaviconMonogramAndSplitReopen() throws {
        XCTAssertEqual(FaviconFetcher.monogram(for: URL(string: "https://www.github.com/")), "G")
        XCTAssertEqual(FaviconFetcher.monogram(for: URL(string: "https://mail.google.com/")), "M")
        XCTAssertEqual(FaviconFetcher.monogram(for: nil), "•")

        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let leftId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        let rightId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        _ = try session.workspace.createSplit(leftItemId: leftId, rightItemId: rightId)
        try session.refreshSnapshot()

        let rightItem = try XCTUnwrap(
            session.sidebarSnapshot.temporary.first(where: { $0.id == rightId })
        )
        let pool = WebViewPool()
        try pool.closeTabAndRecordUndo(
            item: rightItem,
            in: session,
            currentURL: URL(string: "https://example.org/right"),
            currentTitle: "Right Pane",
            splitPartner: (itemId: leftId, side: .right)
        )
        XCTAssertTrue(session.sidebarSnapshot.splits.isEmpty)

        let restoredId = try XCTUnwrap(try pool.undoClose(in: session, windowId: session.windowId))
        XCTAssertEqual(session.sidebarSnapshot.splits.count, 1)
        XCTAssertEqual(session.sidebarSnapshot.splits.first?.left, leftId)
        XCTAssertEqual(session.sidebarSnapshot.splits.first?.right, restoredId)
    }
}
