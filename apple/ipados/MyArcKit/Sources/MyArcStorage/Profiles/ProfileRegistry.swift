import Combine
import Foundation
import MyArcCoreFFI
import WebKit

@MainActor
public final class ProfileRegistry: ObservableObject {
    public let rootURL: URL
    @Published public private(set) var profiles: [ProfileRecord]
    @Published public private(set) var activeProfileID: UUID
    public var onDidPersist: ((ProfilesManifest, Data) -> Void)?
    public var profileStoreRemover: @MainActor (UUID) async throws -> Void = { identifier in
        var lastError: Error?
        for attempt in 0..<3 {
            let existing = await WKWebsiteDataStore.allDataStoreIdentifiers
            guard existing.contains(identifier) else { return }
            do {
                try await WKWebsiteDataStore.remove(forIdentifier: identifier)
                return
            } catch {
                lastError = error
                if attempt < 2 {
                    try? await Task.sleep(for: .milliseconds(50))
                }
            }
        }
        throw lastError ?? POSIXError(.EIO)
    }
    var onSessionCreated: ((ProfileSession) -> Void)? {
        didSet {
            for session in sessions.values { onSessionCreated?(session) }
        }
    }
    private var sessions: [UUID: ProfileSession] = [:]
    private var pendingDeletions: [PendingProfileDeletion] = []
    private var deletionInProgress = false
    private var deletionWaiters: [CheckedContinuation<Void, Never>] = []
    #if DEBUG
        var manifestWriteInterceptor: ((ProfilesManifest) throws -> Void)?
    #endif

    public var manifestURL: URL {
        rootURL.appendingPathComponent("profiles-v1.json")
    }

    public var activeSession: ProfileSession {
        sessions[activeProfileID]!
    }

    private var pendingDeletionIDs: Set<UUID> {
        Set(pendingDeletions.map(\.id))
    }

    public init(rootURL: URL? = nil) throws {
        let resolvedRoot: URL
        if let rootURL {
            resolvedRoot = rootURL
        } else {
            let support = try FileManager.default.url(
                for: .applicationSupportDirectory, in: .userDomainMask,
                appropriateFor: nil, create: true)
            resolvedRoot = support.appendingPathComponent("myArc", isDirectory: true)
        }
        try AtomicFileStore.ensureDirectory(at: resolvedRoot)
        self.rootURL = resolvedRoot

        let manifestURL = resolvedRoot.appendingPathComponent("profiles-v1.json")
        if let manifest = try Self.loadManifest(at: manifestURL) {
            let pendingIDs = Set(manifest.pendingDeletions.map(\.id))
            let loadedActiveID: UUID
            if pendingIDs.contains(manifest.activeProfileID) {
                guard
                    let survivor =
                        manifest.profiles.first(where: {
                            !pendingIDs.contains($0.id) && $0.isDefault
                        })
                        ?? manifest.profiles.first(where: { !pendingIDs.contains($0.id) })
                else {
                    throw ProfileStoreError.invalidManifest
                }
                loadedActiveID = survivor.id
            } else {
                loadedActiveID = manifest.activeProfileID
            }
            self.profiles = manifest.profiles
            self.activeProfileID = loadedActiveID
            self.pendingDeletions = manifest.pendingDeletions
        } else {
            let record = ProfileRecord(
                id: UUID(), name: "Personal", isDefault: true,
                createdAtSecs: Self.nowSecs())
            let manifest = ProfilesManifest(
                version: 1, activeProfileID: record.id, profiles: [record])
            self.profiles = manifest.profiles
            self.activeProfileID = manifest.activeProfileID
            self.pendingDeletions = []
            try Self.writeManifest(manifest, to: manifestURL)
        }

        _ = try session(for: activeProfileID)
        if !pendingDeletions.isEmpty {
            _ = Task { await self.resumePendingDeletions() }
        }
    }

    public func session(for profileID: UUID) throws -> ProfileSession {
        guard !pendingDeletionIDs.contains(profileID) else {
            throw ProfileStoreError.profilePendingDeletion(profileID)
        }
        guard let record = profiles.first(where: { $0.id == profileID }) else {
            throw ProfileStoreError.profileNotFound(profileID)
        }
        if let existing = sessions[profileID] {
            return existing
        }
        let session = try ProfileSession(record: record, rootURL: rootURL)
        sessions[profileID] = session
        onSessionCreated?(session)
        return session
    }

