import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage
import os
import WebKit

/// Extension hook for navigation policy interception (Peek routing in t014,
/// RSS feed sniffing / fragment commands in t016).
public protocol WebTabNavigationIntercepting: AnyObject, Sendable {
    @MainActor
    func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationAction: WKNavigationAction
    ) -> WKNavigationActionPolicy?

    @MainActor
    func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationResponse: WKNavigationResponse
    ) -> WKNavigationResponsePolicy?

    @MainActor
    func webTab(
        _ controller: WebTabController,
        handleNewWindow navigationAction: WKNavigationAction
    ) -> Bool

    @MainActor
    func webTab(_ controller: WebTabController, didCommit url: URL?)

    @MainActor
    func webTab(_ controller: WebTabController, didFinish url: URL?)

    @MainActor
    func webTabDidClose(profileID: UUID, itemId: UInt64)
}

public extension WebTabNavigationIntercepting {
    @MainActor
    func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationAction: WKNavigationAction
    ) -> WKNavigationActionPolicy? {
        nil
    }

    @MainActor
    func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationResponse: WKNavigationResponse
    ) -> WKNavigationResponsePolicy? {
        nil
    }

    @MainActor
    func webTab(
        _ controller: WebTabController,
        handleNewWindow navigationAction: WKNavigationAction
    ) -> Bool {
        false
    }

    @MainActor
    func webTab(_ controller: WebTabController, didCommit url: URL?) {}

    @MainActor
    func webTab(_ controller: WebTabController, didFinish url: URL?) {}

    @MainActor
    func webTabDidClose(profileID: UUID, itemId: UInt64) {}
}

/// Extension hook for customizing `WKWebViewConfiguration` and its
/// `WKUserContentController` (Boosts in t017, Content Blocker in t018).
@MainActor
public protocol WebTabConfigurationCustomizing: AnyObject {
    func customize(
        configuration: WKWebViewConfiguration,
        userContentController: WKUserContentController,
        profileID: UUID,
        itemId: UInt64
    )
}

/// Breaks the strong reference cycle between `WKUserContentController` and `WebTabController`.
private final class WeakScriptMessageHandler: NSObject, WKScriptMessageHandler {
    weak var target: WebTabController?

    init(target: WebTabController) {
        self.target = target
    }

    func userContentController(
        _ userContentController: WKUserContentController,
        didReceive message: WKScriptMessage
    ) {
        MainActor.assumeIsolated {
            target?.handleScriptMessage(message)
        }
    }
}

/// Wraps one live `WKWebView` bound to a `(profileID, itemId)` pair, observing
/// WebKit state via KVO and synchronizing titles, badges, media playback, favicons,
/// and URLs with Rust.
@MainActor
public final class WebTabController: NSObject, ObservableObject, WKNavigationDelegate, WKUIDelegate {
    private static let mediaWorld = WKContentWorld.world(name: "myarc.media")
    private static let mediaMessageName = "myarcMediaState"
    private static let titlePersistDebounceNanoseconds: UInt64 = 250_000_000

    private static let mediaObserverScriptSource = """
    (() => {
      if (window.__myarcMediaHookInstalled) return;
      window.__myarcMediaHookInstalled = true;
      const report = () => {
        let playing = false;
        const nodes = document.querySelectorAll('audio, video');
        for (const el of nodes) {
          if (!el.paused && !el.ended && !el.muted && el.volume > 0) {
            playing = true;
            break;
          }
        }
        try {
          window.webkit.messageHandlers.myarcMediaState.postMessage({ playing });
        } catch (_) {}
      };
      for (const evt of ['play', 'playing', 'pause', 'ended', 'volumechange', 'emptied']) {
        document.addEventListener(evt, report, true);
      }
    })();
    """

    private static let linkIconDiscoveryScript = """
    const selectors = [
      'link[rel="icon"]',
      'link[rel="shortcut icon"]',
      'link[rel~="icon"]',
      'link[rel="apple-touch-icon"]'
    ];
    for (const sel of selectors) {
      const el = document.querySelector(sel);
      if (el) {
        const raw = el.getAttribute('href');
        if (raw && raw.trim().length > 0) {
          try {
            return new URL(raw.trim(), document.baseURI).href;
          } catch (_) {
            return raw.trim();
          }
        }
      }
    }
    return null;
    """

