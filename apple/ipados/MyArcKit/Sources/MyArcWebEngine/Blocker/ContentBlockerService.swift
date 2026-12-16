import Combine
import Foundation
import MyArcCoreFFI
import MyArcStorage
import WebKit

@MainActor
public protocol ContentBlockerControlling: AnyObject {
    var isGlobalBlockingEnabled: Bool { get }
    func isBlockingEnabled(forHost host: String, in session: ProfileSession) -> Bool
    func blockingLevel(forHost host: String, in session: ProfileSession) -> Int32
    func setBlockingEnabled(_ enabled: Bool, forHost host: String, in session: ProfileSession) async throws
    func setGlobalBlockingEnabled(_ enabled: Bool, in session: ProfileSession) async throws
}

private final class WeakContentController {
    weak var value: WKUserContentController?

    init(_ value: WKUserContentController) {
        self.value = value
    }
}

@MainActor
public final class ContentBlockerService: ObservableObject, ContentBlockerControlling, WebTabConfigurationCustomizing {
    public static let defaultLevel: Int32 = 2
    private static let globalEnabledDefaultsKey = "myarc.blocker.global-enabled"

    @Published public var isGlobalBlockingEnabled: Bool {
        didSet { userDefaults.set(isGlobalBlockingEnabled, forKey: Self.globalEnabledDefaultsKey) }
    }

    public weak var webPool: WebViewPool?
    public var sessionProvider: ((UUID) -> ProfileSession?)?
    public private(set) var compiledRulesByProfile: [UUID: WKContentRuleList] = [:]

    private let store: WKContentRuleListStore
    private let userDefaults: UserDefaults
    private var configs: [UUID: BlockerProfileConfig] = [:]
    private var trackedControllers: [UUID: [WeakContentController]] = [:]
    private var rebuildGeneration: [UUID: UInt64] = [:]

    public init(
        store: WKContentRuleListStore = .default(),
        userDefaults: UserDefaults = .standard
    ) {
        self.store = store
        self.userDefaults = userDefaults
        self.isGlobalBlockingEnabled = userDefaults.object(forKey: Self.globalEnabledDefaultsKey) as? Bool ?? true
    }

    public static func loadDefaultRulesJSON() throws -> Data {
        guard let url = Bundle.module.url(forResource: "default-blocker-rules", withExtension: "json") else {
            throw ContentBlockerRuleError.invalidBaseRules
        }
        return try Data(contentsOf: url)
    }

    public static func identifier(for profileID: UUID) -> String {
        "myarc.blocker.\(profileID.uuidString)"
    }

    // MARK: - Switch state

    public func isBlockingEnabled(forHost host: String, in session: ProfileSession) -> Bool {
        guard isGlobalBlockingEnabled else { return false }
        let level = blockingLevel(forHost: host, in: session)
        return WorkspaceEngine.blockerSwitchState(level: level) == .on
    }

    public func blockingLevel(forHost host: String, in session: ProfileSession) -> Int32 {
        guard isGlobalBlockingEnabled else { return 0 }
        guard let normalized = ContentBlockerRuleBuilder.normalizeHost(host) else { return 0 }
        let config = config(for: session)
        let disabled = ContentBlockerRuleBuilder.isHostDisabled(normalized, disabledHosts: config.disabledHosts)
        return WorkspaceEngine.blockerLevelFor(on: !disabled, defaultLevel: config.defaultLevel)
    }

    public func setBlockingEnabled(_ enabled: Bool, forHost host: String, in session: ProfileSession) async throws {
        guard let normalized = ContentBlockerRuleBuilder.normalizeHost(host) else {
            throw ContentBlockerRuleError.invalidHost
        }
        var updated = config(for: session)
        let level = WorkspaceEngine.blockerLevelFor(on: enabled, defaultLevel: updated.defaultLevel)
        if WorkspaceEngine.blockerSwitchState(level: level) == .on {
            updated.disabledHosts.removeAll { $0 == normalized }
        } else if !updated.disabledHosts.contains(normalized) {
            guard updated.disabledHosts.count < ContentBlockerRuleBuilder.maxDisabledHosts else {
                throw ContentBlockerRuleError.tooManyDisabledHosts
            }
            updated.disabledHosts = ContentBlockerRuleBuilder.normalizeHosts(
                updated.disabledHosts + [normalized])
        }
        try ContentBlockerStore.save(updated, to: session.blockerDisabledHostsURL)
        configs[session.id] = updated
        objectWillChange.send()
        try await rebuild(profileID: session.id)
    }

    public func setGlobalBlockingEnabled(_ enabled: Bool, in session: ProfileSession) async throws {
        isGlobalBlockingEnabled = enabled
        _ = config(for: session)
        var profileIDs = Set(configs.keys)
        profileIDs.insert(session.id)
        if let pool = webPool {
            for key in pool.liveTabs.keys { profileIDs.insert(key.profileID) }
        }
        var firstError: Error?
        for profileID in profileIDs {
            do {
                try await rebuild(profileID: profileID)
            } catch {
                if firstError == nil { firstError = error }
            }
        }
        if let firstError { throw firstError }
    }