    public func createProfile(name: String) throws -> ProfileSession {
        let normalized = try Self.normalizedProfileName(name)
        let record = ProfileRecord(
            id: UUID(), name: normalized, isDefault: false, createdAtSecs: Self.nowSecs())
        let previous = profiles
        profiles = previous + [record]
        do {
            try persistManifest()
        } catch {
            profiles = previous
            throw error
        }
        do {
            let session = try ProfileSession(record: record, rootURL: rootURL)
            sessions[record.id] = session
            onSessionCreated?(session)
            return session
        } catch {
            profiles = previous
            try? persistManifest()
            throw error
        }
    }

    public func renameProfile(_ id: UUID, to newName: String) throws {
        guard !pendingDeletionIDs.contains(id) else {
            throw ProfileStoreError.profilePendingDeletion(id)
        }
        let normalized = try Self.normalizedProfileName(newName)
        guard let index = profiles.firstIndex(where: { $0.id == id }) else {
            throw ProfileStoreError.profileNotFound(id)
        }
        var updated = profiles[index]
        guard updated.name != normalized else { return }
        updated.name = normalized
        let previous = profiles
        var next = profiles
        next[index] = updated
        profiles = next
        do {
            try persistManifest()
        } catch {
            profiles = previous
            throw error
        }
        sessions[id]?.updateRecord(updated)
    }

    public func switchProfile(to id: UUID) throws -> ProfileSession {
        guard !pendingDeletionIDs.contains(id) else {
            throw ProfileStoreError.profilePendingDeletion(id)
        }
        guard profiles.contains(where: { $0.id == id }) else {
            throw ProfileStoreError.profileNotFound(id)
        }
        let session = try session(for: id)
        guard activeProfileID != id else { return session }
        let previous = activeProfileID
        activeProfileID = id
        do {
            try persistManifest()
        } catch {
            activeProfileID = previous
            throw error
        }
        return session
    }

    public func deleteProfile(_ id: UUID) async throws {
        guard !pendingDeletionIDs.contains(id) else {
            throw ProfileStoreError.profilePendingDeletion(id)
        }
        await acquireDeletionTurn()
        defer { releaseDeletionTurn() }

        guard !pendingDeletionIDs.contains(id) else {
            throw ProfileStoreError.profilePendingDeletion(id)
        }
        guard let record = profiles.first(where: { $0.id == id }) else {
            throw ProfileStoreError.profileNotFound(id)
        }
        let pendingIDs = pendingDeletionIDs
        let survivors = profiles.filter { $0.id != id && !pendingIDs.contains($0.id) }
        guard
            let fallbackSurvivor =
                survivors.first(where: { $0.isDefault }) ?? survivors.first
        else {
            throw ProfileStoreError.cannotDeleteLastProfile
        }

        let nextActiveID: UUID
        if activeProfileID == id || pendingIDs.contains(activeProfileID) {
            nextActiveID = fallbackSurvivor.id
            _ = try session(for: nextActiveID)
        } else {
            nextActiveID = activeProfileID
        }

        let pending = PendingProfileDeletion(id: id, isDefault: record.isDefault)
        let previousPending = pendingDeletions
        let previousActive = activeProfileID
        pendingDeletions.append(pending)
        activeProfileID = nextActiveID
        sessions[id]?.retire()
        let pendingManifest = ProfilesManifest(
            version: 1, activeProfileID: nextActiveID, profiles: profiles,
            pendingDeletions: pendingDeletions)
        let pendingData: Data
        do {
            pendingData = try writeManifestData(pendingManifest)
        } catch {
            pendingDeletions = previousPending
            activeProfileID = previousActive
            sessions[id]?.cancelRetirement()
            throw error
        }
        onDidPersist?(pendingManifest, pendingData)

        try await profileStoreRemover(id)
        try Self.removeProfileFiles(id: id, isDefault: record.isDefault, rootURL: rootURL)

        let remaining = profiles.filter { $0.id != id }
        let remainingPending = pendingDeletions.filter { $0.id != id }
        let remainingPendingIDs = Set(remainingPending.map(\.id))
        let usable = remaining.filter { !remainingPendingIDs.contains($0.id) }
        guard
            let survivor = usable.first(where: { $0.isDefault }) ?? usable.first
        else {
            throw ProfileStoreError.cannotDeleteLastProfile
        }
        let committedActiveID: UUID
        if activeProfileID == id || remainingPendingIDs.contains(activeProfileID)
            || !usable.contains(where: { $0.id == activeProfileID })
        {
            committedActiveID = survivor.id
            _ = try? session(for: committedActiveID)
        } else {
            committedActiveID = activeProfileID
        }
        let finalManifest = ProfilesManifest(
            version: 1, activeProfileID: committedActiveID, profiles: remaining,
            pendingDeletions: remainingPending)
        profiles = remaining
        activeProfileID = committedActiveID
        pendingDeletions = remainingPending
        sessions[id]?.retire()
        sessions.removeValue(forKey: id)
        try writeManifest(finalManifest)
    }

