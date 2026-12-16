import MyArcCoreFFI
import MyArcFeatures
import MyArcStorage
@testable import MyArcWebEngine
import WebKit
import XCTest

@MainActor
final class ContentBlockerTests: XCTestCase {
    private func makeRoot() -> URL {
        FileManager.default.temporaryDirectory
            .appendingPathComponent("myarc-blocker-tests-\(UUID().uuidString)", isDirectory: true)
    }

    private func cleanup(_ root: URL) {
        try? FileManager.default.removeItem(at: root)
    }

    private func makeDefaults() -> UserDefaults {
        UserDefaults(suiteName: "myarc.blocker.tests.\(UUID().uuidString)")!
    }

    private func trackRuleList(_ identifier: String) {
        addTeardownBlock { @MainActor in
            guard let store = WKContentRuleListStore.default() else { return }
            try? await store.removeContentRuleList(forIdentifier: identifier)
        }
    }

    private func waitForRuleList(
        _ service: ContentBlockerService,
        profileID: UUID,
        timeout: TimeInterval = 5
    ) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if service.compiledRulesByProfile[profileID] != nil { return true }
            try? await Task.sleep(nanoseconds: 20_000_000)
        }
        return service.compiledRulesByProfile[profileID] != nil
    }

    func testDefaultRulesLoadAndCompileInWebKit() async throws {
        let data = try ContentBlockerService.loadDefaultRulesJSON()
        let rules = try JSONSerialization.jsonObject(with: data) as? [[String: Any]]
        XCTAssertNotNil(rules)
        XCTAssertFalse(rules?.isEmpty ?? true)
        let store = try XCTUnwrap(WKContentRuleListStore.default())
        let identifier = "myarc.blocker.test.\(UUID().uuidString)"
        trackRuleList(identifier)
        let compiled = try await store.compileContentRuleList(
            forIdentifier: identifier, encodedContentRuleList: String(decoding: data, as: UTF8.self))
        XCTAssertNotNil(compiled)
    }

    func testDisabledHostCreatesCompilableIgnorePreviousRulesRule() async throws {
        let base = try ContentBlockerService.loadDefaultRulesJSON()
        let json = try ContentBlockerRuleBuilder.buildCompiledJSON(
            baseRulesJSON: base, globalEnabled: true, disabledHosts: ["Example.COM"])
        let rules = try XCTUnwrap(
            try JSONSerialization.jsonObject(with: Data(json.utf8)) as? [[String: Any]])
        let ignoreRule = try XCTUnwrap(rules.last)
        let trigger = try XCTUnwrap(ignoreRule["trigger"] as? [String: Any])
        let action = try XCTUnwrap(ignoreRule["action"] as? [String: Any])
        XCTAssertEqual(action["type"] as? String, "ignore-previous-rules")
        XCTAssertEqual(trigger["url-filter"] as? String, ".*")
        let topURLs = try XCTUnwrap(trigger["if-top-url"] as? [String])
        XCTAssertTrue(topURLs.contains("^https?://([a-z0-9-]+\\.)*example\\.com(:[0-9]+)?/"))

        let store = try XCTUnwrap(WKContentRuleListStore.default())
        let identifier = "myarc.blocker.test.\(UUID().uuidString)"
        trackRuleList(identifier)
        let compiled = try await store.compileContentRuleList(
            forIdentifier: identifier, encodedContentRuleList: json)
        XCTAssertNotNil(compiled)

        let disabledJSON = try ContentBlockerRuleBuilder.buildCompiledJSON(
            baseRulesJSON: base, globalEnabled: false, disabledHosts: ["example.com"])
        XCTAssertEqual(disabledJSON, "[]")
    }

    func testSiteTogglePersistsAndRestoresOptimalLevel() async throws {
        let root = makeRoot()
        defer { cleanup(root) }
        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        trackRuleList(ContentBlockerService.identifier(for: session.id))
        let service = ContentBlockerService(userDefaults: makeDefaults())

        XCTAssertTrue(service.isBlockingEnabled(forHost: "example.com", in: session))
        try await service.setBlockingEnabled(false, forHost: "Example.COM", in: session)

        let saved = try Data(contentsOf: session.blockerDisabledHostsURL)
        let stored = try JSONDecoder().decode(BlockerProfileConfig.self, from: saved)
        XCTAssertEqual(stored.disabledHosts, ["example.com"])
        XCTAssertFalse(service.isBlockingEnabled(forHost: "example.com", in: session))
        XCTAssertEqual(service.blockingLevel(forHost: "example.com", in: session), 0)
        XCTAssertFalse(service.isBlockingEnabled(forHost: "www.example.com", in: session))
        XCTAssertEqual(service.blockingLevel(forHost: "www.example.com", in: session), 0)
        XCTAssertTrue(service.isBlockingEnabled(forHost: "other.com", in: session))

        let reloadedService = ContentBlockerService(userDefaults: makeDefaults())
        XCTAssertFalse(reloadedService.isBlockingEnabled(forHost: "example.com", in: session))

        try await service.setBlockingEnabled(true, forHost: "example.com", in: session)
        XCTAssertTrue(service.isBlockingEnabled(forHost: "example.com", in: session))
        XCTAssertEqual(
            service.blockingLevel(forHost: "example.com", in: session),
            WorkspaceEngine.blockerLevelFor(on: true, defaultLevel: 2))
        XCTAssertEqual(service.blockingLevel(forHost: "example.com", in: session), 2)
        let resaved = try JSONDecoder().decode(
            BlockerProfileConfig.self, from: Data(contentsOf: session.blockerDisabledHostsURL))
        XCTAssertEqual(resaved.disabledHosts, [])
    }

    func testGlobalDisableClearsCompiledListWithoutCrashing() async throws {
        let root = makeRoot()
        defer { cleanup(root) }
        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        trackRuleList(ContentBlockerService.identifier(for: session.id))
        let service = ContentBlockerService(userDefaults: makeDefaults())
        let controller = WKUserContentController()

        await service.compileAndAttach(to: controller, for: session)
        XCTAssertNotNil(service.compiledRulesByProfile[session.id])

        try await service.setGlobalBlockingEnabled(false, in: session)
        XCTAssertFalse(service.isGlobalBlockingEnabled)
        XCTAssertNil(service.compiledRulesByProfile[session.id])
        XCTAssertFalse(service.isBlockingEnabled(forHost: "example.com", in: session))

        await service.compileAndAttach(to: controller, for: session)
        XCTAssertNil(service.compiledRulesByProfile[session.id])

        try await service.setGlobalBlockingEnabled(true, in: session)
        XCTAssertTrue(service.isGlobalBlockingEnabled)
        XCTAssertNotNil(service.compiledRulesByProfile[session.id])
    }

    func testSwitchingToSecondProfilePreparesBlocker() async throws {
        let root = makeRoot()
        defer { cleanup(root) }
        let registry = try ProfileRegistry(rootURL: root)
        let personal = registry.activeSession
        let work = try registry.createProfile(name: "Work")
        trackRuleList(ContentBlockerService.identifier(for: personal.id))
        trackRuleList(ContentBlockerService.identifier(for: work.id))

        let model = BrowserViewModel(registry: registry, webPool: WebViewPool(maxLiveTabs: 4))
        _ = await waitForRuleList(model.contentBlocker, profileID: personal.id)
        XCTAssertNil(model.contentBlocker.compiledRulesByProfile[work.id])

        model.switchProfile(to: work.id)
        XCTAssertEqual(model.activeSession.id, work.id)
        let prepared = await waitForRuleList(model.contentBlocker, profileID: work.id)
        XCTAssertTrue(prepared)
        XCTAssertNotNil(model.contentBlocker.compiledRulesByProfile[work.id])
    }

    func testConcurrentPrepareThenGlobalDisableLeavesBlockingOff() async throws {
        let root = makeRoot()
        defer { cleanup(root) }
        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        trackRuleList(ContentBlockerService.identifier(for: session.id))
        let service = ContentBlockerService(userDefaults: makeDefaults())

        let prepareTask = Task { @MainActor in
            await service.prepare(for: session)
        }
        try await Task.sleep(nanoseconds: 20_000_000)
        try await service.setGlobalBlockingEnabled(false, in: session)
        await prepareTask.value
        try await Task.sleep(nanoseconds: 200_000_000)

        XCTAssertFalse(service.isGlobalBlockingEnabled)
        XCTAssertNil(service.compiledRulesByProfile[session.id])
    }

    func testCorruptJSONFallsBackToBackupAndCapThrows() async throws {
        let root = makeRoot()
        defer { cleanup(root) }
        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        trackRuleList(ContentBlockerService.identifier(for: session.id))
        let url = session.blockerDisabledHostsURL
        let config = BlockerProfileConfig(disabledHosts: ["example.com"])
        try ContentBlockerStore.save(config, to: url)
        try ContentBlockerStore.save(config, to: url)
        try AtomicFileStore.writeAtomically(Data("{not-json".utf8), to: url)
        XCTAssertEqual(ContentBlockerStore.load(from: url).disabledHosts, ["example.com"])

        let full = BlockerProfileConfig(
            disabledHosts: (0..<ContentBlockerRuleBuilder.maxDisabledHosts).map { "h\($0).test" })
        try ContentBlockerStore.save(full, to: url)
        let service = ContentBlockerService(userDefaults: makeDefaults())
        do {
            try await service.setBlockingEnabled(false, forHost: "extra.test", in: session)
            XCTFail("Expected disabled host cap error")
        } catch {
            XCTAssertEqual(error as? ContentBlockerRuleError, .tooManyDisabledHosts)
        }
    }
}
