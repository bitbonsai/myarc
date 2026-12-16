import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine
import SwiftUI

struct SidebarListView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @State private var isNewFolderPresented = false
    @State private var newFolderName = ""
    @State private var isTodayDropTargeted = false

    var body: some View {
        let snapshot = model.snapshot
        let nodes = SidebarTreeBuilder.build(from: snapshot)
        let mediaPlaying = model.mediaPlayingIds()

        ScrollView {
            LazyVStack(alignment: .leading, spacing: 4) {
                spaceHeader(snapshot)
                ForEach(nodes) { node in
                    row(node, snapshot: snapshot, mediaPlaying: mediaPlaying)
                }
                Color.clear
                    .frame(height: 16)
                    .contentShape(Rectangle())
                    .dropDestination(for: String.self) { payloads, _ in
                        var handled = false
                        for payload in payloads {
                            if model.handleSidebarDrop(payload: payload, target: .today(nil)) {
                                handled = true
                            }
                        }
                        return handled
                    } isTargeted: { isTodayDropTargeted = $0 }
                    .background(
                        RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                            .fill(isTodayDropTargeted ? MyArcColors.primary.opacity(0.12) : .clear)
                    )
            }
        }
        .alert("New Folder", isPresented: $isNewFolderPresented) {
            TextField("Folder name", text: $newFolderName)
            Button("Cancel", role: .cancel) {}
            Button("Create") {
                model.createFolder(name: newFolderName)
                newFolderName = ""
            }
        }
    }

    private func spaceHeader(_ snapshot: SidebarSnapshotDTO) -> some View {
        HStack(spacing: 8) {
            SpaceIconView(icon: snapshot.currentSpace.icon, size: 18)
            Text(snapshot.currentSpace.name)
                .font(.headline)
                .lineLimit(1)
                .truncationMode(.tail)
            Spacer(minLength: 0)
            Button {
                model.setPinsCollapsed(!snapshot.pinsCollapsed)
            } label: {
                Image(systemName: snapshot.pinsCollapsed ? "pin.slash" : "pin")
                    .font(.system(size: 12, weight: .semibold))
                    .frame(width: 28, height: 28)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .foregroundStyle(.secondary)
            .accessibilityLabel(
                snapshot.pinsCollapsed ? "Expand Pinned Tabs" : "Collapse Pinned Tabs")
            Menu {
                Button("New Folder") {
                    newFolderName = ""
                    isNewFolderPresented = true
                }
                Button("New Tab") { openNewTab() }
            } label: {
                Image(systemName: "plus")
                    .font(.system(size: 12, weight: .semibold))
                    .frame(width: 28, height: 28)
                    .contentShape(Rectangle())
            }
            .fixedSize()
            .accessibilityLabel("Add")
        }
        .padding(.horizontal, 4)
        .frame(height: 34)
    }

    @ViewBuilder
    private func row(
        _ node: SidebarTreeNode,
        snapshot: SidebarSnapshotDTO,
        mediaPlaying: Set<UInt64>
    ) -> some View {
        switch node {
        case .folder(let folder, let depth):
            FolderRowView(folder: folder, depth: depth)
        case .pin(let item, let depth, let folderId):
            SidebarItemRowView(item: item, depth: depth, folderId: folderId)
        case .divider:
            dividerRow(snapshot: snapshot, mediaPlaying: mediaPlaying)
        case .newTab:
            Button {
                openNewTab()
            } label: {
                HStack(spacing: 8) {
                    Image(systemName: "plus")
                        .font(.system(size: 11, weight: .semibold))
                        .frame(width: 16)
                    Text("New Tab")
                        .font(.subheadline)
                    Spacer(minLength: 0)
                }
                .padding(.horizontal, 8)
                .frame(height: 34)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .keyboardShortcut("t", modifiers: .command)
        case .today(let item):
            SidebarItemRowView(item: item, depth: 0, folderId: nil)
        case .todaySplit(let split, let left, let right):
            SidebarSplitRowPlaceholderView(split: split, left: left, right: right)
        }
    }

    private func dividerRow(
        snapshot: SidebarSnapshotDTO,
        mediaPlaying: Set<UInt64>
    ) -> some View {
        HStack(spacing: 8) {
            Rectangle()
                .fill(.primary.opacity(0.12))
                .frame(height: 1)
            if SidebarTreeBuilder.hasClearableTemporary(in: snapshot, mediaPlayingIds: mediaPlaying) {
                Button("Clear") { model.clearUnpinned() }
                    .font(.caption)
                    .fontWeight(.medium)
                    .buttonStyle(.plain)
                    .foregroundStyle(.secondary)
                    .padding(.vertical, 4)
                    .accessibilityLabel("Clear Unpinned Tabs")
            }
        }
        .padding(.horizontal, 4)
        .frame(height: 22)
    }

    private func openNewTab() {
        model.commandBarInitialQuery = ""
        model.isCommandBarPresented = true
    }
}

/// Placeholder combined pill for a split row until t013 supplies `SplitSidebarRowView`.
private struct SidebarSplitRowPlaceholderView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    let split: SplitDTO
    let left: ItemDTO
    let right: ItemDTO

    var body: some View {
        HStack(spacing: 0) {
            half(left)
            Rectangle()
                .fill(.primary.opacity(0.15))
                .frame(width: 1, height: 16)
            half(right)
        }
        .frame(height: 34)
        .background(
            RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                .fill(
                    .primary.opacity(
                        model.snapshot.selectedItemId == left.id
                            || model.snapshot.selectedItemId == right.id ? 0.1 : 0))
        )
        .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow))
    }

    private func half(_ item: ItemDTO) -> some View {
        Button {
            model.selectItem(item.id)
            model.isSidebarPeeking = false
            if sizeClass == .compact { model.isSidebarVisible = false }
        } label: {
            HStack(spacing: 4) {
                Text(title(item))
                    .font(.caption)
                    .lineLimit(1)
                    .truncationMode(.tail)
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 6)
            .frame(maxWidth: .infinity, maxHeight: 34)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }

    private func title(_ item: ItemDTO) -> String {
        if !item.name.isEmpty { return item.name }
        if !item.title.isEmpty { return item.title }
        return item.canonicalUrl.flatMap(URL.init(string:))?.host ?? "New Tab"
    }
}

