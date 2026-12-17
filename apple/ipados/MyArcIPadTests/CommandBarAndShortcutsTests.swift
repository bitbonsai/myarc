import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import MyArcWebEngine
import UIKit
import XCTest

@MainActor
final class CommandBarAndShortcutsTests: XCTestCase {
    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    private func actions(in results: [CommandBarResultItem]) -> [CommandBarActionDTO] {
        results.compactMap {
            if case .action(let action) = $0 { return action }
            return nil
        }
    }

    func testSlashPinActionExcludesDesktopOnlyActions() throws {
        let model = try makeModel()
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://myarc.dev")))

        let pinBar = CommandBarModel(mode: .newTab, query: "/pin", browser: model)
        let pinActions = actions(in: pinBar.results)
        XCTAssertTrue(pinActions.contains { $0.action == "pinTab" })

        let allBar = CommandBarModel(mode: .newTab, query: "/", browser: model)
        let allActions = actions(in: allBar.results)
        for action in allActions {
            XCTAssertFalse(
                ["devTools", "extensions", "openTaskManager", "quit", "stayOnTop"]
                    .contains(action.action), action.action)
            if action.action == "run", let command = action.command {
                XCTAssertFalse(
                    ["devTools", "extensions", "openTaskManager", "quit", "stayOnTop"]
                        .contains(command), command)
            }
        }
        for query in ["/devtools", "/extensions", "/quit"] {
            let bar = CommandBarModel(mode: .newTab, query: query, browser: model)
            XCTAssertTrue(bar.results.isEmpty, query)
        }
    }

    func testEmptyNewTabQueryShowsQuickActions() throws {
        let model = try makeModel()
        let bar = CommandBarModel(mode: .newTab, query: "", browser: model)
        XCTAssertFalse(bar.results.isEmpty)
        XCTAssertTrue(bar.results.contains {
            if case .action = $0 { return true }
            return false
        })
        XCTAssertLessThanOrEqual(bar.results.count, 7)
        XCTAssertNil(bar.highlightedIndex)
        XCTAssertNil(bar.highlightedResult)
    }

    func testEmptyNewTabReturnDoesNotExecuteFirstActionUntilSelected() throws {
        let model = try makeModel()
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://pinned.example/")))
        let tab = try XCTUnwrap(model.selectedItem)
        model.pinTodayToSpace(tab)
        let pinId = tab.id

        let bar = CommandBarModel(mode: .newTab, query: "", browser: model)
        XCTAssertNil(bar.highlightedIndex)
        bar.executeHighlighted()
        XCTAssertTrue(model.snapshot.spacePins.contains { $0.id == pinId })
        XCTAssertFalse(model.snapshot.pinsCollapsed)

        bar.moveHighlight(by: 1)
        XCTAssertEqual(bar.highlightedIndex, 0)
        XCTAssertNotNil(bar.highlightedResult)
    }

    func testURLAndSearchResults() throws {
        let model = try makeModel()
        let urlBar = CommandBarModel(mode: .newTab, query: "myarc.dev", browser: model)
        guard case .navigateURL(let url, _) = try XCTUnwrap(urlBar.results.first) else {
            return XCTFail("Expected navigateURL as top result")
        }
        XCTAssertEqual(url, try XCTUnwrap(URL(string: "https://myarc.dev")))

        let searchBar = CommandBarModel(mode: .newTab, query: "rust async", browser: model)
        guard case .searchWeb(let query, let engine) = try XCTUnwrap(searchBar.results.first)
        else {
            return XCTFail("Expected searchWeb as top result")
        }
        XCTAssertEqual(query, "rust async")
        XCTAssertFalse(engine.isEmpty)
    }

    func testSwitchToPinnedTabSelectsWithoutDuplicating() throws {
        let model = try makeModel()
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://pinned.example/")))
        let pinId = try XCTUnwrap(model.selectedItem?.id)
        model.pinTodayToSpace(try XCTUnwrap(model.selectedItem))
        model.renameItem(pinId, name: "Rust Book")
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://other.example/")))

        let bar = CommandBarModel(mode: .newTab, query: "Rust Book", browser: model)
        let matching = bar.results.first {
            if case .switchToTab(let item, _, _) = $0 { return item.id == pinId }
            return false
        }
        let result = try XCTUnwrap(matching)
        bar.execute(result)

        XCTAssertEqual(model.snapshot.selectedItemId, pinId)
        XCTAssertEqual(model.snapshot.spacePins.filter { $0.id == pinId }.count, 1)
        XCTAssertTrue(model.snapshot.temporary.allSatisfy { $0.id != pinId })
        XCTAssertEqual(model.snapshot.spacePins.filter { $0.name == "Rust Book" }.count, 1)
    }

