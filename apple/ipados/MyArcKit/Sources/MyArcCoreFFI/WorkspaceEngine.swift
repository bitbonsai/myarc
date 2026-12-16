import Foundation
import MyArcCoreC

public enum BlockerSwitchStateDTO: Int32, Codable, Equatable, Sendable { case unknown, off, on }

// Rust serializes access with a mutex. This instance owns the handle until deinit.
public final class WorkspaceEngine: @unchecked Sendable {
    let handle: OpaquePointer

    public init() throws {
        handle = try makeHandle { _ in myarc_workspace_new() }
    }

    public init(json: String) throws {
        handle = try makeHandle { try myarc_workspace_from_json(checked(json), $0) }
    }

    deinit { myarc_workspace_free(handle) }

    public func encodeJSON() throws -> String {
        try consume(myarc_workspace_encode_json(handle))
    }

    private func dispatch<T: Decodable>(_ command: some Encodable, as: T.Type = T.self) throws -> T {
        try decode(myarc_workspace_dispatch(handle, encode(command)))
    }

    public static func mergeJSON(base: String? = nil, local: String, remote: String) throws -> MergeResultDTO<
        MergeReportDTO
    > {
        try decode(myarc_workspace_merge_json(base.map(checked), checked(local), checked(remote)))
    }

    public func sidebarSnapshot(windowId: UInt64) throws -> SidebarSnapshotDTO {
        try decode(myarc_workspace_sidebar_snapshot(handle, windowId))
    }

    public static func parseTitleBadge(_ title: String) throws -> TitleBadgeDTO {
        try decode(myarc_parse_title_badge(checked(title)))
    }

    public static func routePeekNavigation(
        source: SourceDTO, fromScheme: String, fromSite: String, toScheme: String, toSite: String,
        modifier: ModifierDTO = .none, settings: PeekSettingsDTO = .init()
    ) throws -> PeekRouteDTO {
        try peekRoute(
            source: source,
            from: SiteDTO(scheme: fromScheme, site: fromSite),
            to: SiteDTO(scheme: toScheme, site: toSite),
            modifier: modifier,
            settings: settings
        )
    }

    public static func peekRoute(
        source: SourceDTO, from: SiteDTO, to: SiteDTO, modifier: ModifierDTO = .none,
        settings: PeekSettingsDTO = .init()
    ) throws -> PeekRouteDTO {
        struct Request: Encodable {
            let source: SourceDTO
            let from, to: SiteDTO
            let modifier: ModifierDTO
            let settings: PeekSettingsDTO
        }
        struct Reply: Decodable { let disposition: PeekRouteDTO }
        let request = Request(source: source, from: from, to: to, modifier: modifier, settings: settings)
        return try decode(myarc_peek_route(encode(request)), as: Reply.self).disposition
    }

    public static func commandBarActions(
        query: String, context: CommandBarContextDTO, spaces: [SpaceNameDTO] = [], currentSpaceId: UInt64 = 0
    ) throws -> [CommandBarActionDTO] {
        struct Request: Encodable {
            let query: String
            let context: CommandBarContextDTO
            let spaces: [SpaceNameDTO]
            let currentSpaceId: UInt64
        }
        struct Reply: Decodable { let actions: [CommandBarActionDTO] }
        let request = Request(query: query, context: context, spaces: spaces, currentSpaceId: currentSpaceId)
        return try decode(myarc_command_bar_actions(encode(request)), as: Reply.self).actions
    }

    public static func clearUnpinned(spaceId: UInt64, items: [ClearItemDTO]) throws -> ClearDecisionDTO {
        struct Request: Encodable {
            let spaceId: UInt64
            let items: [ClearItemDTO]
        }
        return try decode(myarc_clear_unpinned(encode(Request(spaceId: spaceId, items: items))))
    }

    public static func splitExpandRatio(currentRatio: Double, focusedPane: UInt32) -> Double {
        myarc_split_expand_ratio(currentRatio, focusedPane)
    }

    public static func blockerLevelFor(on: Bool, defaultLevel: Int32) -> Int32 {
        myarc_blocker_level_for(on, defaultLevel)
    }

