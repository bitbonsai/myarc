import MyArcCoreFFI
import MyArcStorage
import SwiftUI

struct SpaceFooterView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @State private var showCreateSpace = false
    @State private var showProfiles = false
    @State private var showNewFolder = false
    @State private var newFolderName = ""
    @State private var editingSpace: EditingSpace?
    @State private var renamingSpace: RenamingSpace?
    @State private var renameText = ""

    private struct EditingSpace: Identifiable {
        let space: SpaceDTO
        let profileID: UUID
        var id: String { "\(profileID.uuidString)-\(space.id)" }
    }

    private struct RenamingSpace: Identifiable {
        let space: SpaceDTO
        let profileID: UUID
        var id: String { "\(profileID.uuidString)-\(space.id)" }
    }

    var body: some View {
        let currentProfileID = model.activeSession.id
        let otherProfiles = model.registry.allProfileSpaces().filter {
            $0.profile.id != currentProfileID && !$0.spaces.isEmpty
        }
        HStack(spacing: 4) {
            Button {
                model.isLibraryPresented = true
            } label: {
                LucideIcon(.archive)
                    .frame(width: 32, height: 44)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel("Library")
            .accessibilityIdentifier("myarc.spaceFooter.library")

            ScrollView(.horizontal) {
                HStack(spacing: 4) {
                    ForEach(model.snapshot.spaces) { space in
                        spaceButton(
                            space, profileID: currentProfileID, profileName: nil,
                            isActive: space.id == model.snapshot.currentSpace.id,
                            siblings: model.snapshot.spaces)
                    }
                    if !otherProfiles.isEmpty {
                        Divider().frame(width: 1, height: 16)
                        ForEach(otherProfiles, id: \.profile.id) { entry in
                            ForEach(entry.spaces) { space in
                                spaceButton(
                                    space, profileID: entry.profile.id,
                                    profileName: entry.profile.name, isActive: false,
                                    siblings: entry.spaces)
                            }
                        }
                    }
                }
            }
            .scrollIndicators(.hidden)

            Menu {
                Button("New Space…", systemImage: "plus.square") {
                    showCreateSpace = true
                }
                Button("New Folder", systemImage: "folder.badge.plus") {
                    newFolderName = ""
                    showNewFolder = true
                }
                Divider()
                Button("Manage Profiles…", systemImage: "person.2") {
                    showProfiles = true
                }
                Button("Settings…", systemImage: "gearshape") {
                    model.isSettingsPresented = true
                }
            } label: {
                LucideIcon(.plus)
                    .frame(width: 32, height: 44)
                    .contentShape(Rectangle())
            }
            .accessibilityLabel("Add")
            .accessibilityIdentifier("myarc.spaceFooter.add")
        }
        .frame(height: 44)
        .simultaneousGesture(
            DragGesture(minimumDistance: 24)
                .onEnded { value in
                    guard abs(value.translation.width) > 36,
                          abs(value.translation.width) > abs(value.translation.height) * 1.4
                    else { return }
                    let forward = value.translation.width < 0
                    if model.cycleSpace(forward: forward) {
                        UIImpactFeedbackGenerator(style: .light).impactOccurred()
                    }
                }
        )
        .sheet(isPresented: $showCreateSpace) {
            CreateSpaceSheet().environmentObject(model)
        }
        .sheet(isPresented: $showProfiles) {
            ProfileManagerSheet().environmentObject(model)
        }
        .sheet(item: $editingSpace) { item in
            SpaceThemeEditorSheet(space: item.space, profileID: item.profileID)
                .environmentObject(model)
        }
        .alert("New Folder", isPresented: $showNewFolder) {
            TextField("Folder Name", text: $newFolderName)
            Button("Cancel", role: .cancel) {}
            Button("Create") {
                let trimmed = newFolderName.trimmingCharacters(in: .whitespacesAndNewlines)
                guard !trimmed.isEmpty else { return }
                model.createFolder(named: trimmed)
            }
        }
        .alert(
            "Rename Space", isPresented: Binding(
                get: { renamingSpace != nil },
                set: { if !$0 { renamingSpace = nil } })
        ) {
            TextField("Space Name", text: $renameText)
            Button("Cancel", role: .cancel) { renamingSpace = nil }
            Button("Save") {
                if let item = renamingSpace {
                    model.renameSpace(item.space.id, to: renameText, in: item.profileID)
                }
                renamingSpace = nil
            }
        }
    }

    private func spaceButton(
        _ space: SpaceDTO, profileID: UUID, profileName: String?, isActive: Bool,
        siblings: [SpaceDTO]
    ) -> some View {
        let index = siblings.firstIndex(where: { $0.id == space.id }) ?? 0
        let label = profileName.map { "\(space.name) (\($0))" } ?? space.name
        return Button {
            model.switchSpace(to: space.id, in: profileID)
        } label: {
            SpaceIconView(icon: space.icon, size: 16)
                .frame(width: 28, height: 28)
                .background(
                    isActive ? AnyShapeStyle(.primary.opacity(0.16)) : AnyShapeStyle(Color.clear),
                    in: Capsule())
                .opacity(isActive ? 1 : 0.55)
                .frame(height: 44)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .help(label)
        .accessibilityLabel(label)
        .accessibilityIdentifier("myarc.spaceFooter.space.\(profileID.uuidString).\(space.id)")
        .accessibilityAddTraits(isActive ? .isSelected : [])
        .contextMenu {
            Button("Edit Space / Theme…", systemImage: "paintpalette") {
                editingSpace = EditingSpace(space: space, profileID: profileID)
            }
            Button("Rename Space…", systemImage: "pencil") {
                renameText = space.name
                renamingSpace = RenamingSpace(space: space, profileID: profileID)
            }
            Button("Move Left", systemImage: "arrow.left") {
                model.moveSpace(space.id, left: true, in: profileID)
            }
            .disabled(index == 0)
            Button("Move Right", systemImage: "arrow.right") {
                model.moveSpace(space.id, left: false, in: profileID)
            }
            .disabled(index + 1 >= siblings.count)
            Button("Delete Space", systemImage: "trash", role: .destructive) {
                _ = model.deleteSpace(space.id, in: profileID)
            }
            .disabled(siblings.count <= 1)
        }
    }
}
