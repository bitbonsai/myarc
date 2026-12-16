import Foundation
import MyArcCoreFFI

extension SyncedFileKind {
    var filename: String {
        switch self {
        case .workspace: ProfileFileName.workspace
        case .feeds: ProfileFileName.feeds
        case .boosts: ProfileFileName.boosts
        case .profiles: "profiles-v1.json"
        }
    }

    var byteLimit: Int {
        switch self {
        case .workspace: 20 * 1024 * 1024
        case .feeds: 4 * 1024 * 1024
        case .boosts: 8 * 1024 * 1024
        case .profiles: 256 * 1024
        }
    }
}

typealias Object = [String: Any]

func object(_ data: Data) throws -> Object {
    guard let value = try JSONSerialization.jsonObject(with: data) as? Object else {
        throw CocoaError(.fileReadCorruptFile)
    }
    return value
}

func utf8(_ data: Data) throws -> String {
    guard let text = String(data: data, encoding: .utf8) else {
        throw CocoaError(.fileReadInapplicableStringEncoding)
    }
    return text
}

public struct SyncConflictResolver: Sendable {
    public init() {}

    public func mergeWorkspace(base: Data?, local: Data, remote: Data) throws
        -> (merged: Data, report: MergeReportDTO)
    {
        let result = try WorkspaceEngine.mergeJSON(
            base: base.map(utf8), local: utf8(local), remote: utf8(remote))
        let merged = Data(result.snapshotJson.utf8)
        // Direct callers can supply colliding IDs before Drive has aligned them.
        let report = result.report
        var incoming = remote
        if report.remappedItems + report.remappedSpaces + report.remappedFolders > 0 {
            var ids = WorkspaceIDs()
            incoming = try ids.align(local: remote, published: local, base: base)
        }
        try checkCapacity(.workspace, base: base, local: local, remote: incoming, merged: merged)
        return (merged, result.report)
    }

    public func mergeFeeds(base: Data?, local: Data, remote: Data) throws
        -> (merged: Data, report: FeedMergeReportDTO)
    {
        let result = try FeedsEngine.mergeJSON(
            base: base.map(utf8), local: utf8(local), remote: utf8(remote))
        let merged = Data(result.snapshotJson.utf8)
        try checkCapacity(.feeds, base: base, local: local, remote: remote, merged: merged)
        return (merged, result.report)
    }

    public func mergeProfilesManifest(local: ProfilesManifest, remote: ProfilesManifest) -> ProfilesManifest
    {
        var result = local
        var ids = Set(local.profiles.map(\.id))
        var hasDefault = local.profiles.contains(where: \.isDefault)
        for record in remote.profiles where !(record.isDefault && hasDefault) {
            guard ids.insert(record.id).inserted else { continue }
            result.profiles.append(record)
            hasDefault = hasDefault || record.isDefault
        }
        if !ids.contains(result.activeProfileID) {
            result.activeProfileID =
                ids.contains(remote.activeProfileID)
                ? remote.activeProfileID : result.profiles.first?.id ?? local.activeProfileID
        }
        return result
    }

    public func mergeBoosts(local: Data, remote: Data) -> Data {
        guard let lhs = try? checkedBoosts(local) else {
            return (try? checkedBoosts(remote)) ?? local
        }
        guard let rhs = try? checkedBoosts(remote) else { return lhs }
        return (try? unionBoosts(lhs, rhs)) ?? lhs
    }

