import Foundation
import MyArcCoreFFI

// Rust renumbers its remote operand. Reserve IDs already in Drive instead,
// so edits made on the publishing device still address the same rows.
struct WorkspaceIDs {
    private typealias Row = [String: Any]
    private var spaces: [String: String] = [:]
    private var folders: [String: String] = [:]
    private var items: [String: String] = [:]
    var count: Int { spaces.count + folders.count + items.count }
    var remapsSpaces: Bool { !spaces.isEmpty }

    private static func allocate(
        _ local: [Row], _ published: [Row], _ inherited: [Row], next: inout UInt64,
        firstSync: Bool, identity: (Row) -> [String]
    ) throws -> [String: String] {
        let known = Set(inherited.compactMap { $0["id"] as? String })
        var reserved = Set<String>()
        var candidates: [[String]: [String]] = [:]
        for row in published {
            guard let id = row["id"] as? String else { throw CocoaError(.fileReadCorruptFile) }
            reserved.insert(id)
            if firstSync { candidates[identity(row), default: []].append(id) }
        }
        var changes: [String: String] = [:]
        for row in local {
            guard let id = row["id"] as? String, !known.contains(id) else { continue }
            if firstSync, let matched = candidates[identity(row)]?.first {
                candidates[identity(row)]?.removeFirst()
                if id != matched { changes[id] = matched }
            } else if reserved.contains(id) {
                guard next < UInt64.max else { throw CocoaError(.fileWriteOutOfSpace) }
                changes[id] = String(next)
                next += 1
            }
        }
        return changes
    }

    mutating func align(local: Data, published: Data, base: Data?) throws -> Data {
        var root = try object(local)
        let cloud = try object(published)
        let old = try base.map(object) ?? [:]
        func rows(_ value: Row, _ key: String) -> [Row] { value[key] as? [Row] ?? [] }
        func counter(_ key: String) -> UInt64 {
            [root, cloud, old].compactMap { ($0[key] as? String).flatMap(UInt64.init) }.max() ?? 1
        }
        func replace(_ key: String, in row: inout Row, using map: [String: String]) {
            if let id = row[key] as? String, let updated = map[id] { row[key] = updated }
        }
        var nextSpace = counter("next_space_id")
        var nextItem = counter("next_item_id")
        var nextFolder = counter("next_folder_id")
        spaces = try Self.allocate(
            rows(root, "spaces"), rows(cloud, "spaces"), rows(old, "spaces"),
            next: &nextSpace, firstSync: base == nil
        ) { [($0["name"] as? String ?? "").lowercased()] }

        func allItems(_ value: Row) -> [Row] { rows(value, "items") + rows(value, "archived") }
        var tabs = rows(root, "items")
        for i in tabs.indices where tabs[i]["placement"] as? Int != 2 {
            replace("owner_id", in: &tabs[i], using: spaces)
        }
        var archive = rows(root, "archived")
        for i in archive.indices { replace("space_id", in: &archive[i], using: spaces) }
        items = try Self.allocate(
            tabs + archive, allItems(cloud), allItems(old), next: &nextItem, firstSync: base == nil
        ) { row in
            let placement = row["placement"] as? Int ?? -1
            let owner = (row["owner_id"] ?? row["space_id"]) as? String ?? ""
            let url = (row["canonical_url"] ?? row["url"]) as? String ?? ""
            return [String(placement), owner, url, placement == 0 ? row["title"] as? String ?? "" : ""]
        }
        var groups = rows(root, "folders")
        for i in groups.indices { replace("space_id", in: &groups[i], using: spaces) }
        folders = try Self.allocate(
            groups, rows(cloud, "folders"), rows(old, "folders"), next: &nextFolder, firstSync: base == nil
        ) {
            [
                $0["space_id"] as? String ?? "", $0["parent_id"] as? String ?? "",
                $0["name"] as? String ?? "",
            ]
        }
        guard count > 0 else { return local }

        for i in tabs.indices { replace("id", in: &tabs[i], using: items) }
        for i in archive.indices { replace("id", in: &archive[i], using: items) }
        for i in groups.indices {
            replace("id", in: &groups[i], using: folders)
            replace("parent_id", in: &groups[i], using: folders)
            if let pins = groups[i]["items"] as? [String] {
                groups[i]["items"] = pins.map { items[$0] ?? $0 }
            }
        }
        var windows = rows(root, "windows")
        for i in windows.indices {
            replace("space_id", in: &windows[i], using: spaces)
            replace("selected_item_id", in: &windows[i], using: items)
        }
        var splits = rows(root, "splits")
        for i in splits.indices {
            replace("left", in: &splits[i], using: items)
            replace("right", in: &splits[i], using: items)
        }
        root["windows"] = windows
        root["spaces"] = rows(root, "spaces").map { row in
            var space = row
            replace("id", in: &space, using: spaces)
            return space
        }
        root["items"] = tabs
        root["archived"] = archive
        root["folders"] = groups
        root["splits"] = splits
        root["next_space_id"] = String(nextSpace)
        root["next_item_id"] = String(nextItem)
        root["next_folder_id"] = String(nextFolder)
        return try JSONSerialization.data(withJSONObject: root, options: .withoutEscapingSlashes)
    }

    func alignFeeds(_ data: Data) throws -> Data {
        guard !spaces.isEmpty else { return data }
        var root = try object(data)
        guard var subscriptions = root["subscriptions"] as? [Row] else {
            throw CocoaError(.fileReadCorruptFile)
        }
        for i in subscriptions.indices {
            if let id = subscriptions[i]["space_id"] as? UInt64, let mapped = spaces[String(id)] {
                subscriptions[i]["space_id"] = UInt64(mapped)
            }
        }
        root["subscriptions"] = subscriptions
        let json = try JSONSerialization.data(withJSONObject: root, options: .withoutEscapingSlashes)
        return Data(try FeedsEngine(json: utf8(json)).encodeJSON().utf8)
    }
}
