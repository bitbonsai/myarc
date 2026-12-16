import MyArcCoreFFI
import MyArcWebEngine
import SwiftUI
import UIKit

/// Drag payload transferred between sidebar rows.
public enum SidebarDragPayload: Equatable, Sendable {
    case item(UInt64)
    case folder(UInt64)

    public var encoded: String {
        switch self {
        case .item(let id): return "myarc-item:\(id)"
        case .folder(let id): return "myarc-folder:\(id)"
        }
    }

    public init?(encoded: String) {
        if encoded.hasPrefix("myarc-item:"),
            let id = UInt64(encoded.dropFirst("myarc-item:".count))
        {
            self = .item(id)
        } else if encoded.hasPrefix("myarc-folder:"),
            let id = UInt64(encoded.dropFirst("myarc-folder:".count))
        {
            self = .folder(id)
        } else {
            return nil
        }
    }
}

/// Where a sidebar drop lands inside the current Space.
public enum SidebarDropTarget: Equatable, Sendable {
    case folder(UInt64)
    case folderItem(folderId: UInt64, before: UInt64)
    case pins(UInt64)
    case today(UInt64?)
}

struct SidebarItemRowView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    let item: ItemDTO
    let depth: Int
    let folderId: UInt64?
    var onOpenInSplitView: ((ItemDTO) -> Void)? = nil

    @State private var isHovered = false
    @State private var isDropTargeted = false
    @State private var isRenamePresented = false
    @State private var renameText = ""

    private var presentation: TabPresentation {
        model.webPool.presentation(for: item, in: model.activeSession.id)
    }

    private var isSelected: Bool {
        model.snapshot.selectedItemId == item.id
    }

    private var displayTitle: String {
        if !item.name.isEmpty { return item.name }
        if let live = model.webPool.liveTabs[
            ProfileTabKey(profileID: model.activeSession.id, itemId: item.id)
        ]?.presentation.title, !live.isEmpty
        {
            return live
        }
        if !item.title.isEmpty { return item.title }
        let url = presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:))
        if let host = url?.host, !host.isEmpty { return host }
        return "New Tab"
    }

    private var isPinned: Bool {
        if case .pin = item.placement { return true }
        return false
    }

    private var feedUnreadCount: UInt32 {
        guard isPinned, let folderId,
            let folder = model.snapshot.folders.first(where: { $0.id == folderId }),
            folder.name.caseInsensitiveCompare("RSS") == .orderedSame
                || folder.name.caseInsensitiveCompare("Feeds") == .orderedSame,
            let url = item.canonicalUrl
        else { return 0 }
        return model.feedService.unreadCount(for: url)
    }

    private var rowAccessibilityLabel: String {
        var parts = [displayTitle]
        if feedUnreadCount > 0 {
            parts.append("\(feedUnreadCount) unread")
        }
        if presentation.isMuted {
            parts.append("muted")
        } else if presentation.isAudible {
            parts.append("playing audio")
        }
        return parts.joined(separator: ", ")
    }

    private var dropTarget: SidebarDropTarget {
        if let folderId {
            return .folderItem(folderId: folderId, before: item.id)
        }
        return isPinned ? .pins(item.id) : .today(item.id)
    }

    var body: some View {
        HStack(spacing: 0) {
            Button {
                model.selectItem(item.id)
                model.isSidebarPeeking = false
                if sizeClass == .compact { model.isSidebarVisible = false }
            } label: {
                HStack(spacing: 8) {
                    SidebarFaviconView(
                        url: presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:)),
                        faviconURL: presentation.faviconURL,
                        profileID: model.activeSession.id,
                        fallback: FaviconFetcher.monogram(
                            for: presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:))))
                    .accessibilityHidden(true)
                    Text(displayTitle)
                        .font(.subheadline)
                        .lineLimit(1)
                        .truncationMode(.tail)
                    Spacer(minLength: 0)
                    if feedUnreadCount > 0 {
                        UnreadBadgeView(
                            badge: .count(
                                feedUnreadCount > 99 ? "99+" : "\(feedUnreadCount)"))
                    }
                    if presentation.isAudible || presentation.isMuted {
                        Image(
                            systemName: presentation.isMuted
                                ? "speaker.slash.fill" : "speaker.wave.2.fill"
                        )
                        .font(.system(size: 10, weight: .semibold))
                        .foregroundStyle(.secondary)
                    }
                }
                .padding(.leading, 8 + SidebarTreeBuilder.indent(for: depth))
                .padding(.trailing, 6)
                .frame(maxWidth: .infinity, minHeight: 34, maxHeight: 34, alignment: .leading)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel(rowAccessibilityLabel)
            .accessibilityIdentifier("myarc.sidebar.tab.\(item.id)")

            if isHovered || isSelected {
                Button {
                    model.closeItem(item.id)
                } label: {
                    Image(systemName: "xmark")
                        .font(.system(size: 9, weight: .bold))
                        .frame(width: 22, height: 34)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .foregroundStyle(.secondary)
                .accessibilityLabel(isPinned ? "Close Pinned Page" : "Close Tab")
                .accessibilityIdentifier("myarc.sidebar.closeTab")
            }
        }
        .frame(height: 34)
        .background(
            RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                .fill(
                    isDropTargeted
                        ? MyArcColors.primary.opacity(0.16)
                        : .primary.opacity(isSelected ? 0.1 : (isHovered ? 0.05 : 0)))
        )
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .simultaneousGesture(
            DragGesture(minimumDistance: 30).onEnded { value in
                if value.translation.width < -60, abs(value.translation.height) < 30 {
                    model.closeItem(item.id)
                }
            }
        )
        .contextMenu { contextMenu }
        .draggable(SidebarDragPayload.item(item.id).encoded)
        .dropDestination(for: String.self) { payloads, _ in
            var handled = false
            for payload in payloads {
                if model.handleSidebarDrop(payload: payload, target: dropTarget) {
                    handled = true
                }
            }
            return handled
        } isTargeted: { isDropTargeted = $0 }
        .alert("Rename Pin", isPresented: $isRenamePresented) {
            TextField("Name", text: $renameText)
            Button("Cancel", role: .cancel) {}
            Button("Rename") { model.renameItem(item.id, name: renameText) }
        } message: {
            Text("Leave blank to use the page title.")
        }
    }

    @ViewBuilder private var contextMenu: some View {
        if isPinned {
            Button("Reset to Saved URL") { model.resetToSavedURL(item) }
                .disabled(!presentation.navigatedAwayFromCanonical)
            Button("Replace Pinned URL with Current URL") {
                model.replacePinnedURLWithCurrent(item)
            }
            Button("Rename…") {
                renameText = item.name
                isRenamePresented = true
            }
            Button("Add to Favorites") { model.addToFavorites(item) }
            folderMenu
            spaceMenu
            Button("Unpin to Today") { model.unsavePinToToday(item) }
            Button("Delete Pin", role: .destructive) { model.removePin(item) }
        } else {
            Button("Pin to Space") { model.pinTodayToSpace(item) }
            Button("Add to Favorites") { model.addToFavorites(item) }
            folderMenu
            Button("Open in Split View") { onOpenInSplitView?(item) }
                .disabled(onOpenInSplitView == nil)
            spaceMenu
            Button("Duplicate Tab") { model.duplicateTab(item) }
            Button("Archive / Close Tab", role: .destructive) { model.closeItem(item.id) }
        }
    }

    @ViewBuilder private var folderMenu: some View {
        Menu("Move to Folder") {
            if model.snapshot.folders.isEmpty {
                Button("New Folder") {
                    model.createFolderAndMoveItem(name: "New Folder", itemId: item.id)
                }
            } else {
                ForEach(model.snapshot.folders) { folder in
                    Button(folder.name) {
                        model.moveItemToFolder(item.id, folderId: folder.id)
                    }
                }
            }
        }
    }

    @ViewBuilder private var spaceMenu: some View {
        Menu("Move to Space") {
            ForEach(model.snapshot.spaces) { space in
                Button(space.name) { model.moveItemToSpace(item.id, spaceId: space.id) }
                    .disabled(space.id == model.snapshot.currentSpace.id)
            }
        }
    }
}

private struct SidebarFaviconView: View {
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
                    .font(.system(size: 9, weight: .semibold))
                    .foregroundStyle(.secondary)
            }
        }
        .frame(width: 16, height: 16)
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
