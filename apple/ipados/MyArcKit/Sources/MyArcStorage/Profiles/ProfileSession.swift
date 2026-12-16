import Combine
import Foundation
import MyArcCoreFFI
import WebKit

enum ProfileFileName {
    static let workspace = "myarc-workspace-v1.json"
    static let feeds = "feeds-v1.json"
    static let boosts = "boosts-v1.json"
    static let blockerDisabledHosts = "blocker-disabled-hosts-v1.json"
}

public enum SyncedFileKind: String, Sendable, CaseIterable {
    case workspace, feeds, boosts, profiles
}

@MainActor
public final class ProfileSession: ObservableObject, Identifiable {
    public nonisolated let id: UUID
    public private(set) var record: ProfileRecord
    public let directoryURL: URL
    public private(set) var workspace: WorkspaceEngine
    public private(set) var feeds: FeedsEngine
    public private(set) var boosts: BoostsEngine
    public let websiteDataStore: WKWebsiteDataStore
    public private(set) var windowId: UInt64
    @Published public var sidebarSnapshot: SidebarSnapshotDTO
    @Published public var lastSaveError: String?

    public var onDidPersist: ((ProfileRecord, SyncedFileKind, Data) -> Void)?
    private var isRetired = false

    public var workspaceURL: URL {
        directoryURL.appendingPathComponent(ProfileFileName.workspace)
    }

    public var feedsURL: URL {
        directoryURL.appendingPathComponent(ProfileFileName.feeds)
    }

    public var boostsURL: URL {
        directoryURL.appendingPathComponent(ProfileFileName.boosts)
    }

    public var blockerDisabledHostsURL: URL {
        directoryURL.appendingPathComponent(ProfileFileName.blockerDisabledHosts)
    }

    public convenience init(record: ProfileRecord, rootURL: URL) throws {
        try self.init(record: record, directoryURL: record.directoryURL(under: rootURL))
    }

    public init(record: ProfileRecord, directoryURL: URL) throws {
        try AtomicFileStore.ensureDirectory(at: directoryURL)
        let workspaceURL = directoryURL.appendingPathComponent(ProfileFileName.workspace)
        let feedsURL = directoryURL.appendingPathComponent(ProfileFileName.feeds)
        let boostsURL = directoryURL.appendingPathComponent(ProfileFileName.boosts)

        try SyncFeedInstall.recover(workspace: workspaceURL, feeds: feedsURL)
        let loadedWorkspace = try Self.loadWorkspace(at: workspaceURL)
        let resolvedWindowId = try Self.ensureWindow(in: loadedWorkspace)
        let loadedFeeds = try Self.loadFeeds(at: feedsURL)
        let loadedBoosts = try Self.loadBoosts(at: boostsURL)
        let snapshot = try loadedWorkspace.sidebarSnapshot(windowId: resolvedWindowId)

        self.id = record.id
        self.record = record
        self.directoryURL = directoryURL
        self.workspace = loadedWorkspace
        self.feeds = loadedFeeds
        self.boosts = loadedBoosts
        self.websiteDataStore = WKWebsiteDataStore(forIdentifier: record.id)
        self.windowId = resolvedWindowId
        self.sidebarSnapshot = snapshot
    }

    public func refreshSnapshot() throws {
        sidebarSnapshot = try workspace.sidebarSnapshot(windowId: windowId)
    }

    public func refreshSnapshot(windowId: UInt64) throws {
        sidebarSnapshot = try workspace.sidebarSnapshot(windowId: windowId)
    }

    public func persistWorkspace() throws {
        do {
            try ensureWritable()
            let data = Data(try workspace.encodeJSON().utf8)
            try AtomicFileStore.writeAtomically(data, to: workspaceURL)
            lastSaveError = nil
            onDidPersist?(record, .workspace, data)
        } catch {
            lastSaveError = error.localizedDescription
            throw error
        }
    }

    public func persistFeeds() throws {
        do {
            try ensureWritable()
            let data = Data(try feeds.encodeJSON().utf8)
            try AtomicFileStore.writeAtomically(data, to: feedsURL)
            lastSaveError = nil
            onDidPersist?(record, .feeds, data)
        } catch {
            lastSaveError = error.localizedDescription
            throw error
        }
    }

    public func persistBoosts() throws {
        do {
            try ensureWritable()
            let data = Data(try boosts.encodeJSON().utf8)
            try AtomicFileStore.writeAtomically(data, to: boostsURL)
            lastSaveError = nil
            onDidPersist?(record, .boosts, data)
        } catch {
            lastSaveError = error.localizedDescription
            throw error
        }
    }

    func installForSync(_ kind: SyncedFileKind, from original: SyncInput, to result: SyncInput) throws {
        try ensureWritable()
        if result.data == original.data {
            // Sync Now can run between editing the engine and its normal save.
            let url = directoryURL.appendingPathComponent(kind.filename)
            let missing = !FileManager.default.fileExists(atPath: url.path)
            if try missing || Data(contentsOf: url) != result.data {
                try AtomicFileStore.writeAtomically(result.data, to: url)
            }
        } else if let feeds = result.feeds, feeds != original.feeds {
            let pending = try SyncFeedInstall.stage(workspace: result.data, feeds: feeds, at: feedsURL)
            try applySyncedData(result.data, kind: kind)
            try applySyncedData(feeds, kind: .feeds)
            try FileManager.default.removeItem(at: pending)
        } else {
            try applySyncedData(result.data, kind: kind)
        }
    }

