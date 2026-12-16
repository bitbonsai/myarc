import MyArcCoreFFI
import UIKit
import XCTest

@testable import MyArcStorage

private final class SimulatedAccount: SyncContainerProviding, @unchecked Sendable {
    let usesUbiquitousMetadata = true
    let root: URL
    private let lock = NSLock()
    private var name = "first"

    init(root: URL) { self.root = root }
    var accountIdentifier: String? { lock.withLock { name } }
    func switchTo(_ account: String) { lock.withLock { name = account } }

    func documentsRootURL() async -> URL? {
        let folder = root.appendingPathComponent(lock.withLock { name })
        return await LocalFolderSyncContainerProvider(folderURL: folder).documentsRootURL()
    }
    func startDownloadIfNeeded(at url: URL) throws {}
}

private final class InterruptedPublish: SyncContainerProviding, @unchecked Sendable {
    let folder: URL
    private let lock = NSLock()
    private var access = 0

    init(folder: URL) { self.folder = folder }
    func documentsRootURL() async -> URL? { folder }
    func startDownloadIfNeeded(at url: URL) throws {
        if url.lastPathComponent == SyncedFileKind.workspace.filename,
            lock.withLock({
                access += 1
                return access == 2
            })
        {
            throw CocoaError(.fileWriteUnknown)
        }
    }
}

private final class PausedDownload: SyncContainerProviding, @unchecked Sendable {
    let folder: URL
    private let lock = NSLock()
    private var waiting = false
    private var released = false
    private let resume = DispatchSemaphore(value: 0)

    init(folder: URL) { self.folder = folder }
    func documentsRootURL() async -> URL? {
        await LocalFolderSyncContainerProvider(folderURL: folder).documentsRootURL()
    }
    var started: Bool { lock.withLock { waiting } }
    func startDownloadIfNeeded(at url: URL) throws {
        guard url.lastPathComponent == SyncedFileKind.workspace.filename,
            lock.withLock({
                waiting = !released
                return waiting
            })
        else { return }
        guard resume.wait(timeout: .now() + 10) == .success else { throw CocoaError(.fileReadUnknown) }
    }
    func release() {
        lock.withLock { released = true }
        resume.signal()
    }
}

private struct OfflineContainer: SyncContainerProviding {
    func documentsRootURL() async -> URL? { nil }
    func startDownloadIfNeeded(at url: URL) throws { XCTFail("No container") }
}

@MainActor
final class ICloudSyncTests: XCTestCase {
    private let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    private var cloud: URL { root.appendingPathComponent("Shared") }
    private var workspaceFile: URL { cloud.appendingPathComponent("myarc-workspace-v1.json") }
    private let feed = "https://news.example.org/rss"

    override func setUp() async throws {
        let directory = root
        addTeardownBlock { try? FileManager.default.removeItem(at: directory) }
    }

    private func device(_ name: String, today: Bool = true) throws -> (
        ProfileRegistry, ICloudSyncCoordinator
    ) {
        let registry = try ProfileRegistry(rootURL: root.appendingPathComponent(name))
        let sync = ICloudSyncCoordinator(
            registry: registry, provider: LocalFolderSyncContainerProvider(folderURL: cloud),
            enabled: true, syncTodayTabs: today)
        return (registry, sync)
    }

    private func sync(_ coordinator: ICloudSyncCoordinator, line: UInt = #line) async {
        await coordinator.syncNow()
        XCTAssertNil(coordinator.state.lastError, line: line)
        XCTAssertTrue(coordinator.state.availability.isAvailable, line: line)
        XCTAssertNotNil(coordinator.state.lastSyncedAt, line: line)
        XCTAssertFalse(coordinator.state.isSyncing, line: line)
    }

