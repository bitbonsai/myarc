import CryptoKit
import Foundation

/// Bounded on-disk cache of raw feed bodies keyed by feed URL and Profile.
public struct FeedBodyCache: Sendable {
    public static let maxBytes = 4 * 1024 * 1024

    public let directoryURL: URL

    public init(rootURL: URL? = nil, profileID: UUID? = nil) {
        let base = rootURL ?? Self.defaultRootURL()
        let profileDirectory = profileID?.uuidString.lowercased() ?? "default"
        self.directoryURL = base.appendingPathComponent(profileDirectory, isDirectory: true)
    }

    public init(directoryURL: URL) {
        self.directoryURL = directoryURL
    }

    public func cachedBytes(for feedURL: String) -> Data? {
        guard
            let data = try? Data(
                contentsOf: fileURL(for: feedURL), options: [.mappedIfSafe]),
            !data.isEmpty,
            data.count <= Self.maxBytes
        else { return nil }
        return data
    }

    /// Returns true only when the cache contents changed. Identical bytes are
    /// left alone so observers do not reload the feed for no reason.
    @discardableResult
    public func storeBytes(_ data: Data, for feedURL: String) -> Bool {
        guard !data.isEmpty, data.count <= Self.maxBytes else { return false }
        let destination = fileURL(for: feedURL)
        if let existing = try? Data(contentsOf: destination), existing == data {
            return false
        }
        do {
            try FileManager.default.createDirectory(
                at: directoryURL, withIntermediateDirectories: true)
            try data.write(to: destination, options: .atomic)
            return true
        } catch {
            return false
        }
    }

    public func removeBytes(for feedURL: String) {
        try? FileManager.default.removeItem(at: fileURL(for: feedURL))
    }

    private func fileURL(for feedURL: String) -> URL {
        let digest = SHA256.hash(data: Data(feedURL.utf8))
        let name = digest.map { String(format: "%02x", $0) }.joined()
        return directoryURL.appendingPathComponent(name + ".xml", isDirectory: false)
    }

    private static func defaultRootURL() -> URL {
        let caches =
            FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first
            ?? FileManager.default.temporaryDirectory
        return caches.appendingPathComponent("myArc/feeds", isDirectory: true)
    }
}
