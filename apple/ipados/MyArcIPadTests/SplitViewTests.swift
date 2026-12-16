import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import MyArcWebEngine
import XCTest

@MainActor
final class SplitViewTests: XCTestCase {
    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    private func makePair(_ model: BrowserViewModel) throws -> (left: UInt64, right: UInt64) {
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://left.example/")))
        let left = try XCTUnwrap(model.selectedItem?.id)
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://right.example/")))
        let right = try XCTUnwrap(model.selectedItem?.id)
        model.selectItem(left)
        return (left, right)
    }

    func testCreateSplitPersistsAndRendersBothTabs() throws {
        let model = try makeModel()
        let (left, right) = try makePair(model)

        XCTAssertTrue(model.createSplit(with: right))

        XCTAssertEqual(model.snapshot.splits, [SplitDTO(left: left, right: right)])
        XCTAssertEqual(model.activeSplit, SplitDTO(left: left, right: right))
        XCTAssertEqual(model.snapshot.selectedItemId, left)
        XCTAssertTrue(model.webPool.isTabLive(itemId: left, profileID: model.activeSession.id))
        XCTAssertTrue(model.webPool.isTabLive(itemId: right, profileID: model.activeSession.id))
        XCTAssertEqual(
            model.webPool.visibleTabKeys,
            Set([
                ProfileTabKey(profileID: model.activeSession.id, itemId: left),
                ProfileTabKey(profileID: model.activeSession.id, itemId: right),
            ]))

        let restored = try ProfileRegistry(rootURL: model.registry.rootURL).activeSession.sidebarSnapshot
        XCTAssertEqual(restored.splits, [SplitDTO(left: left, right: right)])
    }

    func testToggleExpandFocusedSplitUsesRustExpandRatio() throws {
        let model = try makeModel()
        let (left, right) = try makePair(model)
        XCTAssertTrue(model.createSplit(with: right))
        let split = try XCTUnwrap(model.activeSplit)

        XCTAssertEqual(model.focusedSplitSide, .left)
        XCTAssertTrue(model.toggleExpandFocusedSplit())
        XCTAssertEqual(model.metrics(for: split).ratio, 0.8, accuracy: 0.0001)
        XCTAssertTrue(model.toggleExpandFocusedSplit())
        XCTAssertEqual(model.metrics(for: split).ratio, 0.5, accuracy: 0.0001)

        XCTAssertTrue(model.focusSplitPane(.right, for: split))
        XCTAssertEqual(model.focusedSplitSide, .right)
        XCTAssertTrue(model.toggleExpandFocusedSplit())
        XCTAssertEqual(model.metrics(for: split).ratio, 0.2, accuracy: 0.0001)
        XCTAssertTrue(model.toggleExpandFocusedSplit())
        XCTAssertEqual(model.metrics(for: split).ratio, 0.5, accuracy: 0.0001)
        XCTAssertEqual(model.metrics(for: split).focusedPane, 1)
    }

    func testSwapSplitExchangesLeftAndRight() throws {
        let model = try makeModel()
        let (left, right) = try makePair(model)
        XCTAssertTrue(model.createSplit(with: right))
        let split = try XCTUnwrap(model.activeSplit)

        XCTAssertTrue(model.swapSplit(for: split))

        XCTAssertEqual(model.snapshot.splits, [SplitDTO(left: right, right: left)])
        XCTAssertEqual(model.activeSplit, SplitDTO(left: right, right: left))
        XCTAssertEqual(model.snapshot.selectedItemId, left)
        XCTAssertEqual(model.focusedSplitSide, .right)
    }

    func testSeparateSplitKeepsBothTodayTabsAlive() throws {
        let model = try makeModel()
        let (left, right) = try makePair(model)
        XCTAssertTrue(model.createSplit(with: right))
        let split = try XCTUnwrap(model.activeSplit)

        XCTAssertTrue(model.separateSplit(for: split))

        XCTAssertTrue(model.snapshot.splits.isEmpty)
        XCTAssertNil(model.activeSplit)
        let todayIds = Set(model.snapshot.temporary.map(\.id))
        XCTAssertTrue(todayIds.contains(left))
        XCTAssertTrue(todayIds.contains(right))
        XCTAssertTrue(model.webPool.isTabLive(itemId: left, profileID: model.activeSession.id))
        XCTAssertTrue(model.webPool.isTabLive(itemId: right, profileID: model.activeSession.id))
    }

    func testClosingSplitPaneKeepsPartnerSelectedAndUndoRestoresSide() throws {
        for closedSide in [SplitSideDTO.left, .right] {
            let model = try makeModel()
            let (left, right) = try makePair(model)
            XCTAssertTrue(model.createSplit(with: right))
            let closedId = closedSide == .left ? left : right
            let partnerId = closedSide == .left ? right : left

            model.selectItem(closedId)
            model.closeItem(closedId)

            XCTAssertTrue(model.snapshot.splits.isEmpty, "\(closedSide)")
            XCTAssertEqual(model.snapshot.selectedItemId, partnerId, "\(closedSide)")
            XCTAssertEqual(model.activeSplit, nil)
            XCTAssertNotNil(model.item(partnerId))
            XCTAssertNil(model.item(closedId))

            model.undoCloseTab()

            XCTAssertEqual(model.snapshot.splits.count, 1, "\(closedSide)")
            let restored = try XCTUnwrap(model.snapshot.splits.first)
            XCTAssertEqual(restored.item(for: closedSide.opposite), partnerId, "\(closedSide)")
            let restoredId = restored.item(for: closedSide)
            XCTAssertNotEqual(restoredId, closedId)
            XCTAssertNotNil(model.item(restoredId))
            XCTAssertEqual(model.activeSplit, restored)
        }
    }

    func testClampedRatioNeverSqueezesPaneBelowMinimumWidth() {
        let total: CGFloat = 1000
        let available = total - SplitPaneMetrics.dividerWidth

        let narrowLeft = SplitPaneMetrics(ratio: 0, focusedPane: 0).clampedRatio(for: total)
        XCTAssertGreaterThanOrEqual(available * narrowLeft, SplitPaneMetrics.minPaneWidth)
        XCTAssertGreaterThanOrEqual(available * (1 - narrowLeft), SplitPaneMetrics.minPaneWidth)
        XCTAssertGreaterThanOrEqual(narrowLeft, 0.2)
        XCTAssertLessThanOrEqual(narrowLeft, 0.8)

        let narrowRight = SplitPaneMetrics(ratio: 1, focusedPane: 0).clampedRatio(for: total)
        XCTAssertGreaterThanOrEqual(available * narrowRight, SplitPaneMetrics.minPaneWidth)
        XCTAssertGreaterThanOrEqual(available * (1 - narrowRight), SplitPaneMetrics.minPaneWidth)
        XCTAssertGreaterThanOrEqual(narrowRight, 0.2)
        XCTAssertLessThanOrEqual(narrowRight, 0.8)

        XCTAssertEqual(SplitPaneMetrics(ratio: 0.5, focusedPane: 0).clampedRatio(for: total), 0.5, accuracy: 0.0001)
    }
}