    func testFirstSyncAndOfflineCollisions() async throws {
        let (a, first) = try device("DeviceA")
        let (b, second) = try device("DeviceB")
        let left = a.activeSession
        let right = b.activeSession
        let work = try left.workspace.createSpace(name: "Work")
        try left.workspace.selectSpace(windowId: left.windowId, spaceId: work)
        let pin = try left.workspace.addPinUrl(spaceId: work, url: "https://a.example.org/", title: "Pin A")
        try left.workspace.selectItem(windowId: left.windowId, itemId: pin)
        try left.persistWorkspace()
        try left.feeds.subscribe(feedUrl: feed, title: "Daily", spaceId: work)
        let rss = Data(
            """
            <rss version="2.0"><channel><title>Daily</title><link>https://news.example.org/</link>
            <description>News</description><item><title>One</title><link>https://news.example.org/1</link></item>
            <item><title>Two</title><link>https://news.example.org/2</link></item></channel></rss>
            """.utf8)
        let posts = try left.feeds.parseAndRender(rss, requestUrl: feed, nowSecs: 100).feed.items
        XCTAssertEqual(posts.count, 2)
        try left.persistFeeds()
        await sync(first)
        await sync(second)
        XCTAssertEqual(right.sidebarSnapshot.spaces.map(\.name), ["Everyday", "Work"])
        XCTAssertEqual(right.sidebarSnapshot.currentSpace.name, "Everyday")
        try right.workspace.selectSpace(windowId: right.windowId, spaceId: work)
        try right.refreshSnapshot()
        XCTAssertEqual(right.sidebarSnapshot.pins.map(\.title), ["Pin A"])
        XCTAssertEqual(try right.feeds.unreadCountByUrl(feedUrl: feed), 2)

        let x = try left.workspace.addPinUrl(spaceId: work, url: "https://x.example.org/", title: "X")
        let y = try right.workspace.addPinUrl(spaceId: work, url: "https://y.example.org/", title: "Y")
        XCTAssertEqual(x, y)
        try left.workspace.selectItem(windowId: left.windowId, itemId: x)
        try right.workspace.selectItem(windowId: right.windowId, itemId: y)
        try left.persistWorkspace()
        try right.persistWorkspace()
        XCTAssertTrue(try left.feeds.markItemRead(feedUrl: feed, itemId: XCTUnwrap(posts.first?.id)))
        XCTAssertTrue(try right.feeds.markItemRead(feedUrl: feed, itemId: XCTUnwrap(posts.last?.id)))
        try left.persistFeeds()
        try right.persistFeeds()
        await sync(first)
        await sync(second)
        let published = try Data(contentsOf: workspaceFile)
        for peer in [first, second, first, second] {
            await sync(peer)
            XCTAssertEqual(try Data(contentsOf: workspaceFile), published)
        }
        let order = try XCTUnwrap(object(published)["items"] as? [Object]).compactMap {
            $0["title"] as? String
        }
        XCTAssertEqual(order.sorted(), ["Pin A", "X", "Y"])

        for (session, selected) in [(left, "X"), (right, "Y")] {
            try session.refreshSnapshot()
            let snapshot = session.sidebarSnapshot
            XCTAssertEqual(snapshot.spaces.map(\.name), ["Everyday", "Work"])
            XCTAssertEqual(snapshot.pins.map(\.title), order)
            XCTAssertEqual(snapshot.pins.first { $0.id == snapshot.selectedItemId }?.title, selected)
            XCTAssertEqual(try session.feeds.unreadCountByUrl(feedUrl: feed), 0)
            for post in posts {
                XCTAssertFalse(try session.feeds.markItemRead(feedUrl: feed, itemId: post.id))
            }
        }
        XCTAssertEqual(try left.feeds.encodeJSON(), try right.feeds.encodeJSON())
        XCTAssertTrue(second.state.recentEvents.contains { $0.summary.contains("1 remapped") })
    }

    func testLocalOnlyAndOptIn() async throws {
        let registry = try ProfileRegistry(rootURL: root.appendingPathComponent("DeviceA"))
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let coordinator = ICloudSyncCoordinator(
            registry: registry, provider: LocalFolderSyncContainerProvider(folderURL: cloud),
            defaults: defaults)
        XCTAssertFalse(coordinator.enabled)
        XCTAssertTrue(coordinator.syncTodayTabs)
        await coordinator.syncNow()
        XCTAssertFalse(FileManager.default.fileExists(atPath: cloud.path))
        coordinator.enabled = true
        await sync(coordinator)
        coordinator.enabled = false
        XCTAssertFalse(coordinator.state.availability.isAvailable)
        let offline = ICloudSyncCoordinator(registry: registry, provider: OfflineContainer(), enabled: true)
        await offline.syncNow()
        XCTAssertFalse(offline.state.availability.isAvailable)
        XCTAssertNil(offline.state.lastError)
        try registry.activeSession.workspace.createSpace(name: "Local work")
        try registry.activeSession.persistWorkspace()
        let reopened = try ProfileRegistry(rootURL: registry.rootURL)
        XCTAssertEqual(reopened.activeSession.sidebarSnapshot.spaces.last?.name, "Local work")
        XCTAssertNil(registry.activeSession.lastSaveError)
    }

    func testProfilesAndLocalBases() async throws {
        let (a, first) = try device("DeviceA")
        let (b, second) = try device("DeviceB")
        let personal = b.activeProfileID
        let work = try a.createProfile(name: "Work")
        _ = try a.switchProfile(to: work.id)
        try work.workspace.createSpace(name: "Research")
        try work.persistWorkspace()
        try work.boosts.create(name: "Reading", origins: ["https://example.org"], nowSecs: 10)
        try work.persistBoosts()
        await sync(first)
        await sync(second)
        XCTAssertEqual(b.activeProfileID, personal)
        XCTAssertEqual(b.profiles.filter(\.isDefault).count, 1)
        let imported = try b.session(for: work.id)
        XCTAssertEqual(imported.sidebarSnapshot.spaces.last?.name, "Research")
        XCTAssertEqual(try imported.boosts.list().boosts.map(\.name), ["Reading"])
        try a.renameProfile(work.id, to: "Client")
        await sync(first)
        await sync(second)
        XCTAssertEqual(imported.record.name, "Client")
        let baseRoot = b.rootURL.appendingPathComponent("sync-base")
        for file in ["profiles-v1.json", "myarc-workspace-v1.json", "feeds-v1.json", "boosts-v1.json"] {
            XCTAssertEqual(
                try Data(contentsOf: baseRoot.appendingPathComponent(file)),
                try Data(contentsOf: cloud.appendingPathComponent(file)))
        }
        let base = work.record.directoryURL(under: baseRoot).appendingPathComponent(
            "myarc-workspace-v1.json")
        XCTAssertEqual(
            try Data(contentsOf: base),
            try Data(
                contentsOf:
                    work.record.directoryURL(under: cloud).appendingPathComponent("myarc-workspace-v1.json")
            ))
        let files = try FileManager.default.subpathsOfDirectory(atPath: cloud.path)
        XCTAssertFalse(files.contains { $0.contains("sync-base") || $0.hasSuffix(".bak") })
    }

