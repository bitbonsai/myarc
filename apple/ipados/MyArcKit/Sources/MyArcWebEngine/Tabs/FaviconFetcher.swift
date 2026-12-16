import CryptoKit
import Foundation
import UIKit

/// Result of resolving a favicon for a web page.
public enum FaviconResult: Equatable, Sendable {
    case imageData(Data, sourceURL: URL)
    case monogram(String)
}

/// Lightweight in-memory and disk-cached favicon loader with a strict byte cap,
/// Profile-partitioned cache storage, and offline monogram fallback.
public actor FaviconFetcher {
    public static let shared = FaviconFetcher()
    public static let maxFaviconBytes = 256 * 1024

    public static var defaultCacheDirectory: URL {
        let caches = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first
            ?? FileManager.default.temporaryDirectory
        return caches
            .appendingPathComponent("myArc", isDirectory: true)
            .appendingPathComponent("favicons", isDirectory: true)
    }

    private struct CacheEntry {
        let data: Data
        let sourceURL: URL
    }

    private let cacheDirectory: URL
    private let session: URLSession
    private let maxMemoryEntries: Int
    private let maxBytes: Int
    private var memoryCache: [String: CacheEntry] = [:]
    private var memoryOrder: [String] = []

    public init(
        cacheDirectory: URL? = nil,
        session: URLSession? = nil,
        maxMemoryEntries: Int = 256,
        maxBytes: Int = FaviconFetcher.maxFaviconBytes
    ) {
        self.cacheDirectory = cacheDirectory ?? Self.defaultCacheDirectory
        if let session {
            self.session = session
        } else {
            let config = URLSessionConfiguration.ephemeral
            config.timeoutIntervalForRequest = 8
            config.timeoutIntervalForResource = 8
            config.httpShouldSetCookies = false
            config.httpCookieAcceptPolicy = .never
            config.urlCache = nil
            self.session = URLSession(configuration: config)
        }
        self.maxMemoryEntries = max(1, maxMemoryEntries)
        self.maxBytes = max(1, maxBytes)
    }

    /// Resolves a favicon for `pageURL`, preferring an explicit `<link rel="icon">` URL
    /// before falling back to `https://<host>/favicon.ico`, and finally a host monogram.
    /// Each candidate is resolved through cache and network in strict priority order,
    /// partitioned by `profileID` so browsing artifacts stay isolated per Profile.
    public func fetch(
        for pageURL: URL,
        linkIconURL: URL? = nil,
        profileID: UUID? = nil
    ) async -> FaviconResult {
        let candidates = Self.candidateIconURLs(for: pageURL, linkIconURL: linkIconURL)
        guard !candidates.isEmpty else {
            return .monogram(Self.monogram(for: pageURL))
        }

        let scope = Self.profileScope(for: profileID)
        for candidate in candidates {
            let hash = Self.urlHash(for: candidate)
            let memoryKey = "\(scope):\(hash)"

            if let cached = memoryEntry(forKey: memoryKey) {
                return .imageData(cached.data, sourceURL: cached.sourceURL)
            }
            if let diskData = readDiskCache(hash: hash, scope: scope) {
                storeInMemory(CacheEntry(data: diskData, sourceURL: candidate), forKey: memoryKey)
                return .imageData(diskData, sourceURL: candidate)
            }
            if let data = await downloadBoundedIcon(from: candidate) {
                storeInMemory(CacheEntry(data: data, sourceURL: candidate), forKey: memoryKey)
                writeDiskCache(data, hash: hash, scope: scope)
                return .imageData(data, sourceURL: candidate)
            }
        }

        return .monogram(Self.monogram(for: pageURL))
    }

    /// Returns a deterministic fallback monogram letter for a URL's host.
    public nonisolated static func monogram(for url: URL?) -> String {
        guard let rawHost = url?.host?.trimmingCharacters(in: .whitespacesAndNewlines),
            !rawHost.isEmpty
        else {
            return "•"
        }
        let host = rawHost.lowercased().hasPrefix("www.")
            ? String(rawHost.dropFirst(4))
            : rawHost
        if let first = host.first(where: { $0.isLetter || $0.isNumber }) {
            return String(first).uppercased()
        }
        return "•"
    }

    /// Returns the default `https://<host>/favicon.ico` URL for HTTP/HTTPS pages.
    public nonisolated static func defaultFaviconURL(for pageURL: URL) -> URL? {
        guard Self.isAllowedScheme(pageURL.scheme), let host = pageURL.host, !host.isEmpty else {
            return nil
        }
        var components = URLComponents()
        components.scheme = "https"
        components.host = host
        if let port = pageURL.port, pageURL.scheme?.lowercased() == "https" {
            components.port = port
        }
        components.path = "/favicon.ico"
        return components.url
    }

    public func clearCache() {
        memoryCache.removeAll()
        memoryOrder.removeAll()
        try? FileManager.default.removeItem(at: cacheDirectory)
    }

    public func clearCache(forProfile profileID: UUID) {
        let scope = Self.profileScope(for: profileID)
        let prefix = "\(scope):"
        memoryOrder.removeAll { $0.hasPrefix(prefix) }
        for key in memoryCache.keys where key.hasPrefix(prefix) {
            memoryCache.removeValue(forKey: key)
        }
        try? FileManager.default.removeItem(at: profileDirectoryURL(scope: scope))
    }

    // MARK: - Private helpers

    private nonisolated static func profileScope(for profileID: UUID?) -> String {
        profileID?.uuidString.lowercased() ?? "shared"
    }

    private nonisolated static func isAllowedScheme(_ scheme: String?) -> Bool {
        guard let lower = scheme?.lowercased() else { return false }
        return lower == "https" || lower == "http"
    }

    private nonisolated static func candidateIconURLs(for pageURL: URL, linkIconURL: URL?) -> [URL] {
        var result: [URL] = []
        if let linkIconURL, isAllowedScheme(linkIconURL.scheme) {
            result.append(linkIconURL)
        }
        if let fallback = defaultFaviconURL(for: pageURL), !result.contains(fallback) {
            result.append(fallback)
        }
        return result
    }

    private nonisolated static func urlHash(for url: URL) -> String {
        let digest = SHA256.hash(data: Data(url.absoluteString.utf8))
        return digest.map { String(format: "%02x", $0) }.joined()
    }

    private func memoryEntry(forKey key: String) -> CacheEntry? {
        guard let entry = memoryCache[key] else { return nil }
        if let index = memoryOrder.firstIndex(of: key) {
            memoryOrder.remove(at: index)
            memoryOrder.append(key)
        }
        return entry
    }

    private func storeInMemory(_ entry: CacheEntry, forKey key: String) {
        memoryCache[key] = entry
        if let index = memoryOrder.firstIndex(of: key) {
            memoryOrder.remove(at: index)
        }
        memoryOrder.append(key)
        while memoryOrder.count > maxMemoryEntries {
            let evicted = memoryOrder.removeFirst()
            memoryCache.removeValue(forKey: evicted)
        }
    }

    private func profileDirectoryURL(scope: String) -> URL {
        cacheDirectory.appendingPathComponent(scope, isDirectory: true)
    }

    private func diskFileURL(hash: String, scope: String) -> URL {
        profileDirectoryURL(scope: scope).appendingPathComponent("\(hash).bin")
    }

    private func readDiskCache(hash: String, scope: String) -> Data? {
        let fileURL = diskFileURL(hash: hash, scope: scope)
        guard let attrs = try? FileManager.default.attributesOfItem(atPath: fileURL.path),
            let fileSize = attrs[.size] as? Int,
            fileSize > 0, fileSize <= maxBytes,
            let data = try? Data(contentsOf: fileURL),
            data.count <= maxBytes,
            UIImage(data: data) != nil
        else {
            return nil
        }
        return data
    }

    private func writeDiskCache(_ data: Data, hash: String, scope: String) {
        guard !data.isEmpty, data.count <= maxBytes else { return }
        do {
            try FileManager.default.createDirectory(
                at: profileDirectoryURL(scope: scope),
                withIntermediateDirectories: true
            )
            try data.write(to: diskFileURL(hash: hash, scope: scope), options: .atomic)
        } catch {
            // Disk cache is best-effort; memory cache still serves this session.
        }
    }

    private func downloadBoundedIcon(from url: URL) async -> Data? {
        var request = URLRequest(url: url)
        request.timeoutInterval = 8
        request.cachePolicy = .reloadIgnoringLocalCacheData

        do {
            let (bytes, response) = try await session.bytes(for: request)
            guard let http = response as? HTTPURLResponse,
                (200 ... 299).contains(http.statusCode)
            else {
                return nil
            }
            if http.expectedContentLength > Int64(maxBytes) {
                return nil
            }

            var buffer = Data()
            if http.expectedContentLength > 0 {
                buffer.reserveCapacity(min(Int(http.expectedContentLength), maxBytes))
            }
            for try await byte in bytes {
                if buffer.count >= maxBytes {
                    return nil
                }
                buffer.append(byte)
            }
            guard !buffer.isEmpty, UIImage(data: buffer) != nil else {
                return nil
            }
            return buffer
        } catch {
            return nil
        }
    }
}
