import Darwin
import Foundation

// Coordination is URL-based. File bytes only cross descriptors rooted in a
// verified directory, even if a parent is renamed while coordination waits.
final class DriveDirectory {
    let url: URL
    private let fd: Int32
    private static let flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW

    private static func failure() -> POSIXError { POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO) }

    init(_ url: URL, createUnder root: URL? = nil) throws {
        self.url = url
        // Open the sandbox-accessible container itself, not its system ancestors.
        let anchor = root ?? url
        guard url.isFileURL, anchor.isFileURL, url.pathComponents.starts(with: anchor.pathComponents)
        else { throw CocoaError(.fileReadNoPermission) }
        let parts = url.pathComponents.dropFirst(anchor.pathComponents.count)
        var path = anchor.path
        if path.hasPrefix("/var/") || path.hasPrefix("/tmp/") { path = "/private" + path }
        var parent = open(path, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW_ANY)
        guard parent >= 0 else { throw Self.failure() }
        do {
            for name in parts {
                guard name != "..", !name.utf8.contains(0) else { throw CocoaError(.fileReadNoPermission) }
                var child = openat(parent, name, Self.flags)
                if child < 0 && errno == ENOENT {
                    guard mkdirat(parent, name, 0o700) == 0 || errno == EEXIST else { throw Self.failure() }
                    child = openat(parent, name, Self.flags)
                }
                guard child >= 0 else { throw Self.failure() }
                close(parent)
                parent = child
            }
            fd = parent
        } catch {
            close(parent)
            throw error
        }
    }

    deinit { close(fd) }

    func verify() throws {
        let path = try DriveDirectory(url)
        var a = stat()
        var b = stat()
        guard fstat(fd, &a) == 0, fstat(path.fd, &b) == 0, a.st_dev == b.st_dev, a.st_ino == b.st_ino
        else { throw CocoaError(.fileReadNoPermission) }
    }

    func inspect(_ name: String, limit: Int) throws -> Bool {
        guard !name.isEmpty, name != ".", name != "..", !name.contains("/"), !name.utf8.contains(0)
        else { throw CocoaError(.fileReadNoPermission) }
        var info = stat()
        if fstatat(fd, name, &info, AT_SYMLINK_NOFOLLOW) != 0 {
            if errno == ENOENT { return false }
            throw Self.failure()
        }
        guard info.st_mode & S_IFMT == S_IFREG else { throw CocoaError(.fileReadNoPermission) }
        let values = try url.appendingPathComponent(name).resourceValues(
            forKeys: [.isSymbolicLinkKey, .isRegularFileKey, .fileSizeKey])
        guard values.isSymbolicLink == false, values.isRegularFile == true else {
            throw CocoaError(.fileReadNoPermission)
        }
        guard let size = values.fileSize, size <= limit, info.st_size <= limit else {
            throw CocoaError(.fileReadTooLarge)
        }
        return true
    }

    func read(_ name: String, limit: Int) throws -> Data? {
        guard try inspect(name, limit: limit) else { return nil }
        let file = openat(fd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)
        guard file >= 0 else { throw Self.failure() }
        let handle = FileHandle(fileDescriptor: file, closeOnDealloc: true)
        defer { try? handle.close() }
        var info = stat()
        guard fstat(file, &info) == 0, info.st_mode & S_IFMT == S_IFREG else {
            throw CocoaError(.fileReadNoPermission)
        }
        guard info.st_size >= 0, info.st_size <= limit else { throw CocoaError(.fileReadTooLarge) }
        let data = try handle.read(upToCount: Int(info.st_size) + 1) ?? Data()
        guard data.count == info.st_size else { throw CocoaError(.fileReadCorruptFile) }
        return data
    }

    func replace(_ data: Data, kind: SyncedFileKind, check: () throws -> Void) throws {
        let temp = ".\(UUID().uuidString).tmp"
        let file = openat(fd, temp, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0o600)
        guard file >= 0 else { throw Self.failure() }
        let handle = FileHandle(fileDescriptor: file, closeOnDealloc: true)
        defer { unlinkat(fd, temp, 0) }
        try handle.write(contentsOf: data)
        try handle.synchronize()
        try handle.close()
        try check()
        try verify()
        guard renameat(fd, temp, fd, kind.filename) == 0 else { throw Self.failure() }
    }
}