    func testUnsafeFilesAndDeletionLeaveWorkspaceAndBackupIntact() async throws {
        let (device, coordinator) = try device("DeviceA")
        let session = device.activeSession
        try session.persistWorkspace()
        try session.workspace.addPinUrl(spaceId: 1, url: "https://safe.example.org/", title: "Safe")
        try session.persistWorkspace()
        await sync(coordinator)
        let backupURL = AtomicFileStore.backupURL(for: session.workspaceURL)
        let backup = try Data(contentsOf: backupURL)
        let original = try Data(contentsOf: session.workspaceURL)
        let manager = FileManager.default
        try manager.removeItem(at: workspaceFile)
        try manager.createSymbolicLink(at: workspaceFile, withDestinationURL: backupURL)
        await coordinator.syncNow()
        XCTAssertNotNil(coordinator.state.lastError)
        XCTAssertEqual(try Data(contentsOf: session.workspaceURL), original)
        try manager.removeItem(at: workspaceFile)
        try Data().write(to: workspaceFile)
        let handle = try FileHandle(forWritingTo: workspaceFile)
        try handle.truncate(atOffset: 20 * 1024 * 1024 + 1)
        try handle.close()
        await coordinator.syncNow()
        XCTAssertNotNil(coordinator.state.lastError)
        XCTAssertEqual(try Data(contentsOf: session.workspaceURL), original)
        let invalid = String(decoding: original, as: UTF8.self)
            .replacingOccurrences(of: "https://safe.example.org/", with: "javascript:alert(1)")
        for data in [Data(invalid.utf8), Data("broken".utf8)] {
            try data.write(to: workspaceFile)
            await coordinator.syncNow()
            XCTAssertNotNil(coordinator.state.lastError)
            XCTAssertEqual(try Data(contentsOf: session.workspaceURL), original)
        }
        try manager.removeItem(at: workspaceFile)
        await sync(coordinator)
        XCTAssertEqual(try Data(contentsOf: session.workspaceURL), original)
        XCTAssertEqual(try Data(contentsOf: backupURL), backup)
        XCTAssertTrue(coordinator.state.recentEvents.contains { $0.summary.contains("deleted") })
    }

