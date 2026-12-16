import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import MyArcWebEngine
import XCTest

@MainActor
final class LibraryAndImportTests: XCTestCase {
    private let syntheticArcSidebar = """
        {"sidebar":{"containers":[{"global":{}},{
          "topAppsContainerIDs":[{"default":{}},"fav-main"],
          "spaces":["space-work",{
            "id":"space-work","title":"Work","profile":{"default":{}},
            "containerIDs":["pinned","work-pinned"]
          }],
          "items":[
            "fav-main",{"id":"fav-main","childrenIds":["fav-mail"],"data":{"itemContainer":{}}},
            "fav-mail",{"id":"fav-mail","parentID":"fav-main","childrenIds":[],
              "data":{"tab":{"savedURL":"https://mail.example.test/","savedTitle":"Mail"}}},
            "work-pinned",{"id":"work-pinned","childrenIds":["work-docs","work-folder"],
              "data":{"itemContainer":{}}},
            "work-docs",{"id":"work-docs","parentID":"work-pinned","childrenIds":[],
              "data":{"tab":{"savedURL":"https://docs.example.test/","savedTitle":"Docs"}}},
            "work-folder",{"id":"work-folder","parentID":"work-pinned","title":"Reading",
              "childrenIds":["work-paper"],"data":{"list":{}}},
            "work-paper",{"id":"work-paper","parentID":"work-folder","childrenIds":[],
              "data":{"tab":{"savedURL":"https://paper.example.test/","savedTitle":"Paper"}}}
          ]
        }]}}
        """

    private func makeRoot() -> URL {
        let root = FileManager.default.temporaryDirectory
            .appendingPathComponent("myarc-t019-\(UUID().uuidString)", isDirectory: true)
        addTeardownBlock { try? FileManager.default.removeItem(at: root) }
        return root
    }

    private func makeModel() throws -> BrowserViewModel {
        try BrowserViewModel(registry: ProfileRegistry(rootURL: makeRoot()))
    }

    private func archive(
        _ workspace: WorkspaceEngine, spaceId: UInt64, url: String, title: String, at nowSecs: UInt64
    ) throws {
        let itemId = try workspace.addTemporaryItem(spaceId: spaceId)
        _ = try workspace.setTemporaryPage(itemId: itemId, url: url, title: title)
        XCTAssertTrue(
            try workspace.archiveClosedTab(
                itemId: itemId, url: url, title: title, nowSecs: nowSecs))
    }

    private func pins(in spaceId: UInt64, snapshot: SidebarSnapshotDTO) -> [ItemDTO] {
        snapshot.spacePins.filter { item in
            if case .pin(let owner) = item.placement { return owner == spaceId }
            return false
        }
    }

    func testArcSidebarPreviewApplyAndReimportIsIdempotent() throws {
        let registry = try ProfileRegistry(rootURL: makeRoot())
        let session = registry.activeSession
        let data = Data(syntheticArcSidebar.utf8)

        let preview = try ImportEngine.preview(data, in: session.workspace)
        XCTAssertFalse(preview.isNoop)
        XCTAssertEqual(preview.newFavoriteCount, 1)
        XCTAssertEqual(preview.newSpaceCount, 1)
        XCTAssertEqual(preview.newFolderCount, 1)
        XCTAssertEqual(preview.newPinCount, 2)
        XCTAssertEqual(preview.newFavorites.map(\.url), ["https://mail.example.test/"])

        let applied = try ImportEngine.apply(data, to: session.workspace, isNewProfile: false)
        XCTAssertEqual(applied.newFavoriteCount, preview.newFavoriteCount)
        XCTAssertEqual(applied.newSpaceCount, preview.newSpaceCount)
        XCTAssertEqual(applied.newFolderCount, preview.newFolderCount)
        XCTAssertEqual(applied.newPinCount, preview.newPinCount)
        try session.refreshSnapshot()
        try session.persistWorkspace()

        let initialSnapshot = session.sidebarSnapshot
        let work = try XCTUnwrap(initialSnapshot.spaces.first { $0.name == "Work" })
        XCTAssertEqual(initialSnapshot.favorites.map(\.canonicalUrl), ["https://mail.example.test/"])
        try session.workspace.selectSpace(windowId: session.windowId, spaceId: work.id)
        try session.refreshSnapshot()
        let snapshot = session.sidebarSnapshot
        XCTAssertTrue(snapshot.folders.contains { $0.name == "Reading" })
        let workPins = pins(in: work.id, snapshot: snapshot)
        XCTAssertEqual(
            Set(workPins.compactMap(\.canonicalUrl)),
            Set(["https://docs.example.test/", "https://paper.example.test/"]))
        XCTAssertFalse(
            workPins.contains { $0.canonicalUrl == "https://mail.example.test/" },
            "Favorites must stay Favorites instead of becoming Pins")

        let before = try session.workspace.encodeJSON()
        let secondPreview = try ImportEngine.preview(data, in: session.workspace)
        XCTAssertTrue(secondPreview.isNoop)
        XCTAssertEqual(secondPreview.keptFavoriteCount, 1)
        let second = try ImportEngine.apply(data, to: session.workspace, isNewProfile: false)
        XCTAssertTrue(second.isNoop)
        XCTAssertEqual(try session.workspace.encodeJSON(), before)
    }