    public static func blockerSwitchState(level: Int32) -> BlockerSwitchStateDTO {
        BlockerSwitchStateDTO(rawValue: myarc_blocker_switch_state(level)) ?? .unknown
    }

    @discardableResult
    public func createSpace(name: String, icon: SpaceIconDTO? = nil, theme: SpaceThemeDTO? = nil) throws
        -> UInt64
    {
        struct Request: Encodable {
            let op = "createSpace"
            let name: String
            let icon: SpaceIconDTO?
            let theme: SpaceThemeDTO?
        }
        struct Reply: Decodable { let spaceId: UInt64 }
        return try dispatch(Request(name: name, icon: icon, theme: theme), as: Reply.self).spaceId
    }

    public func renameSpace(spaceId: UInt64, name: String) throws {
        struct Request: Encodable {
            let op = "renameSpace"
            let spaceId: UInt64
            let name: String
        }
        _ = try dispatch(Request(spaceId: spaceId, name: name), as: Done.self)
    }

    @discardableResult
    public func setSpaceIcon(spaceId: UInt64, icon: SpaceIconDTO? = nil) throws -> Bool {
        struct Request: Encodable {
            let op = "setSpaceIcon"
            let spaceId: UInt64
            let icon: SpaceIconDTO?
        }
        return try dispatch(Request(spaceId: spaceId, icon: icon), as: Changed.self).changed
    }

    @discardableResult
    public func setSpaceTheme(
        spaceId: UInt64, color: UInt32? = nil, opacity: UInt8? = nil, color2: UInt32? = nil,
        grain: UInt8? = nil, angle: UInt16? = nil
    ) throws -> Bool {
        struct Request: Encodable {
            let op = "setSpaceTheme"
            let spaceId: UInt64
            let color: UInt32?
            let opacity: UInt8?
            let color2: UInt32?
            let grain: UInt8?
            let angle: UInt16?
        }
        return try dispatch(
            Request(
                spaceId: spaceId, color: color, opacity: opacity, color2: color2, grain: grain, angle: angle),
            as: Changed.self
        ).changed
    }

    @discardableResult
    public func deleteSpace(spaceId: UInt64, archiveAtSecs: UInt64? = nil) throws -> SpaceDeletionDTO {
        struct Request: Encodable {
            let op = "deleteSpace"
            let spaceId: UInt64
            let archiveAtSecs: UInt64?
        }
        return try dispatch(Request(spaceId: spaceId, archiveAtSecs: archiveAtSecs))
    }

    public func moveSpaceBefore(spaceId: UInt64, beforeSpaceId: UInt64? = nil) throws {
        struct Request: Encodable {
            let op = "moveSpaceBefore"
            let spaceId: UInt64
            let beforeSpaceId: UInt64?
        }
        _ = try dispatch(Request(spaceId: spaceId, beforeSpaceId: beforeSpaceId), as: Done.self)
    }

    @discardableResult
    public func createWindow(spaceId: UInt64) throws -> UInt64 {
        struct Request: Encodable {
            let op = "createWindow"
            let spaceId: UInt64
        }
        struct Reply: Decodable { let windowId: UInt64 }
        return try dispatch(Request(spaceId: spaceId), as: Reply.self).windowId
    }

    public func closeWindow(windowId: UInt64) throws {
        struct Request: Encodable {
            let op = "closeWindow"
            let windowId: UInt64
        }
        _ = try dispatch(Request(windowId: windowId), as: Done.self)
    }

    public func selectSpace(windowId: UInt64, spaceId: UInt64) throws {
        struct Request: Encodable {
            let op = "selectSpace"
            let windowId: UInt64
            let spaceId: UInt64
        }
        _ = try dispatch(Request(windowId: windowId, spaceId: spaceId), as: Done.self)
    }

    public func selectItem(windowId: UInt64, itemId: UInt64) throws {
        struct Request: Encodable {
            let op = "selectItem"
            let windowId: UInt64
            let itemId: UInt64?
        }
        _ = try dispatch(Request(windowId: windowId, itemId: itemId), as: Done.self)
    }

