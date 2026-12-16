import CryptoKit
import Foundation

// Only fingerprints travel with a file. The actual ancestors stay in sync-base
// and its atomic backup. Older peers can read the original v1 payload.
struct SyncRevision: Codable {
    static let key = "myarc_sync"
    let parents: [String]
    let filtered: Bool
    // A filtered publication breaks the deletion history of Today and
    // Archive only. Older revisions without this field used the full chain.
    let todayParents: [String]?

    static func digest(_ bytes: Data) -> String {
        Data(SHA256.hash(data: bytes)).base64EncodedString()
    }

    static func read(_ bytes: Data) throws -> Self {
        guard let value = try object(bytes)[key] else {
            return Self(parents: [], filtered: false, todayParents: nil)
        }
        guard let fields = value as? Object, let parents = fields["parents"] as? [String],
            parents.count <= 16, parents.allSatisfy({ $0.utf8.count == 44 }),
            let filtered = fields["filtered"] as? Bool
        else { throw CocoaError(.fileReadCorruptFile) }
        let today = fields["todayParents"] as? [String]
        if fields["todayParents"] != nil {
            guard let today, today.count <= parents.count, today.allSatisfy(parents.contains) else {
                throw CocoaError(.fileReadCorruptFile)
            }
        }
        return Self(parents: parents, filtered: filtered, todayParents: today)
    }

    func sharesToday(with ancestor: Data) -> Bool {
        !filtered && (todayParents ?? parents).contains(Self.digest(ancestor))
    }

    func ancestor(in history: [Data]) -> Data? {
        history.first { parents.contains(Self.digest($0)) }
    }

    static func publish(_ payload: Data, current: Data?, integrated: [Data], filtered: Bool) throws -> Data
    {
        var parents: [String] = []
        for bytes in integrated {
            let hash = digest(bytes)
            if !parents.contains(hash) { parents.append(hash) }
        }
        var todayParents: [String]?
        if let current {
            let previous = try read(current)
            for hash in previous.parents where !parents.contains(hash) { parents.append(hash) }
            if !filtered && (previous.filtered || previous.todayParents != nil) {
                let allowed = previous.filtered ? [] : [digest(current)] + (previous.todayParents ?? [])
                todayParents = parents.prefix(16).filter(allowed.contains)
            }
        }
        guard !parents.isEmpty || filtered else { return payload }
        let revision = Self(
            parents: Array(parents.prefix(16)), filtered: filtered, todayParents: todayParents)
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.sortedKeys, .withoutEscapingSlashes]
        var result = payload.dropLast()
        result.append(contentsOf: ",\"\(key)\":".utf8)
        result.append(try encoder.encode(revision))
        result.append(0x7d)
        return result
    }
}

// Space remapping changes two local files. Replay the feeds half only if the
// workspace rename landed and no newer feed save has superseded the old file.
struct SyncFeedInstall: Codable {
    let workspaceHash: String
    let previousHash: String?
    let feeds: Data

    private static func digest(at url: URL) throws -> String? {
        guard FileManager.default.fileExists(atPath: url.path) else { return nil }
        return try SyncRevision.digest(Data(contentsOf: url))
    }

    static func stage(workspace: Data, feeds: Data, at url: URL) throws -> URL {
        let pending = url.appendingPathExtension("sync-install")
        let transaction = try Self(
            workspaceHash: SyncRevision.digest(workspace),
            previousHash: digest(at: url), feeds: feeds)
        try PropertyListEncoder().encode(transaction).write(
            to: pending, options: [.atomic, .completeFileProtectionUntilFirstUserAuthentication])
        return pending
    }

    static func recover(workspace: URL, feeds: URL) throws {
        let pending = feeds.appendingPathExtension("sync-install")
        guard FileManager.default.fileExists(atPath: pending.path) else { return }
        let transaction = try PropertyListDecoder().decode(Self.self, from: Data(contentsOf: pending))
        if try digest(at: workspace) == transaction.workspaceHash,
            try digest(at: feeds) == transaction.previousHash
        {
            let bytes = try SyncConflictResolver().checked(transaction.feeds, kind: .feeds, today: true)
            try AtomicFileStore.writeAtomically(bytes, to: feeds)
        }
        try FileManager.default.removeItem(at: pending)
    }
}
