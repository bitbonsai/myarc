import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine
import SwiftUI
import UIKit

struct SplitSidebarRowView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    let split: SplitDTO
    let left: ItemDTO
    let right: ItemDTO

    @State private var isHovered = false

    private var selectedItemId: UInt64? { model.snapshot.selectedItemId }

    private var selectedInSplit: Bool {
        guard let selectedItemId else { return false }
        return split.contains(selectedItemId)
    }

    var body: some View {
        HStack(spacing: 0) {
            half(left, side: .left)
            Rectangle()
                .fill(.primary.opacity(0.15))
                .frame(width: 1, height: 16)
            half(right, side: .right)
        }
        .frame(height: 34)
        .background(
            RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                .fill(
                    .primary.opacity(
                        selectedInSplit ? 0.1 : (isHovered ? 0.05 : 0))
                )
        )
        .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow))
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .contextMenu {
            Button("Swap Left & Right") {
                model.swapSplit(for: split)
            }
            Button("Expand Focused Pane") {
                model.toggleExpandFocusedSplit(for: split)
            }
            Button("Separate Split") {
                model.separateSplit(for: split)
            }
            Divider()
            Button("Close Left Pane", role: .destructive) {
                model.closeItem(split.left)
            }
            Button("Close Right Pane", role: .destructive) {
                model.closeItem(split.right)
            }
        }
    }

    private func half(_ item: ItemDTO, side: SplitSideDTO) -> some View {
        let presentation = model.webPool.presentation(for: item, in: model.activeSession.id)
        let url = presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:))
        let isFocused = model.metrics(for: split).focusedPane == side.paneIndex
            && selectedInSplit
        return Button {
            model.focusSplitPane(side, for: split)
            model.isSidebarPeeking = false
            if sizeClass == .compact { model.isSidebarVisible = false }
        } label: {
            HStack(spacing: 4) {
                SplitFaviconView(
                    url: url,
                    faviconURL: presentation.faviconURL,
                    profileID: model.activeSession.id,
                    fallback: FaviconFetcher.monogram(for: url)
                )
                Text(displayTitle(item, presentation: presentation))
                    .font(.caption)
                    .lineLimit(1)
                    .truncationMode(.tail)
                Spacer(minLength: 0)
                if presentation.isAudible || presentation.isMuted {
                    Image(systemName: presentation.isMuted ? "speaker.slash.fill" : "speaker.wave.2.fill")
                        .font(.system(size: 9, weight: .semibold))
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.horizontal, 6)
            .frame(maxWidth: .infinity, maxHeight: 34)
            .background(
                RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow - 2)
                    .fill(isFocused ? MyArcColors.primary.opacity(0.12) : Color.clear)
            )
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(
            "\(side == .left ? "Left" : "Right") Split Pane: \(displayTitle(item, presentation: presentation))"
        )
    }

    private func displayTitle(_ item: ItemDTO, presentation: TabPresentation) -> String {
        if !item.name.isEmpty { return item.name }
        if !presentation.title.isEmpty { return presentation.title }
        if !item.title.isEmpty { return item.title }
        let url = presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:))
        if let host = url?.host, !host.isEmpty { return host }
        return "New Tab"
    }
}

private struct SplitFaviconView: View {
    let url: URL?
    let faviconURL: URL?
    let profileID: UUID
    let fallback: String

    @State private var image: UIImage?

    private var taskKey: String {
        "\(profileID.uuidString)|\(url?.absoluteString ?? "")|\(faviconURL?.absoluteString ?? "")"
    }

    var body: some View {
        Group {
            if let image {
                Image(uiImage: image)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
            } else {
                Text(fallback)
                    .font(.system(size: 8, weight: .semibold))
                    .foregroundStyle(.secondary)
            }
        }
        .frame(width: 14, height: 14)
        .clipShape(RoundedRectangle(cornerRadius: 3))
        .task(id: taskKey) {
            guard let url else {
                image = nil
                return
            }
            let result = await FaviconFetcher.shared.fetch(
                for: url, linkIconURL: faviconURL, profileID: profileID)
            guard !Task.isCancelled else { return }
            switch result {
            case .imageData(let data, _):
                image = UIImage(data: data)
            case .monogram:
                image = nil
            }
        }
    }
}
