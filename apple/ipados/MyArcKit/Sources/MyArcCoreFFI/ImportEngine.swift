import Foundation
import MyArcCoreC

public struct NewItemDTO: Codable, Equatable, Sendable {
    public let url: String
    public let name: String
    public let title: String
}

public struct FolderPreviewDTO: Codable, Equatable, Sendable {
    public let name: String
    public let existingFolderId: UInt64?
    public let newPins: [NewItemDTO]
    public let movedItemIds: [UInt64]
    public let children: [FolderPreviewDTO]
}

public struct SpacePreviewDTO: Codable, Equatable, Sendable {
    public let name: String
    public let existingSpaceId: UInt64?
    public let newPins: [NewItemDTO]
    public let favoritesAsPins: Int
    public let keptPins: Int
    public let folders: [FolderPreviewDTO]
}

public struct SkippedDTO: Codable, Equatable, Sendable {
    public let line: Int
    public let url: String
}

public struct ArcImportPreviewDTO: Codable, Equatable, Sendable {
    public let isNoop: Bool
    public let newSpaceCount: Int
    public let newFolderCount: Int
    public let keptFolderCount: Int
    public let newFavoriteCount: Int
    public let keptFavoriteCount: Int
    public let newPinCount: Int
    public let movedPinCount: Int
    public let keptPinCount: Int
    public let newFavorites: [NewItemDTO]
    public let spaces: [SpacePreviewDTO]
    public let skipped: [SkippedDTO]
    public let summary: [String]
}

public typealias ArcImportApplyResultDTO = ArcImportPreviewDTO

public enum ImportEngine {
    public static func preview(_ sidebar: Data, in workspace: WorkspaceEngine) throws -> ArcImportPreviewDTO {
        try sidebar.withUnsafeBytes { bytes in
            try decode(
                myarc_import_arc_preview(
                    workspace.handle, bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count))
        }
    }

    public static func apply(_ sidebar: Data, to workspace: WorkspaceEngine, isNewProfile: Bool) throws
        -> ArcImportApplyResultDTO
    {
        try sidebar.withUnsafeBytes { bytes in
            try decode(
                myarc_import_arc_apply(
                    workspace.handle, bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count, isNewProfile)
            )
        }
    }
}