    func testDebouncedSavesAndToggle() async throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let registry = try ProfileRegistry(rootURL: root.appendingPathComponent("DeviceA"))
        let coordinator = ICloudSyncCoordinator(
            registry: registry, provider: LocalFolderSyncContainerProvider(folderURL: cloud),
            enabled: true, defaults: defaults)
        let session = registry.activeSession
        await sync(coordinator)
        coordinator.state.recentEvents = []
        let baseline = try Data(contentsOf: workspaceFile)
        try session.persistWorkspace()
        let id = try session.workspace.addTemporaryItem(spaceId: 1)
        try session.workspace.setTemporaryPage(
            itemId: id, url: "https://today.example.org/", title: "Today")
        try session.persistWorkspace()
        try session.feeds.subscribe(feedUrl: feed, title: "Daily", spaceId: 1)
        try session.persistFeeds()
        XCTAssertEqual(try Data(contentsOf: workspaceFile), baseline)
        for _ in 0..<300 {
            if coordinator.state.recentEvents.count >= 2 { break }
            try await Task.sleep(for: .milliseconds(50))
        }
        XCTAssertNil(coordinator.state.lastError)
        XCTAssertEqual(coordinator.state.recentEvents.filter { $0.fileKind == .workspace }.count, 1)
        XCTAssertEqual(coordinator.state.recentEvents.filter { $0.fileKind == .feeds }.count, 1)
        XCTAssertTrue(try String(contentsOf: workspaceFile, encoding: .utf8).contains("today.example.org"))
        coordinator.syncTodayTabs = false
        await sync(coordinator)
        XCTAssertFalse(try String(contentsOf: workspaceFile, encoding: .utf8).contains("today.example.org"))
        XCTAssertTrue(try session.workspace.encodeJSON().contains("today.example.org"))
        XCTAssertFalse(defaults.bool(forKey: ICloudSyncCoordinator.todayKey))
    }

    func testBoostUnionNewerTieCollisionAndFallback() throws {
        let resolver = SyncConflictResolver()
        let left = try BoostsEngine()
        let id = try left.create(name: "Original", origins: ["https://example.org"], nowSecs: 1)
        let right = try BoostsEngine(json: left.encodeJSON())
        try left.update(boostId: id, nowSecs: 2, name: "Local")
        try right.update(boostId: id, nowSecs: 2, name: "Remote")
        let local = Data(try left.encodeJSON().utf8)
        func names() throws -> [String] {
            let bytes = resolver.mergeBoosts(local: local, remote: Data(try right.encodeJSON().utf8))
            return try BoostsEngine(json: String(decoding: bytes, as: UTF8.self)).list().boosts.map(\.name)
        }
        XCTAssertEqual(try names(), ["Local"])
        try right.update(boostId: id, nowSecs: 3, name: "Latest")
        XCTAssertEqual(try names(), ["Latest"])
        let other = try BoostsEngine()
        try other.create(name: "Separate", origins: ["https://other.example.org"], nowSecs: 5)
        let bytes = resolver.mergeBoosts(local: local, remote: Data(try other.encodeJSON().utf8))
        let union = try BoostsEngine(json: String(decoding: bytes, as: UTF8.self)).list()
        XCTAssertEqual(union.boosts.map(\.name).sorted(), ["Local", "Separate"])
        XCTAssertEqual(resolver.mergeBoosts(local: local, remote: bytes), bytes)
        XCTAssertEqual(resolver.mergeBoosts(local: Data(try other.encodeJSON().utf8), remote: bytes), bytes)
        XCTAssertEqual(Set(union.boosts.map(\.id)).count, 2)
        XCTAssertEqual(resolver.mergeBoosts(local: Data(), remote: local), local)
        XCTAssertEqual(resolver.mergeBoosts(local: local, remote: Data()), local)
    }

    func testRemoteInvalidFeedCSSAndPendingDeletionRejected() async throws {
        let (device, coordinator) = try device("DeviceA")
        let session = device.activeSession
        try session.feeds.subscribe(feedUrl: feed, title: "Daily", spaceId: 1)
        try session.persistFeeds()
        let boost = try session.boosts.create(name: "Style", origins: ["https://example.org"])
        try session.boosts.update(boostId: boost, customCss: "body { color: red; }")
        try session.persistBoosts()
        await sync(coordinator)
        let feedURL = cloud.appendingPathComponent("feeds-v1.json")
        let boostURL = cloud.appendingPathComponent("boosts-v1.json")
        let manifestURL = cloud.appendingPathComponent("profiles-v1.json")
        let manifest = try Data(contentsOf: manifestURL)
        var hostile = try JSONDecoder().decode(ProfilesManifest.self, from: manifest)
        hostile.pendingDeletions = [PendingProfileDeletion(id: session.id, isDefault: true)]
        try JSONEncoder().encode(hostile).write(to: manifestURL)
        await coordinator.syncNow()
        XCTAssertTrue(coordinator.state.lastError?.contains("profiles-v1.json") == true)
        try manifest.write(to: manifestURL)
        let feeds = try Data(contentsOf: feedURL)
        try Data(
            String(decoding: feeds, as: UTF8.self).replacingOccurrences(
                of: feed, with: "data:text/html,test"
            ).utf8
        ).write(to: feedURL)
        await coordinator.syncNow()
        XCTAssertTrue(coordinator.state.lastError?.contains("feeds-v1.json") == true)
        XCTAssertEqual(try Data(contentsOf: session.feedsURL), feeds)
        try feeds.write(to: feedURL)
        let boosts = try Data(contentsOf: boostURL)
        for css in [
            "@import 'https://other.example.org';", "body { background:url(https://other.example.org); }",
        ] {
            try Data(
                String(decoding: boosts, as: UTF8.self).replacingOccurrences(
                    of: "body { color: red; }", with: css
                ).utf8
            ).write(to: boostURL)
            await coordinator.syncNow()
            XCTAssertTrue(coordinator.state.lastError?.contains("boosts-v1.json") == true)
            XCTAssertEqual(try Data(contentsOf: session.boostsURL), boosts)
        }
    }

    func testPrivateTodayAndArchiveSurvivePushAndPull() async throws {
        let (a, first) = try device("DeviceA", today: false)
        let (b, second) = try device("DeviceB", today: false)
        let session = a.activeSession
        let engine = session.workspace
        let pin = try engine.addPinUrl(spaceId: 1, url: "https://pin.example.org/", title: "Saved")
        let folder = try engine.createFolder(spaceId: 1, name: "Books")
        try engine.movePinToFolder(itemId: pin, folderId: folder)
        let fav = try engine.addTemporaryItem(spaceId: 1)
        try engine.setPlacement(
            itemId: fav, placement: .favorite(profileId: 1), canonicalUrl: "https://fav.org/")
        let today = try engine.addTemporaryItem(spaceId: 1)
        try engine.setTemporaryPage(itemId: today, url: "https://private.org/", title: "Private")
        let old = try engine.addTemporaryItem(spaceId: 1)
        try engine.archiveClosedTab(itemId: old, url: "https://old.org/", title: "Old", nowSecs: 100)
        try engine.selectItem(windowId: session.windowId, itemId: today)
        try session.persistWorkspace()
        await sync(first)
        let text = try String(contentsOf: workspaceFile, encoding: .utf8)
        XCTAssertFalse(text.contains("private.org"))
        XCTAssertFalse(text.contains("old.org"))
        XCTAssertFalse(text.contains(#""placement":0"#))
        XCTAssertFalse(text.contains(#""archived""#))
        await sync(second)
        let snapshot = b.activeSession.sidebarSnapshot
        XCTAssertTrue(snapshot.temporary.isEmpty)
        XCTAssertEqual(snapshot.favorites.map(\.id), [fav])
        XCTAssertEqual(snapshot.folders.first?.items, [pin])
        try b.activeSession.workspace.createSpace(name: "Shared")
        try b.activeSession.persistWorkspace()
        await sync(second)
        await sync(first)
        XCTAssertEqual(session.sidebarSnapshot.spaces.last?.name, "Shared")
        XCTAssertEqual(session.sidebarSnapshot.temporary.map(\.id), [today])
        XCTAssertEqual(session.sidebarSnapshot.selectedItemId, today)
        XCTAssertEqual(try session.workspace.archivedTabs(nowSecs: 101).map(\.id), [old])
    }
}

extension ICloudSyncTests {
    func testCollisionThenEdit() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        await sync(first)
        await sync(second)
        let x = try a.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        let y = try b.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://y.org/", title: "Y")
        XCTAssertEqual(x, y)
        try a.activeSession.persistWorkspace()
        try b.activeSession.persistWorkspace()
        await sync(first)
        try a.activeSession.workspace.setCanonicalUrl(itemId: x, url: "https://edit.org/")
        try a.activeSession.persistWorkspace()
        await sync(second)
        await sync(first)
        await sync(second)
        for s in [a.activeSession, b.activeSession] {
            try s.refreshSnapshot()
            XCTAssertEqual(s.sidebarSnapshot.pins.first { $0.id == x }?.canonicalUrl, "https://edit.org/")
            XCTAssertEqual(
                s.sidebarSnapshot.pins.compactMap(\.canonicalUrl).sorted(),
                ["https://edit.org/", "https://y.org/"])
        }
    }

    func testMixedToday() async throws {
        let (a, first) = try device("A")
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let second = ICloudSyncCoordinator(
            registry: try ProfileRegistry(rootURL: root.appendingPathComponent("B")),
            provider: LocalFolderSyncContainerProvider(folderURL: cloud), enabled: true,
            syncTodayTabs: false, defaults: defaults)
        let x = try a.activeSession.workspace.addTemporaryItem(spaceId: 1)
        try a.activeSession.workspace.setTemporaryPage(itemId: x, url: "https://open.org/", title: "open")
        let old = try a.activeSession.workspace.addTemporaryItem(spaceId: 1)
        try a.activeSession.workspace.archiveClosedTab(
            itemId: old, url: "https://old.org/", title: "Old", nowSecs: 100)
        try a.activeSession.persistWorkspace()
        await sync(first)
        await sync(second)
        let filtered = try String(contentsOf: workspaceFile, encoding: .utf8)
        XCTAssertFalse(filtered.contains("open.org") || filtered.contains("old.org"))
        second.syncTodayTabs = true
        await sync(second)
        XCTAssertFalse(try SyncRevision.read(Data(contentsOf: workspaceFile)).filtered)
        await sync(first)
        XCTAssertEqual(try a.activeSession.workspace.archivedTabs(nowSecs: 101).map(\.id), [old])
        try a.activeSession.refreshSnapshot()
        XCTAssertEqual(a.activeSession.sidebarSnapshot.temporary.count, 1)
    }

    func testCorruptFolder() async throws {
        let (a, first) = try device("A")
        try a.activeSession.workspace.createFolder(spaceId: 1, name: "Books")
        try a.activeSession.persistWorkspace()
        await sync(first)
        let good = try String(contentsOf: workspaceFile, encoding: .utf8)
        let bad = good.replacingOccurrences(of: #""name":"Books""#, with: #""name":null"#)
        XCTAssertNotEqual(good, bad)
        let base = a.rootURL.appendingPathComponent("sync-base/myarc-workspace-v1.json")
        let prior = try Data(contentsOf: a.activeSession.workspaceURL)
        try Data(bad.utf8).write(to: workspaceFile)
        await first.syncNow()
        XCTAssertNotNil(first.state.lastError)
        try a.activeSession.refreshSnapshot()
        XCTAssertEqual(try Data(contentsOf: base), Data(good.utf8))
        XCTAssertEqual(try Data(contentsOf: a.activeSession.workspaceURL), prior)
        XCTAssertEqual(a.activeSession.sidebarSnapshot.folders.map(\.name), ["Books"])
    }

    func testFeedSpace() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        await sync(first)
        await sync(second)
        let x = try a.activeSession.workspace.createSpace(name: "A")
        let y = try b.activeSession.workspace.createSpace(name: "B")
        XCTAssertEqual(x, y)
        try a.activeSession.feeds.subscribe(feedUrl: feed, title: "A", spaceId: x)
        try b.activeSession.feeds.subscribe(feedUrl: "https://b.org/rss", title: "B", spaceId: y)
        try b.activeSession.persistFeeds()
        try b.activeSession.workspace.selectSpace(windowId: b.activeSession.windowId, spaceId: y)
        try a.activeSession.persistWorkspace()
        try a.activeSession.persistFeeds()
        try b.activeSession.persistWorkspace()
        await sync(first)
        await sync(second)
        await sync(first)
        await sync(second)
        try b.activeSession.refreshSnapshot()
        XCTAssertEqual(b.activeSession.sidebarSnapshot.currentSpace.name, "B")
        for s in [a.activeSession, b.activeSession] {
            try s.refreshSnapshot()
            let subscriptions = try s.feeds.listSubscriptions()
            XCTAssertEqual(subscriptions.count, 2)
            for sub in subscriptions {
                XCTAssertEqual(
                    s.sidebarSnapshot.spaces.first(where: { $0.id == sub.spaceId })?.name, sub.title)
            }
        }
    }

    func testUnsavedRestart() async throws {
        let (a, first) = try device("A")
        try a.activeSession.persistWorkspace()
        await sync(first)
        try a.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        await sync(first)
        XCTAssertTrue(try String(contentsOf: workspaceFile, encoding: .utf8).contains("https://x.org/"))
        let (_, restart) = try device("A")
        await sync(restart)
        XCTAssertTrue(try String(contentsOf: workspaceFile, encoding: .utf8).contains("https://x.org/"))
    }
}

extension ICloudSyncTests {
    func testOfflinePublishedBranches() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        await sync(first)
        await sync(second)
        let common = try Data(contentsOf: workspaceFile)
        try a.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        try b.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://y.org/", title: "Y")
        try a.activeSession.persistWorkspace()
        try b.activeSession.persistWorkspace()
        await sync(first)
        try common.write(to: workspaceFile)
        await sync(second)
        await sync(first)
        try a.activeSession.refreshSnapshot()
        XCTAssertEqual(a.activeSession.sidebarSnapshot.pins.map(\.title).sorted(), ["X", "Y"])
    }

    func testChangedOrigins() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        let id = try a.activeSession.boosts.create(name: "Read", origins: ["https://old.org"], nowSecs: 1)
        try a.activeSession.persistBoosts()
        await sync(first)
        await sync(second)
        try a.activeSession.boosts.update(boostId: id, nowSecs: 2, origins: ["https://new.org"])
        try a.activeSession.persistBoosts()
        await sync(first)
        await sync(second)
        XCTAssertEqual(try b.activeSession.boosts.list().boosts.map(\.name), ["Read"])
        XCTAssertEqual(try b.activeSession.boosts.list().boosts.first?.origins, ["https://new.org"])
    }
}

