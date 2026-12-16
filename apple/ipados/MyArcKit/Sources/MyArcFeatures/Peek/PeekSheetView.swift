import Combine
import MyArcCoreFFI
import SwiftUI
import UIKit
import UniformTypeIdentifiers
import WebKit

@MainActor
public struct PeekSheetView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @StateObject private var browser: PeekBrowser
    public init(peek: PeekSession, websiteDataStore: WKWebsiteDataStore) {
        _browser = StateObject(wrappedValue: PeekBrowser(websiteDataStore: websiteDataStore, url: peek.url))
    }

    public var body: some View {
        GeometryReader { geometry in
            let width = min(max(geometry.size.width * 0.84, 320), 1040)
            let height = min(max(geometry.size.height * 0.88, 320), 820)
            ZStack {
                Color.black.opacity(0.45)
                    .ignoresSafeArea()
                    .contentShape(Rectangle())
                    .onTapGesture { model.dismissPeek() }

                VStack(spacing: 0) {
                    actionBar
                    Divider()
                    PeekWebPage(webView: browser.webView)
                }
                .frame(width: width, height: height)
                .background(Color(uiColor: .systemBackground))
                .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous))
                .shadow(color: .black.opacity(0.25), radius: 24, x: 0, y: 12)
            }
        }
        .accessibilityAddTraits(.isModal)
        .onChange(of: browser.currentURL) { _, url in
            model.updatePeekURL(url)
        }
    }

    private var displayURL: URL {
        browser.currentURL ?? model.activePeek?.url ?? URL(string: "about:blank")!
    }

    private var displayText: String {
        let url = displayURL
        if let host = url.host, !host.isEmpty { return host }
        return url.absoluteString
    }

    private var actionBar: some View {
        HStack(spacing: 1) {
            Button("Back", systemImage: "chevron.left") { browser.goBack() }
                .disabled(!browser.canGoBack)
            Button("Forward", systemImage: "chevron.right") { browser.goForward() }
                .disabled(!browser.canGoForward)
            Button("Reload", systemImage: "arrow.clockwise") { browser.reload() }

            Text(displayText)
                .font(.subheadline)
                .foregroundStyle(.secondary)
                .lineLimit(1)
                .truncationMode(.middle)
                .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
                .padding(.horizontal, 8)

            Button("Expand to Tab", systemImage: "arrow.up.left.and.arrow.down.right") {
                model.expandPeekToTab()
            }
            Button("Open in Split View", systemImage: "rectangle.split.2x1") {
                model.expandPeekToSplit()
            }
            Button("Copy URL", systemImage: "doc.on.doc") {
                copyURL()
            }
            Button("Close", systemImage: "xmark") { model.dismissPeek() }
                .keyboardShortcut(.cancelAction)
        }
        .labelStyle(.iconOnly)
        .buttonStyle(PeekIconButtonStyle())
        .font(.body)
        .frame(height: 44)
        .padding(.horizontal, 2)
        .simultaneousGesture(
            DragGesture(minimumDistance: 24).onEnded { value in
                if value.translation.height > 80,
                    abs(value.translation.height) > abs(value.translation.width)
                {
                    model.dismissPeek()
                }
            }
        )
    }

    private func copyURL() {
        let url = displayURL
        UIPasteboard.general.setItems([[
            UTType.url.identifier: url,
            UTType.plainText.identifier: url.absoluteString,
        ]])
        model.showToast("URL copied")
    }
}

private struct PeekIconButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var enabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .frame(width: 44, height: 44)
            .contentShape(Rectangle())
            .opacity(enabled ? (configuration.isPressed ? 0.6 : 1) : 0.35)
    }
}

private struct PeekWebPage: UIViewRepresentable {
    let webView: WKWebView

    func makeUIView(context: Context) -> UIView { UIView() }

    func updateUIView(_ container: UIView, context: Context) {
        guard webView.superview !== container else { return }
        container.subviews.first?.removeFromSuperview()
        webView.frame = container.bounds
        webView.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        container.addSubview(webView)
    }

    static func dismantleUIView(_ container: UIView, coordinator: ()) {
        container.subviews.first?.removeFromSuperview()
    }
}

@MainActor
private final class PeekBrowser: NSObject, ObservableObject, WKNavigationDelegate, WKUIDelegate {
    let webView: WKWebView
    @Published var currentURL: URL?
    @Published var canGoBack = false
    @Published var canGoForward = false
    @Published var isLoading = false

    nonisolated(unsafe) private var observations: [NSKeyValueObservation] = []

    init(websiteDataStore: WKWebsiteDataStore, url: URL) {
        let configuration = WKWebViewConfiguration()
        configuration.websiteDataStore = websiteDataStore
        configuration.defaultWebpagePreferences.preferredContentMode = .desktop
        configuration.allowsInlineMediaPlayback = true
        configuration.allowsPictureInPictureMediaPlayback = true
        self.webView = WKWebView(frame: .zero, configuration: configuration)
        self.currentURL = url
        super.init()
        webView.navigationDelegate = self
        webView.uiDelegate = self
        observations = [
            webView.observe(\.url, options: [.new]) { [weak self] webView, _ in
                MainActor.assumeIsolated {
                    guard let self else { return }
                    if let url = webView.url { self.currentURL = url }
                    self.sync()
                }
            },
            webView.observe(\.canGoBack, options: [.new]) { [weak self] _, _ in
                MainActor.assumeIsolated { self?.sync() }
            },
            webView.observe(\.canGoForward, options: [.new]) { [weak self] _, _ in
                MainActor.assumeIsolated { self?.sync() }
            },
            webView.observe(\.isLoading, options: [.new]) { [weak self] _, _ in
                MainActor.assumeIsolated { self?.sync() }
            },
        ]
        webView.load(URLRequest(url: url))
    }

    deinit {
        for observation in observations {
            observation.invalidate()
        }
        observations.removeAll()
    }

    func goBack() {
        guard webView.canGoBack else { return }
        webView.goBack()
    }

    func goForward() {
        guard webView.canGoForward else { return }
        webView.goForward()
    }

    func reload() {
        webView.reload()
    }

    func webView(
        _ webView: WKWebView,
        createWebViewWith configuration: WKWebViewConfiguration,
        for navigationAction: WKNavigationAction,
        windowFeatures: WKWindowFeatures
    ) -> WKWebView? {
        if let url = navigationAction.request.url,
            let scheme = url.scheme?.lowercased(), scheme == "http" || scheme == "https"
        {
            webView.load(URLRequest(url: url))
        }
        return nil
    }

    func webView(_ webView: WKWebView, didStartProvisionalNavigation navigation: WKNavigation!) {
        sync()
    }

    func webView(_ webView: WKWebView, didCommit navigation: WKNavigation!) {
        sync()
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        sync()
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: any Error) {
        sync()
    }

    func webView(
        _ webView: WKWebView,
        didFailProvisionalNavigation navigation: WKNavigation!,
        withError error: any Error
    ) {
        sync()
    }

    private func sync() {
        if let url = webView.url { currentURL = url }
        canGoBack = webView.canGoBack
        canGoForward = webView.canGoForward
        isLoading = webView.isLoading
    }
}
