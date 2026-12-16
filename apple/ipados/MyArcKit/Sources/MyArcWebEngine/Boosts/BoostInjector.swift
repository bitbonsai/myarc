import Foundation
import MyArcCoreFFI
import MyArcStorage
import WebKit

/// Compiles persisted Boosts with Rust and applies the resulting CSS through a
/// fixed, textContent-only applicator in an isolated content world.
@MainActor
public final class BoostInjector: NSObject, WebTabConfigurationCustomizing, WebTabNavigationIntercepting {
    public static let killSwitchDefaultsKey = "myarc.boosts.killSwitchEnabled"
    public static let contentWorld = WKContentWorld.world(name: "myarc.boosts")
    public static let styleElementID = "myarc-boost-css"
    private static let documentReadyMessageName = "myarcBoostReady"

    private struct OriginParts {
        let scheme: String
        let host: String
        let port: String
        let origin: String
    }

    private let registry: ProfileRegistry
    public private(set) var lastError: String?

    public init(registry: ProfileRegistry) {
        self.registry = registry
        super.init()
    }

    public var isKillSwitchEnabled: Bool {
        UserDefaults.standard.bool(forKey: Self.killSwitchDefaultsKey)
    }

    // MARK: - Origin extraction

    /// Canonical `scheme://host[:port]` for HTTP(S) URLs; nil for non-web pages.
    public static func canonicalOrigin(for url: URL?) -> String? {
        guard let url, let parts = originParts(for: url) else { return nil }
        return parts.origin
    }

    /// Returns true when `pageOrigin` is the allowed origin or a dot-boundary subdomain.
    public static func origin(
        _ allowedOrigin: String,
        matchesPage pageOrigin: String,
        includeSubdomains: Bool
    ) -> Bool {
        guard let allowedURL = URL(string: allowedOrigin),
            let pageURL = URL(string: pageOrigin),
            let allowed = originParts(for: allowedURL),
            let page = originParts(for: pageURL),
            allowed.scheme == page.scheme,
            allowed.port == page.port
        else { return false }
        if allowed.host == page.host { return true }
        guard includeSubdomains else { return false }
        let allowedBare =
            allowed.host.hasPrefix("[") && allowed.host.hasSuffix("]")
            ? String(allowed.host.dropFirst().dropLast()) : allowed.host
        if allowedBare.contains(":") || allowedBare.allSatisfy({ $0.isNumber || $0 == "." }) {
            return false
        }
        return page.host.hasSuffix("." + allowed.host)
    }

    private static func originParts(for url: URL) -> OriginParts? {
        guard let components = URLComponents(url: url, resolvingAgainstBaseURL: true),
            let scheme = components.scheme?.lowercased(),
            scheme == "http" || scheme == "https",
            var host = components.host?.lowercased(), !host.isEmpty,
            !host.hasPrefix("."), !host.hasSuffix("."), !host.contains(".."),
            url.user == nil, url.password == nil
        else { return nil }
        if host.contains(":") && !host.hasPrefix("[") {
            host = "[\(host)]"
        }
        let defaultPort: UInt16 = scheme == "https" ? 443 : 80
        let portValue = components.port ?? Int(defaultPort)
        guard (1...65535).contains(portValue) else { return nil }
        let port = String(portValue)
        let suffix = UInt16(portValue) == defaultPort ? "" : ":\(port)"
        return OriginParts(
            scheme: scheme,
            host: host,
            port: port,
            origin: "\(scheme)://\(host)\(suffix)"
        )
    }

    // MARK: - Configuration-time injection

    public func customize(
        configuration: WKWebViewConfiguration,
        userContentController: WKUserContentController,
        profileID: UUID,
        itemId: UInt64
    ) {
        let handler = WeakBoostMessageHandler(injector: self, profileID: profileID)
        userContentController.add(
            handler, contentWorld: Self.contentWorld, name: Self.documentReadyMessageName)
        let script = WKUserScript(
            source: Self.documentReadyScript,
            injectionTime: .atDocumentEnd,
            forMainFrameOnly: true,
            in: Self.contentWorld
        )
        userContentController.addUserScript(script)
    }

    // MARK: - Live re-application

    /// Re-compiles Boosts for the tab's current URL and updates or removes the
    /// injected style element immediately, without reloading the page.
    public func applyCurrentBoosts(to tab: WebTabController, in session: ProfileSession) async {
        let url = tab.presentation.currentURL ?? tab.webView.url
        await applyCurrentBoosts(to: tab.webView, in: session, url: url)
    }

