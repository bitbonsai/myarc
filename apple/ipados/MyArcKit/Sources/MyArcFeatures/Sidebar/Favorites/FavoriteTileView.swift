import MyArcCoreFFI
import MyArcWebEngine
import SwiftUI
import UIKit
import UniformTypeIdentifiers

public struct FavoriteTileView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.colorScheme) private var colorScheme

    public let item: ItemDTO
    public let presentation: TabPresentation
    public let isSelected: Bool
    public let onTap: @MainActor () -> Void
    public let onPreviewRequested: (@MainActor (ItemDTO, CGRect) -> Void)?
    public let onHoverEnded: (@MainActor () -> Void)?
    public let onPreviewNow: (@MainActor (ItemDTO, CGRect) -> Void)?

    @State private var isHovered = false
    @State private var isRenamePresented = false
    @State private var renameDraft = ""
    @State private var faviconData: Data?
    @State private var tileFrame: CGRect = .zero

    public init(
        item: ItemDTO,
        presentation: TabPresentation,
        isSelected: Bool,
        onTap: @escaping @MainActor () -> Void,
        onPreviewRequested: (@MainActor (ItemDTO, CGRect) -> Void)? = nil,
        onHoverEnded: (@MainActor () -> Void)? = nil,
        onPreviewNow: (@MainActor (ItemDTO, CGRect) -> Void)? = nil
    ) {
        self.item = item
        self.presentation = presentation
        self.isSelected = isSelected
        self.onTap = onTap
        self.onPreviewRequested = onPreviewRequested
        self.onHoverEnded = onHoverEnded
        self.onPreviewNow = onPreviewNow
    }

    private var pageURL: URL? {
        presentation.currentURL
            ?? item.canonicalUrl.flatMap(URL.init(string:))
            ?? presentation.faviconURL
    }

    private var previewURL: URL? {
        presentation.currentURL
            ?? item.canonicalUrl.flatMap(URL.init(string:))
    }

    private var supportsPreview: Bool {
        PreviewKind.detect(for: previewURL) != nil
    }

    private var badge: ResolvedUnreadBadge {
        resolveUnreadBadge(
            mode: item.unreadBadgeMode,
            titleBadge: presentation.titleBadge,
            domUnreadCount: presentation.domUnreadCount
        )
    }

    private var isLive: Bool {
        model.webPool.isTabLive(itemId: item.id, profileID: model.activeSession.id)
    }

    private var fillColor: Color {
        if isSelected { return .primary.opacity(0.18) }
        if isHovered { return colorScheme == .dark ? .white.opacity(0.18) : .black.opacity(0.09) }
        return colorScheme == .dark ? .white.opacity(0.12) : .black.opacity(0.06)
    }

    public var body: some View {
        GeometryReader { proxy in
            tileContent
                .frame(width: proxy.size.width, height: proxy.size.height)
                .onAppear { tileFrame = proxy.frame(in: .global) }
                .onChange(of: proxy.frame(in: .global)) { _, frame in tileFrame = frame }
                .onHover { hovering in
                    isHovered = hovering
                    if hovering {
                        onPreviewRequested?(item, proxy.frame(in: .global))
                    } else {
                        onHoverEnded?()
                    }
                }
        }
        .frame(height: 48)
        .alert("Rename Favorite", isPresented: $isRenamePresented) {
            TextField("Name", text: $renameDraft)
            Button("Save") { model.renameItem(item.id, name: renameDraft) }
            Button("Cancel", role: .cancel) {}
        }
        .task(id: "\(pageURL?.absoluteString ?? "")|\(presentation.faviconURL?.absoluteString ?? "")|\(model.activeSession.id.uuidString)") {
            guard let pageURL else {
                faviconData = nil
                return
            }
            let result = await FaviconFetcher.shared.fetch(
                for: pageURL,
                linkIconURL: presentation.faviconURL,
                profileID: model.activeSession.id
            )
            guard !Task.isCancelled else { return }
            if case .imageData(let data, _) = result {
                faviconData = data
            } else {
                faviconData = nil
            }
        }
    }

    private var tileContent: some View {
        ZStack {
            RoundedRectangle(cornerRadius: MyArcRadii.favoriteTile, style: .continuous)
                .fill(fillColor)
            if isSelected {
                RoundedRectangle(cornerRadius: MyArcRadii.favoriteTile, style: .continuous)
                    .strokeBorder(.primary.opacity(0.55), lineWidth: 1.5)
            }
            favicon
                .frame(width: 22, height: 22)
        }
        .overlay(alignment: .topTrailing) {
            UnreadBadgeView(badge: badge).padding(4)
        }
        .overlay(alignment: .topLeading) {
            if presentation.navigatedAwayFromCanonical {
                Circle()
                    .fill(.primary.opacity(0.85))
                    .frame(width: 6, height: 6)
                    .padding(5)
                    .accessibilityLabel("Navigated away from pinned URL")
            }
        }
        .contentShape(RoundedRectangle(cornerRadius: MyArcRadii.favoriteTile, style: .continuous))
        .onTapGesture { onTap() }
        .accessibilityElement(children: .combine)
        .accessibilityLabel(accessibilityTitle)
        .accessibilityAddTraits(accessibilityTraits)
        .accessibilityAction { onTap() }
        .contentShape(.contextMenuPreview, RoundedRectangle(cornerRadius: MyArcRadii.favoriteTile, style: .continuous))
        .contextMenu { contextMenuContent }
    }

    private var accessibilityTitle: String {
        let base = item.name.isEmpty
            ? (item.title.isEmpty ? (item.canonicalUrl ?? "Favorite") : item.title)
            : item.name
        var label = base
        if case .count(let text) = badge {
            label += ", \(text) unread"
        } else if badge == .dot {
            label += ", unread"
        }
        if presentation.navigatedAwayFromCanonical {
            label += ", navigated away"
        }
        return label
    }

    private var accessibilityTraits: AccessibilityTraits {
        var traits: AccessibilityTraits = .isButton
        if isSelected { _ = traits.insert(.isSelected) }
        return traits
    }

    @ViewBuilder
    private var favicon: some View {
        if let faviconData, let image = UIImage(data: faviconData) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .clipShape(RoundedRectangle(cornerRadius: 4, style: .continuous))
        } else {
            Text(FaviconFetcher.monogram(for: pageURL))
                .font(.system(size: 13, weight: .bold, design: .rounded))
                .foregroundStyle(.primary.opacity(0.85))
                .frame(width: 22, height: 22)
                .background(.primary.opacity(0.10), in: RoundedRectangle(cornerRadius: 4, style: .continuous))
        }
    }

    @ViewBuilder
    private var contextMenuContent: some View {
        if presentation.navigatedAwayFromCanonical {
            Button("Reset to Pinned URL", systemImage: "arrow.uturn.backward") {
                model.resetItemToCanonical(item.id)
            }
        }
        Button("Copy URL", systemImage: "doc.on.doc") {
            guard let raw = item.canonicalUrl ?? presentation.currentURL?.absoluteString,
                let url = URL(string: raw)
            else { return }
            UIPasteboard.general.setItems([[
                UTType.url.identifier: url,
                UTType.plainText.identifier: url.absoluteString,
            ]])
            model.showToast("URL copied")
        }
        Button("Rename…", systemImage: "pencil") {
            renameDraft = item.name
            isRenamePresented = true
        }
        Menu("Unread Badge", systemImage: "bell") {
            badgeModeButton("Count", mode: .count)
            badgeModeButton("Dot", mode: .dot)
            badgeModeButton("Off", mode: .off)
        }
        Button("Move to Space Pins", systemImage: "pin") {
            model.setPlacement(item.id, placement: .pin(spaceId: model.snapshot.currentSpace.id))
        }
        if supportsPreview, let previewHandler = onPreviewNow ?? onPreviewRequested {
            Button("Preview", systemImage: "eye") {
                previewHandler(item, tileFrame)
            }
        }
        if isLive {
            Button("Close Tab", systemImage: "xmark") {
                model.closeItem(item.id)
            }
        }
        Button("Remove from Favorites", systemImage: "trash", role: .destructive) {
            model.removeSavedItem(item.id)
        }
    }

    private func badgeModeButton(_ title: String, mode: UnreadBadgeModeDTO) -> some View {
        Button {
            model.setUnreadBadgeMode(item.id, mode: mode)
        } label: {
            if item.unreadBadgeMode == mode {
                Label(title, systemImage: "checkmark")
            } else {
                Text(title)
            }
        }
    }
}
