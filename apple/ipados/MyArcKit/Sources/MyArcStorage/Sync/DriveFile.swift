import Foundation

enum SyncRetry: Error { case changed }

struct SyncInput: Equatable, Sendable {
    let data: Data
    let feeds: Data?
}

struct SyncPlan: Sendable {
    let result: SyncInput
    let expected: Data?
    let conflicts: [String]
    let publish: Data
    let summary: String?
}

extension SyncConflictResolver {
    func plan(
        _ kind: SyncedFileKind, input: SyncInput, current: Data?, conflicts: [Data],
        history: [Data], today: Bool
    ) throws -> SyncPlan {
        var merged = input.data
        var feeds = input.feeds
        var summary: String?
        var published: Data?
        var integrated: [Data] = []
        let versioned = kind != .profiles
        let filtered = kind == .workspace && !today

        func fold(_ bytes: Data, isCurrent: Bool) throws {
            let remote = try checked(bytes, kind: kind, today: today)
            if isCurrent { published = remote }
            let revision = try SyncRevision.read(bytes)
            integrated.append(bytes)
            // A conflict equal to our last publish can be the only surviving
            // copy of that branch. Only the current file gets this fast path.
            if isCurrent && bytes == history.first { return }
            if remote == merged { return }
            let projection = kind == .workspace ? try sharedWorkspace(merged, today: today) : merged
            if projection == remote { return }

            // Never infer deletion from a sibling branch. With no provable
            // common snapshot Rust's first-sync union is the safe fallback.
            let common = versioned ? revision.ancestor(in: history) : history.first
            var ancestor: Data?
            if let common, isCurrent || kind == .boosts {
                ancestor = try checked(
                    common, kind: kind, today: today && revision.sharesToday(with: common))
            }
            (merged, summary) = try merge(
                kind, base: ancestor, local: merged, remote: remote, feeds: &feeds, published: isCurrent,
                purePull: isCurrent && projection == ancestor)
        }

        if let current { try fold(current, isCurrent: true) }
        var seen = Set<String>()
        for bytes in conflicts where bytes != current && seen.insert(SyncRevision.digest(bytes)).inserted {
            try fold(bytes, isCurrent: false)
        }
        var shared = try checked(merged, kind: kind, today: today)
        if kind == .profiles, let published {
            // Keep each device's default WebKit identity and active Profile local.
            let updated = try manifest(shared)
            var cloud = try mergeProfilesManifest(local: manifest(published), remote: updated)
            let names = Dictionary(uniqueKeysWithValues: updated.profiles.map { ($0.id, $0.name) })
            for i in cloud.profiles.indices {
                if let name = names[cloud.profiles[i].id] { cloud.profiles[i].name = name }
            }
            shared = try ProfileRegistry.encodeManifest(cloud)
        }
        if versioned {
            if let current, shared == published, conflicts.isEmpty,
                try SyncRevision.read(current).filtered == filtered
            {
                shared = current
            } else {
                if let prior = history.first, prior != current { integrated.append(prior) }
                shared = try SyncRevision.publish(
                    shared, current: current, integrated: integrated, filtered: filtered)
            }
        }
        guard shared.count <= kind.byteLimit else { throw CocoaError(.fileWriteOutOfSpace) }
        if !conflicts.isEmpty {
            summary = "Resolved \(conflicts.count) conflicting versions"
        } else if current == nil && !history.isEmpty {
            summary = "Remote file deleted. Kept local copy and backup."
        } else if summary == nil && current != shared {
            summary = "Saved changes to iCloud Drive"
        }
        return SyncPlan(
            result: SyncInput(data: merged, feeds: feeds), expected: current,
            conflicts: conflicts.map(SyncRevision.digest), publish: shared, summary: summary)
    }
}

struct DriveFile: Sendable {
    let provider: any SyncContainerProviding
    let account: String
    let presenter: DrivePresenter?
    let root: URL
    let record: ProfileRecord?
    let kind: SyncedFileKind
    let today: Bool
    let passive: Bool
    let token: Progress
    let baseURL: URL
    let localURL: URL
    private var receipt: URL { baseURL.appendingPathExtension("install") }

    private struct Install: Codable {
        let before: String?
        let after: String
        let cloud: [String]
    }

    private func localDigest() throws -> String? {
        guard FileManager.default.fileExists(atPath: localURL.path) else { return nil }
        return try SyncRevision.digest(Data(contentsOf: localURL))
    }

    private func check() throws {
        guard !token.isCancelled, provider.accountIdentifier == account else { throw CancellationError() }
    }

