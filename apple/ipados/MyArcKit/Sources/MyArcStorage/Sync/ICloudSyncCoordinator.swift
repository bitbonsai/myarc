import Combine
import CryptoKit
import Foundation
import UIKit

final class DrivePresenter: NSObject, NSFilePresenter, @unchecked Sendable {
    let presentedItemURL: URL?
    let presentedItemOperationQueue = OperationQueue()
    let changed: @Sendable () -> Void

    init(root: URL, changed: @escaping @Sendable () -> Void) {
        presentedItemURL = root
        presentedItemOperationQueue.maxConcurrentOperationCount = 1
        self.changed = changed
    }

    func presentedSubitemDidChange(at url: URL) { changed() }
    func presentedSubitemDidAppear(at url: URL) { changed() }
    func presentedSubitem(at url: URL, didGain version: NSFileVersion) { changed() }
}

@MainActor
private final class DriveWatch {
    let presenter: DrivePresenter
    private let query = NSMetadataQuery()
    private var subscriptions = Set<AnyCancellable>()

    init(root: URL, changed: @escaping @Sendable () -> Void) {
        presenter = DrivePresenter(root: root, changed: changed)
        NSFileCoordinator.addFilePresenter(presenter)
        query.searchScopes = [NSMetadataQueryUbiquitousDocumentsScope]
        query.predicate = NSPredicate(format: "%K LIKE[c] %@", NSMetadataItemFSNameKey, "*.json")
        for name in [Notification.Name.NSMetadataQueryDidFinishGathering, .NSMetadataQueryDidUpdate] {
            NotificationCenter.default.publisher(for: name, object: query)
                .sink { _ in changed() }.store(in: &subscriptions)
        }
        query.start()
    }

    isolated deinit {
        query.stop()
        NSFileCoordinator.removeFilePresenter(presenter)
    }
}

private enum SyncKey: Hashable {
    case profiles, metadata
    case saved(UUID, SyncedFileKind)
}

@MainActor
public final class ICloudSyncCoordinator {
    public static let enabledKey = "myarc.icloudSyncEnabled"
    public static let todayKey = "myarc.icloudSyncTodayTabs"

    public let state = SyncState()
    private let registry: ProfileRegistry
    private let provider: any SyncContainerProviding
    private let defaults: UserDefaults
    private let queue = OperationQueue()
    private static let consentKey = "myarc.icloudSyncAccount"
    private var watch: DriveWatch?
    private var suspended = false
    private var consent: String?
    private var canRun: Bool { enabled && !suspended }
    var isPresenting: Bool { watch != nil }
    private var observers = Set<AnyCancellable>()
    private var waitingForDownload = false
    private var previousPreferences: [Bool] = []
    private var debounce: [SyncKey: Task<Void, Never>] = [:]
    private var pending = Set<SyncKey>()
    private var running: Task<Void, Never>?
    private var cancellation = Progress(totalUnitCount: 1)
    private var enabledOverride: Bool?
    private var todayOverride: Bool?

    public var enabled: Bool {
        get { enabledOverride ?? defaults.bool(forKey: Self.enabledKey) }
        set {
            if newValue { confirmAccount() }
            enabledOverride = nil
            defaults.set(newValue, forKey: Self.enabledKey)
            preferencesChanged()
        }
    }

    public var syncTodayTabs: Bool {
        get { todayOverride ?? (defaults.object(forKey: Self.todayKey) as? Bool ?? true) }
        set {
            todayOverride = nil
            defaults.set(newValue, forKey: Self.todayKey)
            preferencesChanged()
        }
    }

