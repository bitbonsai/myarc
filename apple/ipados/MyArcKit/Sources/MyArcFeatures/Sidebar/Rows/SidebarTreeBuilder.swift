import CoreGraphics
import Foundation
import MyArcCoreFFI

/// One row projected from a `SidebarSnapshotDTO` in Arc's sidebar order.
public enum SidebarTreeNode: Equatable, Sendable, Identifiable {
    case folder(FolderDTO, depth: Int)
    case pin(ItemDTO, depth: Int, folderId: UInt64?)
    case divider
    case newTab
    case today(ItemDTO)
    case todaySplit(SplitDTO, left: ItemDTO, right: ItemDTO)

    public var id: String {
        switch self {
        case .folder(let folder, _):
            return "folder-\(folder.id)"
        case .pin(let item, _, _):
            return "pin-\(item.id)"
        case .divider:
            return "divider"
        case .newTab:
            return "new-tab"
        case .today(let item):
            return "today-\(item.id)"
        case .todaySplit(let split, _, _):
            return "split-\(split.left)-\(split.right)"
        }
    }
}

/// Pure projection of the workspace snapshot into the sidebar's render rows.
public enum SidebarTreeBuilder {
    public static let maxFolderDepth = 9
    public static let indentPerLevel: CGFloat = 14

    public static func indent(for depth: Int) -> CGFloat {
        CGFloat(max(0, depth)) * indentPerLevel
    }

    public static func build(from snapshot: SidebarSnapshotDTO) -> [SidebarTreeNode] {
        var nodes = pinnedNodes(from: snapshot)
        nodes.append(.divider)
        nodes.append(.newTab)
        nodes.append(contentsOf: todayNodes(from: snapshot))
        return nodes
    }

    public static func pinnedNodes(from snapshot: SidebarSnapshotDTO) -> [SidebarTreeNode] {
        let pinsById = Dictionary(uniqueKeysWithValues: snapshot.pins.map { ($0.id, $0) })
        let folders = snapshot.folders

        if snapshot.pinsCollapsed {
            guard let selectedId = snapshot.selectedItemId, let selectedPin = pinsById[selectedId]
            else { return [] }
            if let containing = folders.first(where: { $0.items.contains(selectedId) }) {
                let chain = ancestorChain(of: containing.id, folders: folders)
                    .prefix(maxFolderDepth)
                var nodes: [SidebarTreeNode] = chain.enumerated().map {
                    .folder($0.element, depth: $0.offset)
                }
                nodes.append(.pin(selectedPin, depth: chain.count, folderId: containing.id))
                return nodes
            }
            return [.pin(selectedPin, depth: 0, folderId: nil)]
        }

        var nodes: [SidebarTreeNode] = []
        var emittedItems = Set<UInt64>()
        var visitedFolders = Set<UInt64>()

        func appendFolder(_ folder: FolderDTO, depth: Int) {
            guard depth < maxFolderDepth, visitedFolders.insert(folder.id).inserted else { return }
            nodes.append(.folder(folder, depth: depth))

            if folder.open {
                for child in folders where child.parentId == folder.id {
                    appendFolder(child, depth: depth + 1)
                }
                for itemId in folder.items {
                    guard let item = pinsById[itemId], emittedItems.insert(item.id).inserted else {
                        continue
                    }
                    nodes.append(.pin(item, depth: depth + 1, folderId: folder.id))
                }
            } else if let selectedId = snapshot.selectedItemId,
                let selectedPin = pinsById[selectedId],
                containsItem(folder.id, itemId: selectedId, folders: folders, visited: []),
                emittedItems.insert(selectedPin.id).inserted
            {
                let actualFolder = folders.first(where: { $0.items.contains(selectedPin.id) })?.id
                nodes.append(
                    .pin(selectedPin, depth: depth + 1, folderId: actualFolder ?? folder.id))
            }
        }

        for folder in folders where folder.parentId == nil {
            appendFolder(folder, depth: 0)
        }

        let folderedIds = Set(folders.flatMap(\.items))
        for pin in snapshot.pins where !folderedIds.contains(pin.id) {
            guard emittedItems.insert(pin.id).inserted else { continue }
            nodes.append(.pin(pin, depth: 0, folderId: nil))
        }
        return nodes
    }

    public static func todayNodes(from snapshot: SidebarSnapshotDTO) -> [SidebarTreeNode] {
        let temporaryById = Dictionary(uniqueKeysWithValues: snapshot.temporary.map { ($0.id, $0) })
        var nodes: [SidebarTreeNode] = []
        var emitted = Set<UInt64>()

        for item in snapshot.temporary where !emitted.contains(item.id) {
            if let split = snapshot.splits.first(where: { $0.right == item.id }),
                temporaryById[split.left] != nil
            {
                // Emitted with its left tab when that row is reached.
                continue
            }
            if let split = snapshot.splits.first(where: { $0.left == item.id }),
                let right = temporaryById[split.right],
                right.id != item.id
            {
                emitted.insert(item.id)
                emitted.insert(right.id)
                nodes.append(.todaySplit(split, left: item, right: right))
                continue
            }
            emitted.insert(item.id)
            nodes.append(.today(item))
        }
        return nodes
    }

    public static func hasClearableTemporary(
        in snapshot: SidebarSnapshotDTO,
        mediaPlayingIds: Set<UInt64>
    ) -> Bool {
        snapshot.temporary.contains { !mediaPlayingIds.contains($0.id) }
    }

    private static func containsItem(
        _ folderId: UInt64,
        itemId: UInt64,
        folders: [FolderDTO],
        visited: Set<UInt64>
    ) -> Bool {
        var visited = visited
        guard visited.insert(folderId).inserted,
            let folder = folders.first(where: { $0.id == folderId })
        else { return false }
        if folder.items.contains(itemId) { return true }
        for child in folders where child.parentId == folderId {
            if containsItem(child.id, itemId: itemId, folders: folders, visited: visited) {
                return true
            }
        }
        return false
    }

    private static func ancestorChain(of folderId: UInt64, folders: [FolderDTO]) -> [FolderDTO] {
        var chain: [FolderDTO] = []
        var current: UInt64? = folderId
        var visited = Set<UInt64>()
        while let id = current, visited.insert(id).inserted,
            let folder = folders.first(where: { $0.id == id })
        {
            chain.append(folder)
            current = folder.parentId
        }
        return chain.reversed()
    }
}