extension ICloudSyncTests {
    func testConflictEqualToPreviousPublishIsStillMerged() throws {
        let session = try ProfileRegistry(rootURL: root).activeSession
        let engine = session.workspace
        let resolver = SyncConflictResolver()
        let pin = try engine.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        let prior = try resolver.sharedWorkspace(Data(engine.encodeJSON().utf8), today: true)
        try engine.removeSavedItem(itemId: pin)
        try engine.addPinUrl(spaceId: 1, url: "https://y.org/", title: "Y")
        let input = SyncInput(data: Data(try engine.encodeJSON().utf8), feeds: nil)
        let current = try resolver.sharedWorkspace(input.data, today: true)
        let plan = try resolver.plan(
            .workspace, input: input, current: current, conflicts: [prior],
            history: [prior], today: true)
        let result = try WorkspaceEngine(json: utf8(plan.result.data))
        XCTAssertEqual(
            try result.sidebarSnapshot(windowId: session.windowId).pins.map(\.title).sorted(),
            ["X", "Y"])
        XCTAssertEqual(plan.conflicts, [SyncRevision.digest(prior)])
        XCTAssertThrowsError(
            try resolver.plan(
                .workspace, input: input, current: current,
                conflicts: [prior, Data()], history: [prior], today: true))
    }

