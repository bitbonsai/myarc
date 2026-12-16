public struct SpaceThemeDTO: Codable, Equatable, Sendable {
    public let color: UInt32
    public let opacity: UInt8

    public init(color: UInt32, opacity: UInt8) {
        self.color = color
        self.opacity = opacity
    }
}

public struct SpaceDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let profileId: UInt64
    public let name: String
    public let icon: SpaceIconDTO?
    public let theme: SpaceThemeDTO?
    public let themeColor2: UInt32?
    public let themeGrain: UInt8
    public let themeAngle: UInt16?
    public let agent: Bool
}

public struct ItemDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let placement: PlacementDTO
    public let canonicalUrl: String?
    public let title: String
    public let name: String
    public let unreadBadgeMode: UnreadBadgeModeDTO
    public let lastViewedSecs: UInt64
}

public struct FolderDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let spaceId: UInt64
    public let parentId: UInt64?
    public let name: String
    public let open: Bool
    public let items: [UInt64]
}

public struct SplitDTO: Codable, Equatable, Hashable, Sendable {
    public let left: UInt64
    public let right: UInt64

    public init(left: UInt64, right: UInt64) {
        self.left = left
        self.right = right
    }
}

public struct ArchivedTabDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let spaceId: UInt64
    public let url: String
    public let title: String
    public let archivedSecs: UInt64
}

public struct SpaceDeletionDTO: Codable, Equatable, Sendable {
    public let fallbackSpace: UInt64
    public let removedItems: [UInt64]
    public let archived: Int
    public let movedWindows: [UInt64]
}

public struct FolderDeletionDTO: Codable, Equatable, Sendable {
    public let removedFolders: [UInt64]
    public let removedItems: [UInt64]
    public let archived: Int
}

public struct SidebarSnapshotDTO: Codable, Equatable, Sendable {
    public let windowId: UInt64
    public let currentSpace: SpaceDTO
    public let spaces: [SpaceDTO]
    public let selectedItemId: UInt64?
    public let favorites: [ItemDTO]
    public let pins: [ItemDTO]
    public let temporary: [ItemDTO]
    public let spacePins: [ItemDTO]
    public let folders: [FolderDTO]
    public let splits: [SplitDTO]
    public let pinsCollapsed: Bool
}

public struct MergeReportDTO: Codable, Equatable, Sendable {
    public let remappedSpaces: Int
    public let remappedFolders: Int
    public let remappedItems: Int
    public let conflictsResolved: Int
}

public struct AutoArchiveDTO: Codable, Equatable, Sendable {
    public let archivedIds: [UInt64]
    public let nextWakeSecs: UInt64?
}

public struct SiteDTO: Codable, Equatable, Sendable {
    public let scheme: String
    public let site: String

    public init(scheme: String, site: String) {
        self.scheme = scheme
        self.site = site
    }
}

public struct PeekSettingsDTO: Codable, Equatable, Sendable {
    public let peekEnabled: Bool
    public let shiftClickEnabled: Bool

    public init(peekEnabled: Bool = true, shiftClickEnabled: Bool = true) {
        self.peekEnabled = peekEnabled
        self.shiftClickEnabled = shiftClickEnabled
    }
}

public struct CommandBarContextDTO: Codable, Equatable, Sendable {
    public let selected: SelectedDTO
    public let hasPage: Bool
    public let inSplit: Bool
    public let navigatedAway: Bool
    public let pinsCollapsed: Bool
    public let dark: Bool

    public init(
        selected: SelectedDTO, hasPage: Bool = false, inSplit: Bool = false, navigatedAway: Bool = false,
        pinsCollapsed: Bool = false, dark: Bool = false
    ) {
        self.selected = selected
        self.hasPage = hasPage
        self.inSplit = inSplit
        self.navigatedAway = navigatedAway
        self.pinsCollapsed = pinsCollapsed
        self.dark = dark
    }
}

public struct SpaceNameDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let name: String

    public init(id: UInt64, name: String) {
        self.id = id
        self.name = name
    }
}

public struct CommandBarActionDTO: Codable, Equatable, Sendable {
    public let action: String
    public let spaceId: UInt64?
    public let command: String?
    public let title: String
    public let shortcut: String
    public let strong: Bool
}

public struct ClearItemDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let placement: PlacementDTO
    public let mediaPlaying: Bool
    public let selected: Bool

    public init(id: UInt64, placement: PlacementDTO, mediaPlaying: Bool = false, selected: Bool = false) {
        self.id = id
        self.placement = placement
        self.mediaPlaying = mediaPlaying
        self.selected = selected
    }
}

public struct ClearDecisionDTO: Codable, Equatable, Sendable {
    public let close: [UInt64]
    public let selectedAfter: UInt64?
}