    private struct TaskHandles: Sendable {
        var titlePersist: Task<Void, Never>?
        var favicon: Task<Void, Never>?
        var mediaRefresh: Task<Void, Never>?
        var audibleMonitor: Task<Void, Never>?
        var heyUnreadPoll: Task<Void, Never>?

        mutating func cancelAll() {
            titlePersist?.cancel()
            titlePersist = nil
            favicon?.cancel()
            favicon = nil
            mediaRefresh?.cancel()
            mediaRefresh = nil
            audibleMonitor?.cancel()
            audibleMonitor = nil
            heyUnreadPoll?.cancel()
            heyUnreadPoll = nil
        }
    }

    public let profileID: UUID
    public let itemId: UInt64
    public let webView: WKWebView
    public let userContentController: WKUserContentController

    @Published public private(set) var presentation: TabPresentation

    public var canonicalURL: URL? {
        didSet {
            recomputeNavigatedAway(liveURL: presentation.currentURL)
        }
    }

    /// The real feed URL being displayed by the synthetic viewer document.
    /// Substituted wherever the viewer's reserved origin would otherwise leak.
    public var syntheticViewerURL: URL?

    public var placement: PlacementDTO
    public var navigationInterceptors: [any WebTabNavigationIntercepting]
    public var onPresentationChange: ((TabPresentation) -> Void)?

    private weak var session: ProfileSession?
    private let faviconFetcher: FaviconFetcher
    private var isInvalidated = false
    private var faviconGeneration: UInt64 = 0
    private var hasInstalledMediaHandler = false
    public private(set) var hasCommittedDocument = false
    public private(set) var committedURL: URL?

    private let taskStore = OSAllocatedUnfairLock<TaskHandles>(initialState: TaskHandles())
    nonisolated(unsafe) private var observations: [NSKeyValueObservation] = []

    public init(
        profileSession: ProfileSession,
        itemId: UInt64,
        placement: PlacementDTO,
        canonicalURL: URL? = nil,
        initialPresentation: TabPresentation? = nil,
        configurationCustomizers: [any WebTabConfigurationCustomizing] = [],
        navigationInterceptors: [any WebTabNavigationIntercepting] = [],
        faviconFetcher: FaviconFetcher = .shared
    ) {
        self.profileID = profileSession.id
        self.itemId = itemId
        self.session = profileSession
        self.placement = placement
        self.canonicalURL = canonicalURL
        self.navigationInterceptors = navigationInterceptors
        self.faviconFetcher = faviconFetcher

        let contentController = WKUserContentController()
        self.userContentController = contentController

        let configuration = WKWebViewConfiguration()
        configuration.websiteDataStore = profileSession.websiteDataStore
        configuration.defaultWebpagePreferences.preferredContentMode = .desktop
        configuration.allowsInlineMediaPlayback = true
        configuration.allowsPictureInPictureMediaPlayback = true
        configuration.userContentController = contentController

        for customizer in configurationCustomizers {
            customizer.customize(
                configuration: configuration,
                userContentController: contentController,
                profileID: profileSession.id,
                itemId: itemId
            )
        }

        // Reassert Profile storage isolation and dedicated content controller after customizer hooks.
        configuration.websiteDataStore = profileSession.websiteDataStore
        configuration.userContentController = contentController

        let mediaScript = WKUserScript(
            source: Self.mediaObserverScriptSource,
            injectionTime: .atDocumentEnd,
            forMainFrameOnly: false,
            in: Self.mediaWorld
        )
        contentController.addUserScript(mediaScript)

        self.webView = WKWebView(frame: .zero, configuration: configuration)

        var seed = initialPresentation ?? TabPresentation(itemId: itemId)
        seed.itemId = itemId
        seed.isLive = true
        self.presentation = seed

        super.init()

        let weakHandler = WeakScriptMessageHandler(target: self)
        contentController.add(weakHandler, contentWorld: Self.mediaWorld, name: Self.mediaMessageName)
        self.hasInstalledMediaHandler = true

        self.webView.navigationDelegate = self
        self.webView.uiDelegate = self
        installKVOObservations()
    }

