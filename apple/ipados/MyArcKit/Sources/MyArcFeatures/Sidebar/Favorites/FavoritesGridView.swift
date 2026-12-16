import MyArcCoreFFI
import MyArcWebEngine
import SwiftUI

public struct FavoritesGridView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    public var onPreviewRequested: (@MainActor (ItemDTO, CGRect) -> Void)?
    public var onHoverEnded: (@MainActor () -> Void)?

    private static let hoverDwell: Duration = .milliseconds(350)
    private static let dismissGrace: Duration = .milliseconds(220)

    @State private var previewItemID: UInt64?
    @State private var hoverPreviewTask: Task<Void, Never>?
    @State private var dismissPreviewTask: Task<Void, Never>?
    @State private var hoveredItemID: UInt64?
    @State private var isPopoverHovered = false

    public init(
        onPreviewRequested: (@MainActor (ItemDTO, CGRect) -> Void)? = nil,
        onHoverEnded: (@MainActor () -> Void)? = nil
    ) {
        self.onPreviewRequested = onPreviewRequested
        self.onHoverEnded = onHoverEnded
    }

    public static func columnCount(for favoriteCount: Int) -> Int {
        switch favoriteCount {
        case ...0: 1
        case 1...2: 2
        case 3: 3
        default: 4
        }
    }

    public var body: some View {
        let favorites = model.snapshot.favorites
        if !favorites.isEmpty {
            let columns = Array(
                repeating: GridItem(.flexible(), spacing: 6),
                count: Self.columnCount(for: favorites.count)
            )
            LazyVGrid(columns: columns, spacing: 6) {
                ForEach(favorites) { item in
                    let presentation = model.webPool.presentation(
                        for: item, in: model.activeSession.id)
                    FavoriteTileView(
                        item: item,
                        presentation: presentation,
                        isSelected: model.snapshot.selectedItemId == item.id,
                        onTap: { handleTap(item, presentation: presentation) },
                        onPreviewRequested: { item, frame in
                            scheduleHoverPreview(for: item, frame: frame)
                            onPreviewRequested?(item, frame)
                        },
                        onHoverEnded: {
                            if handleTileHoverEnded(for: item.id) {
                                onHoverEnded?()
                            }
                        },
                        onPreviewNow: { item, frame in
                            showPreviewImmediately(for: item, frame: frame)
                            onPreviewRequested?(item, frame)
                        }
                    )
                    .popover(
                        isPresented: previewBinding(for: item),
                        attachmentAnchor: .rect(.bounds),
                        arrowEdge: .leading
                    ) {
                        FavoritePreviewPopover(
                            item: item,
                            onOpen: { handleTap(item, presentation: presentation) },
                            onDismiss: { dismissPreview() },
                            onHoverChanged: { hovering in setPopoverHovered(hovering) }
                        )
                        .presentationCompactAdaptation(.popover)
                    }
                    .draggable(String(item.id))
                    .dropDestination(for: String.self) { dropped, _ in
                        guard let raw = dropped.first, let draggedId = UInt64(raw),
                            let sourceIndex = favorites.firstIndex(where: { $0.id == draggedId }),
                            let targetIndex = favorites.firstIndex(where: { $0.id == item.id }),
                            sourceIndex != targetIndex
                        else { return false }
                        let beforeItemId: UInt64? =
                            sourceIndex < targetIndex
                            ? (targetIndex + 1 < favorites.count ? favorites[targetIndex + 1].id : nil)
                            : item.id
                        model.moveItemBefore(draggedId, beforeItemId: beforeItemId)
                        return true
                    }
                }
            }
            .onDisappear { dismissPreview() }
        }
    }

    private func isPreviewSupported(for item: ItemDTO) -> Bool {
        let key = ProfileTabKey(profileID: model.activeSession.id, itemId: item.id)
        let url: URL?
        if let tab = model.webPool.liveTabs[key] {
            url = tab.committedURL ?? item.canonicalUrl.flatMap(URL.init(string:))
        } else {
            url = item.canonicalUrl.flatMap(URL.init(string:))
        }
        return PreviewKind.detect(for: url) != nil
    }

    private func isHoveringPreviewableTile() -> Bool {
        guard let hoveredItemID,
            let item = model.snapshot.favorites.first(where: { $0.id == hoveredItemID })
        else { return false }
        return isPreviewSupported(for: item)
    }

    private func scheduleHoverPreview(for item: ItemDTO, frame: CGRect) {
        hoveredItemID = item.id
        hoverPreviewTask?.cancel()
        hoverPreviewTask = nil
        guard isPreviewSupported(for: item) else {
            scheduleDismissIfNeeded()
            return
        }
        dismissPreviewTask?.cancel()
        dismissPreviewTask = nil
        guard previewItemID != item.id else { return }
        hoverPreviewTask = Task { @MainActor in
            do { try await Task.sleep(for: Self.hoverDwell) } catch { return }
            guard !Task.isCancelled, hoveredItemID == item.id else { return }
            isPopoverHovered = false
            previewItemID = item.id
            hoverPreviewTask = nil
        }
    }

    private func showPreviewImmediately(for item: ItemDTO, frame: CGRect) {
        hoverPreviewTask?.cancel()
        hoverPreviewTask = nil
        dismissPreviewTask?.cancel()
        dismissPreviewTask = nil
        guard isPreviewSupported(for: item) else { return }
        hoveredItemID = nil
        isPopoverHovered = false
        previewItemID = item.id
    }

    @discardableResult
    private func handleTileHoverEnded(for itemID: UInt64) -> Bool {
        guard hoveredItemID == itemID else { return false }
        hoveredItemID = nil
        hoverPreviewTask?.cancel()
        hoverPreviewTask = nil
        scheduleDismissIfNeeded()
        return true
    }

    private func setPopoverHovered(_ hovering: Bool) {
        isPopoverHovered = hovering
        if hovering {
            dismissPreviewTask?.cancel()
            dismissPreviewTask = nil
        } else {
            scheduleDismissIfNeeded()
        }
    }

    private func scheduleDismissIfNeeded() {
        guard previewItemID != nil, !isPopoverHovered, !isHoveringPreviewableTile() else { return }
        dismissPreviewTask?.cancel()
        dismissPreviewTask = Task { @MainActor in
            do { try await Task.sleep(for: Self.dismissGrace) } catch { return }
            guard !Task.isCancelled, previewItemID != nil, !isPopoverHovered,
                !isHoveringPreviewableTile()
            else { return }
            dismissPreview()
        }
    }

    private func dismissPreview() {
        hoverPreviewTask?.cancel()
        hoverPreviewTask = nil
        dismissPreviewTask?.cancel()
        dismissPreviewTask = nil
        previewItemID = nil
        hoveredItemID = nil
        isPopoverHovered = false
    }

    private func previewBinding(for item: ItemDTO) -> Binding<Bool> {
        Binding(
            get: { previewItemID == item.id },
            set: { presented in
                if !presented, previewItemID == item.id {
                    dismissPreview()
                }
            }
        )
    }

    private func handleTap(_ item: ItemDTO, presentation: TabPresentation) {
        dismissPreview()
        if model.snapshot.selectedItemId == item.id, presentation.navigatedAwayFromCanonical {
            model.resetItemToCanonical(item.id)
        } else {
            model.selectItem(item.id)
        }
        model.isSidebarPeeking = false
        if sizeClass == .compact { model.isSidebarVisible = false }
    }
}