    // MARK: - Rule compilation & attachment

    public func compileAndAttach(to controller: WKUserContentController, for session: ProfileSession) async {
        track(controller, profileID: session.id)
        _ = config(for: session)
        do {
            try await rebuild(profileID: session.id)
        } catch {
            // rebuild detached stale rules before throwing; public hook is non-throwing.
        }
    }

    public func prepare(for session: ProfileSession) async {
        _ = config(for: session)
        do {
            try await rebuild(profileID: session.id)
        } catch {
            // rebuild detached stale rules before throwing; background preparation is best-effort.
        }
    }

    public func deleteProfile(_ profileID: UUID) async {
        rebuildGeneration[profileID] = (rebuildGeneration[profileID] ?? 0) &+ 1
        for controller in allControllers(for: profileID) {
            controller.removeAllContentRuleLists()
        }
        configs[profileID] = nil
        compiledRulesByProfile[profileID] = nil
        trackedControllers[profileID] = nil
        rebuildGeneration[profileID] = nil
        objectWillChange.send()
        try? await store.removeContentRuleList(forIdentifier: Self.identifier(for: profileID))
    }

    public func customize(
        configuration: WKWebViewConfiguration,
        userContentController: WKUserContentController,
        profileID: UUID,
        itemId: UInt64
    ) {
        track(userContentController, profileID: profileID)
        if isGlobalBlockingEnabled, let rules = compiledRulesByProfile[profileID] {
            userContentController.removeAllContentRuleLists()
            userContentController.add(rules)
        }
    }

    private func config(for session: ProfileSession) -> BlockerProfileConfig {
        if let cached = configs[session.id] { return cached }
        let loaded = ContentBlockerStore.load(from: session.blockerDisabledHostsURL)
        configs[session.id] = loaded
        return loaded
    }

    private func config(forProfileID profileID: UUID) -> BlockerProfileConfig {
        if let cached = configs[profileID] { return cached }
        guard let session = sessionProvider?(profileID) else { return BlockerProfileConfig() }
        let loaded = ContentBlockerStore.load(from: session.blockerDisabledHostsURL)
        configs[profileID] = loaded
        return loaded
    }

    private func track(_ controller: WKUserContentController, profileID: UUID) {
        var entries = trackedControllers[profileID] ?? []
        entries.removeAll { $0.value == nil || $0.value === controller }
        entries.append(WeakContentController(controller))
        trackedControllers[profileID] = entries
    }

    private func allControllers(for profileID: UUID) -> [WKUserContentController] {
        var result: [WKUserContentController] = []
        var seen = Set<ObjectIdentifier>()
        if let tracked = trackedControllers[profileID] {
            trackedControllers[profileID] = tracked.filter { $0.value != nil }
            for box in tracked {
                guard let controller = box.value else { continue }
                let id = ObjectIdentifier(controller)
                if seen.insert(id).inserted { result.append(controller) }
            }
        }
        if let pool = webPool {
            for (key, tab) in pool.liveTabs where key.profileID == profileID {
                let controller = tab.userContentController
                let id = ObjectIdentifier(controller)
                if seen.insert(id).inserted { result.append(controller) }
            }
        }
        return result
    }

    private func detach(profileID: UUID) {
        for controller in allControllers(for: profileID) {
            controller.removeAllContentRuleLists()
        }
        compiledRulesByProfile[profileID] = nil
    }

    private func rebuild(profileID: UUID) async throws {
        let generation = (rebuildGeneration[profileID] ?? 0) &+ 1
        rebuildGeneration[profileID] = generation

        guard isGlobalBlockingEnabled else {
            detach(profileID: profileID)
            return
        }

        let config = config(forProfileID: profileID)
        let list: WKContentRuleList
        do {
            let base = try Self.loadDefaultRulesJSON()
            let json = try ContentBlockerRuleBuilder.buildCompiledJSON(
                baseRulesJSON: base,
                globalEnabled: true,
                disabledHosts: config.disabledHosts)
            guard let compiled = try await store.compileContentRuleList(
                forIdentifier: Self.identifier(for: profileID),
                encodedContentRuleList: json)
            else {
                if rebuildGeneration[profileID] == generation {
                    detach(profileID: profileID)
                }
                return
            }
            list = compiled
        } catch {
            if rebuildGeneration[profileID] == generation {
                detach(profileID: profileID)
                throw error
            }
            return
        }

        guard rebuildGeneration[profileID] == generation, isGlobalBlockingEnabled else { return }
        compiledRulesByProfile[profileID] = list
        // Re-fetch after the await so tabs customized during compilation receive rules too.
        for controller in allControllers(for: profileID) {
            controller.removeAllContentRuleLists()
            controller.add(list)
        }
    }
}
