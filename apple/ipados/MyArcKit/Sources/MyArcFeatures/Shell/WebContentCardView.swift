import MyArcWebEngine
import SwiftUI
import UIKit
import WebKit

struct WebContentCardView: View {
    @EnvironmentObject private var model: BrowserViewModel
    var tab: WebTabController? = nil
    var cornerRadius: CGFloat = MyArcRadii.pageCard
    var onTap: (() -> Void)? = nil

    var body: some View {
        ZStack {
            Color.primary.opacity(0.04)
            if let tab = tab ?? model.activeTabController {
                WebPage(webView: tab.webView, onTap: onTap)
            } else {
                Button {
                    model.openCommandBar(mode: .newTab)
                } label: {
                    Label {
                        Text("New Tab")
                    } icon: {
                        LucideIcon(.plus, size: 14)
                    }
                }
                .buttonStyle(.bordered)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: cornerRadius))
    }
}

private struct WebPage: UIViewRepresentable {
    let webView: WKWebView
    let onTap: (() -> Void)?

    func makeCoordinator() -> Coordinator {
        Coordinator(onTap: onTap)
    }

    func makeUIView(context: Context) -> UIView {
        let container = UIView()
        let tap = UITapGestureRecognizer(target: context.coordinator, action: #selector(Coordinator.handleTap))
        tap.cancelsTouchesInView = false
        tap.delegate = context.coordinator
        container.addGestureRecognizer(tap)
        return container
    }

    func updateUIView(_ container: UIView, context: Context) {
        context.coordinator.onTap = onTap
        guard webView.superview !== container else { return }
        container.subviews.first?.removeFromSuperview()
        webView.frame = container.bounds
        webView.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        container.addSubview(webView)
    }

    static func dismantleUIView(_ container: UIView, coordinator: Coordinator) {
        // A split pane may already have adopted the page.
        container.subviews.first?.removeFromSuperview()
    }

    @MainActor
    final class Coordinator: NSObject, UIGestureRecognizerDelegate {
        var onTap: (() -> Void)?

        init(onTap: (() -> Void)?) {
            self.onTap = onTap
        }

        @objc func handleTap() {
            onTap?()
        }

        func gestureRecognizer(
            _ gestureRecognizer: UIGestureRecognizer,
            shouldRecognizeSimultaneouslyWith otherGestureRecognizer: UIGestureRecognizer
        ) -> Bool {
            true
        }
    }
}