    deinit {
        for observation in observations {
            observation.invalidate()
        }
        observations.removeAll()
        taskStore.withLock { $0.cancelAll() }
    }

    // MARK: - Navigation

    public func load(_ url: URL) {
        guard !isInvalidated else { return }
        if url.host?.lowercased() != FeedNavigationInterceptor.viewerHost {
            syntheticViewerURL = nil
        }
        webView.load(URLRequest(url: url))
    }

    @discardableResult
    public func loadHTMLString(_ html: String, baseURL: URL? = nil) -> WKNavigation? {
        guard !isInvalidated else { return nil }
        return webView.loadHTMLString(html, baseURL: baseURL)
    }

    public func reload() {
        guard !isInvalidated else { return }
        webView.reload()
    }

    public func stopLoading() {
        guard !isInvalidated else { return }
        webView.stopLoading()
    }

    public func goBack() {
        guard !isInvalidated, webView.canGoBack else { return }
        webView.goBack()
    }

    public func goForward() {
        guard !isInvalidated, webView.canGoForward else { return }
        webView.goForward()
    }

    public func resetToCanonicalURL(_ url: URL) {
        guard !isInvalidated else { return }
        canonicalURL = url
        updatePresentation { $0.navigatedAwayFromCanonical = false }
        load(url)
    }

    public func evaluateInPreviewWorld(
        _ js: String,
        arguments: [String: Any] = [:]
    ) async throws -> Any? {
        guard !isInvalidated else { return nil }
        return try await webView.callAsyncJavaScript(
            js,
            arguments: arguments,
            in: nil,
            contentWorld: PreviewScripts.previewWorld
        )
    }

    /// Queries WebKit's public media playback state and conservatively marks
    /// playing unmuted tabs as audible so they are protected from eviction.
    @discardableResult
    public func refreshMediaPlaybackState() async -> Bool {
        guard !isInvalidated else { return false }
        let state = await webView.requestMediaPlaybackState()
        guard !isInvalidated else { return false }
        let playing = (state == .playing) && !presentation.isMuted
        updatePresentation { $0.isAudible = playing }
        if playing {
            startAudibleMonitorIfNeeded()
        } else {
            stopAudibleMonitor()
        }
        return playing
    }

    // MARK: - Metadata & state hooks

    public func updateItemMetadata(canonicalURL: URL?, placement: PlacementDTO) {
        self.placement = placement
        self.canonicalURL = canonicalURL
    }

    public func setAudible(_ isAudible: Bool) {
        let effective = isAudible && !presentation.isMuted
        updatePresentation { $0.isAudible = effective }
        if effective {
            startAudibleMonitorIfNeeded()
        } else {
            stopAudibleMonitor()
        }
    }

    public func setMuted(_ isMuted: Bool) {
        updatePresentation {
            $0.isMuted = isMuted
            if isMuted {
                $0.isAudible = false
            }
        }
        if isMuted {
            stopAudibleMonitor()
        }
    }

    public func setDOMUnreadCount(_ count: UInt32) {
        updatePresentation { $0.domUnreadCount = count }
    }

    public func invalidate() {
        guard !isInvalidated else { return }
        isInvalidated = true
        faviconGeneration &+= 1
        for observation in observations {
            observation.invalidate()
        }
        observations.removeAll()
        taskStore.withLock { $0.cancelAll() }
        if hasInstalledMediaHandler {
            userContentController.removeScriptMessageHandler(
                forName: Self.mediaMessageName,
                contentWorld: Self.mediaWorld
            )
            hasInstalledMediaHandler = false
        }
        webView.stopLoading()
        webView.navigationDelegate = nil
        webView.uiDelegate = nil
        updatePresentation {
            $0.isLive = false
            $0.isLoading = false
            $0.isAudible = false
            $0.estimatedProgress = 0
        }
    }