    private func coordinated<T>(
        _ operation: (DriveDirectory, URL, Data?, [NSFileVersion], [Data]) throws -> T
    )
        throws -> T
    {
        try check()
        let folder = record?.directoryURL(under: root) ?? root
        let directory = try DriveDirectory(folder, createUnder: root)
        let url = folder.appendingPathComponent(kind.filename)
        _ = try directory.inspect(kind.filename, limit: kind.byteLimit)
        try provider.startDownloadIfNeeded(at: url)
        try directory.verify()
        let coordinator = NSFileCoordinator(filePresenter: presenter)
        var error: NSError?
        var result: Result<T, Error>?
        coordinator.coordinate(
            readingItemAt: url, options: .withoutChanges,
            writingItemAt: url, options: .forMerging, error: &error
        ) { source, destination in
            result = Result {
                try check()
                guard source.standardizedFileURL == url.standardizedFileURL,
                    destination.standardizedFileURL == url.standardizedFileURL
                else { throw CocoaError(.fileReadNoPermission) }
                try directory.verify()
                let current = try directory.read(kind.filename, limit: kind.byteLimit)
                let versions = (NSFileVersion.unresolvedConflictVersionsOfItem(at: source) ?? []).sorted {
                    ($0.modificationDate ?? .distantPast) < ($1.modificationDate ?? .distantPast)
                }
                guard versions.count <= 32 else { throw CocoaError(.fileReadTooLarge) }
                var budget = 64 * 1024 * 1024
                let conflicts = try versions.map { version -> Data in
                    try check()
                    let path = version.url
                    let folder = try DriveDirectory(path.deletingLastPathComponent())
                    guard
                        let data = try folder.read(
                            path.lastPathComponent, limit: min(budget, kind.byteLimit))
                    else { throw CocoaError(.fileReadNoSuchFile) }
                    budget -= data.count
                    return data
                }
                return try operation(directory, destination, current, versions, conflicts)
            }
        }
        if let error { throw error }
        guard let result else { throw CocoaError(.fileReadUnknown) }
        return try result.get()
    }

    func prepare(_ input: SyncInput) throws -> SyncPlan {
        let history = try [baseURL, AtomicFileStore.backupURL(for: baseURL)].compactMap { url -> Data? in
            guard FileManager.default.fileExists(atPath: url.path) else { return nil }
            return try Data(contentsOf: url)
        }
        let plan = try coordinated { _, _, current, _, conflicts in
            var ancestors = history
            if FileManager.default.fileExists(atPath: receipt.path) {
                let staged = try JSONDecoder().decode(Install.self, from: Data(contentsOf: receipt))
                let disk = try localDigest()
                if disk == staged.after, let current, staged.cloud.contains(SyncRevision.digest(current)) {
                    ancestors.insert(current, at: 0)
                } else if disk != staged.before {
                    ancestors = []  // Neither side of the staged install is a proven ancestor.
                }
            }
            // A metadata echo must not make two different Today preferences
            // alternate forever between filtered and unfiltered snapshots.
            var includeToday = today
            if passive, let current, try SyncRevision.read(current).filtered { includeToday = false }
            return try SyncConflictResolver().plan(
                kind, input: input, current: current, conflicts: conflicts,
                history: ancestors, today: includeToday)
        }
        // Stage before handing the result to MainActor. A restart can tell
        // which side of the local atomic rename survived by hashing the file.
        if plan.result != input || plan.expected != plan.publish {
            try check()
            try AtomicFileStore.ensureDirectory(at: receipt.deletingLastPathComponent())
            let staged = try Install(
                before: localDigest(), after: SyncRevision.digest(plan.result.data),
                cloud: [plan.expected, plan.publish].compactMap { $0 }.map(SyncRevision.digest))
            try JSONEncoder().encode(staged).write(
                to: receipt, options: [.atomic, .completeFileProtectionUntilFirstUserAuthentication])
        }
        return plan
    }

    // Local installation has succeeded. Recheck both the winner and every
    // conflict under a fresh coordination before publishing or acknowledging.
    func commit(_ plan: SyncPlan) throws {
        try coordinated { directory, destination, current, versions, conflicts in
            guard current == plan.expected, conflicts.map(SyncRevision.digest) == plan.conflicts else {
                throw SyncRetry.changed
            }
            try check()
            if current != plan.publish || !versions.isEmpty {
                try directory.replace(plan.publish, kind: kind, check: check)
            }
            if try AtomicFileStore.readWithBackupFallback(from: baseURL) != plan.publish {
                try AtomicFileStore.writeAtomically(plan.publish, to: baseURL)
            }
            if FileManager.default.fileExists(atPath: receipt.path) {
                try FileManager.default.removeItem(at: receipt)
            }
            if !versions.isEmpty {
                try check()
                try directory.verify()
                for version in versions { version.isResolved = true }
                try NSFileVersion.removeOtherVersionsOfItem(at: destination)
            }
        }
    }
}
