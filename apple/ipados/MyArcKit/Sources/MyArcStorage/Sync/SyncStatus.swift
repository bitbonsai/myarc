import Combine
import Foundation

public enum SyncAvailability: Equatable, Sendable {
    case available(containerURL: URL)
    /// Signed out of iCloud, iCloud Drive off, sync disabled, or a Simulator
    /// without an Apple ID. Local persistence keeps working unchanged.
    case unavailableLocalOnly(reason: String)

    public var isAvailable: Bool {
        if case .available = self { return true }
        return false
    }
}

public struct SyncEvent: Identifiable, Equatable, Sendable {
    public let id: UUID
    public let timestamp: Date
    public let profileName: String
    public let fileKind: SyncedFileKind
    public let summary: String

    public init(
        id: UUID = UUID(), timestamp: Date = Date(), profileName: String,
        fileKind: SyncedFileKind, summary: String
    ) {
        self.id = id
        self.timestamp = timestamp
        self.profileName = profileName
        self.fileKind = fileKind
        self.summary = summary
    }
}

@MainActor
public final class SyncState: ObservableObject {
    public static let maxRecentEvents = 50

    @Published public var availability: SyncAvailability
    @Published public var isSyncing: Bool = false
    @Published public var lastSyncedAt: Date?
    @Published public var lastError: String?
    /// Newest first, capped at `maxRecentEvents`.
    @Published public var recentEvents: [SyncEvent] = []

    public init(
        availability: SyncAvailability = .unavailableLocalOnly(
            reason: "iCloud sync has not started.")
    ) {
        self.availability = availability
    }

    public func record(_ event: SyncEvent) {
        var events = recentEvents
        events.insert(event, at: 0)
        if events.count > Self.maxRecentEvents {
            events.removeLast(events.count - Self.maxRecentEvents)
        }
        recentEvents = events
    }
}