    // MARK: - Media script message handling

    fileprivate func handleScriptMessage(_ message: WKScriptMessage) {
        guard !isInvalidated, message.name == Self.mediaMessageName else { return }
        if let body = message.body as? [String: Any], let playing = body["playing"] as? Bool {
            if playing {
                let effective = !presentation.isMuted
                updatePresentation { $0.isAudible = effective }
                if effective {
                    startAudibleMonitorIfNeeded()
                }
            } else {
                // Re-check WebKit's overall media playback state before clearing protection.
                let task = Task<Void, Never> { @MainActor [weak self] in
                    guard let self else { return }
                    await self.refreshMediaPlaybackState()
                }
                taskStore.withLock { handles in
                    handles.mediaRefresh?.cancel()
                    handles.mediaRefresh = task
                }
            }
        }
    }

    private func startAudibleMonitorIfNeeded() {
        guard !isInvalidated else { return }
        let alreadyRunning = taskStore.withLock { $0.audibleMonitor != nil }
        guard !alreadyRunning else { return }

        let task = Task<Void, Never> { @MainActor [weak self] in
            while !Task.isCancelled {
                do {
                    try await Task.sleep(nanoseconds: 250_000_000)
                } catch {
                    return
                }
                guard let self, !self.isInvalidated else { return }
                let stillPlaying = await self.refreshMediaPlaybackState()
                if !stillPlaying {
                    return
                }
            }
        }
        taskStore.withLock { handles in
            handles.audibleMonitor = task
        }
    }

    private func stopAudibleMonitor() {
        taskStore.withLock { handles in
            handles.audibleMonitor?.cancel()
            handles.audibleMonitor = nil
        }
    }

    // MARK: - WKNavigationDelegate

    public func webView(
        _ webView: WKWebView,
        decidePolicyFor navigationAction: WKNavigationAction,
        decisionHandler: @escaping @MainActor (WKNavigationActionPolicy) -> Void
    ) {
        for interceptor in navigationInterceptors {
            if let policy = interceptor.webTab(self, decidePolicyFor: navigationAction) {
                decisionHandler(policy)
                return
            }
        }
        decisionHandler(.allow)
    }

    public func webView(
        _ webView: WKWebView,
        decidePolicyFor navigationResponse: WKNavigationResponse,
        decisionHandler: @escaping @MainActor (WKNavigationResponsePolicy) -> Void
    ) {
        for interceptor in navigationInterceptors {
            if let policy = interceptor.webTab(self, decidePolicyFor: navigationResponse) {
                decisionHandler(policy)
                return
            }
        }
        decisionHandler(.allow)
    }

    public func webView(
        _ webView: WKWebView,
        createWebViewWith configuration: WKWebViewConfiguration,
        for navigationAction: WKNavigationAction,
        windowFeatures: WKWindowFeatures
    ) -> WKWebView? {
        for interceptor in navigationInterceptors {
            if interceptor.webTab(self, handleNewWindow: navigationAction) {
                return nil
            }
        }
        return nil
    }

    public func webView(_ webView: WKWebView, didCommit navigation: WKNavigation!) {
        guard !isInvalidated else { return }
        hasCommittedDocument = true
        let committedURL = webView.url
        self.committedURL = committedURL
        if let committedURL,
            committedURL.host?.lowercased() != FeedNavigationInterceptor.viewerHost
        {
            syntheticViewerURL = nil
        }

        // New document: bump generation, cancel stale favicon/HEY poll work, clear old
        // icon, reset media state, and drop HEY unread counts outside app.hey.com.
        faviconGeneration &+= 1
        stopAudibleMonitor()
        taskStore.withLock { handles in
            handles.favicon?.cancel()
            handles.favicon = nil
            handles.heyUnreadPoll?.cancel()
            handles.heyUnreadPoll = nil
        }
        updatePresentation {
            $0.faviconURL = nil
            $0.isAudible = false
            if PreviewKind.detect(for: committedURL) != .hey {
                $0.domUnreadCount = 0
            }
        }

        handleURLChange(committedURL, committed: true)
        for interceptor in navigationInterceptors {
            interceptor.webTab(self, didCommit: committedURL)
        }
    }