// MARK: - Sidebar actions on BrowserViewModel

extension BrowserViewModel {
    public func mediaPlayingIds() -> Set<UInt64> {
        let profileId = activeSession.id
        return Set(
            webPool.liveTabs.compactMap { key, controller in
                key.profileID == profileId && controller.presentation.isAudible
                    ? key.itemId : nil
            })
    }

    func liveURLString(for itemId: UInt64) -> String? {
        guard let item = item(itemId) else { return nil }
        if let current = webPool.presentation(for: item, in: activeSession.id).currentURL,
            !current.absoluteString.isEmpty
        {
            return current.absoluteString
        }
        return item.canonicalUrl
    }

    private func syncLiveTabMetadata(for itemId: UInt64) {
        guard webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: itemId)] != nil
        else { return }
        _ = webPool.liveTab(for: itemId, in: activeSession, createIfNeeded: false)
    }

    public func setPinsCollapsed(_ collapsed: Bool) {
        updateWorkspace {
            try activeSession.workspace.setPinsCollapsed(windowId: windowId, collapsed: collapsed)
        }
    }

    public func createFolder(name: String, parentId: UInt64? = nil) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            showToast("Folder name cannot be empty", isError: true)
            return
        }
        let spaceId = snapshot.currentSpace.id
        updateWorkspace {
            _ = try activeSession.workspace.createFolder(
                spaceId: spaceId, parentId: parentId, name: trimmed)
        }
    }

    public func createFolderAndMoveItem(name: String, itemId: UInt64) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            showToast("Folder name cannot be empty", isError: true)
            return
        }
        let spaceId = snapshot.currentSpace.id
        let url = liveURLString(for: itemId)
        let succeeded = updateWorkspace {
            let folderId = try activeSession.workspace.createFolder(
                spaceId: spaceId, parentId: nil, name: trimmed)
            do {
                try activeSession.workspace.dropItem(
                    windowId: windowId, itemId: itemId,
                    target: .folder(folderId: folderId, before: nil), pageUrl: url)
            } catch {
                _ = try? activeSession.workspace.deleteFolder(
                    folderId: folderId, archiveAtSecs: nil)
                throw error
            }
        }
        if succeeded { syncLiveTabMetadata(for: itemId) }
    }

    public func renameFolder(_ folderId: UInt64, name: String) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            showToast("Folder name cannot be empty", isError: true)
            return
        }
        updateWorkspace {
            try activeSession.workspace.renameFolder(folderId: folderId, name: trimmed)
        }
    }

    public func setFolderOpen(_ folderId: UInt64, open: Bool) {
        updateWorkspace {
            _ = try activeSession.workspace.setFolderOpen(folderId: folderId, open: open)
        }
    }

    public func deleteFolder(_ folderId: UInt64) {
        updateWorkspace {
            let deletion = try activeSession.workspace.deleteFolder(
                folderId: folderId,
                archiveAtSecs: UInt64(max(0, Date().timeIntervalSince1970)))
            for id in deletion.removedItems {
                webPool.closeLiveTab(itemId: id, profileID: activeSession.id)
            }
        }
    }

    public func resetToSavedURL(_ item: ItemDTO) {
        guard let urlString = item.canonicalUrl, let url = URL(string: urlString) else { return }
        if let live = webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: item.id)] {
            live.resetToCanonicalURL(url)
        } else if snapshot.selectedItemId == item.id {
            _ = webPool.liveTab(for: item.id, in: activeSession, initialURL: url)
        }
    }

    public func replacePinnedURLWithCurrent(_ item: ItemDTO) {
        guard let urlString = liveURLString(for: item.id) else {
            showToast("No current URL to save", isError: true)
            return
        }
        let succeeded = updateWorkspace {
            try activeSession.workspace.setCanonicalUrl(itemId: item.id, url: urlString)
        }
        if succeeded { syncLiveTabMetadata(for: item.id) }
    }

    public func addToFavorites(_ item: ItemDTO) {
        let profileId = snapshot.currentSpace.profileId
        let url: String?
        if case .temporary = item.placement {
            url = liveURLString(for: item.id) ?? item.canonicalUrl
        } else {
            url = item.canonicalUrl ?? liveURLString(for: item.id)
        }
        let succeeded = updateWorkspace {
            try activeSession.workspace.setPlacement(
                itemId: item.id, placement: .favorite(profileId: profileId), canonicalUrl: url)
        }
        if succeeded { syncLiveTabMetadata(for: item.id) }
    }

    public func moveItemToFolder(_ itemId: UInt64, folderId: UInt64) {
        let url = liveURLString(for: itemId)
        let succeeded = updateWorkspace {
            try activeSession.workspace.dropItem(
                windowId: windowId, itemId: itemId,
                target: .folder(folderId: folderId, before: nil), pageUrl: url)
        }
        if succeeded { syncLiveTabMetadata(for: itemId) }
    }

    public func moveItemToSpace(_ itemId: UInt64, spaceId: UInt64) {
        guard let original = item(itemId) else { return }
        let succeeded = updateWorkspace {
            try activeSession.workspace.moveItemsToSpace(itemIds: [itemId], targetSpaceId: spaceId)
        }
        guard succeeded else { return }
        if item(itemId) != nil {
            syncLiveTabMetadata(for: itemId)
        } else if let controller = webPool.liveTabs[
            ProfileTabKey(profileID: activeSession.id, itemId: itemId)
        ] {
            let placement: PlacementDTO
            switch original.placement {
            case .temporary: placement = .temporary(spaceId: spaceId)
            case .pin: placement = .pin(spaceId: spaceId)
            case .favorite: placement = original.placement
            }
            controller.updateItemMetadata(
                canonicalURL: original.canonicalUrl.flatMap(URL.init(string:)),
                placement: placement)
        }
    }

    public func unsavePinToToday(_ item: ItemDTO) {
        let spaceId = snapshot.currentSpace.id
        let url = liveURLString(for: item.id) ?? item.canonicalUrl
        let presentation = webPool.presentation(for: item, in: activeSession.id)
        let title = [presentation.title, item.title, item.name].first { !$0.isEmpty } ?? ""
        let succeeded = updateWorkspace {
            try activeSession.workspace.unsaveItem(
                itemId: item.id, keepLiveTab: true, liveSpaceId: spaceId)
            if let url {
                _ = try activeSession.workspace.setTemporaryPage(
                    itemId: item.id, url: url, title: title)
            }
        }
        if succeeded { syncLiveTabMetadata(for: item.id) }
    }

    public func removePin(_ item: ItemDTO) {
        updateWorkspace {
            try activeSession.workspace.removeSavedItem(itemId: item.id)
            webPool.closeLiveTab(itemId: item.id, profileID: activeSession.id)
        }
    }

    public func pinTodayToSpace(_ item: ItemDTO) {
        let spaceId = snapshot.currentSpace.id
        let url = liveURLString(for: item.id) ?? item.canonicalUrl
        let succeeded = updateWorkspace {
            try activeSession.workspace.setPlacement(
                itemId: item.id, placement: .pin(spaceId: spaceId), canonicalUrl: url)
        }
        if succeeded { syncLiveTabMetadata(for: item.id) }
    }

    public func duplicateTab(_ item: ItemDTO) {
        let spaceId = snapshot.currentSpace.id
        let url = liveURLString(for: item.id) ?? item.canonicalUrl
        let title = webPool.presentation(for: item, in: activeSession.id).title
        updateWorkspace {
            let id = try activeSession.workspace.addTemporaryItem(spaceId: spaceId)
            do {
                if let url {
                    _ = try activeSession.workspace.setTemporaryPage(
                        itemId: id, url: url, title: title)
                }
                try activeSession.workspace.selectItem(windowId: windowId, itemId: id)
            } catch {
                try? activeSession.workspace.liveTabClosed(itemId: id)
                throw error
            }
        }
    }

    public func clearUnpinned() {
        let snapshot = snapshot
        let spaceId = snapshot.currentSpace.id
        let mediaPlaying = mediaPlayingIds()
        let candidates = snapshot.temporary.map { item in
            ClearItemDTO(
                id: item.id,
                placement: item.placement,
                mediaPlaying: mediaPlaying.contains(item.id),
                selected: item.id == snapshot.selectedItemId)
        }
        do {
            let decision = try WorkspaceEngine.clearUnpinned(spaceId: spaceId, items: candidates)
            for id in decision.close {
                closeItem(id)
            }
        } catch {
            showToast(error.localizedDescription, isError: true)
        }
    }

    @discardableResult
    public func handleSidebarDrop(payload: String, target: SidebarDropTarget) -> Bool {
        guard let decoded = SidebarDragPayload(encoded: payload) else { return false }
        return handleSidebarDrop(payload: decoded, target: target)
    }

    @discardableResult
    public func handleSidebarDrop(payload: SidebarDragPayload, target: SidebarDropTarget) -> Bool {
        switch payload {
        case .item(let itemId):
            let dropTarget: DropTargetDTO
            let pageUrl: String?
            switch target {
            case .folder(let folderId):
                dropTarget = .folder(folderId: folderId, before: nil)
                pageUrl = liveURLString(for: itemId)
            case .folderItem(let folderId, let before):
                dropTarget = .folder(folderId: folderId, before: before)
                pageUrl = liveURLString(for: itemId)
            case .pins(let before):
                dropTarget = .pins(before: before)
                pageUrl = liveURLString(for: itemId)
            case .today(let before):
                dropTarget = .today(before: before)
                pageUrl = nil
            }
            let succeeded = updateWorkspace {
                try activeSession.workspace.dropItem(
                    windowId: windowId, itemId: itemId, target: dropTarget, pageUrl: pageUrl)
            }
            if succeeded { syncLiveTabMetadata(for: itemId) }
            return succeeded
        case .folder(let folderId):
            guard case .folder(let targetFolderId) = target,
                folderId != targetFolderId
            else { return false }
            return updateWorkspace {
                try activeSession.workspace.moveFolder(
                    folderId: folderId, parentId: targetFolderId, beforeFolderId: nil)
            }
        }
    }
}
