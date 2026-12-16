import Foundation

enum SyncMergeError: LocalizedError, Equatable {
    case limit(String, Int)
    case ambiguousSpace

    var errorDescription: String? {
        switch self {
        case .limit(let collection, let count):
            "Sync paused. The merged \(collection) exceed the limit of \(count). Both copies were kept."
        case .ambiguousSpace:
            "Sync paused. Conflicting Spaces share an ID, so feed ownership cannot be determined."
        }
    }
}

extension SyncConflictResolver {
    // Rust caps collections for local recovery. Before installing that result,
    // distinguish truncation from an intentional one-sided deletion.
    func checkCapacity(_ kind: SyncedFileKind, base: Data?, local: Data, remote: Data, merged: Data) throws
    {
        let limits =
            kind == .feeds
            ? [("subscriptions", 256)]
            : [("spaces", 64), ("items", 1024), ("folders", 256), ("archived", 500)]
        let result = try object(merged)
        for (key, limit) in limits {
            guard let rows = result[key] as? [Object], rows.count >= limit else { continue }
            func identity(_ row: Object) throws -> String {
                if kind == .feeds, let url = row["feed_url"] as? String, let scheme = url.range(of: "://") {
                    let end =
                        url[scheme.upperBound...].firstIndex(where: { $0 == "/" || $0 == "?" })
                        ?? url.endIndex
                    return url[..<end].lowercased() + url[end...]
                }
                guard let id = row["id"] as? String else { throw CocoaError(.fileReadCorruptFile) }
                return id
            }
            func index(_ data: Data?) throws -> [String: Object] {
                guard let data, let entries = try object(data)[key] as? [Object] else { return [:] }
                var byID: [String: Object] = [:]
                for entry in entries { byID[try identity(entry)] = entry }
                return byID
            }
            let left = try index(local)
            let right = try index(remote)
            let old = try index(base)
            var retained = Set(try rows.map(identity))
            if key == "archived" {
                // A reopened tab is represented in the live collection.
                retained.formUnion(try (result["items"] as? [Object] ?? []).map(identity))
            }
            for id in Set(left.keys).union(right.keys).subtracting(retained) {
                guard left[id] == nil || right[id] == nil, let previous = old[id],
                    let side = left[id] ?? right[id]
                else { throw SyncMergeError.limit(key, limit) }
                if kind == .feeds {
                    // Rust only treats changes to subscription settings as edits.
                    if side["space_id"] as? UInt64 == previous["space_id"] as? UInt64,
                        side["unread_only"] as? Bool == previous["unread_only"] as? Bool
                    {
                        continue
                    }
                } else if NSDictionary(dictionary: previous).isEqual(to: side) {
                    continue
                }
                throw SyncMergeError.limit(key, limit)
            }
        }
    }
}