    public func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        guard !isInvalidated else { return }
        committedURL = webView.url
        handleURLChange(webView.url, committed: true)
        handleTitleChange(webView.title)
        updatePresentation {
            $0.isLoading = webView.isLoading
            $0.estimatedProgress = webView.estimatedProgress
            $0.canGoBack = webView.canGoBack
            $0.canGoForward = webView.canGoForward
        }
        if let finishedURL = displayURL(for: webView.url) {
            scheduleFaviconDiscoveryAndFetch(for: finishedURL, generation: faviconGeneration)
        }
        if PreviewKind.detect(for: committedURL) == .hey {
            let generation = faviconGeneration
            let task = Task { @MainActor [weak self] in
                guard let self, !self.isInvalidated else { return }
                guard let count = await FavoritePreviewExtractor().pollHeyUnreadCount(in: self) else {
                    return
                }
                guard !self.isInvalidated, !Task.isCancelled,
                    self.faviconGeneration == generation,
                    PreviewKind.detect(for: self.committedURL) == .hey
                else { return }
                self.setDOMUnreadCount(count)
            }
            taskStore.withLock { handles in
                handles.heyUnreadPoll?.cancel()
                handles.heyUnreadPoll = task
            }
        }
        for interceptor in navigationInterceptors {
            interceptor.webTab(self, didFinish: webView.url)
        }
    }

    public func webView(
        _ webView: WKWebView,
        didFail navigation: WKNavigation!,
        withError error: any Error
    ) {
        guard !isInvalidated else { return }
        updatePresentation { $0.isLoading = false }
    }

    public func webView(
        _ webView: WKWebView,
        didFailProvisionalNavigation navigation: WKNavigation!,
        withError error: any Error
    ) {
        guard !isInvalidated else { return }
        let revertedURL = displayURL(for: webView.url)
        updatePresentation {
            $0.isLoading = false
            $0.currentURL = revertedURL
        }
        recomputeNavigatedAway(liveURL: revertedURL)
    }

    // MARK: - KVO

    private func installKVOObservations() {
        observations = [
            webView.observe(\.title, options: [.initial, .new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    self?.handleTitleChange(webView.title)
                }
            },
            webView.observe(\.url, options: [.initial, .new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    self?.handleURLChange(webView.url, committed: false)
                }
            },
            webView.observe(\.isLoading, options: [.initial, .new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    self?.updatePresentation { $0.isLoading = webView.isLoading }
                }
            },
            webView.observe(\.estimatedProgress, options: [.initial, .new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    self?.updatePresentation { $0.estimatedProgress = webView.estimatedProgress }
                }
            },
            webView.observe(\.canGoBack, options: [.initial, .new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    self?.updatePresentation { $0.canGoBack = webView.canGoBack }
                }
            },
            webView.observe(\.canGoForward, options: [.initial, .new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    self?.updatePresentation { $0.canGoForward = webView.canGoForward }
                }
            },
        ]
    }

    private func handleTitleChange(_ rawTitle: String?) {
        guard !isInvalidated else { return }
        let newTitle = rawTitle ?? ""
        // Do not overwrite a seeded dormant title with an empty string before any URL is loaded.
        if newTitle.isEmpty, webView.url == nil, !presentation.title.isEmpty {
            return
        }
        let parsedBadge = (try? WorkspaceEngine.parseTitleBadge(newTitle)) ?? .none
        let titleChanged = presentation.title != newTitle
        updatePresentation {
            $0.title = newTitle
            $0.titleBadge = parsedBadge
        }
        if titleChanged, !newTitle.isEmpty {
            scheduleDebouncedTitlePersist(newTitle)
        }
    }

    private func handleURLChange(_ newURL: URL?, committed: Bool) {
        guard !isInvalidated else { return }
        if let newURL {
            guard let resolvedURL = displayURL(for: newURL) else { return }
            updatePresentation { $0.currentURL = resolvedURL }
            recomputeNavigatedAway(liveURL: resolvedURL)
            if committed,
                case .temporary = placement,
                !Self.isBlankURL(resolvedURL),
                let session
            {
                _ = try? session.workspace.setTemporaryPage(
                    itemId: itemId,
                    url: resolvedURL.absoluteString,
                    title: presentation.title
                )
            }
        }
    }

    private func displayURL(for url: URL?) -> URL? {
        guard let url else { return nil }
        if url.host?.lowercased() == FeedNavigationInterceptor.viewerHost {
            return syntheticViewerURL ?? canonicalURL
        }
        return url
    }

    private func recomputeNavigatedAway(liveURL: URL?) {
        let away: Bool
        if let canonicalURL, let liveURL, !Self.isBlankURL(liveURL) {
            away = !Self.urlsMatchCanonical(live: liveURL, canonical: canonicalURL)
        } else {
            away = false
        }
        updatePresentation { $0.navigatedAwayFromCanonical = away }
    }

    private func scheduleDebouncedTitlePersist(_ title: String) {
        let task = Task { @MainActor [weak self] in
            do {
                try await Task.sleep(nanoseconds: Self.titlePersistDebounceNanoseconds)
            } catch {
                return
            }
            guard let self, !self.isInvalidated, let session = self.session else { return }
            _ = try? session.workspace.setTitle(itemId: self.itemId, title: title)
        }
        taskStore.withLock { handles in
            handles.titlePersist?.cancel()
            handles.titlePersist = task
        }
    }

    private func scheduleFaviconDiscoveryAndFetch(for pageURL: URL, generation: UInt64) {
        guard !Self.isBlankURL(pageURL) else { return }
        let fetcher = faviconFetcher
        let scopedProfileID = profileID
        let task = Task { @MainActor [weak self] in
            guard let self, !self.isInvalidated, self.faviconGeneration == generation else { return }

            let linkIconURL: URL?
            if let href = (try? await self.evaluateInPreviewWorld(Self.linkIconDiscoveryScript)) as? String,
                !href.isEmpty
            {
                linkIconURL = URL(string: href, relativeTo: pageURL)?.absoluteURL
            } else {
                linkIconURL = nil
            }

            guard !self.isInvalidated, !Task.isCancelled, self.faviconGeneration == generation else {
                return
            }

            let result = await fetcher.fetch(
                for: pageURL,
                linkIconURL: linkIconURL,
                profileID: scopedProfileID
            )

            guard !self.isInvalidated, !Task.isCancelled, self.faviconGeneration == generation else {
                return
            }

            switch result {
            case .imageData(_, let sourceURL):
                self.updatePresentation { $0.faviconURL = sourceURL }
            case .monogram:
                self.updatePresentation { $0.faviconURL = nil }
            }
        }
        taskStore.withLock { handles in
            handles.favicon?.cancel()
            handles.favicon = task
        }
    }

    private func updatePresentation(_ mutate: (inout TabPresentation) -> Void) {
        var next = presentation
        mutate(&next)
        guard next != presentation else { return }
        presentation = next
        onPresentationChange?(next)
    }

    // MARK: - URL comparison

    private static func isBlankURL(_ url: URL) -> Bool {
        url.absoluteString.lowercased() == "about:blank"
    }

    public static func urlsMatchCanonical(live: URL, canonical: URL) -> Bool {
        if live == canonical {
            return true
        }
        guard let a = URLComponents(url: live, resolvingAgainstBaseURL: true),
            let b = URLComponents(url: canonical, resolvingAgainstBaseURL: true)
        else {
            return live.absoluteString == canonical.absoluteString
        }
        let normalizedPathA = a.path.isEmpty ? "/" : a.path
        let normalizedPathB = b.path.isEmpty ? "/" : b.path
        return a.scheme?.lowercased() == b.scheme?.lowercased()
            && a.host?.lowercased() == b.host?.lowercased()
            && a.port == b.port
            && normalizedPathA == normalizedPathB
            && a.query == b.query
            && a.fragment == b.fragment
    }
}