public enum UnreadBadgeModeDTO: String, Codable, Equatable, Sendable {
    case count, dot, off
}

public enum SplitSideDTO: String, Codable, Equatable, Sendable {
    case left, right
}

public enum SourceDTO: String, Codable, Equatable, Sendable {
    case temporary, pinned, favorite
}

public enum ModifierDTO: String, Codable, Equatable, Sendable {
    case none, newTab, shift
}

public enum SelectedDTO: String, Codable, Equatable, Sendable {
    case nothing, today, pin, favorite
}

public enum PeekRouteDTO: String, Codable, Equatable, Sendable {
    case peek, currentTab, newTab
}

public enum SpaceIconDTO: Codable, Equatable, Sendable {
    case emoji(String)
    case named(String)

    private enum Keys: String, CodingKey { case kind, value }
    private enum Kind: String, Codable { case emoji, named }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: Keys.self)
        switch try c.decode(Kind.self, forKey: .kind) {
        case .emoji: self = .emoji(try c.decode(String.self, forKey: .value))
        case .named: self = .named(try c.decode(String.self, forKey: .value))
        }
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: Keys.self)
        switch self {
        case .emoji(let value):
            try c.encode(Kind.emoji, forKey: .kind)
            try c.encode(value, forKey: .value)
        case .named(let value):
            try c.encode(Kind.named, forKey: .kind)
            try c.encode(value, forKey: .value)
        }
    }
}

public enum PlacementDTO: Codable, Equatable, Sendable {
    case temporary(spaceId: UInt64)
    case pin(spaceId: UInt64)
    case favorite(profileId: UInt64)

    private enum Keys: String, CodingKey { case kind, spaceId, profileId }
    private enum Kind: String, Codable { case temporary, pin, favorite }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: Keys.self)
        switch try c.decode(Kind.self, forKey: .kind) {
        case .temporary: self = .temporary(spaceId: try c.decode(UInt64.self, forKey: .spaceId))
        case .pin: self = .pin(spaceId: try c.decode(UInt64.self, forKey: .spaceId))
        case .favorite: self = .favorite(profileId: try c.decode(UInt64.self, forKey: .profileId))
        }
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: Keys.self)
        switch self {
        case .temporary(let spaceId):
            try c.encode(Kind.temporary, forKey: .kind)
            try c.encode(spaceId, forKey: .spaceId)
        case .pin(let spaceId):
            try c.encode(Kind.pin, forKey: .kind)
            try c.encode(spaceId, forKey: .spaceId)
        case .favorite(let profileId):
            try c.encode(Kind.favorite, forKey: .kind)
            try c.encode(profileId, forKey: .profileId)
        }
    }
}

public enum DropTargetDTO: Codable, Equatable, Sendable {
    case pins(before: UInt64? = nil)
    case folder(folderId: UInt64, before: UInt64? = nil)
    case today(before: UInt64? = nil)

    private enum Keys: String, CodingKey { case kind, before, folderId }
    private enum Kind: String, Codable { case pins, folder, today }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: Keys.self)
        switch try c.decode(Kind.self, forKey: .kind) {
        case .pins: self = .pins(before: try c.decodeIfPresent(UInt64.self, forKey: .before))
        case .folder:
            self = .folder(
                folderId: try c.decode(UInt64.self, forKey: .folderId),
                before: try c.decodeIfPresent(UInt64.self, forKey: .before))
        case .today: self = .today(before: try c.decodeIfPresent(UInt64.self, forKey: .before))
        }
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: Keys.self)
        switch self {
        case .pins(let before):
            try c.encode(Kind.pins, forKey: .kind)
            try c.encodeIfPresent(before, forKey: .before)
        case .folder(let folderId, let before):
            try c.encode(Kind.folder, forKey: .kind)
            try c.encode(folderId, forKey: .folderId)
            try c.encodeIfPresent(before, forKey: .before)
        case .today(let before):
            try c.encode(Kind.today, forKey: .kind)
            try c.encodeIfPresent(before, forKey: .before)
        }
    }
}

public enum TitleBadgeDTO: Codable, Equatable, Sendable {
    case none
    case dot
    case count(UInt32)

    private enum Keys: String, CodingKey { case kind, count }
    private enum Kind: String, Codable { case none, dot, count }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: Keys.self)
        switch try c.decode(Kind.self, forKey: .kind) {
        case .none: self = .none
        case .dot: self = .dot
        case .count: self = .count(try c.decode(UInt32.self, forKey: .count))
        }
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: Keys.self)
        switch self {
        case .none:
            try c.encode(Kind.none, forKey: .kind)

        case .dot:
            try c.encode(Kind.dot, forKey: .kind)

        case .count(let count):
            try c.encode(Kind.count, forKey: .kind)
            try c.encode(count, forKey: .count)
        }
    }
}
