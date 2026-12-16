import Darwin
import Foundation

public enum AtomicFileStore {
    private static var protectionAttributes: [FileAttributeKey: Any] {
        [.protectionKey: FileProtectionType.completeUntilFirstUserAuthentication]
    }

    static func ensureDirectory(at url: URL) throws {
        let fileManager = FileManager.default
        if !fileManager.fileExists(atPath: url.path) {
            try fileManager.createDirectory(at: url, withIntermediateDirectories: true)
        }
        try applyProtection(to: url)
    }

    public static func backupURL(for url: URL) -> URL {
        URL(fileURLWithPath: url.path + ".bak")
    }

    public static func corruptURL(for url: URL) -> URL {
        URL(fileURLWithPath: url.path + ".corrupt")
    }

    private static func tempURL(for url: URL) -> URL {
        URL(fileURLWithPath: url.path + ".tmp")
    }

    public static func writeAtomically(_ data: Data, to url: URL) throws {
        let fileManager = FileManager.default
        try ensureDirectory(at: url.deletingLastPathComponent())
        let temp = tempURL(for: url)
        try? fileManager.removeItem(at: temp)
        do {
            try data.write(to: temp, options: [.completeFileProtectionUntilFirstUserAuthentication])
        } catch {
            try? fileManager.removeItem(at: temp)
            throw error
        }

        if fileManager.fileExists(atPath: url.path) {
            keepBackup(of: url)
        }
        guard renameItem(from: temp, to: url) == 0 else {
            let code = errno
            try? fileManager.removeItem(at: temp)
            throw POSIXError(POSIXErrorCode(rawValue: code) ?? .EIO)
        }
    }

    public static func readWithBackupFallback(from url: URL) throws -> Data? {
        let fileManager = FileManager.default
        guard fileManager.fileExists(atPath: url.path) else { return nil }
        do {
            return try Data(contentsOf: url)
        } catch {
            let backup = backupURL(for: url)
            if fileManager.fileExists(atPath: backup.path) {
                return try Data(contentsOf: backup)
            }
            throw error
        }
    }

    @discardableResult
    public static func setAsideCorrupt(at url: URL) throws -> URL {
        let aside = corruptURL(for: url)
        guard renameItem(from: url, to: aside) == 0 else {
            throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
        }
        return aside
    }

    private static func keepBackup(of url: URL) {
        let fileManager = FileManager.default
        let backup = backupURL(for: url)
        let staged = URL(fileURLWithPath: url.path + ".bak.tmp")
        try? fileManager.removeItem(at: staged)

        var made = linkItem(from: url, to: staged) == 0
        if !made, fileManager.fileExists(atPath: url.path) {
            try? fileManager.removeItem(at: staged)
            if (try? fileManager.copyItem(at: url, to: staged)) != nil {
                made = true
            }
        }
        guard made else { return }
        if renameItem(from: staged, to: backup) != 0 {
            try? fileManager.removeItem(at: staged)
        }
    }

    private static func applyProtection(to url: URL) throws {
        try FileManager.default.setAttributes(
            protectionAttributes, ofItemAtPath: url.path)
    }

    private static func renameItem(from source: URL, to destination: URL) -> Int32 {
        source.withUnsafeFileSystemRepresentation { sourcePath in
            destination.withUnsafeFileSystemRepresentation { destinationPath in
                guard let sourcePath, let destinationPath else { return -1 }
                return rename(sourcePath, destinationPath)
            }
        }
    }

    private static func linkItem(from source: URL, to destination: URL) -> Int32 {
        source.withUnsafeFileSystemRepresentation { sourcePath in
            destination.withUnsafeFileSystemRepresentation { destinationPath in
                guard let sourcePath, let destinationPath else { return -1 }
                return link(sourcePath, destinationPath)
            }
        }
    }
}
