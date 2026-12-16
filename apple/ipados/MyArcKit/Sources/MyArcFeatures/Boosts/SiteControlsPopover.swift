import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import WebKit

struct SiteControlsPopover: View {
    @EnvironmentObject private var model: BrowserViewModel
    @State private var editingBoost: BoostDTO?
    @State private var isClearing = false

    var body: some View {
        let url = model.currentSiteURL
        let siteHost = model.currentSiteHost
        let hasSite = siteHost != nil
        let host = siteHost ?? "No site"
        let boosts = model.boostsForCurrentOrigin()
        let boostsDisabled = !model.boostsGloballyEnabled

        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                siteHeader(url: url, host: host, hasSite: hasSite)
                Divider()
                blockerSection(host: host, isAvailable: hasSite)
                Divider()
                boostsSection(host: host, isAvailable: hasSite, result: boosts, disabled: boostsDisabled)
                Divider()
                siteDataSection(url: url, host: host, isAvailable: hasSite)
            }
            .padding(16)
        }
        .frame(width: 300)
        .background(Color(uiColor: .systemBackground))
        .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.popover, style: .continuous))
        .sheet(item: $editingBoost) { boost in
            BoostEditorSheet(
                session: model.activeSession,
                boost: boost,
                onChange: { model.boostsDidChange() },
                onDeleted: { model.boostsDidChange() }
            )
        }
    }

    private func siteHeader(url: URL?, host: String, hasSite: Bool) -> some View {
        let secure = hasSite && url?.scheme?.lowercased() == "https"
        return VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 8) {
                Image(systemName: secure ? "lock.fill" : "lock.open")
                    .font(.caption)
                    .foregroundStyle(secure ? MyArcColors.primary : .secondary)
                Text(host)
                    .font(.headline)
                    .lineLimit(1)
            }
            Text(!hasSite ? "No site selected" : (secure ? "Secure HTTPS connection" : "Not HTTPS"))
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }

    private func blockerSection(host: String, isAvailable: Bool) -> some View {
        Toggle(
            "Ad & Tracker Blocker",
            isOn: Binding(
                get: { model.isBlockerEnabled(forHost: host) },
                set: { model.setBlockerEnabled($0, forHost: host) }
            )
        )
        .disabled(!isAvailable)
    }

    private func boostsSection(
        host: String,
        isAvailable: Bool,
        result: (globalEnabled: Bool, boosts: [BoostDTO]),
        disabled: Bool
    ) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("Boosts for this site").font(.headline)
                Spacer()
                Toggle(
                    "Boosts globally",
                    isOn: Binding(
                        get: { model.boostsGloballyEnabled },
                        set: { model.setBoostsGloballyEnabled($0) }
                    )
                )
                .labelsHidden()
            }
            if disabled {
                Text(
                    model.boostsKillSwitchEnabled
                        ? "Boosts are turned off globally."
                        : "Boosts are disabled in the global switch."
                )
                .font(.caption)
                .foregroundStyle(.secondary)
            }
            if result.boosts.isEmpty {
                Text("No Boosts target this origin.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            ForEach(result.boosts, id: \.id) { boost in
                HStack(spacing: 8) {
                    Toggle(
                        boost.name,
                        isOn: Binding(
                            get: { boost.enabled },
                            set: { model.setBoostEnabled(boostId: boost.id, enabled: $0) }
                        )
                    )
                    .disabled(disabled)
                    Button("Edit") {
                        editingBoost = model.boost(id: boost.id) ?? boost
                    }
                    .font(.caption)
                    .buttonStyle(.borderless)
                }
            }
            Button("New Boost for \(host)") {
                guard let id = model.createBoostForCurrentOrigin() else { return }
                if let created = model.boost(id: id) {
                    editingBoost = created
                }
            }
            .buttonStyle(.borderless)
            .disabled(!isAvailable || model.currentBoostOrigin == nil)
        }
    }

    private func siteDataSection(url: URL?, host: String, isAvailable: Bool) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Site Data").font(.headline)
            Button("Clear Cookies for Site") {
                guard let url, isAvailable else { return }
                isClearing = true
                Task { @MainActor in
                    await model.clearCookiesForSite(url)
                    isClearing = false
                }
            }
            .buttonStyle(.borderless)
            .disabled(!isAvailable || isClearing)
            Button("Clear Cache for Site") {
                guard let url, isAvailable else { return }
                isClearing = true
                Task { @MainActor in
                    await model.clearCacheForSite(url)
                    isClearing = false
                }
            }
            .buttonStyle(.borderless)
            .disabled(!isAvailable || isClearing)
            Text("Clears data only for \(host) in this Profile.")
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }
}
