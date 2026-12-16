import Foundation
import MyArcFeatures
import MyArcStorage
import SwiftUI

@MainActor
private final class AppBootstrap: ObservableObject {
    static let shared = AppBootstrap()

    @Published var viewModel: BrowserViewModel?
    @Published var failure: String?

    private let storageRootURL: URL?
    private var syncCoordinator: ICloudSyncCoordinator?
    private var archiveScheduler: AutoArchiveScheduler?

    private init() {
        let isCleanUITest = ProcessInfo.processInfo.arguments.contains("--myarc-uitest-clean")
        if isCleanUITest {
            Self.resetUITestUserDefaults()
            storageRootURL = FileManager.default.temporaryDirectory
                .appendingPathComponent("myarc-uitest-\(UUID().uuidString)", isDirectory: true)
        } else {
            storageRootURL = nil
        }
    }

    func startIfNeeded() {
        guard viewModel == nil, failure == nil else { return }
        do {
            let registry = try ProfileRegistry(rootURL: storageRootURL)
            let coordinator = ICloudSyncCoordinator(registry: registry)
            let model = BrowserViewModel(registry: registry, syncCoordinator: coordinator)
            model.onTriggerSyncNow = { await coordinator.syncNow() }
            let scheduler = AutoArchiveScheduler(model: model)
            scheduler.start()
            syncCoordinator = coordinator
            archiveScheduler = scheduler
            viewModel = model
            Task { @MainActor in
                await model.refreshSubscribedFeedsInBackground()
            }
        } catch {
            failure = error.localizedDescription
        }
    }

    func handleSceneBecameActive() {
        archiveScheduler?.runPass()
        guard let viewModel else { return }
        Task { @MainActor in
            await viewModel.triggerSyncNow()
            await viewModel.refreshSubscribedFeedsInBackground()
        }
    }

    private static func resetUITestUserDefaults() {
        let defaults = UserDefaults.standard
        for key in defaults.dictionaryRepresentation().keys where key.hasPrefix("myarc.") {
            defaults.removeObject(forKey: key)
        }
    }
}

private struct AppRootContainer: View {
    @ObservedObject var bootstrap: AppBootstrap

    var body: some View {
        Group {
            if let viewModel = bootstrap.viewModel {
                BrowserRootView(viewModel: viewModel, managesAutoArchive: false)
            } else if let failure = bootstrap.failure {
                ContentUnavailableView(
                    "Workspace unavailable",
                    systemImage: "exclamationmark.triangle",
                    description: Text(failure)
                )
            } else {
                ProgressView()
            }
        }
        .task {
            bootstrap.startIfNeeded()
        }
    }
}

@main
struct MyArcIPadApp: App {
    @Environment(\.scenePhase) private var scenePhase
    private let bootstrap = AppBootstrap.shared

    var body: some Scene {
        WindowGroup {
            AppRootContainer(bootstrap: bootstrap)
        }
        .onChange(of: scenePhase) { _, phase in
            guard phase == .active else { return }
            bootstrap.handleSceneBecameActive()
        }
    }
}