    public func resumePendingDeletions() async {
        guard !pendingDeletions.isEmpty else { return }
        await acquireDeletionTurn()
        defer { releaseDeletionTurn() }

        let initialIDs = pendingDeletions.map(\.id)
        for id in initialIDs {
            guard let pending = pendingDeletions.first(where: { $0.id == id }) else {
                continue
            }
            do {
                try await profileStoreRemover(id)
                try Self.removeProfileFiles(
                    id: id, isDefault: pending.isDefault, rootURL: rootURL)
            } catch {
                continue
            }

            let remaining = profiles.filter { $0.id != id }
            let remainingPending = pendingDeletions.filter { $0.id != id }
            let remainingPendingIDs = Set(remainingPending.map(\.id))
            let usable = remaining.filter { !remainingPendingIDs.contains($0.id) }
            guard
                let survivor = usable.first(where: { $0.isDefault }) ?? usable.first
            else {
                continue
            }
            let committedActiveID: UUID
            if activeProfileID == id || remainingPendingIDs.contains(activeProfileID)
                || !usable.contains(where: { $0.id == activeProfileID })
            {
                committedActiveID = survivor.id
                _ = try? session(for: committedActiveID)
            } else {
                committedActiveID = activeProfileID
            }
            let finalManifest = ProfilesManifest(
                version: 1, activeProfileID: committedActiveID, profiles: remaining,
                pendingDeletions: remainingPending)
            profiles = remaining
            activeProfileID = committedActiveID
            pendingDeletions = remainingPending
            sessions[id]?.retire()
            sessions.removeValue(forKey: id)
            do {
                try writeManifest(finalManifest)
            } catch {
                continue
            }
        }
    }

    public func allProfileSpaces() -> [(profile: ProfileRecord, spaces: [SpaceDTO])] {
        let pendingIDs = pendingDeletionIDs
        let records = profiles.filter { !pendingIDs.contains($0.id) }
        return records.map { record in
            guard let session = try? session(for: record.id) else {
                return (record, [])
            }
            if let fresh = try? session.workspace.sidebarSnapshot(windowId: session.windowId).spaces {
                return (record, fresh)
            }
            return (record, session.sidebarSnapshot.spaces)
        }
    }

    var currentManifest: ProfilesManifest {
        ProfilesManifest(
            activeProfileID: activeProfileID, profiles: profiles, pendingDeletions: pendingDeletions)
    }

    // Only the local deletion workflow may retire sessions or remove WebKit data.
    func applySyncedManifest(_ manifest: ProfilesManifest) throws {
        guard Self.isValid(manifest), manifest.activeProfileID == activeProfileID,
            manifest.pendingDeletions == pendingDeletions
        else { throw ProfileStoreError.invalidManifest }
        guard profiles != manifest.profiles else { return }
        _ = try writeManifestData(manifest)
        profiles = manifest.profiles
        for record in profiles { sessions[record.id]?.updateRecord(record) }
    }

    private func persistManifest() throws {
        try writeManifest(currentManifest)
    }

    private func writeManifestData(_ manifest: ProfilesManifest) throws -> Data {
        let data = try Self.encodeManifest(manifest)
        #if DEBUG
            try manifestWriteInterceptor?(manifest)
        #endif
        try AtomicFileStore.writeAtomically(data, to: manifestURL)
        return data
    }

    private func writeManifest(_ manifest: ProfilesManifest) throws {
        let data = try writeManifestData(manifest)
        onDidPersist?(manifest, data)
    }

    private func acquireDeletionTurn() async {
        if !deletionInProgress {
            deletionInProgress = true
            return
        }
        await withCheckedContinuation { continuation in
            deletionWaiters.append(continuation)
        }
    }