    public func selectItemInItsSpace(windowId: UInt64, itemId: UInt64) throws {
        struct Request: Encodable {
            let op = "selectItemInItsSpace"
            let windowId: UInt64
            let itemId: UInt64
        }
        _ = try dispatch(Request(windowId: windowId, itemId: itemId), as: Done.self)
    }

    public func setPinsCollapsed(windowId: UInt64, collapsed: Bool) throws {
        struct Request: Encodable {
            let op = "setPinsCollapsed"
            let windowId: UInt64
            let collapsed: Bool
        }
        _ = try dispatch(Request(windowId: windowId, collapsed: collapsed), as: Done.self)
    }

    @discardableResult
    public func addTemporaryItem(spaceId: UInt64) throws -> UInt64 {
        struct Request: Encodable {
            let op = "addTemporaryItem"
            let spaceId: UInt64
        }
        struct Reply: Decodable { let itemId: UInt64 }
        return try dispatch(Request(spaceId: spaceId), as: Reply.self).itemId
    }

    @discardableResult
    public func addPinUrl(spaceId: UInt64, url: String, title: String, name: String? = nil) throws -> UInt64 {
        struct Request: Encodable {
            let op = "addPinUrl"
            let spaceId: UInt64
            let url: String
            let title: String
            let name: String?
        }
        struct Reply: Decodable { let itemId: UInt64 }
        return try dispatch(Request(spaceId: spaceId, url: url, title: title, name: name), as: Reply.self)
            .itemId
    }

    public func setPlacement(itemId: UInt64, placement: PlacementDTO, canonicalUrl: String? = nil) throws {
        struct Request: Encodable {
            let op = "setPlacement"
            let itemId: UInt64
            let placement: PlacementDTO
            let canonicalUrl: String?
        }
        _ = try dispatch(
            Request(itemId: itemId, placement: placement, canonicalUrl: canonicalUrl), as: Done.self)
    }

    public func setCanonicalUrl(itemId: UInt64, url: String) throws {
        struct Request: Encodable {
            let op = "setCanonicalUrl"
            let itemId: UInt64
            let url: String
        }
        _ = try dispatch(Request(itemId: itemId, url: url), as: Done.self)
    }

    @discardableResult
    public func setTitle(itemId: UInt64, title: String) throws -> Bool {
        struct Request: Encodable {
            let op = "setTitle"
            let itemId: UInt64
            let title: String
        }
        return try dispatch(Request(itemId: itemId, title: title), as: Changed.self).changed
    }

    @discardableResult
    public func renameItem(itemId: UInt64, name: String) throws -> Bool {
        struct Request: Encodable {
            let op = "renameItem"
            let itemId: UInt64
            let name: String
        }
        return try dispatch(Request(itemId: itemId, name: name), as: Changed.self).changed
    }

    @discardableResult
    public func setUnreadBadgeMode(itemId: UInt64, mode: UnreadBadgeModeDTO) throws -> Bool {
        struct Request: Encodable {
            let op = "setUnreadBadgeMode"
            let itemId: UInt64
            let mode: UnreadBadgeModeDTO
        }
        return try dispatch(Request(itemId: itemId, mode: mode), as: Changed.self).changed
    }

    @discardableResult
    public func setTemporaryPage(itemId: UInt64, url: String, title: String) throws -> Bool {
        struct Request: Encodable {
            let op = "setTemporaryPage"
            let itemId: UInt64
            let url: String
            let title: String
        }
        return try dispatch(Request(itemId: itemId, url: url, title: title), as: Changed.self).changed
    }

    public func liveTabClosed(itemId: UInt64) throws {
        struct Request: Encodable {
            let op = "liveTabClosed"
            let itemId: UInt64
        }
        _ = try dispatch(Request(itemId: itemId), as: Done.self)
    }

    public func removeSavedItem(itemId: UInt64) throws {
        struct Request: Encodable {
            let op = "removeSavedItem"
            let itemId: UInt64
        }
        _ = try dispatch(Request(itemId: itemId), as: Done.self)
    }

