import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import MyArcWebEngine
import SwiftUI
import WebKit
import XCTest

@MainActor
final class SidebarShellTests: XCTestCase {
    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    func testToggleClearsPeek() throws {
        let model = try makeModel()
        model.toggleSidebar()
        XCTAssertFalse(model.isSidebarVisible)
        model.isSidebarPeeking = true
        model.toggleSidebar()
        XCTAssertTrue(model.isSidebarVisible)
        XCTAssertFalse(model.isSidebarPeeking)
    }

    func testOpenPersistsSelectionAndHydrates() throws {
        let model = try makeModel()
        let url = try XCTUnwrap(URL(string: "https://myarc.dev"))
        model.openURLInNewTab(url)
        let item = try XCTUnwrap(model.selectedItem)
        XCTAssertEqual(item.placement, .temporary(spaceId: model.snapshot.currentSpace.id))
        XCTAssertEqual(model.activeTabController?.itemId, item.id)
        XCTAssertEqual(model.activeTabController?.presentation.isLive, true)
        let restored = try ProfileRegistry(rootURL: model.registry.rootURL).activeSession.sidebarSnapshot
        XCTAssertEqual(restored.selectedItemId, item.id)
        XCTAssertEqual(restored.temporary.first { $0.id == item.id }?.canonicalUrl, url.absoluteString)
    }

    func testCloseAndUndo() throws {
        let model = try makeModel()
        let url = try XCTUnwrap(URL(string: "https://myarc.dev"))
        model.openURLInNewTab(url)
        let id = try XCTUnwrap(model.selectedItem?.id)
        model.closeItem(id)
        XCTAssertFalse(model.snapshot.temporary.contains { $0.id == id })
        XCTAssertFalse(model.webPool.isTabLive(itemId: id, profileID: model.activeSession.id))
        model.undoCloseTab()
        let restored = try XCTUnwrap(model.selectedItem?.canonicalUrl.flatMap(URL.init(string:)))
        XCTAssertTrue(WebTabController.urlsMatchCanonical(live: restored, canonical: url))
        XCTAssertNotNil(model.activeTabController)
        XCTAssertEqual(model.activeTabController?.itemId, model.selectedItem?.id)
    }

    func testResolveUserInput() {
        func resolve(_ input: String) -> String? {
            BrowserViewModel.resolveUserInput(input, searchTemplate: "https://example.org/?q=%s")?.absoluteString
        }
        XCTAssertEqual(resolve("myarc.dev"), "https://myarc.dev")
        XCTAssertEqual(resolve("http://myarc.dev/path"), "http://myarc.dev/path")
        XCTAssertEqual(resolve("swift ui"), "https://example.org/?q=swift%20ui")
        XCTAssertEqual(resolve("a & b"), "https://example.org/?q=a%20%26%20b")
        for query in ["site:github.com myarc", "define:swift", "error: cannot find type", "...",
            ".foo", "a..b", "foo."]
        {
            let result = resolve(query).flatMap { URLComponents(string: $0) }
            XCTAssertEqual(result?.host, "example.org", query)
            XCTAssertEqual(result?.queryItems?.first?.value, query)
        }
        for input in ["javascript:alert(1)", "JaVaScRiPt: alert(1)", "data:text/html,test",
            "java\nscript:alert(1)", "data : foo", "DATA:text/html, hello", "vbscript: foo", "file:///tmp/a b", "blob: foo", "about: blank",
            "http: bad", "https://", "ftp://example.org", "mailto:a@example.org", "https://..."]
        {
            XCTAssertNil(resolve(input), input)
        }
    }

    func testProfileSwitchKeepsTabsSeparate() throws {
        let model = try makeModel()
        let first = model.activeSession
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://myarc.dev")))
        let tab = try XCTUnwrap(model.activeTabController)
        let second = try model.registry.createProfile(name: "Work")
        model.switchSpace(to: second.sidebarSnapshot.currentSpace.id, in: second.id)
        XCTAssertNil(model.activeTabController)
        XCTAssertTrue(model.webPool.visibleTabKeys.isEmpty)
        model.switchSpace(to: first.sidebarSnapshot.currentSpace.id, in: first.id)
        XCTAssertTrue(model.activeTabController === tab)
    }

    func testProfileChangesReachShell() throws {
        let model = try makeModel()
        var notified = false
        let observation = model.objectWillChange.sink { notified = true }
        defer { observation.cancel() }
        try model.registry.renameProfile(model.activeSession.id, to: "Renamed")
        XCTAssertTrue(notified)
    }

    func testCollapsedPanelKeepsExpandedWidth() throws {
        let model = try makeModel()
        model.toggleSidebar()
        let panel = UIHostingController(rootView: SidebarPanel().environmentObject(model))
        XCTAssertEqual(panel.sizeThatFits(in: CGSize(width: 0, height: 768)).width, 256)
    }

    func testRootLayout() async throws {
        let model = try makeModel()
        func root(_ size: UserInterfaceSizeClass) -> some View {
            BrowserRootView(viewModel: model)
                .environment(\.horizontalSizeClass, size)
                .transaction { $0.disablesAnimations = true }
        }
        let host = UIHostingController(rootView: root(.regular))
        let scene = try XCTUnwrap(UIApplication.shared.connectedScenes.first as? UIWindowScene)
        let window = UIWindow(windowScene: scene)
        host.safeAreaRegions = []
        window.rootViewController = host
        window.isHidden = false
        defer { window.isHidden = true }
        func layout() async {
            await Task.yield()
            window.layoutIfNeeded()
            host.view.setNeedsLayout()
            host.view.layoutIfNeeded()
            XCTAssertFalse(host.view.hasAmbiguousLayout)
        }
        await layout()
        let dockedWidth = host.view.bounds.width - 256 - 12
        let expandedWidth = host.view.bounds.width - 20
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://myarc.dev")))
        let page = try XCTUnwrap(model.activeTabController?.webView)
        await layout()
        XCTAssertEqual(page.bounds.width, dockedWidth)
        model.toggleSidebar()
        await layout()
        XCTAssertEqual(page.bounds.width, expandedWidth)
        model.isSidebarPeeking = true
        await layout()
        XCTAssertEqual(page.bounds.width, expandedWidth)

        model.toggleSidebar()
        await layout()
        host.rootView = root(.compact)
        await layout()
        XCTAssertFalse(model.isSidebarVisible)
        XCTAssertFalse(model.isSidebarPeeking)
        XCTAssertEqual(page.bounds.width, expandedWidth)
        model.toggleSidebar()
        await layout()
        XCTAssertTrue(model.isSidebarVisible)
        XCTAssertEqual(page.bounds.width, expandedWidth)

        let container = try XCTUnwrap(page.superview)
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://example.org")))
        await layout()
        XCTAssertNil(page.superview)
        XCTAssertTrue(model.activeTabController?.webView.superview === container)
    }
}
