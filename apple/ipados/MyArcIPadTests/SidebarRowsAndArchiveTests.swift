import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import MyArcWebEngine
import XCTest

@MainActor
final class SidebarRowsAndArchiveTests: XCTestCase {
    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    func testFoldersComeBeforeUngroupedPinsAndPinsBeforeToday() throws {
        let model = try makeModel()
        let workspace = model.activeSession.workspace
        let spaceId = model.snapshot.currentSpace.id

        let outer = try workspace.createFolder(spaceId: spaceId, name: "Outer")
        let inner = try workspace.createFolder(spaceId: spaceId, parentId: outer, name: "Inner")
        let outerPin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://outer.example/", title: "Outer Pin")
        let innerPin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://inner.example/", title: "Inner Pin")
        let loosePin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://loose.example/", title: "Loose Pin")
        try workspace.movePinToFolder(itemId: outerPin, folderId: outer)
        try workspace.movePinToFolder(itemId: innerPin, folderId: inner)
        let today = try workspace.addTemporaryItem(spaceId: spaceId)
        _ = try workspace.setTemporaryPage(
            itemId: today, url: "https://today.example/", title: "Today Tab")
        try model.activeSession.refreshSnapshot()

        let nodes = SidebarTreeBuilder.build(from: model.snapshot)
        let outerFolder = nodes.firstIndex {
            if case .folder(let folder, let depth) = $0 {
                return folder.id == outer && depth == 0
            }
            return false
        }
        let innerFolder = nodes.firstIndex {
            if case .folder(let folder, let depth) = $0 {
                return folder.id == inner && depth == 1
            }
            return false
        }
        let outerPinIndex = nodes.firstIndex {
            if case .pin(let item, let depth, _) = $0 {
                return item.id == outerPin && depth == 1
            }
            return false
        }
        let innerPinIndex = nodes.firstIndex {
            if case .pin(let item, let depth, _) = $0 {
                return item.id == innerPin && depth == 2
            }
            return false
        }
        let loosePinIndex = nodes.firstIndex {
            if case .pin(let item, let depth, let folderId) = $0 {
                return item.id == loosePin && depth == 0 && folderId == nil
            }
            return false
        }
        let todayIndex = nodes.firstIndex {
            if case .today(let item) = $0 { return item.id == today }
            return false
        }

        let outerFolderIndex = try XCTUnwrap(outerFolder)
        let innerFolderIndex = try XCTUnwrap(innerFolder)
        let outerPinRow = try XCTUnwrap(outerPinIndex)
        let innerPinRow = try XCTUnwrap(innerPinIndex)
        let loosePinRow = try XCTUnwrap(loosePinIndex)
        let todayRow = try XCTUnwrap(todayIndex)

        XCTAssertLessThan(outerFolderIndex, innerFolderIndex)
        XCTAssertLessThan(innerFolderIndex, innerPinRow)
        XCTAssertLessThan(innerPinRow, outerPinRow)
        XCTAssertLessThan(outerPinRow, loosePinRow)
        XCTAssertLessThan(loosePinRow, todayRow)
    }

    func testClosedFolderShowsOnlyItsSelectedDescendantPin() throws {
        let model = try makeModel()
        let workspace = model.activeSession.workspace
        let spaceId = model.snapshot.currentSpace.id

        let outer = try workspace.createFolder(spaceId: spaceId, name: "Outer")
        let inner = try workspace.createFolder(spaceId: spaceId, parentId: outer, name: "Inner")
        let outerPin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://outer.example/", title: "Outer")
        let selectedPin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://selected.example/", title: "Selected")
        let hiddenPin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://hidden.example/", title: "Hidden")
        try workspace.movePinToFolder(itemId: outerPin, folderId: outer)
        try workspace.movePinToFolder(itemId: selectedPin, folderId: inner)
        try workspace.movePinToFolder(itemId: hiddenPin, folderId: inner)
        try workspace.setFolderOpen(folderId: outer, open: false)
        model.selectItem(selectedPin)

        let nodes = SidebarTreeBuilder.pinnedNodes(from: model.snapshot)
        let folderIds = nodes.compactMap { node -> UInt64? in
            if case .folder(let folder, _) = node { return folder.id }
            return nil
        }
        let pinIds = nodes.compactMap { node -> UInt64? in
            if case .pin(let item, _, _) = node { return item.id }
            return nil
        }
        XCTAssertEqual(folderIds, [outer])
        XCTAssertEqual(pinIds, [selectedPin])
        XCTAssertTrue(nodes.contains {
            if case .folder(let folder, let depth) = $0 {
                return folder.id == outer && !folder.open && depth == 0
            }
            return false
        })
        XCTAssertTrue(nodes.contains {
            if case .pin(let item, let depth, _) = $0 {
                return item.id == selectedPin && depth == 1
            }
            return false
        })

        let today = try workspace.addTemporaryItem(spaceId: spaceId)
        model.selectItem(today)
        let unselectedNodes = SidebarTreeBuilder.pinnedNodes(from: model.snapshot)
        XCTAssertFalse(unselectedNodes.contains {
            if case .pin = $0 { return true }
            return false
        })
    }

