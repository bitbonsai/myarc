import MyArcStorage
import SwiftUI

struct ProfileManagerSheet: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss
    @State private var newProfileName = ""
    @State private var renamingProfile: ProfileRecord?
    @State private var renameText = ""
    @State private var profileToDelete: ProfileRecord?

    var body: some View {
        NavigationStack {
            List {
                Section {
                    HStack {
                        TextField("New Profile Name", text: $newProfileName)
                        Button("New Profile") {
                            let trimmed = newProfileName.trimmingCharacters(
                                in: .whitespacesAndNewlines)
                            guard !trimmed.isEmpty else { return }
                            if model.createProfile(named: trimmed) != nil {
                                newProfileName = ""
                            }
                        }
                        .buttonStyle(.borderless)
                        .disabled(
                            newProfileName.trimmingCharacters(in: .whitespacesAndNewlines)
                                .isEmpty)
                    }
                } header: {
                    Text("Profiles")
                } footer: {
                    Text("Each Profile keeps isolated cookies, logins & storage.")
                }

                Section {
                    ForEach(model.registry.profiles) { profile in
                        profileRow(profile)
                    }
                }
            }
            .navigationTitle("Manage Profiles")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
            .presentationDetents([.medium, .large])
            .alert(
                "Rename Profile", isPresented: Binding(
                    get: { renamingProfile != nil },
                    set: { if !$0 { renamingProfile = nil } })
            ) {
                TextField("Profile Name", text: $renameText)
                Button("Cancel", role: .cancel) { renamingProfile = nil }
                Button("Save") {
                    if let profile = renamingProfile {
                        model.renameProfile(profile.id, to: renameText)
                    }
                    renamingProfile = nil
                }
            }
            .alert(
                "Delete Profile?",
                isPresented: Binding(
                    get: { profileToDelete != nil },
                    set: { if !$0 { profileToDelete = nil } }),
                presenting: profileToDelete
            ) { profile in
                Button("Cancel", role: .cancel) { profileToDelete = nil }
                Button("Delete", role: .destructive) {
                    let id = profile.id
                    profileToDelete = nil
                    Task { await model.deleteProfile(id) }
                }
            } message: { profile in
                Text(
                    "Deleting “\(profile.name)” wipes its cookies, logins, and site data permanently."
                )
            }
        }
    }

    @ViewBuilder
    private func profileRow(_ profile: ProfileRecord) -> some View {
        let isActive = profile.id == model.registry.activeProfileID
        let count =
            model.registry.allProfileSpaces().first(where: { $0.profile.id == profile.id })?
            .spaces.count ?? 0
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text(profile.name).font(.headline)
                if isActive {
                    Text("Active")
                        .font(.caption.weight(.semibold))
                        .padding(.horizontal, 6).padding(.vertical, 2)
                        .background(MyArcColors.primary.opacity(0.16), in: Capsule())
                }
                Spacer()
                Text("\(count) \(count == 1 ? "Space" : "Spaces")")
                    .font(.caption).foregroundStyle(.secondary)
            }
            Text("Isolated cookies, logins & storage")
                .font(.caption).foregroundStyle(.secondary)
            HStack(spacing: 12) {
                if !isActive {
                    Button("Switch to Profile") { model.switchProfile(to: profile.id) }
                }
                Button("Rename") {
                    renameText = profile.name
                    renamingProfile = profile
                }
                Button("Delete", role: .destructive) {
                    profileToDelete = profile
                }
                .disabled(model.registry.profiles.count <= 1)
            }
            .buttonStyle(.borderless)
            .font(.caption)
        }
        .padding(.vertical, 4)
    }
}