    func testSaveDuringCoordinationRechecksRevision() async throws {
        let (a, first) = try device("A")
        let b = try ProfileRegistry(rootURL: root.appendingPathComponent("B"))
        let provider = PausedDownload(folder: cloud)
        let second = ICloudSyncCoordinator(registry: b, provider: provider, enabled: true)
        try a.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://remote.org/", title: "Remote")
        await sync(first)
        let task = Task { await second.syncNow() }
        for _ in 0..<500 {
            if provider.started { break }
            try await Task.sleep(for: .milliseconds(10))
        }
        XCTAssertTrue(provider.started)
        try b.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://local.org/", title: "Local")
        try b.activeSession.persistWorkspace()
        provider.release()
        await task.value
        XCTAssertNil(second.state.lastError)
        let reopened = try ProfileRegistry(rootURL: b.rootURL)
        XCTAssertEqual(
            reopened.activeSession.sidebarSnapshot.pins.map(\.title).sorted(), ["Local", "Remote"])
        await sync(first)
        XCTAssertEqual(a.activeSession.sidebarSnapshot.pins.map(\.title).sorted(), ["Local", "Remote"])
    }

    func testBackgroundStopsPresenterAndBlocksRegistrationUntilForeground() async throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let registry = try ProfileRegistry(rootURL: root.appendingPathComponent("A"))
        let provider = SimulatedAccount(root: cloud)
        let coordinator = ICloudSyncCoordinator(registry: registry, provider: provider, defaults: defaults)
        coordinator.enabled = true
        await sync(coordinator)
        XCTAssertTrue(coordinator.isPresenting)
        let file = cloud.appendingPathComponent("first/myarc-workspace-v1.json")
        let prior = try Data(contentsOf: file)
        try registry.activeSession.workspace.createSpace(name: "New")
        try registry.activeSession.persistWorkspace()
        NotificationCenter.default.post(name: UIApplication.didEnterBackgroundNotification, object: nil)
        XCTAssertFalse(coordinator.isPresenting)
        await coordinator.syncNow()
        XCTAssertFalse(coordinator.isPresenting)
        XCTAssertEqual(try Data(contentsOf: file), prior)
        NotificationCenter.default.post(name: UIApplication.willEnterForegroundNotification, object: nil)
        await sync(coordinator)
        XCTAssertTrue(coordinator.isPresenting)
        XCTAssertNotEqual(try Data(contentsOf: file), prior)
        coordinator.enabled = false
    }

    func testAccountChangeNeedsConsentDuringUseAndAtLaunch() async throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let provider = SimulatedAccount(root: cloud)
        let registry = try ProfileRegistry(rootURL: root.appendingPathComponent("A"))
        try registry.activeSession.workspace.createSpace(name: "Personal")
        var coordinator = ICloudSyncCoordinator(registry: registry, provider: provider, defaults: defaults)
        coordinator.enabled = true
        await sync(coordinator)
        provider.switchTo("second")
        await coordinator.syncNow()
        XCTAssertFalse(coordinator.enabled)
        XCTAssertFalse(coordinator.isPresenting)
        XCTAssertFalse(FileManager.default.fileExists(atPath: cloud.appendingPathComponent("second").path))
        coordinator.enabled = true
        await sync(coordinator)
        let base = registry.rootURL.appendingPathComponent("sync-base")
        XCTAssertEqual(try FileManager.default.contentsOfDirectory(atPath: base.path).count, 2)
        provider.switchTo("third")
        coordinator = ICloudSyncCoordinator(registry: registry, provider: provider, defaults: defaults)
        await coordinator.syncNow()
        XCTAssertFalse(coordinator.enabled)
        XCTAssertFalse(FileManager.default.fileExists(atPath: cloud.appendingPathComponent("third").path))
    }

    func testSwappedParentCannotRedirectReadOrReplacement() throws {
        let manager = FileManager.default
        let victim = root.appendingPathComponent("outside")
        let moved = root.appendingPathComponent("old")
        let folder = cloud.appendingPathComponent("profiles")
        let name = SyncedFileKind.workspace.filename
        try manager.createDirectory(at: victim, withIntermediateDirectories: true)
        try manager.createDirectory(at: folder, withIntermediateDirectories: true)
        let safe = Data("inside".utf8)
        let secret = Data("outside".utf8)
        try safe.write(to: folder.appendingPathComponent(name))
        try secret.write(to: victim.appendingPathComponent(name))
        let directory = try DriveDirectory(folder, createUnder: cloud)
        try manager.moveItem(at: folder, to: moved)
        try manager.createSymbolicLink(at: folder, withDestinationURL: victim)
        XCTAssertThrowsError(try DriveDirectory(folder, createUnder: cloud))
        XCTAssertThrowsError(try directory.verify())
        XCTAssertNotEqual(try? directory.read(name, limit: 128), secret)
        XCTAssertThrowsError(try directory.replace(Data(), kind: .workspace, check: {}))
        XCTAssertEqual(try Data(contentsOf: victim.appendingPathComponent(name)), secret)
    }
}