    func testExecutingPinAndToggleSidebarActions() throws {
        let model = try makeModel()
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://example.org/")))
        let tabId = try XCTUnwrap(model.selectedItem?.id)
        let spaceId = model.snapshot.currentSpace.id

        let pinBar = CommandBarModel(mode: .newTab, query: "/pin", browser: model)
        let pinResult = try XCTUnwrap(
            pinBar.results.first {
                if case .action(let action) = $0 { return action.action == "pinTab" }
                return false
            })
        pinBar.execute(pinResult)

        let pinned = try XCTUnwrap(model.snapshot.spacePins.first { $0.id == tabId })
        XCTAssertEqual(pinned.placement, .pin(spaceId: spaceId))

        let before = model.isSidebarVisible
        let sidebarBar = CommandBarModel(mode: .newTab, query: "/sidebar", browser: model)
        let sidebarResult = try XCTUnwrap(
            sidebarBar.results.first {
                if case .action(let action) = $0 {
                    return action.action == "run" && action.command == "toggleSidebar"
                }
                return false
            })
        sidebarBar.execute(sidebarResult)
        XCTAssertEqual(model.isSidebarVisible, !before)
    }

    func testRecentSwitcherCyclesUpToFiveAndWraps() throws {
        let empty = try makeModel()
        empty.cycleRecentTab(step: 1)
        empty.cycleRecentTab(step: -1)
        XCTAssertFalse(empty.isRecentTabsSwitcherPresented)
        XCTAssertNil(empty.recentTabsSwitcherTargetId)

        let single = try makeModel()
        single.openURLInNewTab(try XCTUnwrap(URL(string: "https://one.example/")))
        single.cycleRecentTab(step: 1)
        single.cycleRecentTab(step: -1)
        XCTAssertFalse(single.isRecentTabsSwitcherPresented)
        XCTAssertNil(single.recentTabsSwitcherTargetId)

        let model = try makeModel()
        var ids: [UInt64] = []
        for index in 0..<6 {
            model.openURLInNewTab(try XCTUnwrap(URL(string: "https://tab\(index).example/")))
            ids.append(try XCTUnwrap(model.selectedItem?.id))
        }
        let recent = model.recentTabIds()
        XCTAssertEqual(recent, Array(ids.suffix(5).reversed()))
        XCTAssertEqual(recent.count, 5)
        XCTAssertFalse(recent.contains(ids[0]))

        let expected: [UInt64] = [ids[4], ids[3], ids[2], ids[1], ids[5], ids[4]]
        var targets: [UInt64] = []
        for _ in 0..<6 {
            model.cycleRecentTab(step: 1)
            XCTAssertTrue(model.isRecentTabsSwitcherPresented)
            targets.append(try XCTUnwrap(model.recentTabsSwitcherTargetId))
            XCTAssertEqual(model.recentTabsSwitcherItems.count, 5)
        }
        XCTAssertEqual(targets, expected)

        model.cycleRecentTab(step: -1)
        XCTAssertEqual(model.recentTabsSwitcherTargetId, ids[5])
        model.cancelRecentTabSwitcher()
        XCTAssertFalse(model.isRecentTabsSwitcherPresented)
        XCTAssertEqual(model.recentTabIds().first, ids[5])

        model.cycleRecentTab(step: 1)
        let target = try XCTUnwrap(model.recentTabsSwitcherTargetId)
        model.commitRecentTabSwitcher()
        XCTAssertFalse(model.isRecentTabsSwitcherPresented)
        XCTAssertEqual(model.snapshot.selectedItemId, target)
        XCTAssertEqual(model.recentTabIds().first, target)
    }

    func testKeyCommandHostExposesRequiredShortcuts() {
        let controller = KeyCommandHostController()
        let commands = controller.keyCommands ?? []
        func has(_ input: String, _ modifiers: UIKeyModifierFlags) -> Bool {
            commands.contains { $0.input == input && $0.modifierFlags == modifiers }
        }
        XCTAssertTrue(has("t", .command))
        XCTAssertTrue(has("l", .command))
        XCTAssertTrue(has("w", .command))
        XCTAssertTrue(has("t", [.command, .shift]))
        XCTAssertTrue(has("s", .command))
        XCTAssertTrue(has("d", .command))
        XCTAssertTrue(has("k", [.command, .shift]))
        XCTAssertTrue(has("c", [.command, .shift]))
        XCTAssertTrue(has("r", .command))
        XCTAssertTrue(has("[", .command))
        XCTAssertTrue(has("]", .command))
        XCTAssertTrue(has("\t", .control))
        XCTAssertTrue(has("\t", [.control, .shift]))
        XCTAssertTrue(has(UIKeyCommand.inputRightArrow, .control))
        XCTAssertTrue(has(UIKeyCommand.inputLeftArrow, .control))
        XCTAssertTrue(has("=", [.control, .shift]))
        XCTAssertTrue(has("s", [.alternate, .command]))
        XCTAssertTrue(has(",", .command))
        XCTAssertTrue(has(UIKeyCommand.inputEscape, []))
        for index in 1...9 {
            XCTAssertTrue(has("\(index)", .command))
            XCTAssertTrue(has("\(index)", .control))
        }
        XCTAssertTrue(commands.allSatisfy { !($0.discoverabilityTitle ?? "").isEmpty })
        XCTAssertTrue(commands.allSatisfy(\.wantsPriorityOverSystemBehavior))

        controller.isRecentSwitcherPresented = true
        XCTAssertTrue(
            (controller.keyCommands ?? []).contains { $0.input == "\r" })
        controller.isRecentSwitcherPresented = false
        XCTAssertFalse(
            (controller.keyCommands ?? []).contains { $0.input == "\r" })
    }