    // A feed refresh must not replace the live workspace or discard unsaved tabs.
    private func applySyncedData(_ data: Data, kind: SyncedFileKind) throws {
        try ensureWritable()
        let json = String(decoding: data, as: UTF8.self)
        switch kind {
        case .workspace:
            let updated = try WorkspaceEngine(json: json)
            let snapshot = try updated.sidebarSnapshot(windowId: windowId)
            try AtomicFileStore.writeAtomically(data, to: workspaceURL)
            workspace = updated
            sidebarSnapshot = snapshot
        case .feeds:
            let updated = try FeedsEngine(json: json)
            try AtomicFileStore.writeAtomically(data, to: feedsURL)
            feeds = updated
        case .boosts:
            let updated = try BoostsEngine(json: json)
            try AtomicFileStore.writeAtomically(data, to: boostsURL)
            boosts = updated
        case .profiles:
            throw ProfileStoreError.invalidManifest
        }
    }

    public func reloadFromDisk() throws {
        do {
            try ensureWritable()
            let newWorkspace = try Self.loadWorkspace(at: workspaceURL)
            let resolvedWindowId = try Self.ensureWindow(in: newWorkspace)
            let newFeeds = try Self.loadFeeds(at: feedsURL)
            let newBoosts = try Self.loadBoosts(at: boostsURL)
            let snapshot = try newWorkspace.sidebarSnapshot(windowId: resolvedWindowId)
            workspace = newWorkspace
            feeds = newFeeds
            boosts = newBoosts
            windowId = resolvedWindowId
            sidebarSnapshot = snapshot
            lastSaveError = nil
        } catch {
            lastSaveError = error.localizedDescription
            throw error
        }
    }

    func updateRecord(_ newRecord: ProfileRecord) {
        guard !isRetired else { return }
        record = newRecord
    }

    func retire() {
        isRetired = true
    }

    func cancelRetirement() {
        isRetired = false
    }

    private func ensureWritable() throws {
        guard !isRetired else {
            throw ProfileStoreError.sessionRetired
        }
    }

    private static func loadWorkspace(at url: URL) throws -> WorkspaceEngine {
        try loadStoredJSON(
            at: url,
            makeEmpty: { try WorkspaceEngine() },
            decode: { try WorkspaceEngine(json: $0) })
    }

    private static func loadFeeds(at url: URL) throws -> FeedsEngine {
        try loadStoredJSON(
            at: url,
            makeEmpty: { try FeedsEngine() },
            decode: { try FeedsEngine(json: $0) })
    }

    private static func loadBoosts(at url: URL) throws -> BoostsEngine {
        try loadStoredJSON(
            at: url,
            makeEmpty: { try BoostsEngine() },
            decode: { try BoostsEngine(json: $0) })
    }

    private static func loadStoredJSON<T>(
        at url: URL,
        makeEmpty: () throws -> T,
        decode: (String) throws -> T
    ) throws -> T {
        let fileManager = FileManager.default
        let backup = AtomicFileStore.backupURL(for: url)

        guard fileManager.fileExists(atPath: url.path) else {
            guard fileManager.fileExists(atPath: backup.path) else {
                return try makeEmpty()
            }
            let backupData = try Data(contentsOf: backup)
            let decoded = try decode(String(decoding: backupData, as: UTF8.self))
            try AtomicFileStore.writeAtomically(backupData, to: url)
            return decoded
        }

        let data = try Data(contentsOf: url)
        do {
            return try decode(String(decoding: data, as: UTF8.self))
        } catch {
            let primaryError = error
            guard fileManager.fileExists(atPath: backup.path) else {
                throw primaryError
            }
            let backupData = try Data(contentsOf: backup)
            let decoded: T
            do {
                decoded = try decode(String(decoding: backupData, as: UTF8.self))
            } catch {
                throw primaryError
            }
            try AtomicFileStore.setAsideCorrupt(at: url)
            try AtomicFileStore.writeAtomically(backupData, to: url)
            return decoded
        }
    }

    private static func ensureWindow(in workspace: WorkspaceEngine) throws -> UInt64 {
        guard
            let json = try? workspace.encodeJSON(),
            let root = (try? JSONSerialization.jsonObject(with: Data(json.utf8))) as? [String: Any]
        else { return 1 }

        let windows = root["windows"] as? [[String: Any]] ?? []
        if !windows.isEmpty {
            if windows.contains(where: { parseID($0["id"]) == 1 }) {
                return 1
            }
            if let first = windows.first.flatMap({ parseID($0["id"]) }) {
                return first
            }
            return 1
        }

        let spaces = root["spaces"] as? [[String: Any]] ?? []
        if let spaceId = spaces.first.flatMap({ parseID($0["id"]) }) {
            return try workspace.createWindow(spaceId: spaceId)
        }
        let spaceId = try workspace.createSpace(name: "Everyday")
        return try workspace.createWindow(spaceId: spaceId)
    }

    private static func parseID(_ value: Any?) -> UInt64? {
        if let text = value as? String {
            return UInt64(text)
        }
        if let number = value as? NSNumber {
            return number.uint64Value
        }
        return nil
    }
}