    // Keep published IDs stable. Otherwise two offline creations with the
    // same ID swap it on every pull. A local edit wins a timestamp tie.
    private func unionBoosts(
        _ local: Data, _ remote: Data, base: Data? = nil, preserveLocal: Bool = false
    ) throws -> Data {
        let prior = try base.map(object)?["boosts"] as? [Object] ?? []
        let inherited = Set(prior.compactMap { $0["id"] as? UInt64 })
        var root = try object(preserveLocal ? local : remote)
        let other = try object(preserveLocal ? remote : local)
        if !preserveLocal { root["global_enabled"] = other["global_enabled"] }
        guard var rows = root["boosts"] as? [Object], let incoming = other["boosts"] as? [Object],
            let l = root["next_boost_id"] as? UInt64, let r = other["next_boost_id"] as? UInt64
        else { throw CocoaError(.fileReadCorruptFile) }
        var next = max(l, r)
        var used = Set(rows.compactMap { $0["id"] as? UInt64 })
        var matched = Set<Int>()
        for var row in incoming {
            guard let id = row["id"] as? UInt64, let origins = row["origins"] as? [String] else {
                throw CocoaError(.fileReadCorruptFile)
            }
            let key = origins.sorted()
            let candidates = rows.indices.filter {
                guard !matched.contains($0), let otherID = rows[$0]["id"] as? UInt64 else { return false }
                if inherited.contains(id) || inherited.contains(otherID) { return id == otherID }
                return (rows[$0]["origins"] as? [String])?.sorted() == key
            }
            if let i = candidates.first(where: { rows[$0]["id"] as? UInt64 == id }) ?? candidates.first {
                matched.insert(i)
                let incomingTime = row["updated_secs"] as? UInt64 ?? 0
                let rowTime = rows[i]["updated_secs"] as? UInt64 ?? 0
                if incomingTime > rowTime || (!preserveLocal && incomingTime == rowTime) {
                    row["id"] = rows[i]["id"]
                    rows[i] = row
                }
            } else {
                if !used.insert(id).inserted {
                    guard next < UInt64.max else { throw CocoaError(.fileWriteOutOfSpace) }
                    row["id"] = next
                    next += 1
                }
                matched.insert(rows.count)
                rows.append(row)
            }
        }
        root["boosts"] = rows
        root["next_boost_id"] = next
        let json = try JSONSerialization.data(withJSONObject: root)
        return Data(try BoostsEngine(json: utf8(json)).encodeJSON().utf8)
    }

    private func checkedBoosts(_ data: Data) throws -> Data {
        let engine = try BoostsEngine(json: utf8(data))
        // Rust permits quarantined CSS in disabled Boosts and revision history.
        for boost in try engine.list().boosts {
            guard boost.scriptPayload == nil else { throw CocoaError(.fileReadCorruptFile) }
            for css in [boost.customCss] + boost.revisions.map(\.customCss) where !css.isEmpty {
                guard try engine.sanitizeCss(css: css).findings.isEmpty else {
                    throw CocoaError(.fileReadCorruptFile)
                }
            }
        }
        return Data(try engine.encodeJSON().utf8)
    }

    func manifest(_ data: Data) throws -> ProfilesManifest {
        let value = try JSONDecoder().decode(ProfilesManifest.self, from: data)
        guard ProfileRegistry.isValid(value), value.pendingDeletions.isEmpty else {
            throw ProfileStoreError.invalidManifest
        }
        return value
    }

    // Windows are device-local. Strip private rows on both incoming and outgoing
    // projections, never on the live local operand of the Rust merge.
    func sharedWorkspace(_ data: Data, today: Bool) throws -> Data {
        let canonical = Data(try WorkspaceEngine(json: utf8(data)).encodeJSON().utf8)
        try checkRoundTrip(data, canonical)
        var root = try object(canonical)
        guard let items = root["items"] as? [Object],
            !items.contains(where: { ($0["canonical_url"] as? String)?.hasPrefix("javascript:") == true })
        else { throw CocoaError(.fileReadCorruptFile) }
        root["windows"] = []
        root["next_window_id"] = "2"  // The local window counter must not create a cloud edit.
        if !today {
            root["items"] = items.filter { $0["placement"] as? Int != 0 }
            root.removeValue(forKey: "archived")
            // Rust drops splits whose members no longer exist.
        }
        let json = try JSONSerialization.data(withJSONObject: root)
        return Data(try WorkspaceEngine(json: utf8(json)).encodeJSON().utf8)
    }

    // The Rust loaders intentionally salvage malformed optional rows for local
    // recovery. A dropped row in a sync input would instead mean "delete".
    private func checkRoundTrip(_ input: Data, _ canonical: Data) throws {
        guard input != canonical else { return }
        var original = try object(input)
        original.removeValue(forKey: SyncRevision.key)
        guard try NSDictionary(dictionary: original).isEqual(to: object(canonical)) else {
            throw CocoaError(.fileReadCorruptFile)
        }
    }

