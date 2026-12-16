import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import UniformTypeIdentifiers

enum ArcImportError: LocalizedError, Equatable {
    case tooLarge(maxBytes: Int)
    case notRegularFile
    case symlink

    var errorDescription: String? {
        switch self {
        case .tooLarge(let maxBytes):
            let mb = maxBytes / (1024 * 1024)
            return "That file is larger than \(mb) MB."
        case .notRegularFile:
            return "That file cannot be read."
        case .symlink:
            return "Symbolic links cannot be imported."
        }
    }
}

enum BoundedFileReader {
    static let maxSidebarBytes = 20 * 1024 * 1024
    static let maxOPMLBytes = 4 * 1024 * 1024

    static func read(from url: URL, maxBytes: Int) throws -> Data {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        let values = try url.resourceValues(forKeys: [
            .fileSizeKey, .isRegularFileKey, .isSymbolicLinkKey,
        ])
        if values.isSymbolicLink == true { throw ArcImportError.symlink }
        if values.isRegularFile == false { throw ArcImportError.notRegularFile }
        if let size = values.fileSize, size > maxBytes {
            throw ArcImportError.tooLarge(maxBytes: maxBytes)
        }
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        let data = try handle.read(upToCount: maxBytes + 1) ?? Data()
        guard data.count <= maxBytes else { throw ArcImportError.tooLarge(maxBytes: maxBytes) }
        return data
    }
}

struct ArcImportSheet: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss

    @State private var data: Data?
    @State private var preview: ArcImportPreviewDTO?
    @State private var isNewProfile = false
    @State private var showImporter = false
    @State private var isImporting = false
    @State private var errorMessage: String?

    var body: some View {
        NavigationStack {
            Group {
                if let preview {
                    previewContent(preview)
                } else {
                    pickerContent
                }
            }
            .navigationTitle("Import from Arc")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
            }
            .interactiveDismissDisabled(isImporting)
        }
        .fileImporter(isPresented: $showImporter, allowedContentTypes: [.json]) { result in
            handleImportResult(result)
        }
    }

    private var pickerContent: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                Image(systemName: "square.and.arrow.down.on.square")
                    .font(.largeTitle)
                    .foregroundStyle(MyArcColors.primary)
                Text(
                    "Export or copy StorableSidebar.json from Arc on your Mac (via iCloud Drive / AirDrop / Files) and pick it below."
                )
                .font(.body)
                Text("The file is only read. Arc on your Mac is never modified.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                if let errorMessage {
                    Text(errorMessage)
                        .font(.caption)
                        .foregroundStyle(MyArcColors.danger)
                }
                Button("Choose StorableSidebar.json…", systemImage: "doc.badge.plus") {
                    showImporter = true
                }
                .buttonStyle(.borderedProminent)
            }
            .frame(maxWidth: 520, alignment: .leading)
            .padding(24)
        }
    }

    private func previewContent(_ preview: ArcImportPreviewDTO) -> some View {
        Form {
            Section("What Will Be Imported") {
                if preview.isNoop {
                    Label("Everything in this file is already present.", systemImage: "checkmark.circle")
                        .foregroundStyle(.secondary)
                }
                importCount(
                    "Favorites", systemImage: "star",
                    detail: "\(preview.newFavoriteCount) to add, \(preview.keptFavoriteCount) kept")
                importCount(
                    "Spaces", systemImage: "square.grid.2x2",
                    detail:
                        "\(preview.newSpaceCount) to create, \(reusedSpaceCount(preview)) reused")
                importCount(
                    "Folders", systemImage: "folder",
                    detail: "\(preview.newFolderCount) new, \(preview.keptFolderCount) kept")
                importCount(
                    "Pins", systemImage: "pin",
                    detail:
                        "\(preview.newPinCount) new, \(preview.movedPinCount) moved, \(preview.keptPinCount) kept")
                if !preview.summary.isEmpty {
                    VStack(alignment: .leading, spacing: 4) {
                        ForEach(preview.summary, id: \.self) { line in
                            Text(line).font(.caption).foregroundStyle(.secondary)
                        }
                    }
                }
            }

            if !preview.skipped.isEmpty {
                Section("Skipped") {
                    ForEach(Array(preview.skipped.enumerated()), id: \.offset) { _, skipped in
                        VStack(alignment: .leading, spacing: 2) {
                            Text(skipped.url)
                                .font(.caption.monospaced())
                                .lineLimit(2)
                            if skipped.line > 0 {
                                Text("Line \(skipped.line)").font(.caption2).foregroundStyle(.secondary)
                            }
                        }
                    }
                }
            }

            Section("Profile") {
                Picker("Target Profile", selection: $isNewProfile) {
                    Text("Import into current Profile").tag(false)
                    Text("Create a new Profile for this import").tag(true)
                }
                .pickerStyle(.inline)
                .labelsHidden()
                .onChange(of: isNewProfile) { _, _ in refreshPreview() }
                if isNewProfile {
                    Text("A new Profile named “Arc Import” will be created.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if let errorMessage {
                    Text(errorMessage)
                        .font(.caption)
                        .foregroundStyle(MyArcColors.danger)
                }
            }

            Section {
                Button {
                    Task { await performImport() }
                } label: {
                    HStack {
                        Spacer()
                        if isImporting {
                            ProgressView()
                        } else {
                            Text("Import")
                        }
                        Spacer()
                    }
                }
                .disabled(isImporting)
            }
        }
    }

    private func importCount(_ title: String, systemImage: String, detail: String) -> some View {
        HStack(spacing: 12) {
            Image(systemName: systemImage)
                .foregroundStyle(MyArcColors.primary)
                .frame(width: 20)
            VStack(alignment: .leading, spacing: 2) {
                Text(title).font(.subheadline.weight(.medium))
                Text(detail).font(.caption).foregroundStyle(.secondary)
            }
        }
    }

    private func reusedSpaceCount(_ preview: ArcImportPreviewDTO) -> Int {
        preview.spaces.filter { $0.existingSpaceId != nil }.count
    }

    private func handleImportResult(_ result: Result<URL, Error>) {
        switch result {
        case .success(let url):
            do {
                let loaded = try BoundedFileReader.read(
                    from: url, maxBytes: BoundedFileReader.maxSidebarBytes)
                let preview = try ImportEngine.preview(loaded, in: model.activeSession.workspace)
                data = loaded
                self.preview = preview
                errorMessage = nil
            } catch {
                errorMessage = error.localizedDescription
            }
        case .failure(let error):
            errorMessage = error.localizedDescription
        }
    }

    private func refreshPreview() {
        guard let data else { return }
        do {
            let workspace: WorkspaceEngine
            if isNewProfile {
                workspace = try WorkspaceEngine()
            } else {
                workspace = model.activeSession.workspace
            }
            preview = try ImportEngine.preview(data, in: workspace)
            errorMessage = nil
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    private func performImport() async {
        guard let data else { return }
        isImporting = true
        defer { isImporting = false }
        do {
            let result = try await model.importArcSidebar(data, intoNewProfile: isNewProfile)
            model.showToast(
                result.isNoop ? "Arc import already up to date" : "Imported from Arc")
            dismiss()
        } catch {
            errorMessage = error.localizedDescription
        }
    }
}
