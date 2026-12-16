import MyArcWebEngine
import SwiftUI
import WebKit

struct WebContentCardView: View {
    @EnvironmentObject private var model: BrowserViewModel
    var tab: WebTabController? = nil

    var body: some View {
        ZStack {
            Color.primary.opacity(0.04)
            if let tab = tab ?? model.activeTabController {
                WebPage(webView: tab.webView)
            } else {
                Button("New Tab", systemImage: "plus") {
                    model.commandBarInitialQuery = ""
                    model.isCommandBarPresented = true
                }
                .buttonStyle(.bordered)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.pageCard))
    }
}

private struct WebPage: UIViewRepresentable {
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
        // A split pane may already have adopted the page.
        container.subviews.first?.removeFromSuperview()
    }
}