    func checked(_ data: Data, kind: SyncedFileKind, today: Bool) throws -> Data {
        guard data.count <= kind.byteLimit else { throw CocoaError(.fileReadTooLarge) }
        switch kind {
        case .workspace:
            return try sharedWorkspace(data, today: today)
        case .feeds:
            let engine = try FeedsEngine(json: utf8(data))
            let canonical = Data(try engine.encodeJSON().utf8)
            try checkRoundTrip(data, canonical)
            return canonical
        case .boosts:
            let canonical = try checkedBoosts(data)
            try checkRoundTrip(data, canonical)
            return canonical
        case .profiles:
            return try ProfileRegistry.encodeManifest(manifest(data))
        }
    }

    // Rust preserves local ordering. A pull instead follows the published
    // order, keeping repaired local windows and any device-only rows.
    private func publishedOrder(_ remote: Data, merged: Data) throws -> Data {
        let cloud = try object(remote)
        var result = try object(merged)
        for key in ["spaces", "items", "folders", "archived", "splits"] {
            guard let ordered = cloud[key] as? [Object], let rows = result[key] as? [Object] else {
                continue
            }
            let field = key == "splits" ? "left" : "id"
            let ids = Set(ordered.compactMap { $0[field] as? String })
            result[key] = ordered + rows.filter { !ids.contains($0[field] as? String ?? "") }
        }
        let json = try JSONSerialization.data(withJSONObject: result)
        return Data(try WorkspaceEngine(json: utf8(json)).encodeJSON().utf8)
    }

    func merge(
        _ kind: SyncedFileKind, base: Data?, local: Data, remote: Data, feeds: inout Data?,
        published: Bool = true, purePull: Bool = false
    ) throws
        -> (data: Data, summary: String)
    {
        switch kind {
        case .workspace:
            var ids = WorkspaceIDs()
            let aligned = try ids.align(
                local: published ? local : remote, published: published ? remote : local, base: base)
            // A conflict version has no reliable association with a separate
            // feeds version. Leave both unresolved rather than guessing.
            if !published && ids.remapsSpaces { throw SyncMergeError.ambiguousSpace }
            if published, let original = feeds { feeds = try ids.alignFeeds(original) }
            let (merged, report) = try mergeWorkspace(
                base: base, local: published ? aligned : local, remote: published ? remote : aligned)
            guard report.remappedSpaces == 0 else { throw SyncMergeError.ambiguousSpace }
            let result = purePull ? try publishedOrder(remote, merged: merged) : merged
            let count = ids.count + report.remappedItems + report.remappedSpaces + report.remappedFolders
            return (result, "Merged workspace (\(count) remapped, \(report.conflictsResolved) conflicts)")
        case .feeds:
            // Preserve the published read-ID order on a pure pull.
            let (merged, report) = try mergeFeeds(
                base: base, local: local == base ? remote : local, remote: local == base ? local : remote)
            return (merged, "Merged feeds (\(report.conflictsResolved) conflicts)")
        case .profiles:
            let incoming = try manifest(remote)
            var result = try mergeProfilesManifest(local: manifest(local), remote: incoming)
            if let base {
                let previous = try manifest(base)
                let old = Dictionary(uniqueKeysWithValues: previous.profiles.map { ($0.id, $0.name) })
                let names = Dictionary(uniqueKeysWithValues: incoming.profiles.map { ($0.id, $0.name) })
                for i in result.profiles.indices {
                    let profile = result.profiles[i]
                    if old[profile.id] == profile.name, let name = names[profile.id] {
                        result.profiles[i].name = name
                    }
                }
            }
            return (try ProfileRegistry.encodeManifest(result), "Merged Profiles")
        case .boosts:
            // Unlike the convenience API, sync must fail closed on overflow.
            return (
                try unionBoosts(local, remote, base: base, preserveLocal: !published), "Merged Boosts"
            )
        }
    }
}