    public func unsaveItem(itemId: UInt64, keepLiveTab: Bool, liveSpaceId: UInt64? = nil) throws {
        struct Request: Encodable {
            let op = "unsaveItem"
            let itemId: UInt64
            let keepLiveTab: Bool
            let liveSpaceId: UInt64?
        }
        _ = try dispatch(
            Request(itemId: itemId, keepLiveTab: keepLiveTab, liveSpaceId: liveSpaceId), as: Done.self)
    }

    public func moveItemBefore(itemId: UInt64, beforeItemId: UInt64? = nil) throws {
        struct Request: Encodable {
            let op = "moveItemBefore"
            let itemId: UInt64
            let beforeItemId: UInt64?
        }
        _ = try dispatch(Request(itemId: itemId, beforeItemId: beforeItemId), as: Done.self)
    }

    public func moveItemsToSpace(itemIds: [UInt64], targetSpaceId: UInt64) throws {
        struct Request: Encodable {
            let op = "moveItemsToSpace"
            let itemIds: [UInt64]
            let targetSpaceId: UInt64
        }
        _ = try dispatch(Request(itemIds: itemIds, targetSpaceId: targetSpaceId), as: Done.self)
    }

    @discardableResult
    public func createFolder(spaceId: UInt64, parentId: UInt64? = nil, name: String) throws -> UInt64 {
        struct Request: Encodable {
            let op = "createFolder"
            let spaceId: UInt64
            let parentId: UInt64?
            let name: String
        }
        struct Reply: Decodable { let folderId: UInt64 }
        return try dispatch(Request(spaceId: spaceId, parentId: parentId, name: name), as: Reply.self)
            .folderId
    }

    public func renameFolder(folderId: UInt64, name: String) throws {
        struct Request: Encodable {
            let op = "renameFolder"
            let folderId: UInt64
            let name: String
        }
        _ = try dispatch(Request(folderId: folderId, name: name), as: Done.self)
    }

    @discardableResult
    public func setFolderOpen(folderId: UInt64, open: Bool) throws -> Bool {
        struct Request: Encodable {
            let op = "setFolderOpen"
            let folderId: UInt64
            let open: Bool
        }
        return try dispatch(Request(folderId: folderId, open: open), as: Changed.self).changed
    }

    public func moveFolder(folderId: UInt64, parentId: UInt64? = nil, beforeFolderId: UInt64? = nil) throws {
        struct Request: Encodable {
            let op = "moveFolder"
            let folderId: UInt64
            let parentId: UInt64?
            let beforeFolderId: UInt64?
        }
        _ = try dispatch(
            Request(folderId: folderId, parentId: parentId, beforeFolderId: beforeFolderId), as: Done.self)
    }

    public func movePinToFolder(itemId: UInt64, folderId: UInt64? = nil, beforeItemId: UInt64? = nil) throws {
        struct Request: Encodable {
            let op = "movePinToFolder"
            let itemId: UInt64
            let folderId: UInt64?
            let beforeItemId: UInt64?
        }
        _ = try dispatch(
            Request(itemId: itemId, folderId: folderId, beforeItemId: beforeItemId), as: Done.self)
    }

    @discardableResult
    public func deleteFolder(folderId: UInt64, archiveAtSecs: UInt64? = nil) throws -> FolderDeletionDTO {
        struct Request: Encodable {
            let op = "deleteFolder"
            let folderId: UInt64
            let archiveAtSecs: UInt64?
        }
        return try dispatch(Request(folderId: folderId, archiveAtSecs: archiveAtSecs))
    }

    public func dropItem(windowId: UInt64, itemId: UInt64, target: DropTargetDTO, pageUrl: String? = nil)
        throws
    {
        struct Request: Encodable {
            let op = "dropItem"
            let windowId: UInt64
            let itemId: UInt64
            let target: DropTargetDTO
            let pageUrl: String?
        }
        _ = try dispatch(
            Request(windowId: windowId, itemId: itemId, target: target, pageUrl: pageUrl), as: Done.self)
    }