extension ICloudSyncTests {
    func testInterruptedMergeRestartsWithoutLosingOrDuplicatingEitherPin() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        await sync(first)
        await sync(second)
        try a.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        await sync(first)
        let interrupted = ICloudSyncCoordinator(
            registry: b, provider: InterruptedPublish(folder: cloud), enabled: true)
        try b.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://y.org/", title: "Y")
        await interrupted.syncNow()
        XCTAssertNotNil(interrupted.state.lastError)
        let (reopened, retry) = try device("B")
        XCTAssertEqual(reopened.activeSession.sidebarSnapshot.pins.map(\.title).sorted(), ["X", "Y"])
        await sync(retry)
        await sync(first)
        for session in [reopened.activeSession, a.activeSession] {
            try session.refreshSnapshot()
            XCTAssertEqual(session.sidebarSnapshot.pins.map(\.title).sorted(), ["X", "Y"])
        }
    }

    func testExplicitCloseInUnfilteredSnapshotStillPropagates() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        let id = try a.activeSession.workspace.addTemporaryItem(spaceId: 1)
        try a.activeSession.workspace.setTemporaryPage(itemId: id, url: "https://open.org/", title: "Open")
        await sync(first)
        await sync(second)
        XCTAssertEqual(b.activeSession.sidebarSnapshot.temporary.map(\.id), [id])
        try b.activeSession.workspace.liveTabClosed(itemId: id)
        await sync(second)
        await sync(first)
        try a.activeSession.refreshSnapshot()
        XCTAssertTrue(a.activeSession.sidebarSnapshot.temporary.isEmpty)
    }
}

extension ICloudSyncTests {
    func testOverflowRefusesToPublishOrResolveEitherBranch() throws {
        let session = try ProfileRegistry(rootURL: root).activeSession
        let resolver = SyncConflictResolver()
        func check(
            _ kind: SyncedFileKind, _ base: Data, _ local: Data, _ remote: Data,
            _ error: SyncMergeError
        ) throws {
            if kind == .workspace {
                XCTAssertThrowsError(try resolver.mergeWorkspace(base: base, local: local, remote: remote))
                {
                    XCTAssertEqual($0 as? SyncMergeError, error)
                }
            }
            let branch = try SyncRevision.publish(
                remote, current: base, integrated: [base], filtered: false)
            for (winner, conflicts) in [(branch, [Data]()), (base, [branch])] {
                XCTAssertThrowsError(
                    try resolver.plan(
                        kind, input: SyncInput(data: local, feeds: nil),
                        current: winner, conflicts: conflicts, history: [base], today: true)
                ) {
                    XCTAssertEqual($0 as? SyncMergeError, error)
                }
            }
        }
        let workspace = session.workspace
        for i in 0..<1023 {
            try workspace.addPinUrl(spaceId: 1, url: "https://example.org/\(i)", title: "Pin \(i)")
        }
        let pins = try resolver.sharedWorkspace(Data(workspace.encodeJSON().utf8), today: true)
        let other = try WorkspaceEngine(json: utf8(pins))
        try workspace.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        try other.addPinUrl(spaceId: 1, url: "https://y.org/", title: "Y")
        try check(
            .workspace, pins, Data(workspace.encodeJSON().utf8), Data(other.encodeJSON().utf8),
            .limit("items", 1024))

        let feeds = session.feeds
        for i in 0..<255 {
            try feeds.subscribe(feedUrl: "https://example.org/\(i)", title: "Feed \(i)", spaceId: 1)
        }
        let subscriptions = try feeds.encodeJSON()
        let peer = try FeedsEngine(json: subscriptions)
        try feeds.subscribe(feedUrl: "https://x.org/feed", title: "X", spaceId: 1)
        try peer.subscribe(feedUrl: "https://y.org/feed", title: "Y", spaceId: 1)
        try check(
            .feeds, Data(subscriptions.utf8), Data(feeds.encodeJSON().utf8),
            Data(peer.encodeJSON().utf8), .limit("subscriptions", 256))
    }

    func testConflictingSpaceOwnershipDefersFeedSync() throws {
        let session = try ProfileRegistry(rootURL: root).activeSession
        let resolver = SyncConflictResolver()
        let base = try resolver.sharedWorkspace(Data(session.workspace.encodeJSON().utf8), today: true)
        let other = try WorkspaceEngine(json: utf8(base))
        let a = try session.workspace.createSpace(name: "A")
        XCTAssertEqual(try other.createSpace(name: "B"), a)
        try session.feeds.subscribe(feedUrl: feed, title: "A", spaceId: a)
        let input = try SyncInput(
            data: Data(session.workspace.encodeJSON().utf8),
            feeds: Data(session.feeds.encodeJSON().utf8))
        let current = try resolver.sharedWorkspace(input.data, today: true)
        let conflict = Data(try other.encodeJSON().utf8)
        XCTAssertThrowsError(
            try resolver.plan(
                .workspace, input: input, current: current,
                conflicts: [conflict], history: [base], today: true)
        ) {
            XCTAssertEqual($0 as? SyncMergeError, .ambiguousSpace)
        }
    }

