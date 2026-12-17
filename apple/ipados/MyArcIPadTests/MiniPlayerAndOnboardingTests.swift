import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import MyArcWebEngine
import XCTest

@MainActor
final class MiniPlayerStateTests: XCTestCase {
    private typealias Candidate = MiniPlayerState.Candidate

    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try? FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    func testHiddenWithoutAudibleTabs() {
        let state = MiniPlayerState()
        XCTAssertNil(state.visibleItemId(candidates: [], selectedItemId: nil))
        XCTAssertNil(state.visibleItemId(
            candidates: [Candidate(itemId: 1, isAudible: false)], selectedItemId: nil))
    }

    func testShowsAudibleTabAndPrefersBackgroundTab() {
        let state = MiniPlayerState()
        let candidates = [
            Candidate(itemId: 2, isAudible: true),
            Candidate(itemId: 5, isAudible: true),
            Candidate(itemId: 7, isAudible: false),
        ]
        XCTAssertEqual(state.visibleItemId(candidates: candidates, selectedItemId: nil), 2)
        XCTAssertEqual(state.visibleItemId(candidates: candidates, selectedItemId: 2), 5)
        XCTAssertEqual(
            state.visibleItemId(candidates: [candidates[0]], selectedItemId: 2), 2,
            "The selected tab still shows when it is the only one playing")
    }

    func testPausedFromMiniPlayerStaysDockedUntilClosed() {
        var state = MiniPlayerState()
        state.hold(3)
        let paused = [Candidate(itemId: 3, isAudible: false)]
        XCTAssertEqual(state.visibleItemId(candidates: paused, selectedItemId: nil), 3)
        state.reconcile(candidates: paused)
        XCTAssertEqual(state.heldItemId, 3)

        state.reconcile(candidates: [])
        XCTAssertNil(state.heldItemId)
        XCTAssertNil(state.visibleItemId(candidates: paused, selectedItemId: nil))
    }

    func testDismissHidesUntilTabPlaysAgain() {
        var state = MiniPlayerState()
        state.hold(4)
        let playing = [Candidate(itemId: 4, isAudible: true)]
        state.dismiss(4)
        XCTAssertNil(state.heldItemId)
        XCTAssertNil(state.visibleItemId(candidates: playing, selectedItemId: nil))

        // Still audible (e.g. cross-origin media): stays dismissed.
        state.reconcile(candidates: playing)
        XCTAssertNil(state.visibleItemId(candidates: playing, selectedItemId: nil))

        // Went quiet, then played again: the card returns.
        state.reconcile(candidates: [Candidate(itemId: 4, isAudible: false)])
        XCTAssertTrue(state.dismissedItemIds.isEmpty)
        XCTAssertEqual(state.visibleItemId(candidates: playing, selectedItemId: nil), 4)
    }

    func testModelReportsAudibleLiveTab() throws {
        let model = try makeModel()
        XCTAssertNil(model.miniPlayerItemId)
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://myarc.dev")))
        let controller = try XCTUnwrap(model.activeTabController)
        XCTAssertNil(model.miniPlayerItemId)

        controller.setAudible(true)
        XCTAssertEqual(model.miniPlayerItemId, controller.itemId)

        model.dismissMiniPlayer(controller.itemId)
        XCTAssertNil(model.miniPlayerItemId)

        controller.setMuted(true)
        model.miniPlayer.reconcile(candidates: model.miniPlayerCandidates)
        XCTAssertNil(model.miniPlayerItemId)
    }
}

@MainActor
final class WelcomeOnboardingTests: XCTestCase {
    private func makeDefaults() throws -> UserDefaults {
        let suite = "myarc.tests.onboarding.\(UUID().uuidString)"
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        addTeardownBlock { UserDefaults.standard.removePersistentDomain(forName: suite) }
        return defaults
    }

    func testPresentsUntilCompleted() throws {
        let defaults = try makeDefaults()
        XCTAssertTrue(WelcomeOnboarding.shouldPresent(defaults: defaults, arguments: []))
        WelcomeOnboarding.markCompleted(defaults: defaults)
        XCTAssertTrue(defaults.bool(forKey: WelcomeOnboarding.completedKey))
        XCTAssertFalse(WelcomeOnboarding.shouldPresent(defaults: defaults, arguments: []))
    }

    func testCleanUITestLaunchSkipsWelcome() throws {
        let defaults = try makeDefaults()
        XCTAssertFalse(WelcomeOnboarding.shouldPresent(
            defaults: defaults, arguments: ["MyArcIPad", "--myarc-uitest-clean"]))
        XCTAssertFalse(defaults.bool(forKey: WelcomeOnboarding.completedKey))
    }

    func testDebugForceShowOverridesCompletion() throws {
        #if DEBUG
        let defaults = try makeDefaults()
        WelcomeOnboarding.markCompleted(defaults: defaults)
        XCTAssertTrue(WelcomeOnboarding.shouldPresent(
            defaults: defaults, arguments: ["--myarc-uitest-clean", "--myarc-show-welcome"]))
        XCTAssertTrue(WelcomeOnboarding.shouldShowThemeEditor(
            arguments: ["--myarc-show-theme-editor"]))
        XCTAssertFalse(WelcomeOnboarding.shouldShowThemeEditor(arguments: []))
        #else
        throw XCTSkip("Launch-argument overrides are DEBUG only")
        #endif
    }
}
