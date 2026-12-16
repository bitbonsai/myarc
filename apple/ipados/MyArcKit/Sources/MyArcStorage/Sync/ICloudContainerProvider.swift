import CryptoKit
import Foundation

/// Where the shared sync folder lives. Real devices use the iCloud Drive
/// ubiquity container; tests point two "devices" at one local folder.
public protocol SyncContainerProviding: Sendable {
    /// The shared Documents folder, or `nil` when iCloud Drive is unavailable.
    func documentsRootURL() async -> URL?
    /// Asks iCloud to fetch a not-yet-downloaded item. No-op for local folders.
    func startDownloadIfNeeded(at url: URL) throws
    /// Whether `NSMetadataQuery` should watch the ubiquitous Documents scope.
    var usesUbiquitousMetadata: Bool { get }
    /// Opaque account fingerprint, nil while signed out.
    var accountIdentifier: String? { get }
}

extension SyncContainerProviding {
    public var usesUbiquitousMetadata: Bool { false }
    public var accountIdentifier: String? { usesUbiquitousMetadata ? nil : "local" }
}

enum DriveDownload: Error { case pending }

public struct AppleICloudContainerProvider: SyncContainerProviding {
    public static let defaultContainerIdentifier = "iCloud.dev.myarc.browser"

    public let containerIdentifier: String

    public init(containerIdentifier: String = Self.defaultContainerIdentifier) {
        self.containerIdentifier = containerIdentifier
    }

    public var usesUbiquitousMetadata: Bool { true }

    public var accountIdentifier: String? {
        guard let token = FileManager.default.ubiquityIdentityToken,
            let archived = try? NSKeyedArchiver.archivedData(
                withRootObject: token, requiringSecureCoding: false)
        else { return nil }
        return SHA256.hash(data: archived).map { String(format: "%02x", $0) }.joined()
    }

    public func documentsRootURL() async -> URL? {
        let identifier = containerIdentifier
        // `url(forUbiquityContainerIdentifier:)` can block; never call it on main.
        return await Task.detached(priority: .utility) { () -> URL? in
            let fileManager = FileManager.default
            guard fileManager.ubiquityIdentityToken != nil,
                let container = fileManager.url(forUbiquityContainerIdentifier: identifier)
            else { return nil }
            let documents = container.appendingPathComponent("Documents", isDirectory: true)
            do {
                if !fileManager.fileExists(atPath: documents.path) {
                    try fileManager.createDirectory(
                        at: documents, withIntermediateDirectories: true)
                }
            } catch {
                return nil
            }
            return documents
        }.value
    }

    public func startDownloadIfNeeded(at url: URL) throws {
        let fileManager = FileManager.default
        // An evicted item may only have a hidden placeholder. Publishing a
        // new file here would race the download of the user's existing file.
        let placeholder = url.deletingLastPathComponent()
            .appendingPathComponent(".\(url.lastPathComponent).icloud")
        guard fileManager.isUbiquitousItem(at: url) || fileManager.fileExists(atPath: placeholder.path)
        else { return }
        let values = try? url.resourceValues(forKeys: [.ubiquitousItemDownloadingStatusKey])
        if values?.ubiquitousItemDownloadingStatus == .current { return }
        try fileManager.startDownloadingUbiquitousItem(at: url)
        throw DriveDownload.pending
    }
}

public struct LocalFolderSyncContainerProvider: SyncContainerProviding {
    public let folderURL: URL

    public init(folderURL: URL) {
        self.folderURL = folderURL
    }

    public func documentsRootURL() async -> URL? {
        let fileManager = FileManager.default
        if !fileManager.fileExists(atPath: folderURL.path) {
            do {
                try fileManager.createDirectory(at: folderURL, withIntermediateDirectories: true)
            } catch {
                return nil
            }
        }
        return folderURL
    }

    public func startDownloadIfNeeded(at url: URL) throws {}
}
