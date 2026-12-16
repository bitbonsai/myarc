import MyArcCoreFFI
import XCTest

final class MyArcCoreFFISmokeTests: XCTestCase {
    func testWorkspaceRoundTrip() throws {
        let engine = try WorkspaceEngine()
        let space = try engine.createSpace(name: "Reading", icon: .emoji("📖"))
        let window = try engine.createWindow(spaceId: space)
        let pin = try engine.addPinUrl(spaceId: space, url: "https://example.org/", title: "News")
        let folder = try engine.createFolder(spaceId: space, name: "Daily")
        try engine.movePinToFolder(itemId: pin, folderId: folder)
        let favorite = try engine.addTemporaryItem(spaceId: space)
        let profile = try engine.sidebarSnapshot(windowId: window).currentSpace.profileId
        try engine.setPlacement(
            itemId: favorite, placement: .favorite(profileId: profile), canonicalUrl: "https://example.net/")
        let left = try engine.addTemporaryItem(spaceId: space)
        let right = try engine.addTemporaryItem(spaceId: space)
        XCTAssertTrue(try engine.createSplit(leftItemId: left, rightItemId: right))
        let snapshot = try engine.sidebarSnapshot(windowId: window)
        XCTAssertEqual(snapshot.currentSpace.icon, .emoji("📖"))
        XCTAssertEqual(snapshot.favorites.map(\.id), [favorite])
        XCTAssertEqual(snapshot.folders.first?.items, [pin])
        XCTAssertEqual(snapshot.splits.first?.left, left)
        let restored = try WorkspaceEngine(json: engine.encodeJSON())
        XCTAssertEqual(try restored.sidebarSnapshot(windowId: window), snapshot)
    }

    func testThreeWayMerge() throws {
        let local = try WorkspaceEngine()
        let space = try local.createSpace(name: "Shared")
        let window = try local.createWindow(spaceId: space)
        let base = try local.encodeJSON()
        let remote = try WorkspaceEngine(json: base)
        try local.renameSpace(spaceId: space, name: "Reading")
        try remote.addPinUrl(spaceId: space, url: "https://example.org/", title: "Remote")
        let result = try WorkspaceEngine.mergeJSON(
            base: base, local: local.encodeJSON(), remote: remote.encodeJSON())
        let merged = try WorkspaceEngine(json: result.snapshotJson).sidebarSnapshot(windowId: window)
        XCTAssertEqual(merged.currentSpace.name, "Reading")
        XCTAssertEqual(merged.pins.first?.title, "Remote")
    }

    func testBadgeAndPeek() throws {
        XCTAssertEqual(try WorkspaceEngine.parseTitleBadge("Inbox (3) - Gmail"), .count(3))
        let from = SiteDTO(scheme: "https", site: "example.org")
        let to = SiteDTO(scheme: "https", site: "example.net")
        XCTAssertEqual(try WorkspaceEngine.peekRoute(source: .pinned, from: from, to: to), .peek)
        XCTAssertEqual(try WorkspaceEngine.peekRoute(source: .temporary, from: from, to: to), .currentTab)
    }

    func testFeed() throws {
        let engine = try FeedsEngine()
        let url = "https://example.org/rss"
        let rss = Data(
            """
            <rss version="2.0"><channel><title>Daily</title><link>https://example.org/</link>
            <description>News</description><item><title>First post</title>
            <link>https://example.org/1</link></item></channel></rss>
            """.utf8)
        try engine.subscribe(feedUrl: url, title: "Daily", spaceId: 1, nowSecs: 1)
        let result = try engine.parseAndRender(rss, requestUrl: url, nowSecs: 2)
        XCTAssertEqual(result.feed.kind, .rss)
        XCTAssertEqual(result.feed.items.first?.title, "First post")
        XCTAssertTrue(result.html.contains("First post"))
        let restored = try FeedsEngine(json: engine.encodeJSON())
        XCTAssertEqual(try restored.listSubscriptions().first?.feedUrl, url)
        XCTAssertEqual(try FeedsEngine.parseOPML(Data(restored.exportOPML().utf8)).first?.feedUrl, url)
    }

    func testBoost() throws {
        let engine = try BoostsEngine()
        let origin = "https://example.org"
        let id = try engine.create(name: "Reading", origins: [origin])
        let update = try engine.update(
            boostId: id, appearance: .init(font: .systemSerif), customCss: "body { color: red; }")
        XCTAssertEqual(update.boost.appearance.font, .systemSerif)
        let restored = try BoostsEngine(json: engine.encodeJSON())
        XCTAssertEqual(try restored.list().boosts.first, update.boost)
        XCTAssertTrue(try restored.compileForOrigin(origin: origin).contains("red"))
    }

    func testArcImport() throws {
        let sidebar = Data(
            """
            {"sidebar":{"containers":[{"global":{}},{
              "topAppsContainerIDs":[],
              "spaces":["s",{"id":"s","title":"Imported","profile":{"default":{}},"containerIDs":["pinned","p"]}],
              "items":["p",{"id":"p","childrenIds":["t"],"data":{"itemContainer":{}}},
                       "t",{"id":"t","parentID":"p","childrenIds":[],"data":{"tab":{"savedURL":"https://example.org/","savedTitle":"News"}}}]
            }]}}
            """.utf8)
        let workspace = try WorkspaceEngine()
        let before = try workspace.encodeJSON()
        let preview = try ImportEngine.preview(sidebar, in: workspace)
        XCTAssertEqual(preview.newPinCount, 1)
        XCTAssertEqual(try workspace.encodeJSON(), before)
        let applied = try ImportEngine.apply(sidebar, to: workspace, isNewProfile: false)
        XCTAssertEqual(applied.newPinCount, preview.newPinCount)
        XCTAssertTrue(try ImportEngine.preview(sidebar, in: workspace).isNoop)
    }

    func testCoreErrors() throws {
        XCTAssertThrowsError(try WorkspaceEngine(json: "{")) { XCTAssertTrue($0 is MyArcFFIError) }
        let workspace = try WorkspaceEngine()
        XCTAssertThrowsError(try workspace.sidebarSnapshot(windowId: .max)) {
            XCTAssertTrue($0 is MyArcFFIError)
        }
    }
}
