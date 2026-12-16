import MyArcCoreFFI
import SwiftUI

struct FolderRowView: View {
    @EnvironmentObject private var model: BrowserViewModel
    let folder: FolderDTO
    let depth: Int

    @State private var isHovered = false
    @State private var isDropTargeted = false
    @State private var isRenamePresented = false
    @State private var renameText = ""
    @State private var isNewSubfolderPresented = false
    @State private var newSubfolderName = ""
    @State private var isDeletePresented = false

    private var canAddSubfolder: Bool {
        depth < SidebarTreeBuilder.maxFolderDepth - 1
    }

    var body: some View {
        HStack(spacing: 6) {
            Image(systemName: folder.open ? "chevron.down" : "chevron.right")
                .font(.system(size: 9, weight: .bold))
                .frame(width: 12)
                .foregroundStyle(.secondary)
            Image(systemName: folder.open ? "folder.fill" : "folder")
                .font(.system(size: 12))
                .frame(width: 16)
            Text(folder.name)
                .font(.subheadline)
                .lineLimit(1)
                .truncationMode(.tail)
            Spacer(minLength: 0)
        }
        .padding(.leading, 8 + SidebarTreeBuilder.indent(for: depth))
        .padding(.trailing, 6)
        .frame(height: 34)
        .background(
            RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                .fill(
                    isDropTargeted
                        ? MyArcColors.primary.opacity(0.16)
                        : .primary.opacity(isHovered ? 0.05 : 0))
        )
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .onTapGesture {
            model.setFolderOpen(folder.id, open: !folder.open)
        }
        .contextMenu {
            Button("New Subfolder") {
                newSubfolderName = ""
                isNewSubfolderPresented = true
            }
            .disabled(!canAddSubfolder)
            Button("Rename Folder…") {
                renameText = folder.name
                isRenamePresented = true
            }
            Button(folder.open ? "Collapse" : "Expand") {
                model.setFolderOpen(folder.id, open: !folder.open)
            }
            Button("Delete Folder", role: .destructive) {
                isDeletePresented = true
            }
        }
        .draggable(SidebarDragPayload.folder(folder.id).encoded)
        .dropDestination(for: String.self) { payloads, _ in
            var handled = false
            for payload in payloads {
                if model.handleSidebarDrop(payload: payload, target: .folder(folder.id)) {
                    handled = true
                }
            }
            return handled
        } isTargeted: { isDropTargeted = $0 }
        .alert("Rename Folder", isPresented: $isRenamePresented) {
            TextField("Folder name", text: $renameText)
            Button("Cancel", role: .cancel) {}
            Button("Rename") { model.renameFolder(folder.id, name: renameText) }
        }
        .alert("New Subfolder", isPresented: $isNewSubfolderPresented) {
            TextField("Folder name", text: $newSubfolderName)
            Button("Cancel", role: .cancel) {}
            Button("Create") {
                model.createFolder(name: newSubfolderName, parentId: folder.id)
            }
        }
        .alert("Delete Folder?", isPresented: $isDeletePresented) {
            Button("Cancel", role: .cancel) {}
            Button("Delete", role: .destructive) { model.deleteFolder(folder.id) }
        } message: {
            Text("The folder and its subfolders are removed. Its Pins will be archived.")
        }
    }
}
