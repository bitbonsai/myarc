import Foundation
import MyArcStorage

public struct BlockerProfileConfig: Codable, Equatable, Sendable {
    public var defaultLevel: Int32 = 2
    public var disabledHosts: [String] = []

    public init(defaultLevel: Int32 = 2, disabledHosts: [String] = []) {
        self.defaultLevel = defaultLevel
        self.disabledHosts = disabledHosts
    }
}

public enum ContentBlockerRuleError: Error, LocalizedError, Equatable, Sendable {
    case invalidBaseRules
    case invalidHost
    case tooManyDisabledHosts

    public var errorDescription: String? {
        switch self {
        case .invalidBaseRules:
            return "The base content blocker ruleset is not a JSON array of rules."
        case .invalidHost:
            return "The site host is not a valid host name."
        case .tooManyDisabledHosts:
            return "Up to 500 disabled sites can be stored per Profile. Enable blocking for another site before disabling this one."
        }
    }
}

public enum ContentBlockerRuleBuilder {
    public static let maxDisabledHosts = 500

    public static func normalizeHost(_ raw: String) -> String? {
        var host = raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if host.hasPrefix("http://") || host.hasPrefix("https://") {
            host = String(host.drop(while: { $0 != ":" }).dropFirst())
            if host.hasPrefix("//") { host = String(host.dropFirst(2)) }
            if let slash = host.firstIndex(of: "/") { host = String(host[..<slash]) }
        }
        if !host.hasPrefix("["), let colon = host.lastIndex(of: ":"),
            host[host.index(after: colon)...].allSatisfy(\.isNumber)
        {
            host = String(host[..<colon])
        }
        while host.hasSuffix(".") { host.removeLast() }
        guard !host.isEmpty, host.utf8.allSatisfy({ $0 < 128 }) else { return nil }
        let allowed = Set("abcdefghijklmnopqrstuvwxyz0123456789.-")
        guard host.allSatisfy({ allowed.contains($0) }),
            !host.hasPrefix("."), !host.hasPrefix("-"), !host.hasSuffix("-"), !host.contains("..")
        else { return nil }
        return host
    }

    public static func normalizeHosts(_ hosts: [String]) -> [String] {
        var seen = Set<String>()
        var out: [String] = []
        for raw in hosts {
            guard let host = normalizeHost(raw), !seen.contains(host) else { continue }
            seen.insert(host)
            out.append(host)
            if out.count >= maxDisabledHosts { break }
        }
        return out
    }

    public static func isHostDisabled(_ host: String, disabledHosts: [String]) -> Bool {
        guard let normalized = normalizeHost(host) else { return false }
        return disabledHosts.contains { normalized == $0 || normalized.hasSuffix("." + $0) }
    }

    private static func escapeRegex(_ host: String) -> String {
        host.map { ch in
            if ".^$*+?()[]{}\\|".contains(ch) { return "\\\(ch)" }
            return String(ch)
        }.joined()
    }

    /// Injects one trailing `ignore-previous-rules` rule for disabled hosts so
    /// exempting works for both block and cosmetic rules without touching
    /// per-rule domain filters. Returns `"[]"` when blocking is globally disabled.
    public static func buildCompiledJSON(
        baseRulesJSON: Data,
        globalEnabled: Bool,
        disabledHosts: [String]
    ) throws -> String {
        let object = try JSONSerialization.jsonObject(with: baseRulesJSON)
        guard var rules = object as? [[String: Any]] else {
            throw ContentBlockerRuleError.invalidBaseRules
        }
        guard globalEnabled else { return "[]" }
        let hosts = normalizeHosts(disabledHosts)
        if !hosts.isEmpty {
            let patterns = hosts.map { host in
                "^https?://([a-z0-9-]+\\.)*\(escapeRegex(host))(:[0-9]+)?/"
            }
            rules.append([
                "trigger": [
                    "url-filter": ".*",
                    "if-top-url": patterns,
                ],
                "action": ["type": "ignore-previous-rules"],
            ])
        }
        let data = try JSONSerialization.data(
            withJSONObject: rules, options: [.sortedKeys, .withoutEscapingSlashes])
        return String(decoding: data, as: UTF8.self)
    }
}

public enum ContentBlockerStore {
    private static func decode(_ data: Data) -> BlockerProfileConfig? {
        guard let stored = try? JSONDecoder().decode(BlockerProfileConfig.self, from: data) else {
            return nil
        }
        var config = stored
        config.disabledHosts = ContentBlockerRuleBuilder.normalizeHosts(stored.disabledHosts)
        return config
    }

    public static func load(from url: URL) -> BlockerProfileConfig {
        let fileManager = FileManager.default
        let backup = AtomicFileStore.backupURL(for: url)
        let primaryExists = fileManager.fileExists(atPath: url.path)
        let backupExists = fileManager.fileExists(atPath: backup.path)

        guard primaryExists else {
            guard backupExists,
                let backupData = try? Data(contentsOf: backup),
                let config = decode(backupData)
            else { return BlockerProfileConfig() }
            try? AtomicFileStore.writeAtomically(backupData, to: url)
            return config
        }

        if let data = try? Data(contentsOf: url), let config = decode(data) {
            return config
        }
        if backupExists, let backupData = try? Data(contentsOf: backup), let config = decode(backupData) {
            _ = try? AtomicFileStore.setAsideCorrupt(at: url)
            try? AtomicFileStore.writeAtomically(backupData, to: url)
            return config
        }
        return BlockerProfileConfig()
    }

    public static func save(_ config: BlockerProfileConfig, to url: URL) throws {
        var normalized = config
        normalized.disabledHosts = ContentBlockerRuleBuilder.normalizeHosts(config.disabledHosts)
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        let data = try encoder.encode(normalized)
        try AtomicFileStore.writeAtomically(data, to: url)
    }
}