    public init(
        registry: ProfileRegistry,
        provider: any SyncContainerProviding = AppleICloudContainerProvider(),
        enabled: Bool? = nil, syncTodayTabs: Bool? = nil, defaults: UserDefaults = .standard
    ) {
        self.registry = registry
        self.provider = provider
        self.defaults = defaults
        consent = defaults.string(forKey: Self.consentKey)
        enabledOverride = enabled
        suspended = UIApplication.shared.applicationState == .background
        todayOverride = syncTodayTabs
        queue.maxConcurrentOperationCount = 1
        queue.qualityOfService = .utility
        registry.onSessionCreated = { [weak self] session in
            session.onDidPersist = { [weak self] record, kind, _ in
                self?.schedule(.saved(record.id, kind))
            }
        }
        registry.onDidPersist = { [weak self] _, _ in self?.schedule(.profiles) }
        NotificationCenter.default.publisher(for: UserDefaults.didChangeNotification)
            .receive(on: DispatchQueue.main)
            .sink { [weak self] _ in self?.preferencesChanged() }
            .store(in: &observers)
        let notifications = NotificationCenter.default
        notifications.publisher(for: UIApplication.didEnterBackgroundNotification)
            .sink { [weak self] _ in
                // UIKit posts synchronously on main. Do not enqueue behind suspension.
                self?.suspended = true
                self?.pause()
            }.store(in: &observers)
        notifications.publisher(for: UIApplication.willEnterForegroundNotification)
            .sink { [weak self] _ in
                self?.suspended = false
                self?.schedule(.profiles)
            }.store(in: &observers)
        if provider.usesUbiquitousMetadata {
            notifications.publisher(for: .NSUbiquityIdentityDidChange)
                .receive(on: DispatchQueue.main)
                .sink { [weak self] _ in
                    self?.pause()
                    _ = self?.confirmedAccount()
                }.store(in: &observers)
        }
        preferencesChanged()
    }

    private func confirmAccount() {
        guard provider.usesUbiquitousMetadata else { return }
        consent = provider.accountIdentifier
        defaults.set(consent, forKey: Self.consentKey)
    }

    private func confirmedAccount() -> String? {
        guard enabled else { return nil }
        let current = provider.accountIdentifier
        if provider.usesUbiquitousMetadata && (current == nil || current != consent) {
            enabled = false
            state.availability = .unavailableLocalOnly(
                reason: "Confirm iCloud sync for the current account in Settings.")
            return nil
        }
        return current
    }

    private func pause() {
        cancellation.cancel()
        cancellation = Progress(totalUnitCount: 1)
        watch = nil
        for task in debounce.values { task.cancel() }
        debounce.removeAll()
        pending.removeAll()
    }

    private func preferencesChanged() {
        let preferences = [enabled, syncTodayTabs]
        guard preferences != previousPreferences else { return }
        let initial = previousPreferences.isEmpty
        // A Settings toggle is consent; an enabled bit read at launch is not.
        if enabled && previousPreferences.first == false { confirmAccount() }
        previousPreferences = preferences
        pause()
        if !enabled {
            state.availability = .unavailableLocalOnly(reason: "iCloud sync is off.")
            state.lastError = nil
        } else if confirmedAccount() != nil && (!initial || provider.usesUbiquitousMetadata) {
            schedule(.profiles)
        }
    }

    private func schedule(_ key: SyncKey) {
        guard canRun else { return }
        debounce[key]?.cancel()
        debounce[key] = Task { [weak self] in
            do { try await Task.sleep(for: .milliseconds(750)) } catch { return }
            self?.debounce[key] = nil
            await self?.enqueue(key)
        }
    }

    public func syncNow() async {
        for task in debounce.values { task.cancel() }
        debounce.removeAll()
        await enqueue(.profiles)
    }

    private func enqueue(_ key: SyncKey) async {
        guard canRun else { return }
        pending.insert(key)
        if let running {
            await running.value
            return
        }
        let task = Task {
            state.isSyncing = true
            while !pending.isEmpty {
                let keys = pending
                pending.removeAll()
                await perform(keys, token: cancellation)
            }
            state.isSyncing = false
            running = nil
        }
        running = task
        await task.value
    }

    private func perform(_ keys: Set<SyncKey>, token: Progress) async {
        guard canRun, let account = confirmedAccount() else { return }
        let root = await provider.documentsRootURL()
        guard canRun, !token.isCancelled, confirmedAccount() == account else { return }
        state.lastError = nil
        waitingForDownload = false
        guard let root else {
            watch = nil
            state.availability = .unavailableLocalOnly(
                reason: "iCloud Drive is unavailable. Saved locally.")
            return
        }
        state.availability = .available(containerURL: root)
        if provider.usesUbiquitousMetadata, watch?.presenter.presentedItemURL != root {
            watch = DriveWatch(root: root) { [weak self] in
                Task { @MainActor in self?.schedule(.metadata) }
            }
        }
        let all = keys.contains(.profiles) || keys.contains(.metadata)
        if all && registry.currentManifest.pendingDeletions.isEmpty {
            _ = await sync(.profiles, record: nil, root: root, account: account, token: token)
        }
        let manifest = registry.currentManifest
        let deleting = Set(manifest.pendingDeletions.map(\.id))
        for record in manifest.profiles where !deleting.contains(record.id) {
            guard canRun, !token.isCancelled else { return }
            func requested(_ kind: SyncedFileKind) -> Bool {
                all || keys.contains(.saved(record.id, kind))
            }
            // Feed space IDs must always be interpreted against this workspace.
            if requested(.workspace) || requested(.feeds) {
                if await sync(
                    .workspace, record: record, root: root, account: account, token: token,
                    passive: keys == [.metadata])
                {
                    _ = await sync(.feeds, record: record, root: root, account: account, token: token)
                }
            }
            if requested(.boosts) {
                _ = await sync(.boosts, record: record, root: root, account: account, token: token)
            }
        }
        if state.lastError == nil && !waitingForDownload && !token.isCancelled {
            state.lastSyncedAt = Date()
        }
    }

