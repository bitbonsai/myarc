import MyArcCoreFFI
@testable import MyArcFeatures
import MyArcStorage
import XCTest

@MainActor
final class SpaceAndThemeUITests: XCTestCase {
    private func makeModel() throws -> BrowserViewModel {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        addTeardownBlock { try FileManager.default.removeItem(at: root) }
        return try BrowserViewModel(registry: ProfileRegistry(rootURL: root))
    }

    func testCreateSpaceWithIconAndExtendedThemePersistsAcrossReload() throws {
        let model = try makeModel()
        let id = try XCTUnwrap(
            model.createSpace(
                name: "Deep Work", icon: .named("briefcase"),
                theme: SpaceThemeDTO(color: 0x034BF4, opacity: 75),
                color2: 0x7C3AED, grain: 30, angle: 135))
        let space = try XCTUnwrap(model.snapshot.spaces.first(where: { $0.id == id }))
        XCTAssertEqual(space.icon, .named("briefcase"))
        XCTAssertEqual(space.theme, SpaceThemeDTO(color: 0x034BF4, opacity: 75))
        XCTAssertEqual(space.themeColor2, 0x7C3AED)
        XCTAssertEqual(space.themeGrain, 30)
        XCTAssertEqual(space.themeAngle, 135)

        let reloaded = try ProfileRegistry(rootURL: model.registry.rootURL)
        let restored = try XCTUnwrap(reloaded.activeSession.sidebarSnapshot.spaces.first(where: { $0.id == id }))
        XCTAssertEqual(restored.icon, .named("briefcase"))
        XCTAssertEqual(restored.theme, SpaceThemeDTO(color: 0x034BF4, opacity: 75))
        XCTAssertEqual(restored.themeColor2, 0x7C3AED)
        XCTAssertEqual(restored.themeGrain, 30)
        XCTAssertEqual(restored.themeAngle, 135)
    }

    func testSecondProfileSpacesListedAndSwitchSpaceSwitchesProfile() throws {
        let model = try makeModel()
        let personal = model.activeSession
        let personalSpace = personal.sidebarSnapshot.currentSpace.id
        let work = try XCTUnwrap(model.createProfile(named: "Work"))
        let workSpace = try XCTUnwrap(model.createSpace(name: "Work Space", in: work.id))

        let all = model.registry.allProfileSpaces()
        XCTAssertEqual(all.count, 2)
        XCTAssertTrue(all.first(where: { $0.profile.id == personal.id })?.spaces.contains(where: { $0.id == personalSpace }) == true)
        XCTAssertTrue(all.first(where: { $0.profile.id == work.id })?.spaces.contains(where: { $0.id == workSpace }) == true)

        model.switchSpace(to: personalSpace, in: personal.id)
        XCTAssertEqual(model.activeSession.record.name, "Personal")
        model.switchSpace(to: workSpace, in: work.id)
        XCTAssertEqual(model.activeSession.record.name, "Work")
        XCTAssertEqual(model.snapshot.currentSpace.id, workSpace)
    }

    func testResetSpaceThemeReturnsToDefaultDusk() throws {
        let model = try makeModel()
        let id = try XCTUnwrap(
            model.createSpace(
                name: "Themed", icon: .emoji("🚀"),
                theme: SpaceThemeDTO(color: 0xF29BBB, opacity: 60),
                color2: 0x7C3AED, grain: 20, angle: 90))
        XCTAssertTrue(model.resetSpaceTheme(spaceId: id))
        let space = try XCTUnwrap(model.snapshot.spaces.first(where: { $0.id == id }))
        XCTAssertNil(space.theme)
        XCTAssertNil(space.themeColor2)
        XCTAssertEqual(space.themeGrain, 0)
        XCTAssertNil(space.themeAngle)
    }

    func testDeletingLastSpaceShowsErrorToast() throws {
        let model = try makeModel()
        let lastSpace = model.snapshot.currentSpace.id
        XCTAssertFalse(model.deleteSpace(lastSpace))
        XCTAssertTrue(model.snapshot.spaces.contains(where: { $0.id == lastSpace }))
        let toast = try XCTUnwrap(model.activeToast)
        XCTAssertTrue(toast.isError)
        XCTAssertTrue(toast.text.lowercased().contains("last space"))
    }
}
