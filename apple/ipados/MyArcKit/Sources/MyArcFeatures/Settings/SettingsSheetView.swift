import Combine
import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import UniformTypeIdentifiers

struct OPMLExportDocument: FileDocument {
    static var readableContentTypes: [UTType] { [.xml] }

    var data: Data

    init(data: Data) {
        self.data = data
    }

    init(configuration: ReadConfiguration) throws {
        data = configuration.file.regularFileContents ?? Data()
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: data)
    }
}

struct SettingsSheetView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss

    @State private var showProfiles = false
    @State private var showArcImport = false
    @State private var showOPMLImporter = false
    @State private var showOPMLExporter = false
    @State private var exportDocument: OPMLExportDocument?
    @State private var archiveIntervalSeconds = AutoArchiveInterval.hours12.rawValue
    @State private var syncEnabled = false
    @State private var syncTodayTabs = true
    @State private var didLoad = false

    private var opmlType: UTType {
        UTType(filenameExtension: "opml") ?? .xml
    }

    private var availabilityPublisher: AnyPublisher<SyncAvailability, Never> {
        if let coordinator = model.syncCoordinator {
            return coordinator.state.$availability.eraseToAnyPublisher()
        }
        return Empty<SyncAvailability, Never>().eraseToAnyPublisher()
    }

    var body: some View {
        NavigationStack {
            Form {
                generalSection
                profilesSection
                syncSection
                privacySection
                importSection
            }
            .navigationTitle("Settings")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
            .onAppear(perform: loadState)
            .onReceive(availabilityPublisher) { _ in reconcileSyncState() }
            .onChange(of: model.activeSession.id) { _, _ in
                archiveIntervalSeconds = model.currentArchiveIntervalSeconds()
            }
            .onChange(of: archiveIntervalSeconds) { _, seconds in
                guard didLoad, seconds != model.currentArchiveIntervalSeconds() else { return }
                _ = model.setArchiveInterval(seconds: seconds)
            }
            .onChange(of: syncEnabled) { _, enabled in
                guard didLoad else { return }
                if let coordinator = model.syncCoordinator {
                    if coordinator.enabled != enabled {
                        coordinator.enabled = enabled
                    }
                    reconcileSyncState()
                } else {
                    UserDefaults.standard.set(enabled, forKey: ICloudSyncCoordinator.enabledKey)
                }
            }
            .onChange(of: syncTodayTabs) { _, enabled in
                guard didLoad else { return }
                if let coordinator = model.syncCoordinator {
                    if coordinator.syncTodayTabs != enabled {
                        coordinator.syncTodayTabs = enabled
                    }
                    reconcileSyncState()
                } else {
                    UserDefaults.standard.set(enabled, forKey: ICloudSyncCoordinator.todayKey)
                }
            }
            .sheet(isPresented: $showProfiles) {
                ProfileManagerSheet().environmentObject(model)
            }
            .sheet(isPresented: $showArcImport) {
                ArcImportSheet().environmentObject(model)
            }
            .fileImporter(
                isPresented: $showOPMLImporter,
                allowedContentTypes: [opmlType, .xml]
            ) { result in
                handleOPMLImport(result)
            }
            .fileExporter(
                isPresented: $showOPMLExporter,
                document: exportDocument,
                contentType: .xml,
                defaultFilename: "myarc-feeds.opml"
            ) { result in
                switch result {
                case .success:
                    model.showToast("Exported OPML feeds")
                case .failure(let error):
                    model.showToast(error.localizedDescription, isError: true)
                }
            }
        }
    }

    private var generalSection: some View {
        Section("General") {
            Picker(
                "Default Search Engine",
                selection: Binding(
                    get: { model.searchEngine },
                    set: { model.searchEngine = $0 }
                )
            ) {
                ForEach(SearchEngine.allCases) { engine in
                    Text(engine.displayName).tag(engine)
                }
            }
            Toggle(
                "Open cross-site links from Pins/Favorites in Peek",
                isOn: Binding(
                    get: { model.peekSettings.peekEnabled },
                    set: { model.setPeekSettings(peekEnabled: $0) }
                )
            )
            Toggle(
                "Shift+Click opens Peek",
                isOn: Binding(
                    get: { model.peekSettings.shiftClickEnabled },
                    set: { model.setPeekSettings(shiftClickEnabled: $0) }
                )
            )
        }
    }

    private var profilesSection: some View {
        Section("Profiles & Auto-Archive") {
            Button("Manage Profiles…") { showProfiles = true }
            Text("Active Profile: \(model.activeSession.record.name)")
                .font(.caption)
                .foregroundStyle(.secondary)
            Picker("Archive tabs after", selection: $archiveIntervalSeconds) {
                ForEach(AutoArchiveInterval.allCases) { interval in
                    Text(interval.displayName).tag(interval.rawValue)
                }
            }
        }
    }

    private var syncSection: some View {
        Section {
            Toggle("Enable iCloud Drive Sync", isOn: $syncEnabled)
            if syncEnabled {
                Toggle("Sync Today & Archived Tabs", isOn: $syncTodayTabs)
            }
            Text(
                "Syncs via your private iCloud Drive container. Cookies, logins, and passwords never leave your device."
            )
            .font(.caption)
            .foregroundStyle(.secondary)
            if let coordinator = model.syncCoordinator {
                SyncStatusContent(state: coordinator.state)
            } else {
                LocalOnlySyncStatus()
            }
        } header: {
            Label("iCloud Drive Sync", systemImage: "icloud")
        } footer: {
            Text("Zero account, zero server. iCloud Drive is optional and off by default.")
        }
    }

    private var privacySection: some View {
        Section {
            Toggle(
                "Global Ad & Tracker Blocker",
                isOn: Binding(
                    get: { model.isGlobalBlockingEnabled },
                    set: { enabled in
                        Task { @MainActor in
                            do {
                                try await model.setGlobalBlockingEnabled(
                                    enabled, in: model.activeSession)
                            } catch {
                                model.showToast(error.localizedDescription, isError: true)
                            }
                        }
                    }
                )
            )
            Toggle(
                "Global Boosts Kill Switch",
                isOn: Binding(
                    get: { !model.boostsGloballyEnabled },
                    set: { model.setBoostsGloballyEnabled(!$0) }
                )
            )
            if !model.boostsGloballyEnabled {
                Text("All Boosts are turned off across every site.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        } header: {
            Text("Privacy & Boosts")
        }
    }

    private var importSection: some View {
        Section("Import & Feeds") {
            Button("Import from Arc (StorableSidebar.json)…") {
                showArcImport = true
            }
            Button("Import OPML Feeds…") { showOPMLImporter = true }
            Button("Export OPML Feeds…") { exportOPML() }
        }
    }

    private func loadState() {
        guard !didLoad else { return }
        archiveIntervalSeconds = model.currentArchiveIntervalSeconds()
        if let coordinator = model.syncCoordinator {
            syncEnabled = coordinator.enabled
            syncTodayTabs = coordinator.syncTodayTabs
        } else {
            syncEnabled = UserDefaults.standard.bool(forKey: ICloudSyncCoordinator.enabledKey)
            syncTodayTabs =
                UserDefaults.standard.object(forKey: ICloudSyncCoordinator.todayKey) as? Bool ?? true
        }
        didLoad = true
    }

    private func reconcileSyncState() {
        guard let coordinator = model.syncCoordinator else { return }
        if syncEnabled != coordinator.enabled {
            syncEnabled = coordinator.enabled
        }
        if syncTodayTabs != coordinator.syncTodayTabs {
            syncTodayTabs = coordinator.syncTodayTabs
        }
    }

    private func exportOPML() {
        do {
            let data = try model.feedService.exportOPML(from: model.activeSession)
            exportDocument = OPMLExportDocument(data: data)
            showOPMLExporter = true
        } catch {
            model.showToast(error.localizedDescription, isError: true)
        }
    }

    private func handleOPMLImport(_ result: Result<URL, Error>) {
        switch result {
        case .success(let url):
            do {
                let data = try BoundedFileReader.read(
                    from: url, maxBytes: BoundedFileReader.maxOPMLBytes)
                let count = try model.feedService.importOPML(
                    data, in: model.activeSession, spaceId: model.snapshot.currentSpace.id)
                model.showToast(count == 0 ? "No feeds found in file" : "Imported \(count) feeds")
            } catch {
                model.showToast(error.localizedDescription, isError: true)
            }
        case .failure(let error):
            model.showToast(error.localizedDescription, isError: true)
        }
    }
}

private struct LocalOnlySyncStatus: View {
    let reason: String?

    init(reason: String? = nil) {
        self.reason = reason
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Local Only")
                .font(.caption.weight(.semibold))
                .padding(.horizontal, 8)
                .padding(.vertical, 3)
                .background(Color.primary.opacity(0.08), in: Capsule())
            if let reason, !reason.isEmpty {
                Text(reason)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            if Self.showsSignInHint(reason) {
                Text("Sign in to iCloud Drive in iPadOS Settings to sync across devices.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        }
        .padding(.vertical, 2)
    }

    private static func showsSignInHint(_ reason: String?) -> Bool {
        guard let reason, !reason.isEmpty else { return true }
        return reason.hasPrefix("iCloud Drive is unavailable")
            || reason.hasPrefix("iCloud sync has not started")
    }
}

private struct SyncStatusContent: View {
    @EnvironmentObject private var model: BrowserViewModel
    @ObservedObject var state: SyncState
    @State private var showActivity = false

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            switch state.availability {
            case .available:
                HStack(spacing: 8) {
                    Circle()
                        .fill(Color.green)
                        .frame(width: 8, height: 8)
                    Text("Syncing via your iCloud Drive")
                        .font(.subheadline.weight(.medium))
                }
                if let lastSyncedAt = state.lastSyncedAt {
                    Text("Last synced \(relative(lastSyncedAt))")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if let lastError = state.lastError {
                    Text(lastError)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                Button {
                    Task { await model.triggerSyncNow() }
                } label: {
                    HStack(spacing: 8) {
                        if state.isSyncing { ProgressView() }
                        Text(state.isSyncing ? "Syncing…" : "Sync Now")
                    }
                }
                .disabled(state.isSyncing)
            case .unavailableLocalOnly(let reason):
                LocalOnlySyncStatus(reason: reason)
            }

            DisclosureGroup("Recent Sync Activity", isExpanded: $showActivity) {
                if state.recentEvents.isEmpty {
                    Text("No sync events yet.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                } else {
                    ForEach(state.recentEvents) { event in
                        VStack(alignment: .leading, spacing: 2) {
                            Text("\(event.profileName) · \(event.fileKind.rawValue)")
                                .font(.caption.weight(.medium))
                            Text(event.summary)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                            Text(relative(event.timestamp))
                                .font(.caption2)
                                .foregroundStyle(.tertiary)
                        }
                        .padding(.vertical, 2)
                    }
                }
            }
        }
        .padding(.vertical, 2)
    }

    private func relative(_ date: Date) -> String {
        let formatter = RelativeDateTimeFormatter()
        formatter.unitsStyle = .full
        return formatter.localizedString(for: date, relativeTo: Date())
    }
}