    private func snapshot(_ kind: SyncedFileKind, record: ProfileRecord?) throws -> Data {
        guard let record else { return try ProfileRegistry.encodeManifest(registry.currentManifest) }
        let session = try registry.session(for: record.id)
        switch kind {
        case .workspace: return Data(try session.workspace.encodeJSON().utf8)
        case .feeds: return Data(try session.feeds.encodeJSON().utf8)
        case .boosts: return Data(try session.boosts.encodeJSON().utf8)
        case .profiles: throw ProfileStoreError.invalidManifest
        }
    }

    private func onQueue<T: Sendable>(_ operation: @escaping @Sendable () throws -> T) async throws -> T {
        try await withCheckedThrowingContinuation { continuation in
            queue.addOperation { continuation.resume(with: Result(catching: operation)) }
        }
    }

    private func input(_ kind: SyncedFileKind, record: ProfileRecord?) throws -> SyncInput {
        try SyncInput(
            data: snapshot(kind, record: record),
            feeds: kind == .workspace ? snapshot(.feeds, record: record) : nil)
    }

    private func sync(
        _ kind: SyncedFileKind, record: ProfileRecord?, root: URL,
        account: String, token: Progress, passive: Bool = false
    ) async -> Bool {
        guard canRun, !token.isCancelled else { return false }
        var baseRoot = registry.rootURL.appendingPathComponent("sync-base", isDirectory: true)
        if provider.usesUbiquitousMetadata {
            let key = SHA256.hash(data: Data(account.utf8)).map { String(format: "%02x", $0) }.joined()
            baseRoot.appendPathComponent(key, isDirectory: true)
        }
        let baseURL = (record?.directoryURL(under: baseRoot) ?? baseRoot).appendingPathComponent(
            kind.filename)
        let file = DriveFile(
            provider: provider, account: account, presenter: watch?.presenter, root: root,
            record: record, kind: kind, today: syncTodayTabs, passive: passive, token: token,
            baseURL: baseURL,
            localURL: (record?.directoryURL(under: registry.rootURL) ?? registry.rootURL)
                .appendingPathComponent(kind.filename))
        do {
            // Neither queue waits synchronously for the other. Recompute off main
            // if a save arrived during coordination instead of applying stale IDs.
            for _ in 0..<4 {
                guard canRun, !token.isCancelled, confirmedAccount() == account else { return false }
                let revision = try input(kind, record: record)
                let plan = try await onQueue { try file.prepare(revision) }
                guard canRun, !token.isCancelled, confirmedAccount() == account else { return false }
                guard try input(kind, record: record) == revision else { continue }
                if let record {
                    try registry.session(for: record.id).installForSync(
                        kind, from: revision, to: plan.result)
                } else {
                    try registry.applySyncedManifest(SyncConflictResolver().manifest(plan.result.data))
                }
                do {
                    try await onQueue { try file.commit(plan) }
                } catch SyncRetry.changed { continue }
                if let summary = plan.summary {
                    state.record(
                        SyncEvent(
                            profileName: record?.name ?? "Profiles", fileKind: kind,
                            summary: summary))
                }
                return true
            }
            schedule(record.map { .saved($0.id, kind) } ?? .profiles)
            waitingForDownload = true
        } catch DriveDownload.pending {
            waitingForDownload = true
        } catch is CancellationError {
            _ = confirmedAccount()
        } catch {
            if !token.isCancelled { state.lastError = "\(kind.filename): \(error.localizedDescription)" }
        }
        return false
    }
}
