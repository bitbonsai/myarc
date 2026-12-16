import MyArcCoreFFI
import MyArcStorage
import SwiftUI

struct CreateSpaceSheet: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss
    @State private var name = ""
    @State private var selectedProfileID: UUID?
    @State private var initializedProfile = false
    @State private var newProfileName = ""
    @State private var iconMode = IconMode.icons
    @State private var selectedNamedIcon = SpaceIconCatalog.pickerNamedIcons.first ?? "star"
    @State private var selectedEmoji = SpaceIconCatalog.pickerEmojis.first ?? "📖"
    @State private var customEmoji = ""
    @State private var draft = SpaceThemeDraft()
    @State private var usesTheme = false
    @State private var validationError: String?

    private enum IconMode: String, CaseIterable, Identifiable {
        case icons = "Icons"
        case emoji = "Emoji"
        var id: String { rawValue }
    }

    private var selectedIcon: SpaceIconDTO {
        switch iconMode {
        case .icons:
            return .named(selectedNamedIcon)
        case .emoji:
            let custom = customEmoji.trimmingCharacters(in: .whitespacesAndNewlines)
            return .emoji(custom.isEmpty ? selectedEmoji : custom)
        }
    }

    var body: some View {
        NavigationStack {
            Form {
                Section("Name") {
                    TextField("Space Name", text: $name)
                        .textInputAutocapitalization(.words)
                        .accessibilityIdentifier("myarc.createSpace.name")
                    if let validationError {
                        Text(validationError).font(.caption).foregroundStyle(MyArcColors.danger)
                    }
                }

                Section("Profile") {
                    Picker("Profile", selection: $selectedProfileID) {
                        ForEach(model.registry.profiles) { profile in
                            Text(profile.name).tag(Optional(profile.id))
                        }
                        Text("Create New Profile…").tag(Optional<UUID>.none)
                    }
                    if selectedProfileID == nil {
                        TextField("New Profile Name", text: $newProfileName)
                    }
                    Text("Several Spaces can share one Profile.")
                        .font(.caption).foregroundStyle(.secondary)
                }

                Section("Icon") {
                    Picker("Icon Kind", selection: $iconMode) {
                        ForEach(IconMode.allCases) { mode in
                            Text(mode.rawValue).tag(mode)
                        }
                    }
                    .pickerStyle(.segmented)
                    if iconMode == .icons {
                        LazyVGrid(
                            columns: Array(repeating: GridItem(.flexible()), count: 8), spacing: 8
                        ) {
                            ForEach(SpaceIconCatalog.pickerNamedIcons, id: \.self) { iconName in
                                Button {
                                    selectedNamedIcon = iconName
                                } label: {
                                    SpaceIconView(icon: .named(iconName), size: 18)
                                        .frame(width: 32, height: 32)
                                        .background(
                                            selectedNamedIcon == iconName
                                                ? MyArcColors.primary.opacity(0.16) : Color.clear,
                                            in: RoundedRectangle(cornerRadius: 6))
                                }
                                .buttonStyle(.plain)
                                .accessibilityLabel(iconName)
                            }
                        }
                    } else {
                        TextField("Custom emoji", text: $customEmoji)
                        LazyVGrid(
                            columns: Array(repeating: GridItem(.flexible()), count: 8), spacing: 8
                        ) {
                            ForEach(SpaceIconCatalog.pickerEmojis, id: \.self) { emoji in
                                Button {
                                    selectedEmoji = emoji
                                    customEmoji = ""
                                } label: {
                                    Text(emoji).font(.title3)
                                        .frame(width: 32, height: 32)
                                        .background(
                                            customEmoji.isEmpty && selectedEmoji == emoji
                                                ? MyArcColors.primary.opacity(0.16) : Color.clear,
                                            in: RoundedRectangle(cornerRadius: 6))
                                }
                                .buttonStyle(.plain)
                            }
                        }
                    }
                }

                Section("Theme") {
                    SpaceThemePickerView(
                        draft: $draft,
                        onPreview: { _ in usesTheme = true },
                        onReset: {
                            draft = SpaceThemeDraft()
                            usesTheme = false
                        })
                }
            }
            .navigationTitle("New Space")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Create") { create() }
                }
            }
            .presentationDetents([.medium, .large])
            .onAppear {
                guard !initializedProfile else { return }
                initializedProfile = true
                selectedProfileID = model.activeSession.id
            }
        }
    }

    private func create() {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            validationError = "Enter a Space name."
            return
        }
        guard trimmed.utf8.count <= 128 else {
            validationError = "Space name exceeds 128 UTF-8 bytes."
            return
        }
        guard !trimmed.unicodeScalars.contains(where: { CharacterSet.controlCharacters.contains($0) })
        else {
            validationError = "Space name cannot contain control characters."
            return
        }

        let icon = selectedIcon
        let theme: SpaceThemeDTO? = usesTheme ? draft.themeDTO : nil
        let color2: UInt32? = usesTheme ? draft.color2Value : nil
        let grain: UInt8 = usesTheme ? draft.grainValue : 0
        let angle: UInt16? = usesTheme && draft.useGradient ? draft.angleValue : nil

        do {
            let validator = try WorkspaceEngine()
            _ = try validator.createSpace(name: trimmed, icon: icon, theme: theme)
        } catch {
            validationError = error.localizedDescription
            return
        }

        var createdNewProfile = false
        let targetProfileID: UUID
        if let selectedProfileID {
            targetProfileID = selectedProfileID
        } else {
            let profileName = newProfileName.trimmingCharacters(in: .whitespacesAndNewlines)
            do {
                let session = try model.registry.createProfile(name: profileName)
                targetProfileID = session.record.id
                createdNewProfile = true
                self.selectedProfileID = targetProfileID
                newProfileName = ""
            } catch {
                validationError = error.localizedDescription
                return
            }
        }

        guard
            model.createSpace(
                name: trimmed, icon: icon, theme: theme, color2: color2, grain: grain,
                angle: angle, in: targetProfileID) != nil
        else {
            validationError = model.activeToast?.text ?? "Could not create Space."
            if createdNewProfile {
                Task { try? await model.registry.deleteProfile(targetProfileID) }
                selectedProfileID = model.activeSession.id
            }
            return
        }
        dismiss()
    }
}
