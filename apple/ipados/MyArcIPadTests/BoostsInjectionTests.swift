import MyArcCoreFFI
import MyArcStorage
@testable import MyArcFeatures
@testable import MyArcWebEngine
import WebKit
import XCTest

@MainActor
final class BoostsInjectionTests: XCTestCase {
    private func makeRoot() -> URL {
        FileManager.default.temporaryDirectory
            .appendingPathComponent("myarc-boost-tests-\(UUID().uuidString)", isDirectory: true)
    }

    private func cleanup(_ root: URL) {
        try? FileManager.default.removeItem(at: root)
    }

    private func waitUntil(
        timeout: TimeInterval = 5.0,
        pollNanoseconds: UInt64 = 25_000_000,
        _ condition: @escaping @MainActor () async -> Bool
    ) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if await condition() { return true }
            try? await Task.sleep(nanoseconds: pollNanoseconds)
        }
        return await condition()
    }

    private func injectedCSS(in tab: WebTabController) async -> String? {
        let result = try? await tab.webView.callAsyncJavaScript(
            "return document.getElementById('myarc-boost-css')?.textContent ?? null;",
            arguments: [:],
            in: nil,
            contentWorld: BoostInjector.contentWorld
        )
        return result as? String
    }

    private func makeSessionAndItem(_ registry: ProfileRegistry) throws -> (ProfileSession, UInt64) {
        let session = registry.activeSession
        let itemId = try session.workspace.addTemporaryItem(
            spaceId: session.sidebarSnapshot.currentSpace.id)
        try session.refreshSnapshot()
        return (session, itemId)
    }

    func testEnabledBoostInjectsStyleIntoMatchingOrigin() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let (session, itemId) = try makeSessionAndItem(registry)
        let origin = "https://example.test"
        let id = try session.boosts.create(name: "Example Invert", origins: [origin])
        _ = try session.boosts.update(
            boostId: id,
            appearance: BoostAppearanceDTO(colorMode: .invert, textScalePct: 125),
            hiddenSelectors: [".banner"]
        )
        try session.persistBoosts()

        let compiled = try session.boosts.compileForOrigin(origin: origin)
        XCTAssertFalse(compiled.isEmpty)
        XCTAssertTrue(compiled.contains("invert"))
        XCTAssertTrue(compiled.contains("125%"))
        XCTAssertTrue(compiled.contains(".banner"))

        let injector = BoostInjector(registry: registry)
        let pool = WebViewPool(
            configurationCustomizers: [injector],
            navigationInterceptors: [injector]
        )
        let tab = try XCTUnwrap(
            pool.liveTab(for: itemId, in: session, createIfNeeded: true)
        )
        tab.loadHTMLString(
            "<html><body><div class='banner'>Banner</div><p>Hello</p></body></html>",
            baseURL: URL(string: "https://example.test/")
        )

        let injected = await waitUntil {
            guard let css = await self.injectedCSS(in: tab) else { return false }
            return css.contains("invert") && css.contains("125%") && css.contains(".banner")
        }
        XCTAssertTrue(injected, "Expected #myarc-boost-css to contain compiled CSS")
    }

    func testDisablingBoostOrGlobalKillSwitchRemovesStyleWithoutReload() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let (session, itemId) = try makeSessionAndItem(registry)
        let origin = "https://example.test"
        let id = try session.boosts.create(name: "Toggle", origins: [origin])
        _ = try session.boosts.update(
            boostId: id, appearance: BoostAppearanceDTO(colorMode: .invert, textScalePct: 125))

        let injector = BoostInjector(registry: registry)
        let pool = WebViewPool(
            configurationCustomizers: [injector],
            navigationInterceptors: [injector]
        )
        let tab = try XCTUnwrap(pool.liveTab(for: itemId, in: session, createIfNeeded: true))
        tab.loadHTMLString(
            "<html><body><p>Hello</p></body></html>",
            baseURL: URL(string: "https://example.test/")
        )
        let appeared = await waitUntil {
            await self.injectedCSS(in: tab)?.isEmpty == false
        }
        XCTAssertTrue(appeared)

        _ = try session.boosts.setEnabled(boostId: id, enabled: false)
        await injector.applyCurrentBoosts(to: tab, in: session)
        let removed = await waitUntil {
            await self.injectedCSS(in: tab) == nil
        }
        XCTAssertTrue(removed, "Disabling the Boost must remove #myarc-boost-css without reload")

        _ = try session.boosts.setEnabled(boostId: id, enabled: true)
        await injector.applyCurrentBoosts(to: tab, in: session)
        let restored = await waitUntil {
            await self.injectedCSS(in: tab)?.isEmpty == false
        }
        XCTAssertTrue(restored)

        _ = try session.boosts.setGlobalEnabled(enabled: false)
        await injector.applyCurrentBoosts(to: tab, in: session)
        let removedByRustSwitch = await waitUntil {
            await self.injectedCSS(in: tab) == nil
        }
        XCTAssertTrue(removedByRustSwitch)

        _ = try session.boosts.setGlobalEnabled(enabled: true)
        let defaultsKey = BoostInjector.killSwitchDefaultsKey
        UserDefaults.standard.set(true, forKey: defaultsKey)
        defer { UserDefaults.standard.removeObject(forKey: defaultsKey) }
        await injector.applyCurrentBoosts(to: tab, in: session)
        let removedByUserDefaults = await waitUntil {
            await self.injectedCSS(in: tab) == nil
        }
        XCTAssertTrue(removedByUserDefaults)
    }

    func testBoostForOtherOriginDoesNotInjectIntoPage() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let (session, itemId) = try makeSessionAndItem(registry)
        let id = try session.boosts.create(name: "Other Site", origins: ["https://other.test"])
        _ = try session.boosts.update(
            boostId: id, appearance: BoostAppearanceDTO(colorMode: .invert))

        let injector = BoostInjector(registry: registry)
        let pool = WebViewPool(
            configurationCustomizers: [injector],
            navigationInterceptors: [injector]
        )
        let tab = try XCTUnwrap(pool.liveTab(for: itemId, in: session, createIfNeeded: true))
        tab.loadHTMLString(
            "<html><body><p>Hello</p></body></html>",
            baseURL: URL(string: "https://example.test/")
        )
        let loaded = await waitUntil {
            tab.presentation.currentURL?.host == "example.test" && !tab.presentation.isLoading
        }
        XCTAssertTrue(loaded)
        await injector.applyCurrentBoosts(to: tab, in: session)
        try? await Task.sleep(nanoseconds: 150_000_000)
        let css = await injectedCSS(in: tab)
        XCTAssertNil(css, "Boost scoped to other.test must not inject into example.test")
    }

    func testDisabledBoostRemainsListedAndReloadDoesNotReinjectStaleCSS() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let itemId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        _ = try session.workspace.setTemporaryPage(
            itemId: itemId, url: "https://example.test/", title: "Example")
        try session.workspace.selectItem(windowId: session.windowId, itemId: itemId)
        try session.refreshSnapshot()

        let origin = "https://example.test"
        let id = try session.boosts.create(name: "Toggle Keeps Listing", origins: [origin])
        _ = try session.boosts.update(
            boostId: id, appearance: BoostAppearanceDTO(colorMode: .invert))
        try session.persistBoosts()

        let model = BrowserViewModel(registry: registry)
        XCTAssertTrue(model.boostsForCurrentOrigin().boosts.contains(where: { $0.id == id }))
        let tab = try XCTUnwrap(model.activeTabController)

        tab.loadHTMLString(
            "<html><head><title>Boosted</title></head><body><p>Hello</p></body></html>",
            baseURL: URL(string: "https://example.test/")
        )
        let appeared = await waitUntil {
            await self.injectedCSS(in: tab)?.contains("invert") == true
        }
        XCTAssertTrue(appeared)

        model.setBoostEnabled(boostId: id, enabled: false)
        let removed = await waitUntil {
            await self.injectedCSS(in: tab) == nil
        }
        XCTAssertTrue(removed)
        let listed = model.boostsForCurrentOrigin().boosts.first(where: { $0.id == id })
        XCTAssertEqual(listed?.id, id)
        XCTAssertEqual(listed?.enabled, false)

        // Reload after disabling: the old document-end script must not re-inject a stale snapshot.
        tab.loadHTMLString(
            "<html><head><title>Reloaded</title></head><body><p>Hello again</p></body></html>",
            baseURL: URL(string: "https://example.test/")
        )
        let reloaded = await waitUntil {
            tab.presentation.title == "Reloaded" && !tab.presentation.isLoading
        }
        XCTAssertTrue(reloaded)
        try? await Task.sleep(nanoseconds: 250_000_000)
        let cssAfterReload = await injectedCSS(in: tab)
        XCTAssertNil(cssAfterReload, "Disabled Boost must not be re-injected by a stale WKUserScript")
        XCTAssertEqual(
            model.boostsForCurrentOrigin().boosts.first(where: { $0.id == id })?.enabled, false)
    }

    func testDisallowedCSSIsRejectedWithActionableError() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let id = try session.boosts.create(name: "Unsafe CSS", origins: ["https://example.test"])
        let blocked = "@import url(\"https://evil.test/x.css\");"

        let sanitized = try session.boosts.sanitizeCss(css: blocked)
        XCTAssertFalse(sanitized.findings.isEmpty)

        XCTAssertThrowsError(try session.boosts.update(boostId: id, customCss: blocked)) { error in
            let message = error.localizedDescription
            XCTAssertTrue(
                message.contains("blocked") && message.contains("@import"),
                "Expected actionable Rust error, got: \(message)"
            )
            XCTAssertTrue(message.contains("1"), "Expected line number in error: \(message)")
        }
    }
}
