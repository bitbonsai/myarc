import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine
import SwiftUI

struct SplitPaneHeaderView: View {
    @EnvironmentObject private var model: BrowserViewModel
    let split: SplitDTO
    let side: SplitSideDTO
    let isFocused: Bool

    private var itemId: UInt64 { split.item(for: side) }

    private var item: ItemDTO? { model.item(itemId) }

    private var controller: WebTabController? {
        model.webPool.liveTabs[ProfileTabKey(profileID: model.activeSession.id, itemId: itemId)]
    }

    private var presentation: TabPresentation? {
        if let controller { return controller.presentation }
        return item.map { model.webPool.presentation(for: $0, in: model.activeSession.id) }
    }

    private var displayURL: URL? {
        presentation?.currentURL ?? item?.canonicalUrl.flatMap(URL.init(string:))
    }

    private var displayText: String {
        if let host = displayURL?.host, !host.isEmpty { return host }
        if let url = displayURL, !url.absoluteString.isEmpty { return url.absoluteString }
        return "New Tab"
    }

    var body: some View {
        let page = presentation
        HStack(spacing: 0) {
            compactButton("Back", systemImage: "chevron.left") {
                model.focusSplitPane(side, for: split)
                controller?.goBack()
            }
            .disabled(page?.canGoBack != true)
            .accessibilityIdentifier("myarc.split.back.\(side == .left ? "left" : "right")")

            compactButton("Forward", systemImage: "chevron.right") {
                model.focusSplitPane(side, for: split)
                controller?.goForward()
            }
            .disabled(page?.canGoForward != true)

            compactButton(
                page?.isLoading == true ? "Stop" : "Reload",
                systemImage: page?.isLoading == true ? "xmark" : "arrow.clockwise"
            ) {
                model.focusSplitPane(side, for: split)
                guard let controller else { return }
                if controller.presentation.isLoading {
                    controller.stopLoading()
                } else {
                    controller.reload()
                }
            }
            .disabled(controller == nil)

            Button {
                model.focusSplitPane(side, for: split)
                model.openCommandBar(mode: .editCurrentURL)
            } label: {
                Text(displayText)
                    .font(.caption2.weight(isFocused ? .medium : .regular))
                    .foregroundStyle(isFocused ? Color.primary : Color.secondary)
                    .lineLimit(1)
                    .truncationMode(.middle)
                    .frame(maxWidth: .infinity, minHeight: 32, alignment: .leading)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel("Edit Address for \(side == .left ? "Left" : "Right") Pane")
            .accessibilityIdentifier("myarc.split.header.\(side == .left ? "left" : "right")")

            compactButton("Swap Panes", systemImage: "arrow.left.arrow.right") {
                model.focusSplitPane(side, for: split)
                model.swapSplit(for: split)
            }
            compactButton("Separate Split", systemImage: "rectangle.split.2x1.slash") {
                model.focusSplitPane(side, for: split)
                model.separateSplit(for: split)
            }
            .accessibilityIdentifier("myarc.split.separate.\(side == .left ? "left" : "right")")
            compactButton("Close Pane", systemImage: "xmark") {
                model.closeItem(itemId)
            }
        }
        .padding(.horizontal, 4)
        .frame(height: 32)
        .background(.primary.opacity(isFocused ? 0.07 : 0.035))
    }

    private func compactButton(
        _ label: String,
        systemImage: String,
        action: @escaping () -> Void
    ) -> some View {
        Button(label, systemImage: systemImage, action: action)
            .labelStyle(.iconOnly)
            .font(.system(size: 11, weight: .semibold))
            .frame(width: 28, height: 32)
            .contentShape(Rectangle())
            .buttonStyle(.plain)
            .foregroundStyle(isFocused ? Color.primary : Color.secondary)
    }
}
