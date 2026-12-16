import Foundation

public enum ProfileStoreError: Error, LocalizedError, Equatable, Sendable {
    case invalidProfileName
    case cannotDeleteLastProfile
    case profileNotFound(UUID)
    case profilePendingDeletion(UUID)
    case invalidManifest
    case sessionRetired

    public var errorDescription: String? {
        switch self {
        case .invalidProfileName:
            return "A Profile name must be 1 to 64 UTF-8 bytes after trimming."
        case .cannotDeleteLastProfile:
            return "The last Profile cannot be deleted."
        case .profileNotFound(let id):
            return "Profile \(id.uuidString) was not found."
        case .profilePendingDeletion(let id):
            return "Profile \(id.uuidString) is pending deletion and is unavailable."
        case .invalidManifest:
            return "The Profiles manifest is invalid."
        case .sessionRetired:
            return "This Profile session was deleted and can no longer save."
        }
    }
}

public struct ProfileRecord: Codable, Equatable, Hashable, Identifiable, Sendable {
    public let id: UUID
    public var name: String
    public let isDefault: Bool
    public let createdAtSecs: UInt64

    public init(id: UUID, name: String, isDefault: Bool, createdAtSecs: UInt64) {
        self.id = id
        self.name = name
        self.isDefault = isDefault
        self.createdAtSecs = createdAtSecs
    }

    /// The directory is derived only from `(isDefault, id)`, never from JSON.
    public func directoryURL(under rootURL: URL) -> URL {
        isDefault
            ? rootURL
            : rootURL.appendingPathComponent("profiles", isDirectory: true)
                .appendingPathComponent(id.uuidString.lowercased(), isDirectory: true)
    }
}

public struct PendingProfileDeletion: Codable, Equatable, Hashable, Sendable, Identifiable {
    public let id: UUID
    public let isDefault: Bool

    public init(id: UUID, isDefault: Bool) {
        self.id = id
        self.isDefault = isDefault
    }
}

public struct ProfilesManifest: Codable, Equatable, Sendable {
    public var version: Int
    public var activeProfileID: UUID
    public var profiles: [ProfileRecord]
    public var pendingDeletions: [PendingProfileDeletion]

    public init(
        version: Int = 1, activeProfileID: UUID, profiles: [ProfileRecord],
        pendingDeletions: [PendingProfileDeletion] = []
    ) {
        self.version = version
        self.activeProfileID = activeProfileID
        self.profiles = profiles
        self.pendingDeletions = pendingDeletions
    }

    private enum CodingKeys: String, CodingKey {
        case version, activeProfileID, profiles, pendingDeletions
    }

    public init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        version = try container.decodeIfPresent(Int.self, forKey: .version) ?? 1
        activeProfileID = try container.decode(UUID.self, forKey: .activeProfileID)
        profiles = try container.decode([ProfileRecord].self, forKey: .profiles)
        pendingDeletions =
            try container.decodeIfPresent([PendingProfileDeletion].self, forKey: .pendingDeletions)
            ?? []
    }

    public func encode(to encoder: Encoder) throws {
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(version, forKey: .version)
        try container.encode(activeProfileID, forKey: .activeProfileID)
        try container.encode(profiles, forKey: .profiles)
        if !pendingDeletions.isEmpty {
            try container.encode(pendingDeletions, forKey: .pendingDeletions)
        }
    }
}