    func testArcImportIntoNewProfileCreatesAndSelectsProfile() async throws {
        let model = try makeModel()
        let data = Data(syntheticArcSidebar.utf8)
        let result = try await model.importArcSidebar(data, intoNewProfile: true)
        XCTAssertEqual(result.newSpaceCount, 1)
        XCTAssertEqual(model.registry.profiles.count, 2)
        XCTAssertEqual(model.activeSession.record.name, "Arc Import")
        XCTAssertTrue(model.snapshot.spaces.contains { $0.name == "Work" })
        XCTAssertEqual(model.snapshot.favorites.map(\.canonicalUrl), ["https://mail.example.test/"])
    }

    func testArchivedTabsGroupByDateAndSearchByHostAndSpaceName() throws {
        let model = try makeModel()
        let workspace = model.activeSession.workspace
        let defaultSpace = model.snapshot.currentSpace.id
        let workSpace = try XCTUnwrap(model.createSpace(name: "Work"))
        model.switchSpace(to: defaultSpace)

        let now: UInt64 = 1_800_000_000
        let day: UInt64 = 86_400
        try archive(
            workspace, spaceId: defaultSpace, url: "https://docs.example.test/",
            title: "Today Docs", at: now)
        try archive(
            workspace, spaceId: workSpace, url: "https://mail.work.test/",
            title: "Work Mail", at: now - day)
        try archive(
            workspace, spaceId: defaultSpace, url: "https://news.example.test/",
            title: "Weekly News", at: now - 3 * day)
        try archive(
            workspace, spaceId: workSpace, url: "https://paper.example.test/",
            title: "Old Paper", at: now - 10 * day)
        try model.activeSession.refreshSnapshot()

        let tabs = try workspace.archivedTabs(nowSecs: now)
        let groups = ArchivedTabsOrganizer.grouped(tabs, nowSecs: now)
        XCTAssertEqual(groups.map(\.bucket), [.today, .yesterday, .thisWeek, .earlier])
        XCTAssertEqual(groups.map { $0.tabs.map(\.title) }, [
            ["Today Docs"], ["Work Mail"], ["Weekly News"], ["Old Paper"],
        ])

        let spaces = Dictionary(
            uniqueKeysWithValues: model.snapshot.spaces.map { ($0.id, $0.name) })
        XCTAssertEqual(
            ArchivedTabsOrganizer.filter(tabs, query: "mail.work", spaceNames: spaces)
                .map(\.title),
            ["Work Mail"])
        XCTAssertEqual(
            ArchivedTabsOrganizer.filter(tabs, query: "work", spaceNames: spaces)
                .map(\.title),
            ["Work Mail", "Old Paper"])
        XCTAssertEqual(
            ArchivedTabsOrganizer.filter(tabs, query: "weekly", spaceNames: spaces)
                .map(\.title),
            ["Weekly News"])
    }

