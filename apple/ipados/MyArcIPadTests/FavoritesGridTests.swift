import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
@testable import MyArcWebEngine
import WebKit
import XCTest

@MainActor
private final class ResetNavigationRecorder: WebTabNavigationIntercepting {
    var requestedURLs: [URL] = []

    func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationAction: WKNavigationAction
    ) -> WKNavigationActionPolicy? {
        if let url = navigationAction.request.url {
            requestedURLs.append(url)
        }
        return .cancel
    }
}

@MainActor
final class FavoritesGridTests: XCTestCase {
    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    @discardableResult
    private func addFavorite(
        to model: BrowserViewModel, url: String, title: String
    ) throws -> ItemDTO {
        let workspace = model.activeSession.workspace
        let spaceId = model.snapshot.currentSpace.id
        let profileId = model.snapshot.currentSpace.profileId
        let id = try workspace.addTemporaryItem(spaceId: spaceId)
        _ = try workspace.setTemporaryPage(itemId: id, url: url, title: title)
        try workspace.setPlacement(
            itemId: id, placement: .favorite(profileId: profileId), canonicalUrl: url)
        try model.activeSession.refreshSnapshot()
        try model.activeSession.persistWorkspace()
        return try XCTUnwrap(model.snapshot.favorites.first { $0.id == id })
    }

    func testResolveUnreadBadgeAllModesAndTitleBadges() {
        let titleBadges: [TitleBadgeDTO] = [.count(3), .count(142), .dot, .none]

        for titleBadge in titleBadges {
            let countResult = resolveUnreadBadge(mode: .count, titleBadge: titleBadge, domUnreadCount: 0)
            let dotResult = resolveUnreadBadge(mode: .dot, titleBadge: titleBadge, domUnreadCount: 0)
            let offResult = resolveUnreadBadge(mode: .off, titleBadge: titleBadge, domUnreadCount: 0)

            XCTAssertEqual(offResult, .none)
            switch titleBadge {
            case .count(3):
                XCTAssertEqual(countResult, .count("3"))
                XCTAssertEqual(dotResult, .dot)
            case .count(142):
                XCTAssertEqual(countResult, .count("99+"))
                XCTAssertEqual(dotResult, .dot)
            case .dot:
                XCTAssertEqual(countResult, .dot)
                XCTAssertEqual(dotResult, .dot)
            case .none:
                XCTAssertEqual(countResult, .none)
                XCTAssertEqual(dotResult, .none)
            default:
                XCTFail("Unexpected title badge")
            }
        }
    }

    func testResolveUnreadBadgeHEYDomCountOverridesTitle() {
        let titleBadges: [TitleBadgeDTO] = [.count(3), .count(142), .dot, .none]
        for titleBadge in titleBadges {
            XCTAssertEqual(
                resolveUnreadBadge(mode: .count, titleBadge: titleBadge, domUnreadCount: 5),
                .count("5"))
            XCTAssertEqual(
                resolveUnreadBadge(mode: .dot, titleBadge: titleBadge, domUnreadCount: 5),
                .dot)
            XCTAssertEqual(
                resolveUnreadBadge(mode: .off, titleBadge: titleBadge, domUnreadCount: 5),
                .none)
        }
    }

    func testResolveUnreadBadgeFormattingAndDotDowncast() {
        XCTAssertEqual(
            resolveUnreadBadge(mode: .count, titleBadge: .count(142), domUnreadCount: 0),
            .count("99+"))
        XCTAssertEqual(
            resolveUnreadBadge(mode: .dot, titleBadge: .count(5), domUnreadCount: 0),
            .dot)
        XCTAssertEqual(
            resolveUnreadBadge(mode: .off, titleBadge: .count(5), domUnreadCount: 99),
            .none)
        XCTAssertEqual(
            resolveUnreadBadge(mode: .count, titleBadge: .count(0), domUnreadCount: 0),
            .none)
    }

    func testBadgeModeViaBrowserViewModelUpdatesSnapshotAndPersists() throws {
        let model = try makeModel()
        let favorite = try addFavorite(
            to: model, url: "https://mail.google.com/", title: "Inbox (3) - Gmail")

        model.setUnreadBadgeMode(favorite.id, mode: .dot)
        XCTAssertEqual(
            model.snapshot.favorites.first { $0.id == favorite.id }?.unreadBadgeMode, .dot)

        let reopened = try ProfileRegistry(rootURL: model.registry.rootURL)
        XCTAssertEqual(
            reopened.activeSession.sidebarSnapshot.favorites.first { $0.id == favorite.id }?
                .unreadBadgeMode,
            .dot)

        model.setUnreadBadgeMode(favorite.id, mode: .off)
        let reopenedAgain = try ProfileRegistry(rootURL: model.registry.rootURL)
        XCTAssertEqual(
            reopenedAgain.activeSession.sidebarSnapshot.favorites.first { $0.id == favorite.id }?
                .unreadBadgeMode,
            .off)
    }