    func testKeyCommandHostDispatchesCopiedUIKeyCommands() throws {
        var dispatched: [BrowserKeyCommand] = []
        let controller = KeyCommandHostController { dispatched.append($0) }
        let commands = controller.keyCommands ?? []

        let newTab = try XCTUnwrap(
            commands.first { $0.input == "t" && $0.modifierFlags == .command })
        let copiedNewTab = UIKeyCommand(
            title: "Copied New Tab", image: nil, action: Selector(("myarcNoop:")),
            input: newTab.input ?? "t", modifierFlags: newTab.modifierFlags)
        XCTAssertFalse(copiedNewTab === newTab)
        XCTAssertTrue(controller.dispatchKeyCommand(copiedNewTab))
        XCTAssertEqual(dispatched, [.newTab])

        let reopen = try XCTUnwrap(
            commands.first { $0.input == "t" && $0.modifierFlags == [.command, .shift] })
        let copiedReopen = UIKeyCommand(
            title: "Copied Reopen", image: nil, action: Selector(("myarcOther:")),
            input: reopen.input ?? "t", modifierFlags: reopen.modifierFlags)
        XCTAssertTrue(controller.dispatchKeyCommand(copiedReopen))
        XCTAssertEqual(dispatched, [.newTab, .reopenClosedTab])

        controller.isRecentSwitcherPresented = true
        let copiedReturn = UIKeyCommand(
            title: "Copied Choose", image: nil, action: Selector(("myarcChoose:")),
            input: "\r", modifierFlags: [])
        XCTAssertTrue(controller.dispatchKeyCommand(copiedReturn))
        XCTAssertEqual(dispatched, [.newTab, .reopenClosedTab, .commitRecentTab])

        controller.isRecentSwitcherPresented = false
        XCTAssertFalse(controller.dispatchKeyCommand(copiedReturn))
        XCTAssertFalse(
            controller.dispatchKeyCommand(
                UIKeyCommand(
                    title: "Unknown", image: nil, action: Selector(("myarcUnknown:")),
                    input: "z", modifierFlags: [.command, .control])))
    }

    func testSyncRecentTabsPreservesOtherSpacesAndProfilesMRU() throws {
        let model = try makeModel()
        let space1 = model.snapshot.currentSpace.id
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://space1.example/")))
        let tab1 = try XCTUnwrap(model.selectedItem?.id)

        let space2 = try XCTUnwrap(model.createSpace(name: "Reading"))
        XCTAssertEqual(model.snapshot.currentSpace.id, space2)
        model.openURLInNewTab(try XCTUnwrap(URL(string: "https://space2.example/")))
        let tab2 = try XCTUnwrap(model.selectedItem?.id)

        model.switchSpace(to: space1)
        XCTAssertEqual(model.recentTabIds(in: space1), [tab1])
        XCTAssertEqual(model.recentTabIds(in: space2), [tab2])
        model.switchSpace(to: space2)
        XCTAssertEqual(model.recentTabIds(in: space2), [tab2])
        XCTAssertEqual(model.recentTabIds(in: space1), [tab1])

        let profileA = model.activeSession.id
        let profileB = try XCTUnwrap(model.createProfile(named: "Work")).id
        let b1URL = try XCTUnwrap(URL(string: "https://b1.example/"))
        let b2URL = try XCTUnwrap(URL(string: "https://b2.example/"))
        let b3URL = try XCTUnwrap(URL(string: "https://b3.example/"))
        model.switchProfile(to: profileB)
        model.openURLInNewTab(b1URL)
        let b1 = try XCTUnwrap(model.selectedItem?.id)
        model.openURLInNewTab(b2URL)
        let b2 = try XCTUnwrap(model.selectedItem?.id)
        model.openURLInNewTab(b3URL)
        let b3 = try XCTUnwrap(model.selectedItem?.id)
        XCTAssertEqual(model.recentTabIds(), [b3, b2, b1])

        model.switchProfile(to: profileA)
        XCTAssertEqual(model.recentTabIds(in: space2, profileID: profileA), [tab2])

        model.switchProfile(to: profileB)
        XCTAssertEqual(model.recentTabIds(), [b3, b2, b1])
    }
}