    func testDropTodayIntoFolderAndPinBackToToday() throws {
        let model = try makeModel()
        let url = try XCTUnwrap(URL(string: "https://drop.example/path"))
        model.openURLInNewTab(url)
        let itemId = try XCTUnwrap(model.snapshot.temporary.first?.id)
        let folder = try model.activeSession.workspace.createFolder(
            spaceId: model.snapshot.currentSpace.id, name: "Drop")
        try model.activeSession.refreshSnapshot()

        XCTAssertTrue(
            model.handleSidebarDrop(
                payload: SidebarDragPayload.item(itemId).encoded, target: .folder(folder)))

        let pinnedSnapshot = model.snapshot
        XCTAssertTrue(
            pinnedSnapshot.folders.first(where: { $0.id == folder })?.items.contains(itemId)
                == true)
        XCTAssertTrue(pinnedSnapshot.pins.contains { $0.id == itemId })
        XCTAssertFalse(pinnedSnapshot.temporary.contains { $0.id == itemId })
        XCTAssertEqual(
            pinnedSnapshot.pins.first(where: { $0.id == itemId })?.canonicalUrl,
            url.absoluteString)

        XCTAssertTrue(
            model.handleSidebarDrop(payload: "myarc-item:\(itemId)", target: .today(nil)))

        let todaySnapshot = model.snapshot
        XCTAssertTrue(todaySnapshot.temporary.contains { $0.id == itemId })
        XCTAssertFalse(todaySnapshot.pins.contains { $0.id == itemId })
        XCTAssertFalse(
            todaySnapshot.folders.first(where: { $0.id == folder })?.items.contains(itemId)
                == true)
        XCTAssertEqual(
            todaySnapshot.temporary.first(where: { $0.id == itemId })?.canonicalUrl,
            url.absoluteString)
    }

    func testUnsavePinToTodayPreservesURLAndTitle() throws {
        let model = try makeModel()
        let workspace = model.activeSession.workspace
        let spaceId = model.snapshot.currentSpace.id
        let url = "https://unsave.example/page"
        let pinId = try workspace.addPinUrl(
            spaceId: spaceId, url: url, title: "Saved Title", name: "Custom Name")
        try model.activeSession.refreshSnapshot()
        let live = try XCTUnwrap(model.webPool.liveTab(for: pinId, in: model.activeSession))
        XCTAssertEqual(live.placement, .pin(spaceId: spaceId))
        let pin = try XCTUnwrap(model.snapshot.pins.first { $0.id == pinId })

        model.unsavePinToToday(pin)

        let today = try XCTUnwrap(model.snapshot.temporary.first { $0.id == pinId })
        XCTAssertEqual(today.placement, .temporary(spaceId: spaceId))
        XCTAssertEqual(today.canonicalUrl, url)
        XCTAssertEqual(today.title, "Saved Title")
        XCTAssertEqual(live.placement, .temporary(spaceId: spaceId))
    }

