import MyArcCoreFFI
import SwiftUI
import UIKit

private enum LibrarySection: String, CaseIterable, Identifiable {
    case archivedTabs = "Archived Tabs"
    case spaces = "Spaces"
    case boosts = "Boosts"

    var id: String { rawValue }

    var glyph: LucideGlyph {
        switch self {
        case .archivedTabs: return .archive
        case .spaces: return .layoutGrid
        case .boosts: return .paintbrush
        }
    }
}

struct LibrarySheetView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss
    @State private var selection: LibrarySection? = .archivedTabs

    var body: some View {
        NavigationSplitView {
            List(LibrarySection.allCases, selection: $selection) { section in
                Label {
                    Text(section.rawValue)
                } icon: {
                    LucideIcon(section.glyph, size: 18)
                }
                    .tag(section)
            }
            .navigationTitle("Library")
            .navigationBarTitleDisplayMode(.inline)
        } detail: {
            Group {
                switch selection ?? .archivedTabs {
                case .archivedTabs:
                    ArchivedTabsView(onClose: { dismiss() })
                case .spaces:
                    SpacesOverviewView(onClose: { dismiss() })
                case .boosts:
                    BoostsLibraryView()
                }
            }
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .navigationSplitViewStyle(.balanced)
    }
}

private struct SpacesOverviewView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.colorScheme) private var scheme
    var onClose: () -> Void

    private let columns = [GridItem(.adaptive(minimum: 220), spacing: 16)]

    var body: some View {
        let spaces = model.snapshot.spaces
        let allPins = model.snapshot.spacePins
        ScrollView {
            LazyVGrid(columns: columns, spacing: 16) {
                ForEach(spaces) { space in
                    spaceCard(space, allPins: allPins)
                }
            }
            .padding(20)
        }
        .navigationTitle("Spaces")
        .overlay {
            if spaces.isEmpty {
                ContentUnavailableView(
                    "No Spaces", systemImage: "square.grid.2x2",
                    description: Text("Create a Space from the sidebar footer."))
            }
        }
    }

    private func spaceCard(_ space: SpaceDTO, allPins: [ItemDTO]) -> some View {
        let pins = allPins.filter { item in
            if case .pin(let spaceId) = item.placement { return spaceId == space.id }
            return false
        }
        let tint = SidebarTintEngine.tint(
            dark: scheme == .dark, theme: space.theme, color2: space.themeColor2,
            grain: Int(space.themeGrain), angleDegrees: space.themeAngle.map(Int.init),
            isAgentDefault: space.agent, solid: true)
        let isCurrent = space.id == model.snapshot.currentSpace.id

        return VStack(alignment: .leading, spacing: 12) {
            Button {
                model.switchSpace(to: space.id)
                onClose()
            } label: {
                HStack(spacing: 10) {
                    SpaceIconView(icon: space.icon, size: 20)
                    Text(space.name)
                        .font(.headline)
                        .lineLimit(1)
                    Spacer(minLength: 0)
                    if isCurrent {
                        Text("Current")
                            .font(.caption2.weight(.semibold))
                            .padding(.horizontal, 6)
                            .padding(.vertical, 2)
                            .background(MyArcColors.primary.opacity(0.18), in: Capsule())
                    }
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)

            if pins.isEmpty {
                Text("No Pins in this Space")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(pins) { pin in
                        Button {
                            model.switchSpace(to: space.id)
                            model.selectItem(pin.id)
                            onClose()
                        } label: {
                            HStack(spacing: 6) {
                                Image(systemName: "pin")
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                                Text(pin.name.isEmpty ? (pin.title.isEmpty ? (pin.canonicalUrl ?? "") : pin.title) : pin.name)
                                    .font(.caption)
                                    .lineLimit(1)
                                Spacer(minLength: 0)
                            }
                            .padding(.vertical, 3)
                            .contentShape(Rectangle())
                        }
                        .buttonStyle(.plain)
                    }
                }
            }
        }
        .padding(16)
        .background {
            ZStack {
                SpaceThemeBackgroundView(tint: tint).opacity(0.65)
                Color(uiColor: .secondarySystemBackground).opacity(0.55)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous)
                .strokeBorder(
                    isCurrent ? MyArcColors.primary.opacity(0.5) : Color.primary.opacity(0.08),
                    lineWidth: 1)
        )
    }
}

private struct BoostsLibraryView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @State private var editingBoost: BoostDTO?

    var body: some View {
        let list = try? model.activeSession.boosts.list()
        let boosts = list?.boosts ?? []
        let globalEnabled = (list?.globalEnabled ?? false) && !model.boostsKillSwitchEnabled
        List {
            Section {
                if boosts.isEmpty {
                    ContentUnavailableView(
                        "No Boosts",
                        systemImage: "paintbrush",
                        description: Text("Create a Boost from Site Controls on any page."))
                }
                ForEach(boosts) { boost in
                    boostRow(boost, globalEnabled: globalEnabled)
                        .swipeActions(edge: .trailing, allowsFullSwipe: true) {
                            Button("Delete", role: .destructive) {
                                model.deleteBoost(boostId: boost.id)
                            }
                        }
                }
            } header: {
                Text("Boosts in \(model.activeSession.record.name)")
            } footer: {
                Text(
                    globalEnabled
                        ? "Tap a Boost to edit selectors, CSS, colors, and typography."
                        : "Boosts are disabled globally. Enable them in Settings or Site Controls.")
            }
        }
        .navigationTitle("Boosts")
        .sheet(item: $editingBoost) { boost in
            BoostEditorSheet(
                session: model.activeSession,
                boost: boost,
                onChange: { model.boostsDidChange() },
                onDeleted: { model.boostsDidChange() }
            )
            .environmentObject(model)
        }
    }

    private func boostRow(_ boost: BoostDTO, globalEnabled: Bool) -> some View {
        HStack(spacing: 12) {
            Button {
                editingBoost = model.boost(id: boost.id) ?? boost
            } label: {
                VStack(alignment: .leading, spacing: 2) {
                    Text(boost.name)
                        .font(.subheadline.weight(.medium))
                        .foregroundStyle(.primary)
                    Text(boost.origins.joined(separator: ", "))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            Toggle(
                "Enabled",
                isOn: Binding(
                    get: { boost.enabled },
                    set: { model.setBoostEnabled(boostId: boost.id, enabled: $0) }
                )
            )
            .labelsHidden()
            .disabled(!globalEnabled)
        }
    }
}
