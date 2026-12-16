import MyArcCoreFFI
import MyArcWebEngine
import SwiftUI

public struct FavoritesGridView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    public var onPreviewRequested: (@MainActor (ItemDTO, CGRect) -> Void)?
    public var onHoverEnded: (@MainActor () -> Void)?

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
                        onPreviewRequested: onPreviewRequested,
                        onHoverEnded: onHoverEnded
                    )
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
        }
    }

    private func handleTap(_ item: ItemDTO, presentation: TabPresentation) {
        if model.snapshot.selectedItemId == item.id, presentation.navigatedAwayFromCanonical {
            model.resetItemToCanonical(item.id)
        } else {
            model.selectItem(item.id)
        }
        model.isSidebarPeeking = false
        if sizeClass == .compact { model.isSidebarVisible = false }
    }
}
