import MyArcCoreFFI
import SwiftUI

enum ArchivedDateBucket: String, CaseIterable, Identifiable, Equatable, Sendable {
    case today = "Today"
    case yesterday = "Yesterday"
    case thisWeek = "This Week"
    case earlier = "Earlier"

    var id: String { rawValue }
}

struct ArchivedTabGroup: Identifiable, Sendable {
    let bucket: ArchivedDateBucket
    let tabs: [ArchivedTabDTO]
    var id: String { bucket.rawValue }
}

enum ArchivedTabsOrganizer {
    private static let day: UInt64 = 86_400

    static func bucket(for tab: ArchivedTabDTO, nowSecs: UInt64) -> ArchivedDateBucket {
        let age = nowSecs > tab.archivedSecs ? nowSecs - tab.archivedSecs : 0
        if age < day { return .today }
        if age < 2 * day { return .yesterday }
        if age < 7 * day { return .thisWeek }
        return .earlier
    }

    static func grouped(_ tabs: [ArchivedTabDTO], nowSecs: UInt64) -> [ArchivedTabGroup] {
        let sorted = tabs.sorted { $0.archivedSecs > $1.archivedSecs }
        return ArchivedDateBucket.allCases.compactMap { bucket in
            let matching = sorted.filter { self.bucket(for: $0, nowSecs: nowSecs) == bucket }
            return matching.isEmpty ? nil : ArchivedTabGroup(bucket: bucket, tabs: matching)
        }
    }

    static func filter(
        _ tabs: [ArchivedTabDTO], query: String, spaceNames: [UInt64: String]
    ) -> [ArchivedTabDTO] {
        let needle = query.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !needle.isEmpty else { return tabs }
        return tabs.filter { tab in
            guard let host = URL(string: tab.url)?.host?.lowercased() else {
                return tab.title.lowercased().contains(needle)
                    || tab.url.lowercased().contains(needle)
                    || (spaceNames[tab.spaceId]?.lowercased().contains(needle) ?? false)
            }
            return tab.title.lowercased().contains(needle)
                || tab.url.lowercased().contains(needle)
                || host.contains(needle)
                || (spaceNames[tab.spaceId]?.lowercased().contains(needle) ?? false)
        }
    }
}

struct ArchivedTabsView: View {
    @EnvironmentObject private var model: BrowserViewModel
    var onClose: () -> Void = {}

    @State private var query = ""
    @State private var showClearConfirmation = false

    var body: some View {
        let now = UInt64(max(0, Date().timeIntervalSince1970))
        let all = (try? model.activeSession.workspace.archivedTabs(nowSecs: now)) ?? []
        let spaceNames = Dictionary(
            uniqueKeysWithValues: model.snapshot.spaces.map { ($0.id, $0.name) })
        let filtered = ArchivedTabsOrganizer.filter(all, query: query, spaceNames: spaceNames)
        let groups = ArchivedTabsOrganizer.grouped(filtered, nowSecs: now)

        VStack(spacing: 0) {
            HStack(spacing: 10) {
                Image(systemName: "magnifyingglass")
                    .foregroundStyle(.secondary)
                TextField("Search title, host, or Space", text: $query)
                    .textFieldStyle(.plain)
                if !query.isEmpty {
                    Button("Clear Search", systemImage: "xmark.circle.fill") { query = "" }
                        .labelStyle(.iconOnly)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(10)
            .background(Color.primary.opacity(0.06), in: RoundedRectangle(cornerRadius: 10))
            .padding(.horizontal, 16)
            .padding(.top, 12)

            HStack {
                Text("\(all.count) archived \(all.count == 1 ? "tab" : "tabs")")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Spacer()
                Button("Clear Archive", role: .destructive) {
                    showClearConfirmation = true
                }
                .font(.caption.weight(.semibold))
                .disabled(all.isEmpty)
            }
            .padding(.horizontal, 16)
            .padding(.vertical, 10)

            if all.isEmpty {
                ContentUnavailableView(
                    "No Archived Tabs",
                    systemImage: "archivebox",
                    description: Text("Closed Today tabs are archived here after their interval."))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else if filtered.isEmpty {
                ContentUnavailableView.search(text: query)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 16) {
                        ForEach(groups) { group in
                            VStack(alignment: .leading, spacing: 6) {
                                Text(group.bucket.rawValue)
                                    .font(.headline)
                                    .padding(.horizontal, 4)
                                ForEach(group.tabs) { tab in
                                    archivedRow(tab, spaceName: spaceNames[tab.spaceId])
                                }
                            }
                        }
                    }
                    .padding(.horizontal, 16)
                    .padding(.bottom, 24)
                }
            }
        }
        .navigationTitle("Archived Tabs")
        .confirmationDialog(
            "Clear Archive?",
            isPresented: $showClearConfirmation,
            titleVisibility: .visible
        ) {
            Button("Clear All Archived Tabs", role: .destructive) {
                model.clearArchivedTabs()
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("This removes every archived tab from this Profile.")
        }
    }

    private func archivedRow(_ tab: ArchivedTabDTO, spaceName: String?) -> some View {
        Button {
            if model.reopenArchivedTab(tab) != nil {
                onClose()
            }
        } label: {
            HStack(spacing: 12) {
                Image(systemName: "clock.arrow.circlepath")
                    .foregroundStyle(MyArcColors.primary)
                    .frame(width: 22)
                VStack(alignment: .leading, spacing: 2) {
                    Text(tab.title.isEmpty ? (URL(string: tab.url)?.host ?? tab.url) : tab.title)
                        .font(.subheadline.weight(.medium))
                        .lineLimit(1)
                    Text(subtitle(tab, spaceName: spaceName))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
                Spacer(minLength: 8)
                Image(systemName: "arrow.uturn.backward")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(.secondary)
            }
            .padding(10)
            .background(Color.primary.opacity(0.05), in: RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel("Reopen \(tab.title.isEmpty ? tab.url : tab.title)")
    }

    private func subtitle(_ tab: ArchivedTabDTO, spaceName: String?) -> String {
        let host = URL(string: tab.url)?.host ?? tab.url
        if let spaceName, !spaceName.isEmpty {
            return "\(host) · \(spaceName)"
        }
        return host
    }
}