    private func releaseDeletionTurn() {
        if deletionWaiters.isEmpty {
            deletionInProgress = false
        } else {
            let next = deletionWaiters.removeFirst()
            next.resume()
        }
    }

    private static func removeProfileFiles(id: UUID, isDefault: Bool, rootURL: URL) throws {
        let fileManager = FileManager.default
        if isDefault {
            let baseNames = [
                ProfileFileName.workspace, ProfileFileName.feeds, ProfileFileName.boosts,
                ProfileFileName.blockerDisabledHosts, ProfileFileName.feeds + ".sync-install",
            ]
            let suffixes = ["", ".bak", ".tmp", ".corrupt", ".bak.tmp"]
            for name in baseNames {
                for suffix in suffixes {
                    let url = rootURL.appendingPathComponent(name + suffix)
                    if fileManager.fileExists(atPath: url.path) {
                        try fileManager.removeItem(at: url)
                    }
                }
            }
            return
        }
        let directory = rootURL.appendingPathComponent("profiles", isDirectory: true)
            .appendingPathComponent(id.uuidString.lowercased(), isDirectory: true)
        if fileManager.fileExists(atPath: directory.path) {
            try fileManager.removeItem(at: directory)
        }
    }

    private static func loadManifest(at url: URL) throws -> ProfilesManifest? {
        let fileManager = FileManager.default
        let backup = AtomicFileStore.backupURL(for: url)
        let decoder = JSONDecoder()

        func decodeValid(_ data: Data) throws -> ProfilesManifest {
            let manifest = try decoder.decode(ProfilesManifest.self, from: data)
            guard isValid(manifest) else {
                throw ProfileStoreError.invalidManifest
            }
            return manifest
        }

        guard fileManager.fileExists(atPath: url.path) else {
            guard fileManager.fileExists(atPath: backup.path) else { return nil }
            let backupData = try Data(contentsOf: backup)
            let manifest = try decodeValid(backupData)
            try AtomicFileStore.writeAtomically(backupData, to: url)
            return manifest
        }

        let data = try Data(contentsOf: url)
        do {
            return try decodeValid(data)
        } catch {
            let primaryError = error
            guard fileManager.fileExists(atPath: backup.path) else {
                throw primaryError
            }
            let backupData = try Data(contentsOf: backup)
            let manifest: ProfilesManifest
            do {
                manifest = try decodeValid(backupData)
            } catch {
                throw primaryError
            }
            try AtomicFileStore.setAsideCorrupt(at: url)
            try AtomicFileStore.writeAtomically(backupData, to: url)
            return manifest
        }
    }

    nonisolated static func encodeManifest(_ manifest: ProfilesManifest) throws -> Data {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.sortedKeys]
        return try encoder.encode(manifest)
    }

    private static func writeManifest(_ manifest: ProfilesManifest, to url: URL) throws {
        let data = try encodeManifest(manifest)
        try AtomicFileStore.writeAtomically(data, to: url)
    }

    nonisolated static func isValid(_ manifest: ProfilesManifest) -> Bool {
        guard manifest.version == 1, !manifest.profiles.isEmpty else { return false }
        let ids = Set(manifest.profiles.map(\.id))
        guard ids.count == manifest.profiles.count else { return false }
        guard ids.contains(manifest.activeProfileID) else { return false }
        guard manifest.profiles.filter({ $0.isDefault }).count <= 1 else { return false }
        guard manifest.profiles.allSatisfy({ isValidProfileName($0.name) }) else { return false }
        var pendingIDs = Set<UUID>()
        for pending in manifest.pendingDeletions {
            guard pendingIDs.insert(pending.id).inserted else { return false }
            guard
                let record = manifest.profiles.first(where: { $0.id == pending.id }),
                record.isDefault == pending.isDefault
            else { return false }
        }
        guard manifest.pendingDeletions.count < manifest.profiles.count else { return false }
        return true
    }

    nonisolated private static func isValidProfileName(_ name: String) -> Bool {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        return !trimmed.isEmpty && trimmed == name && trimmed.utf8.count <= 64
    }

    private static func normalizedProfileName(_ name: String) throws -> String {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, trimmed.utf8.count <= 64 else {
            throw ProfileStoreError.invalidProfileName
        }
        return trimmed
    }

    private static func nowSecs() -> UInt64 {
        UInt64(max(0, Date().timeIntervalSince1970.rounded(.down)))
    }
}