    func testReopeningArchivedTabRemovesItAndOpensTodayTabInOwningSpace() throws {
        let model = try makeModel()
        let workspace = model.activeSession.workspace
        let defaultSpace = model.snapshot.currentSpace.id
        let workSpace = try XCTUnwrap(model.createSpace(name: "Work"))
        model.switchSpace(to: defaultSpace)

        let now = UInt64(Date().timeIntervalSince1970)
        try archive(
            workspace, spaceId: workSpace, url: "https://reopen.example.test/story",
            title: "Reopen Me", at: now)
        let archived = try XCTUnwrap(try workspace.archivedTabs(nowSecs: now).first)

        let reopenedId = try XCTUnwrap(model.reopenArchivedTab(archived))
        XCTAssertTrue(try workspace.archivedTabs(nowSecs: now).isEmpty)
        let snapshot = model.snapshot
        XCTAssertEqual(snapshot.currentSpace.id, workSpace)
        XCTAssertEqual(snapshot.selectedItemId, reopenedId)
        let item = try XCTUnwrap(snapshot.temporary.first { $0.id == reopenedId })
        XCTAssertEqual(item.canonicalUrl, "https://reopen.example.test/story")
        XCTAssertEqual(item.title, "Reopen Me")
        if case .temporary(let owner) = item.placement {
            XCTAssertEqual(owner, workSpace)
        } else {
            XCTFail("Reopened archived tab must be a Temporary item")
        }
        let key = ProfileTabKey(profileID: model.activeSession.id, itemId: reopenedId)
        XCTAssertNotNil(model.webPool.liveTabs[key])
    }

    func testChangingArchiveIntervalPersistsInWorkspaceFile() throws {
        let model = try makeModel()
        XCTAssertEqual(model.currentArchiveIntervalSeconds(), AutoArchiveInterval.hours12.rawValue)
        XCTAssertTrue(model.setArchiveInterval(seconds: AutoArchiveInterval.days7.rawValue))
        XCTAssertEqual(model.currentArchiveIntervalSeconds(), AutoArchiveInterval.days7.rawValue)

        let workspaceURL = model.activeSession.workspaceURL
        XCTAssertEqual(workspaceURL.lastPathComponent, "myarc-workspace-v1.json")
        let raw = try Data(contentsOf: workspaceURL)
        let object = try JSONSerialization.jsonObject(with: raw) as? [String: Any]
        let value = object?["archive_interval_secs"]
        let persisted = (value as? String).flatMap(UInt64.init)
            ?? (value as? NSNumber)?.uint64Value
        XCTAssertEqual(persisted, AutoArchiveInterval.days7.rawValue)

        let reloaded = try ProfileRegistry(rootURL: model.registry.rootURL)
        let reloadedModel = BrowserViewModel(registry: reloaded)
        XCTAssertEqual(
            reloadedModel.currentArchiveIntervalSeconds(), AutoArchiveInterval.days7.rawValue)
    }


    func testBoundedReaderRejectsOversizedAndSymlinkedSidebarFiles() throws {
        let root = makeRoot()
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        XCTAssertEqual(BoundedFileReader.maxSidebarBytes, 20 * 1024 * 1024)
        XCTAssertEqual(BoundedFileReader.maxOPMLBytes, 4 * 1024 * 1024)

        let oversized = root.appendingPathComponent("StorableSidebar.json")
        XCTAssertTrue(FileManager.default.createFile(atPath: oversized.path, contents: nil))
        let writer = try FileHandle(forWritingTo: oversized)
        try writer.truncate(atOffset: UInt64(BoundedFileReader.maxSidebarBytes + 1))
        try writer.close()
        XCTAssertThrowsError(
            try BoundedFileReader.read(
                from: oversized, maxBytes: BoundedFileReader.maxSidebarBytes)
        ) { error in
            XCTAssertEqual(
                error as? ArcImportError,
                .tooLarge(maxBytes: BoundedFileReader.maxSidebarBytes))
        }

        let target = root.appendingPathComponent("target.json")
        try Data("{}".utf8).write(to: target)
        let symlink = root.appendingPathComponent("StorableSidebarLink.json")
        try FileManager.default.createSymbolicLink(at: symlink, withDestinationURL: target)
        XCTAssertThrowsError(
            try BoundedFileReader.read(
                from: symlink, maxBytes: BoundedFileReader.maxSidebarBytes)
        ) { error in
            XCTAssertEqual(error as? ArcImportError, .symlink)
        }
    }

    func testSyncNowHookUsesTriggerClosure() async throws {
        let model = try makeModel()
        var triggered = false
        model.onTriggerSyncNow = { triggered = true }
        await model.triggerSyncNow()
        XCTAssertTrue(triggered)
    }
}
