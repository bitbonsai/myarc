import XCTest

@MainActor
final class MyArcIPadSmokeUITests: XCTestCase {
    private let timeout: TimeInterval = 8

    override func setUp() async throws {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
    }

    private func launchCleanApp() -> XCUIApplication {
        let app = XCUIApplication()
        app.launchArguments = ["--myarc-uitest-clean"]
        app.launch()
        XCTAssertTrue(
            app.buttons["myarc.sidebar.toggle"].waitForExistence(timeout: timeout),
            "App shell should finish launching with sidebar visible"
        )
        return app
    }

    private func openCommandBarAndSubmit(_ text: String, in app: XCUIApplication) {
        let newTabButton = app.buttons["myarc.sidebar.newTab"]
        XCTAssertTrue(newTabButton.waitForExistence(timeout: timeout))
        newTabButton.tap()

        let input = app.textFields["myarc.commandBar.input"]
        XCTAssertTrue(input.waitForExistence(timeout: timeout), "Command Bar input should appear")
        input.tap()
        input.typeText(text + "\n")
    }

    private func sidebarTabRow(labeled label: String, in app: XCUIApplication) -> XCUIElement {
        app.buttons
            .matching(NSPredicate(format: "identifier BEGINSWITH 'myarc.sidebar.tab.' AND label == %@", label))
            .firstMatch
    }

    private func spaceFooterButton(labeled label: String, in app: XCUIApplication) -> XCUIElement {
        app.buttons
            .matching(NSPredicate(format: "identifier BEGINSWITH 'myarc.spaceFooter.space.' AND label == %@", label))
            .firstMatch
    }

    private func waitUntilGone(_ element: XCUIElement, timeout: TimeInterval = 6) -> Bool {
        let predicate = NSPredicate(format: "exists == false")
        let expectation = XCTNSPredicateExpectation(predicate: predicate, object: element)
        return XCTWaiter.wait(for: [expectation], timeout: timeout) == .completed
    }

    private func assertWithinWindow(_ element: XCUIElement, windowFrame: CGRect, file: StaticString = #filePath, line: UInt = #line) {
        XCTAssertTrue(element.exists, "Expected \(element) to exist", file: file, line: line)
        let frame = element.frame
        XCTAssertGreaterThan(frame.width, 0, "Element width should be > 0", file: file, line: line)
        XCTAssertGreaterThan(frame.height, 0, "Element height should be > 0", file: file, line: line)
        XCTAssertGreaterThanOrEqual(frame.minX, windowFrame.minX - 1, "Element clipped on left", file: file, line: line)
        XCTAssertLessThanOrEqual(frame.maxX, windowFrame.maxX + 1, "Element clipped on right", file: file, line: line)
        XCTAssertGreaterThanOrEqual(frame.minY, windowFrame.minY - 1, "Element clipped on top", file: file, line: line)
        XCTAssertLessThanOrEqual(frame.maxY, windowFrame.maxY + 1, "Element clipped on bottom", file: file, line: line)
    }

    // MARK: - 1. Sidebar collapse and expand

    func testSidebarCollapseAndExpand() {
        let app = launchCleanApp()

        let newTab = app.buttons["myarc.sidebar.newTab"]
        let toggle = app.buttons["myarc.sidebar.toggle"]
        XCTAssertTrue(newTab.waitForExistence(timeout: timeout))
        XCTAssertTrue(newTab.isHittable)

        toggle.tap()
        XCTAssertTrue(waitUntilGone(newTab), "Sidebar controls should hide when collapsed")
        XCTAssertTrue(toggle.waitForExistence(timeout: timeout), "Floating sidebar restore toggle should remain accessible")

        toggle.tap()
        XCTAssertTrue(newTab.waitForExistence(timeout: timeout), "Sidebar should restore when toggled again")
        XCTAssertTrue(newTab.isHittable)
    }

    // MARK: - 2. Command Bar open tab, close, Undo Close, and pin

    func testCommandBarOpenTabAndPin() {
        let app = launchCleanApp()

        openCommandBarAndSubmit("https://alpha.example", in: app)

        let tabRow = sidebarTabRow(labeled: "alpha.example", in: app)
        XCTAssertTrue(tabRow.waitForExistence(timeout: timeout), "Today tab row should appear after Command Bar commit")

        let closeButton = app.buttons["myarc.sidebar.closeTab"]
        XCTAssertTrue(closeButton.waitForExistence(timeout: timeout))
        XCTAssertEqual(closeButton.label, "Close Tab")
        closeButton.tap()

        XCTAssertTrue(waitUntilGone(tabRow), "Closed Today tab should disappear from sidebar")

        openCommandBarAndSubmit("/reopen", in: app)
        XCTAssertTrue(tabRow.waitForExistence(timeout: timeout), "Undo Close should restore the closed Today tab")

        openCommandBarAndSubmit("/pin tab", in: app)
        XCTAssertTrue(tabRow.waitForExistence(timeout: timeout), "Pinned tab should remain in sidebar")
        let pinnedClose = app.buttons["myarc.sidebar.closeTab"]
        XCTAssertTrue(pinnedClose.waitForExistence(timeout: timeout))
        let pinnedPredicate = NSPredicate(format: "label == %@", "Close Pinned Page")
        let pinnedExpectation = XCTNSPredicateExpectation(predicate: pinnedPredicate, object: pinnedClose)
        XCTAssertEqual(XCTWaiter.wait(for: [pinnedExpectation], timeout: timeout), .completed)
    }