    private func applyCurrentBoosts(
        to webView: WKWebView,
        in session: ProfileSession,
        url: URL? = nil
    ) async {
        let origin = Self.canonicalOrigin(for: url ?? webView.url)
        let css: String
        if isKillSwitchEnabled {
            css = ""
        } else if let origin, let compiled = try? session.boosts.compileForOrigin(origin: origin) {
            css = compiled
        } else {
            css = ""
        }
        await inject(css: css, expectedOrigin: origin ?? "", into: webView)
    }

    private func inject(css: String, expectedOrigin: String, into webView: WKWebView) async {
        do {
            _ = try await webView.callAsyncJavaScript(
                Self.liveApplicatorSource,
                arguments: ["css": css, "expectedOrigin": expectedOrigin],
                in: nil,
                contentWorld: Self.contentWorld
            )
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    // MARK: - Navigation & document hooks

    public func webTab(_ controller: WebTabController, didCommit url: URL?) {
        applyAfterNavigation(to: controller)
    }

    public func webTab(_ controller: WebTabController, didFinish url: URL?) {
        applyAfterNavigation(to: controller)
    }

    private func applyAfterNavigation(to controller: WebTabController) {
        guard let session = try? registry.session(for: controller.profileID) else { return }
        Task { @MainActor [weak self, weak controller] in
            guard let self, let controller else { return }
            await self.applyCurrentBoosts(to: controller, in: session)
        }
    }

    fileprivate func documentReady(webView: WKWebView, profileID: UUID) {
        guard let session = try? registry.session(for: profileID) else { return }
        Task { @MainActor [weak self, weak webView] in
            guard let self, let webView else { return }
            await self.applyCurrentBoosts(to: webView, in: session)
        }
    }

    // MARK: - Scripts (fixed applicators only; never interpolate user JavaScript)

    private static let documentReadyScript = """
    (() => {
      try {
        window.webkit.messageHandlers.\(documentReadyMessageName).postMessage(true);
      } catch (_) {}
    })();
    """

    private static let liveApplicatorSource = """
    return (() => {
      const cssText = typeof css === 'string' ? css : '';
      const targetOrigin = typeof expectedOrigin === 'string' ? expectedOrigin : '';
      const remove = () => {
        const existing = document.getElementById('\(styleElementID)');
        if (existing) existing.remove();
      };
      const originInfo = () => {
        try {
          const protocol = window.location.protocol;
          let raw = '';
          if (protocol === 'http:' || protocol === 'https:') {
            raw = window.location.href;
          } else if (protocol === 'about:') {
            raw = document.baseURI || '';
          }
          if (!raw) return null;
          const u = new URL(raw);
          if (u.protocol !== 'http:' && u.protocol !== 'https:') return null;
          const scheme = u.protocol.slice(0, -1);
          let host = u.hostname.toLowerCase();
          if (!host) return null;
          if (host.includes(':') && !host.startsWith('[')) host = '[' + host + ']';
          const port = u.port ? u.port : (scheme === 'https' ? '443' : '80');
          const defaultPort = scheme === 'https' ? '443' : '80';
          const origin = scheme + '://' + host + (port === defaultPort ? '' : ':' + port);
          return { origin };
        } catch (_) {
          return null;
        }
      };
      const info = originInfo();
      if (!info || !targetOrigin || info.origin !== targetOrigin || !cssText) {
        remove();
        return null;
      }
      let style = document.getElementById('\(styleElementID)');
      if (!style) {
        style = document.createElement('style');
        style.id = '\(styleElementID)';
        (document.head || document.documentElement).appendChild(style);
      }
      if (style.textContent !== cssText) style.textContent = cssText;
      return true;
    })();
    """
}

/// Breaks the retain cycle between `WKUserContentController` and `BoostInjector`.
private final class WeakBoostMessageHandler: NSObject, WKScriptMessageHandler {
    weak var injector: BoostInjector?
    let profileID: UUID

    init(injector: BoostInjector, profileID: UUID) {
        self.injector = injector
        self.profileID = profileID
    }

    func userContentController(
        _ userContentController: WKUserContentController,
        didReceive message: WKScriptMessage
    ) {
        MainActor.assumeIsolated {
            guard let injector, let webView = message.webView else { return }
            injector.documentReady(webView: webView, profileID: profileID)
        }
    }
}
