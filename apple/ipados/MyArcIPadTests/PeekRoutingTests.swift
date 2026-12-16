import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
@testable import MyArcWebEngine
import XCTest

@MainActor
final class PeekRoutingTests: XCTestCase {
    func testRegistrableDomainSiteKey() throws {
        XCTAssertEqual(
            RegistrableDomain.siteKey(for: try XCTUnwrap(URL(string: "https://docs.myarc.dev/guide"))),
            "myarc.dev")
        XCTAssertEqual(
            RegistrableDomain.siteKey(for: try XCTUnwrap(URL(string: "https://news.bbc.co.uk/world"))),
            "bbc.co.uk")
        XCTAssertEqual(
            RegistrableDomain.siteKey(for: try XCTUnwrap(URL(string: "http://localhost:8080/"))),
            "localhost")
        XCTAssertEqual(
            RegistrableDomain.siteKey(for: try XCTUnwrap(URL(string: "http://127.0.0.1:8080/"))),
            "127.0.0.1")
        XCTAssertEqual(
            RegistrableDomain.siteKey(for: try XCTUnwrap(URL(string: "https://a..b.com/"))),
            "")
        XCTAssertEqual(
            RegistrableDomain.siteKey(for: try XCTUnwrap(URL(string: "https://.example.com/"))),
            "")
    }

    func testCrossSiteClickFromPinOrFavoritePeekSetting() throws {
        let router = PeekNavigationRouter()
        let from = try XCTUnwrap(URL(string: "https://myarc.dev/"))
        let to = try XCTUnwrap(URL(string: "https://github.com/bitbonsai/myarc"))
        let sources: [PlacementDTO] = [.pin(spaceId: 1), .favorite(profileId: 1)]

        for source in sources {
            XCTAssertEqual(
                try router.disposition(
                    source: source, from: from, to: to,
                    settings: PeekSettingsDTO(peekEnabled: true)),
                .peek)
            XCTAssertEqual(
                try router.disposition(
                    source: source, from: from, to: to,
                    settings: PeekSettingsDTO(peekEnabled: false)),
                .newTab)
        }
    }

    func testSameSiteClickFromPinStaysInCurrentTab() throws {
        let router = PeekNavigationRouter()
        let from = try XCTUnwrap(URL(string: "https://docs.myarc.dev/"))
        let to = try XCTUnwrap(URL(string: "https://myarc.dev/"))
        XCTAssertEqual(
            try router.disposition(
                source: .pin(spaceId: 1), from: from, to: to,
                settings: PeekSettingsDTO(peekEnabled: true)),
            .currentTab)
    }

    func testShiftClickFromTemporaryPeeksAndCommandClickAlwaysNewTab() throws {
        let router = PeekNavigationRouter()
        let from = try XCTUnwrap(URL(string: "https://myarc.dev/"))
        let to = try XCTUnwrap(URL(string: "https://github.com/"))
        let source = PlacementDTO.temporary(spaceId: 1)

        XCTAssertEqual(
            try router.disposition(
                source: source, from: from, to: to, modifier: .shift,
                settings: PeekSettingsDTO(peekEnabled: true, shiftClickEnabled: true)),
            .peek)
        XCTAssertEqual(
            try router.disposition(
                source: source, from: from, to: from, modifier: .newTab,
                settings: PeekSettingsDTO(peekEnabled: true, shiftClickEnabled: true)),
            .newTab)
    }

    func testExpandPeekToTabCreatesAndSelectsTemporary() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        let model = try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
        let url = try XCTUnwrap(URL(string: "https://github.com/bitbonsai/myarc"))
        let spaceId = model.snapshot.currentSpace.id

        model.openPeek(url: url, fromItemId: 0)
        XCTAssertNotNil(model.activePeek)
        model.expandPeekToTab()

        XCTAssertNil(model.activePeek)
        let selected = try XCTUnwrap(model.selectedItem)
        XCTAssertEqual(selected.placement, .temporary(spaceId: spaceId))
        XCTAssertEqual(selected.canonicalUrl, url.absoluteString)
        XCTAssertEqual(model.snapshot.selectedItemId, selected.id)
        XCTAssertEqual(model.activeTabController?.itemId, selected.id)
    }

    func testClosingPeekRecordsURLAndCanReopen() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        let model = try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
        let url = try XCTUnwrap(URL(string: "https://github.com/bitbonsai/myarc"))

        model.openPeek(url: url, fromItemId: 0)
        model.dismissPeek()
        XCTAssertNil(model.activePeek)
        XCTAssertEqual(model.lastClosedPeekURL, url)
        model.undoCloseTab()
        XCTAssertEqual(model.activePeek?.url, url)
    }
}