    @discardableResult
    public func createSplit(leftItemId: UInt64, rightItemId: UInt64) throws -> Bool {
        struct Request: Encodable {
            let op = "createSplit"
            let leftItemId: UInt64
            let rightItemId: UInt64
        }
        struct Reply: Decodable { let created: Bool }
        return try dispatch(Request(leftItemId: leftItemId, rightItemId: rightItemId), as: Reply.self).created
    }

    @discardableResult
    public func reopenSplit(leftItemId: UInt64, rightItemId: UInt64, side: SplitSideDTO) throws -> Bool {
        struct Request: Encodable {
            let op = "reopenSplit"
            let leftItemId: UInt64
            let rightItemId: UInt64
            let side: SplitSideDTO
        }
        struct Reply: Decodable { let created: Bool }
        return try dispatch(
            Request(leftItemId: leftItemId, rightItemId: rightItemId, side: side), as: Reply.self
        ).created
    }

    @discardableResult
    public func separateSplit(itemId: UInt64) throws -> SplitDTO? {
        struct Request: Encodable {
            let op = "separateSplit"
            let itemId: UInt64
        }
        struct Reply: Decodable { let split: SplitDTO? }
        return try dispatch(Request(itemId: itemId), as: Reply.self).split
    }

    @discardableResult
    public func swapSplit(itemId: UInt64) throws -> SplitDTO? {
        struct Request: Encodable {
            let op = "swapSplit"
            let itemId: UInt64
        }
        struct Reply: Decodable { let split: SplitDTO? }
        return try dispatch(Request(itemId: itemId), as: Reply.self).split
    }

    @discardableResult
    public func autoArchive(
        elapsedSecs: UInt64, nowSecs: UInt64, selectedIds: [UInt64] = [], mediaPlayingIds: [UInt64] = []
    ) throws -> AutoArchiveDTO {
        struct Request: Encodable {
            let op = "autoArchive"
            let elapsedSecs: UInt64
            let nowSecs: UInt64
            let selectedIds: [UInt64]
            let mediaPlayingIds: [UInt64]
        }
        return try dispatch(
            Request(
                elapsedSecs: elapsedSecs, nowSecs: nowSecs, selectedIds: selectedIds,
                mediaPlayingIds: mediaPlayingIds))
    }

    public func setArchiveInterval(seconds: UInt64) throws {
        struct Request: Encodable {
            let op = "setArchiveInterval"
            let seconds: UInt64
        }
        _ = try dispatch(Request(seconds: seconds), as: Done.self)
    }

    @discardableResult
    public func archiveClosedTab(
        itemId: UInt64, spaceId: UInt64? = nil, url: String, title: String, nowSecs: UInt64
    ) throws -> Bool {
        struct Request: Encodable {
            let op = "archiveClosedTab"
            let itemId: UInt64
            let spaceId: UInt64?
            let url: String
            let title: String
            let nowSecs: UInt64
        }
        struct Reply: Decodable { let archived: Bool }
        return try dispatch(
            Request(itemId: itemId, spaceId: spaceId, url: url, title: title, nowSecs: nowSecs),
            as: Reply.self
        ).archived
    }

    public func archivedTabs(nowSecs: UInt64) throws -> [ArchivedTabDTO] {
        struct Request: Encodable {
            let op = "archivedTabs"
            let nowSecs: UInt64
        }
        struct Reply: Decodable { let tabs: [ArchivedTabDTO] }
        return try dispatch(Request(nowSecs: nowSecs), as: Reply.self).tabs
    }

    @discardableResult
    public func removeArchivedTab(itemId: UInt64) throws -> ArchivedTabDTO {
        struct Request: Encodable {
            let op = "removeArchivedTab"
            let itemId: UInt64
        }
        return try dispatch(Request(itemId: itemId))
    }

    @discardableResult
    public func clearArchivedTabs() throws -> Int {
        struct Request: Encodable {
            let op = "clearArchivedTabs"
        }
        struct Reply: Decodable { let removed: Int }
        return try dispatch(Request(), as: Reply.self).removed
    }
}