    func testColumnCountMapping() {
        XCTAssertEqual(FavoritesGridView.columnCount(for: 0), 1)
        XCTAssertEqual(FavoritesGridView.columnCount(for: 1), 2)
        XCTAssertEqual(FavoritesGridView.columnCount(for: 2), 2)
        XCTAssertEqual(FavoritesGridView.columnCount(for: 3), 3)
        XCTAssertEqual(FavoritesGridView.columnCount(for: 4), 4)
        XCTAssertEqual(FavoritesGridView.columnCount(for: 9), 4)
    }

    func testMoveFavoriteToEnd() throws {
        let model = try makeModel()
        let a = try addFavorite(to: model, url: "https://a.example/", title: "A")
        let b = try addFavorite(to: model, url: "https://b.example/", title: "B")
        let c = try addFavorite(to: model, url: "https://c.example/", title: "C")

        model.moveItemBefore(a.id, beforeItemId: nil)
        XCTAssertEqual(model.snapshot.favorites.map(\.id), [b.id, c.id, a.id])

        let reopened = try ProfileRegistry(rootURL: model.registry.rootURL)
        XCTAssertEqual(
            reopened.activeSession.sidebarSnapshot.favorites.map(\.id), [b.id, c.id, a.id])
    }

    func testResetFavoriteToCanonicalAfterNavigatingAway() async throws {
        let model = try makeModel()
        let favorite = try addFavorite(
            to: model, url: "https://mail.google.com/", title: "Inbox - Gmail")
        model.selectItem(favorite.id)
        let tab = try XCTUnwrap(model.activeTabController)

        let awayURL = try XCTUnwrap(URL(string: "https://mail.google.com/mail/u/0/#sent"))
        tab.loadHTMLString("<title>Sent Mail - Gmail</title>", baseURL: awayURL)
        var settled = false
        for _ in 0..<150 {
            if tab.presentation.currentURL == awayURL, tab.presentation.navigatedAwayFromCanonical {
                settled = true
                break
            }
            try await Task.sleep(for: .milliseconds(20))
        }
        XCTAssertTrue(settled, "Expected navigatedAwayFromCanonical == true; got \(tab.presentation)")

        let canonicalURL = try XCTUnwrap(URL(string: "https://mail.google.com/"))
        let recorder = ResetNavigationRecorder()
        tab.navigationInterceptors = [recorder]
        model.resetItemToCanonical(favorite.id)
        var requestedCanonical = false
        for _ in 0..<150 {
            if recorder.requestedURLs.contains(canonicalURL) {
                requestedCanonical = true
                break
            }
            try await Task.sleep(for: .milliseconds(20))
        }
        XCTAssertTrue(requestedCanonical, "Expected canonical load request; got \(recorder.requestedURLs)")
        XCTAssertFalse(tab.presentation.navigatedAwayFromCanonical)
        XCTAssertEqual(model.snapshot.selectedItemId, favorite.id)
    }

    func testReorderFavoritesIsDeterministicAndPersisted() throws {
        let model = try makeModel()
        let a = try addFavorite(to: model, url: "https://a.example/", title: "A")
        let b = try addFavorite(to: model, url: "https://b.example/", title: "B")
        let c = try addFavorite(to: model, url: "https://c.example/", title: "C")
        XCTAssertEqual(model.snapshot.favorites.map(\.id), [a.id, b.id, c.id])

        model.moveItemBefore(c.id, beforeItemId: a.id)
        XCTAssertEqual(model.snapshot.favorites.map(\.id), [c.id, a.id, b.id])

        let reopened = try ProfileRegistry(rootURL: model.registry.rootURL)
        XCTAssertEqual(
            reopened.activeSession.sidebarSnapshot.favorites.map(\.id), [c.id, a.id, b.id])

        model.moveItemBefore(b.id, beforeItemId: c.id)
        XCTAssertEqual(model.snapshot.favorites.map(\.id), [b.id, c.id, a.id])
    }
}