    func testClearClosesOrdinaryTodayTabsButKeepsAudibleAndSaved() throws {
        let model = try makeModel()
        let workspace = model.activeSession.workspace
        let spaceId = model.snapshot.currentSpace.id

        let stale = try workspace.addTemporaryItem(spaceId: spaceId)
        _ = try workspace.setTemporaryPage(
            itemId: stale, url: "https://stale.example/", title: "Stale")
        let audible = try workspace.addTemporaryItem(spaceId: spaceId)
        _ = try workspace.setTemporaryPage(
            itemId: audible, url: "https://audio.example/", title: "Audio")
        let pin = try workspace.addPinUrl(
            spaceId: spaceId, url: "https://pin.example/", title: "Pin")
        let favorite = try workspace.addTemporaryItem(spaceId: spaceId)
        _ = try workspace.setTemporaryPage(
            itemId: favorite, url: "https://favorite.example/", title: "Favorite")
        let profileId = model.snapshot.currentSpace.profileId
        try workspace.setPlacement(
            itemId: favorite, placement: .favorite(profileId: profileId),
            canonicalUrl: "https://favorite.example/")
        try workspace.selectItem(windowId: model.windowId, itemId: audible)
        try model.activeSession.refreshSnapshot()

        let liveAudible = try XCTUnwrap(model.webPool.liveTab(for: audible, in: model.activeSession))
        liveAudible.setAudible(true)

        model.clearUnpinned()

        XCTAssertFalse(model.snapshot.temporary.contains { $0.id == stale })
        XCTAssertTrue(model.snapshot.temporary.contains { $0.id == audible })
        XCTAssertTrue(model.snapshot.pins.contains { $0.id == pin })
        XCTAssertTrue(model.snapshot.favorites.contains { $0.id == favorite })
        XCTAssertTrue(model.webPool.isTabLive(itemId: audible, profileID: model.activeSession.id))
    }

    func testAutoArchiveSchedulerArchivesExpiredTodayTabOnly() throws {
        let model = try makeModel()
        let spaceId = model.snapshot.currentSpace.id

        let expiredURL = try XCTUnwrap(URL(string: "https://expired.example/"))
        model.openURLInNewTab(expiredURL)
        let expiredId = try XCTUnwrap(
            model.snapshot.temporary.first {
                $0.canonicalUrl == expiredURL.absoluteString
            }?.id)

        let audibleURL = try XCTUnwrap(URL(string: "https://audible.example/"))
        model.openURLInNewTab(audibleURL)
        let audibleId = try XCTUnwrap(
            model.snapshot.temporary.first {
                $0.canonicalUrl == audibleURL.absoluteString
            }?.id)
        let audibleTab = try XCTUnwrap(model.webPool.liveTab(for: audibleId, in: model.activeSession))
        audibleTab.setAudible(true)

        let pin = try model.activeSession.workspace.addPinUrl(
            spaceId: spaceId, url: "https://pin.example/", title: "Pin")
        try model.activeSession.refreshSnapshot()

        let keptURL = try XCTUnwrap(URL(string: "https://kept.example/"))
        model.openURLInNewTab(keptURL)
        let keptId = try XCTUnwrap(model.snapshot.selectedItemId)
        XCTAssertEqual(
            model.snapshot.temporary.first { $0.id == keptId }?.canonicalUrl,
            keptURL.absoluteString)

        let scheduler = AutoArchiveScheduler(model: model)
        scheduler.runPass(elapsedSecs: 0)
        for _ in 0..<73 {
            scheduler.runPass(elapsedSecs: 600)
        }

        XCTAssertFalse(model.snapshot.temporary.contains { $0.id == expiredId })
        XCTAssertTrue(model.snapshot.temporary.contains { $0.id == audibleId })
        XCTAssertTrue(model.snapshot.temporary.contains { $0.id == keptId })
        XCTAssertTrue(model.snapshot.pins.contains { $0.id == pin })
        XCTAssertFalse(model.webPool.isTabLive(itemId: expiredId, profileID: model.activeSession.id))
        XCTAssertTrue(model.webPool.isTabLive(itemId: audibleId, profileID: model.activeSession.id))
        XCTAssertTrue(model.webPool.isTabLive(itemId: keptId, profileID: model.activeSession.id))

        let archived = try model.activeSession.workspace.archivedTabs(
            nowSecs: UInt64(Date().timeIntervalSince1970))
        XCTAssertTrue(archived.contains { $0.url == expiredURL.absoluteString })
    }
}