    func testStagedReceiptBeforeAndAfterLocalRename() async throws {
        let (a, first) = try device("A")
        let (b, second) = try device("B")
        await sync(first)
        await sync(second)
        try a.activeSession.workspace.addPinUrl(spaceId: 1, url: "https://x.org/", title: "X")
        await sync(first)
        let session = b.activeSession
        try session.workspace.addPinUrl(spaceId: 1, url: "https://y.org/", title: "Y")
        let local = Data(try session.workspace.encodeJSON().utf8)
        try AtomicFileStore.writeAtomically(local, to: session.workspaceURL)
        let base = b.rootURL.appendingPathComponent("sync-base/myarc-workspace-v1.json")
        let file = DriveFile(
            provider: LocalFolderSyncContainerProvider(folderURL: cloud), account: "local",
            presenter: nil, root: cloud, record: session.record, kind: .workspace, today: true,
            passive: false, token: Progress(totalUnitCount: 1), baseURL: base,
            localURL: session.workspaceURL)
        let input = SyncInput(data: local, feeds: nil)
        let plan = try await Task.detached { try file.prepare(input) }.value
        XCTAssertTrue(FileManager.default.fileExists(atPath: base.appendingPathExtension("install").path))
        // Before rename: the receipt alone cannot prove X is installed.
        let retry = try await Task.detached { try file.prepare(input) }.value
        XCTAssertEqual(retry.result, plan.result)
        try session.installForSync(.workspace, from: input, to: retry.result)
        // After rename, before commit: X must not be allocated a second time.
        let (reopened, restart) = try device("B")
        await sync(restart)
        XCTAssertEqual(reopened.activeSession.sidebarSnapshot.pins.map(\.title).sorted(), ["X", "Y"])
        XCTAssertFalse(FileManager.default.fileExists(atPath: base.appendingPathExtension("install").path))
    }

    func testResolvedBoostCreationConflictKeepsBothOnPeerPull() throws {
        let resolver = SyncConflictResolver()
        let base = Data(try BoostsEngine().encodeJSON().utf8)
        let currentEngine = try BoostsEngine(json: utf8(base))
        let currentID = try currentEngine.create(
            name: "Published", origins: ["https://published.example.org"], nowSecs: 5)
        let current = try SyncRevision.publish(
            Data(try currentEngine.encodeJSON().utf8), current: base,
            integrated: [base], filtered: false)
        let conflictEngine = try BoostsEngine(json: utf8(base))
        let conflictID = try conflictEngine.create(
            name: "Conflict", origins: ["https://conflict.example.org"], nowSecs: 3)
        XCTAssertEqual(conflictID, currentID)
        let conflict = try SyncRevision.publish(
            Data(try conflictEngine.encodeJSON().utf8), current: base,
            integrated: [base], filtered: false)

        let resolved = try resolver.plan(
            .boosts, input: SyncInput(data: base, feeds: nil), current: current,
            conflicts: [conflict], history: [base], today: true)
        let resolvedList = try BoostsEngine(json: utf8(resolved.result.data)).list().boosts
        XCTAssertEqual(resolvedList.first { $0.id == currentID }?.name, "Published")
        XCTAssertEqual(resolvedList.map(\.name).sorted(), ["Conflict", "Published"])
        XCTAssertEqual(Set(resolvedList.map(\.id)).count, 2)

        let peer = try resolver.plan(
            .boosts, input: SyncInput(data: current, feeds: nil), current: resolved.publish,
            conflicts: [], history: [current], today: true)
        let peerList = try BoostsEngine(json: utf8(peer.result.data)).list().boosts
        XCTAssertEqual(peerList.map(\.name).sorted(), ["Conflict", "Published"])
        XCTAssertEqual(peerList.first { $0.id == currentID }?.name, "Published")
        XCTAssertEqual(Set(peerList.map(\.id)).count, 2)
        XCTAssertEqual(
            Set(peerList.flatMap(\.origins)), ["https://published.example.org", "https://conflict.example.org"])
    }

    func testBoostConflictUsesInheritedIDEvenAfterOriginChange() throws {
        let engine = try BoostsEngine()
        let id = try engine.create(name: "Style", origins: ["https://old.org"], nowSecs: 1)
        let base = Data(try engine.encodeJSON().utf8)
        func branch(_ origin: String, _ time: UInt64) throws -> Data {
            let edit = try BoostsEngine(json: utf8(base))
            try edit.update(boostId: id, nowSecs: time, origins: [origin])
            return try SyncRevision.publish(
                Data(edit.encodeJSON().utf8), current: base,
                integrated: [base], filtered: false)
        }
        let current = try branch("https://first.org", 2)
        let conflict = try branch("https://latest.org", 3)
        let plan = try SyncConflictResolver().plan(
            .boosts, input: SyncInput(data: base, feeds: nil),
            current: current, conflicts: [conflict], history: [base], today: true)
        let boosts = try BoostsEngine(json: utf8(plan.result.data)).list().boosts
        XCTAssertEqual(boosts.map(\.id), [id])
        XCTAssertEqual(boosts.first?.origins, ["https://latest.org"])
    }
}