    // MARK: - 3. Create Space, switch Spaces, and switch Profile

    func testCreateSpaceAndSwitchProfile() {
        let app = launchCleanApp()

        let spaceTitle = app.staticTexts["myarc.sidebar.spaceTitle"]
        XCTAssertTrue(spaceTitle.waitForExistence(timeout: timeout))
        XCTAssertEqual(spaceTitle.label, "Everyday")

        let addButton = app.buttons["myarc.spaceFooter.add"]
        XCTAssertTrue(addButton.waitForExistence(timeout: timeout))
        addButton.tap()

        let newSpaceMenuItem = app.buttons["New Space…"]
        XCTAssertTrue(newSpaceMenuItem.waitForExistence(timeout: timeout))
        newSpaceMenuItem.tap()

        let nameField = app.textFields["myarc.createSpace.name"]
        XCTAssertTrue(nameField.waitForExistence(timeout: timeout))
        nameField.tap()
        nameField.typeText("Work")

        let iconButton = app.buttons["briefcase"]
        XCTAssertTrue(iconButton.waitForExistence(timeout: timeout))
        iconButton.tap()

        let createButton = app.buttons["Create"]
        XCTAssertTrue(createButton.waitForExistence(timeout: timeout))
        createButton.tap()

        let workSpaceButton = spaceFooterButton(labeled: "Work", in: app)
        let everydaySpaceButton = spaceFooterButton(labeled: "Everyday", in: app)
        XCTAssertTrue(workSpaceButton.waitForExistence(timeout: timeout), "Work should appear in Space footer")
        XCTAssertTrue(everydaySpaceButton.waitForExistence(timeout: timeout))

        let workTitleExpectation = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "label == %@", "Work"),
            object: spaceTitle
        )
        XCTAssertEqual(XCTWaiter.wait(for: [workTitleExpectation], timeout: timeout), .completed)

        everydaySpaceButton.tap()
        let everydayTitleExpectation = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "label == %@", "Everyday"),
            object: spaceTitle
        )
        XCTAssertEqual(XCTWaiter.wait(for: [everydayTitleExpectation], timeout: timeout), .completed)

        workSpaceButton.tap()
        let backToWorkExpectation = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "label == %@", "Work"),
            object: spaceTitle
        )
        XCTAssertEqual(XCTWaiter.wait(for: [backToWorkExpectation], timeout: timeout), .completed)

        // Create and switch to a second Profile to verify multi-Profile switching end-to-end.
        addButton.tap()
        let manageProfiles = app.buttons["Manage Profiles…"]
        XCTAssertTrue(manageProfiles.waitForExistence(timeout: timeout))
        manageProfiles.tap()

        let profileNameField = app.textFields["New Profile Name"]
        XCTAssertTrue(profileNameField.waitForExistence(timeout: timeout))
        profileNameField.tap()
        profileNameField.typeText("Client")

        let newProfileButton = app.buttons["New Profile"]
        XCTAssertTrue(newProfileButton.waitForExistence(timeout: timeout))
        newProfileButton.tap()

        let switchProfileButton = app.buttons["Switch to Profile"]
        XCTAssertTrue(switchProfileButton.waitForExistence(timeout: timeout))
        switchProfileButton.tap()

        let doneButton = app.buttons["Done"]
        XCTAssertTrue(doneButton.waitForExistence(timeout: timeout))
        doneButton.tap()

        let clientSpaceExpectation = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "label == %@", "Everyday"),
            object: spaceTitle
        )
        XCTAssertEqual(XCTWaiter.wait(for: [clientSpaceExpectation], timeout: timeout), .completed)
    }

    // MARK: - 4. Split View lifecycle

    func testSplitViewAndPeekLifecycle() {
        let app = launchCleanApp()

        openCommandBarAndSubmit("https://alpha.example", in: app)
        let alphaRow = sidebarTabRow(labeled: "alpha.example", in: app)
        XCTAssertTrue(alphaRow.waitForExistence(timeout: timeout))

        openCommandBarAndSubmit("https://beta.example", in: app)
        let betaRow = sidebarTabRow(labeled: "beta.example", in: app)
        XCTAssertTrue(betaRow.waitForExistence(timeout: timeout))

        // Long-press the first Today tab to open it beside the active tab in Split View.
        alphaRow.press(forDuration: 1.0)
        let openInSplit = app.buttons["Open in Split View"]
        XCTAssertTrue(openInSplit.waitForExistence(timeout: timeout), "Context menu should offer Open in Split View")
        openInSplit.tap()

        let leftHeader = app.buttons["myarc.split.header.left"]
        let rightHeader = app.buttons["myarc.split.header.right"]
        let leftBack = app.buttons["myarc.split.back.left"]
        XCTAssertTrue(leftHeader.waitForExistence(timeout: timeout), "Left split pane header should render")
        XCTAssertTrue(rightHeader.waitForExistence(timeout: timeout), "Right split pane header should render")
        XCTAssertTrue(leftBack.waitForExistence(timeout: timeout), "Left split pane Back button should render")

        // Verify side-by-side layout on landscape iPad.
        XCTAssertLessThan(leftHeader.frame.minX, rightHeader.frame.minX, "Split panes should render side-by-side")
        XCTAssertLessThan(abs(leftHeader.frame.midY - rightHeader.frame.midY), 24, "Split headers should align horizontally")

        // Collapse sidebar in Split View and verify the collapsed sidebar toggle does NOT overlap
        // the left pane Back button or split headers.
        let toggle = app.buttons["myarc.sidebar.toggle"]
        let newTab = app.buttons["myarc.sidebar.newTab"]
        toggle.tap()
        XCTAssertTrue(waitUntilGone(newTab), "Sidebar should collapse while Split View is active")
        XCTAssertTrue(toggle.waitForExistence(timeout: timeout), "Collapsed sidebar restore toggle should appear")
        XCTAssertTrue(leftBack.waitForExistence(timeout: timeout))
        XCTAssertTrue(leftHeader.waitForExistence(timeout: timeout))
        XCTAssertTrue(rightHeader.waitForExistence(timeout: timeout))

        let windowFrame = app.windows.firstMatch.frame
        assertWithinWindow(toggle, windowFrame: windowFrame)
        assertWithinWindow(leftBack, windowFrame: windowFrame)
        XCTAssertFalse(
            toggle.frame.intersects(leftBack.frame),
            "Collapsed sidebar restore button must not overlap Split View left pane Back button"
        )
        XCTAssertFalse(
            toggle.frame.intersects(leftHeader.frame),
            "Collapsed sidebar restore button must not overlap Split View left pane header"
        )
        XCTAssertLessThanOrEqual(
            toggle.frame.maxY, leftBack.frame.minY + 1,
            "Collapsed sidebar top bar should sit cleanly above Split View controls"
        )

        // Restore sidebar cleanly before separating the split.
        toggle.tap()
        XCTAssertTrue(newTab.waitForExistence(timeout: timeout), "Sidebar should restore cleanly from Split View")

        let separateButton = app.buttons["myarc.split.separate.left"]
        XCTAssertTrue(separateButton.waitForExistence(timeout: timeout))
        separateButton.tap()

        XCTAssertTrue(waitUntilGone(leftHeader), "Left split header should dismiss on Separate Split")
        XCTAssertTrue(waitUntilGone(rightHeader), "Right split header should dismiss on Separate Split")
        XCTAssertTrue(alphaRow.waitForExistence(timeout: timeout), "First tab should survive split separation")
        XCTAssertTrue(betaRow.waitForExistence(timeout: timeout), "Second tab should survive split separation")
    }

    // MARK: - 5. Library and Settings navigation

    func testLibraryAndSettingsNavigation() {
        let app = launchCleanApp()

        // Library
        let libraryButton = app.buttons["myarc.spaceFooter.library"]
        XCTAssertTrue(libraryButton.waitForExistence(timeout: timeout))
        libraryButton.tap()

        XCTAssertTrue(
            app.staticTexts["No Archived Tabs"].waitForExistence(timeout: timeout),
            "Library should open on Archived Tabs section"
        )

        let spacesSection = app.staticTexts["Spaces"].firstMatch
        XCTAssertTrue(spacesSection.waitForExistence(timeout: timeout))
        spacesSection.tap()
        XCTAssertTrue(
            app.staticTexts["No Pins in this Space"].waitForExistence(timeout: timeout),
            "Spaces overview card should render"
        )

        let boostsSection = app.staticTexts["Boosts"].firstMatch
        XCTAssertTrue(boostsSection.waitForExistence(timeout: timeout))
        boostsSection.tap()
        XCTAssertTrue(
            app.staticTexts["No Boosts"].waitForExistence(timeout: timeout),
            "Boosts section should render"
        )

        let libraryDone = app.buttons["Done"]
        XCTAssertTrue(libraryDone.waitForExistence(timeout: timeout))
        libraryDone.tap()
        XCTAssertTrue(waitUntilGone(libraryDone))

        // Settings
        let addButton = app.buttons["myarc.spaceFooter.add"]
        XCTAssertTrue(addButton.waitForExistence(timeout: timeout))
        addButton.tap()

        let settingsItem = app.buttons["Settings…"]
        XCTAssertTrue(settingsItem.waitForExistence(timeout: timeout))
        settingsItem.tap()

        XCTAssertTrue(app.navigationBars["Settings"].waitForExistence(timeout: timeout))
        XCTAssertTrue(app.staticTexts["General"].waitForExistence(timeout: timeout))
        XCTAssertTrue(app.buttons["Manage Profiles…"].waitForExistence(timeout: timeout))

        // Scroll through the Settings form to verify lower sections render cleanly.
        let form = app.collectionViews.firstMatch.exists ? app.collectionViews.firstMatch : app.tables.firstMatch
        let syncToggle = app.switches["Enable iCloud Drive Sync"]
        if !syncToggle.isHittable { form.swipeUp() }
        XCTAssertTrue(syncToggle.waitForExistence(timeout: timeout))

        let blockerToggle = app.switches["Global Ad & Tracker Blocker"]
        if !blockerToggle.isHittable { form.swipeUp() }
        XCTAssertTrue(blockerToggle.waitForExistence(timeout: timeout))

        let arcImportButton = app.buttons["Import from Arc (StorableSidebar.json)…"]
        if !arcImportButton.isHittable { form.swipeUp() }
        XCTAssertTrue(arcImportButton.waitForExistence(timeout: timeout))

        let settingsDone = app.buttons["Done"]
        XCTAssertTrue(settingsDone.waitForExistence(timeout: timeout))
        settingsDone.tap()
        XCTAssertTrue(waitUntilGone(settingsDone))
    }

    // MARK: - 6. Orientation & Stage Manager layout sanity check

    func testOrientationAndStageManagerLayout() {
        let app = launchCleanApp()
        defer { XCUIDevice.shared.orientation = .landscapeLeft }

        func verifyLayout(_ label: String) {
            let window = app.windows.firstMatch
            XCTAssertTrue(window.waitForExistence(timeout: timeout), "\(label): window should exist")
            let windowFrame = window.frame

            let toggle = app.buttons["myarc.sidebar.toggle"]
            let addressPill = app.buttons["myarc.header.addressPill"]
            let siteControls = app.buttons["myarc.header.siteControls"]
            let newTab = app.buttons["myarc.sidebar.newTab"]
            let library = app.buttons["myarc.spaceFooter.library"]
            let add = app.buttons["myarc.spaceFooter.add"]

            for control in [toggle, addressPill, siteControls, newTab, library, add] {
                XCTAssertTrue(control.waitForExistence(timeout: timeout), "\(label): control missing")
                assertWithinWindow(control, windowFrame: windowFrame)
            }

            // Verify key sidebar controls do not overlap each other.
            XCTAssertFalse(
                toggle.frame.intersects(siteControls.frame),
                "\(label): toggle and site controls must not overlap"
            )
            XCTAssertFalse(
                addressPill.frame.intersects(newTab.frame),
                "\(label): address pill \(addressPill.frame) and new tab row \(newTab.frame) must not overlap"
            )
            XCTAssertFalse(
                library.frame.intersects(add.frame),
                "\(label): library and add buttons must not overlap"
            )
        }

        func waitForOrientation(landscape: Bool, label: String) {
            let window = app.windows.firstMatch
            XCTAssertTrue(window.waitForExistence(timeout: timeout), "\(label): window should exist")
            let deadline = Date().addingTimeInterval(timeout)
            while Date() < deadline {
                let frame = window.frame
                let matches = landscape ? (frame.width > frame.height) : (frame.height > frame.width)
                if matches { break }
                RunLoop.current.run(until: Date().addingTimeInterval(0.1))
            }
            RunLoop.current.run(until: Date().addingTimeInterval(0.4))
        }

        verifyLayout("Landscape initial")

        XCUIDevice.shared.orientation = .portrait
        waitForOrientation(landscape: false, label: "Portrait")
        verifyLayout("Portrait")

        // Verify sidebar collapse/restore also works cleanly in portrait.
        let toggle = app.buttons["myarc.sidebar.toggle"]
        let newTab = app.buttons["myarc.sidebar.newTab"]
        toggle.tap()
        XCTAssertTrue(waitUntilGone(newTab))
        XCTAssertTrue(toggle.waitForExistence(timeout: timeout))
        toggle.tap()
        XCTAssertTrue(newTab.waitForExistence(timeout: timeout))

        XCUIDevice.shared.orientation = .landscapeLeft
        waitForOrientation(landscape: true, label: "Landscape restored")
        verifyLayout("Landscape restored")
    }
}
