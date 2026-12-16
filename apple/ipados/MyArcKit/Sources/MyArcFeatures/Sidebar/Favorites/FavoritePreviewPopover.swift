import MyArcCoreFFI
import MyArcWebEngine
import SwiftUI

@MainActor
public struct FavoritePreviewPopover: View {
    public static let width: CGFloat = 280
    public static let maxListHeight: CGFloat = 296
    public static let cornerRadius: CGFloat = MyArcRadii.popover

    @EnvironmentObject private var model: BrowserViewModel

    public let item: ItemDTO
    private let onOpen: @MainActor () -> Void
    private let onDismiss: @MainActor () -> Void
    private let onHoverChanged: @MainActor (Bool) -> Void

    @State private var payload: FavoritePreviewPayload?
    @State private var isLoading = true

    public init(
        item: ItemDTO,
        onOpen: @escaping @MainActor () -> Void,
        onDismiss: @escaping @MainActor () -> Void,
        onHoverChanged: @escaping @MainActor (Bool) -> Void
    ) {
        self.item = item
        self.onOpen = onOpen
        self.onDismiss = onDismiss
        self.onHoverChanged = onHoverChanged
    }

    private var liveTab: WebTabController? {
        model.webPool.liveTabs[ProfileTabKey(profileID: model.activeSession.id, itemId: item.id)]
    }

    private var canPreview: Bool {
        guard let tab = liveTab, tab.hasCommittedDocument else { return false }
        return PreviewKind.detect(for: tab.committedURL) != nil
    }

    private var loadToken: String {
        let tab = liveTab
        return [
            tab?.hasCommittedDocument == true ? "1" : "0",
            tab?.committedURL?.absoluteString ?? item.canonicalUrl ?? "",
        ].joined(separator: "|")
    }

    public var body: some View {
        Group {
            if !canPreview {
                promptView
            } else if isLoading {
                loadingView
            } else {
                switch payload {
                case .some(.mail(let kind, let messages)):
                    mailView(kind: kind, messages: messages)
                case .some(.calendar(_, let events)):
                    calendarView(events: events)
                case .none:
                    unavailableView
                }
            }
        }
        .frame(width: Self.width)
        .background(.regularMaterial)
        .clipShape(RoundedRectangle(cornerRadius: Self.cornerRadius, style: .continuous))
        .onHover { hovering in onHoverChanged(hovering) }
        .task(id: loadToken) { await loadPreview() }
    }

    private var promptView: some View {
        VStack(spacing: 10) {
            Text("Open to preview")
                .font(.system(size: 13, weight: .medium))
                .foregroundStyle(.secondary)
            Button("Open") {
                onOpen()
                onDismiss()
            }
            .buttonStyle(.borderedProminent)
            .controlSize(.small)
        }
        .padding(.vertical, 22)
        .padding(.horizontal, 16)
        .frame(maxWidth: .infinity)
    }

    private var loadingView: some View {
        HStack(spacing: 8) {
            ProgressView()
            Text("Loading preview")
                .font(.system(size: 12))
                .foregroundStyle(.secondary)
        }
        .frame(maxWidth: .infinity, minHeight: 84)
    }

    private var unavailableView: some View {
        Text("Preview unavailable")
            .font(.system(size: 12))
            .foregroundStyle(.secondary)
            .frame(maxWidth: .infinity, minHeight: 84)
    }

    private func mailView(kind: PreviewKind, messages: [MailPreviewMessage]) -> some View {
        VStack(spacing: 0) {
            header(
                title: kind == .gmail ? "Inbox" : "Imbox",
                accessibilityLabel: "Compose",
                systemImage: "square.and.pencil",
                action: { compose(kind: kind) }
            )
            Divider()
            if messages.isEmpty {
                Text(kind == .gmail ? "No messages" : "Imbox is clear")
                    .font(.system(size: 12))
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, minHeight: 76)
            } else {
                let listHeight = min(
                    max(CGFloat(messages.count) * 70 + 4, 52),
                    Self.maxListHeight
                )
                List {
                    ForEach(messages) { message in
                        mailRow(message, kind: kind)
                    }
                }
                .listStyle(.plain)
                .scrollContentBackground(.hidden)
                .environment(\.defaultMinListRowHeight, 0)
                .frame(height: listHeight)
            }
        }
    }

    @ViewBuilder
    private func mailRow(_ message: MailPreviewMessage, kind: PreviewKind) -> some View {
        let row = MailRowView(
            message: message,
            showActions: kind == .gmail,
            onOpen: { openMail(message, kind: kind, action: .open) },
            onReply: { openMail(message, kind: kind, action: .reply) },
            onDelete: { deleteMail(message, kind: kind) }
        )
        if kind == .gmail {
            row
                .listRowInsets(EdgeInsets())
                .listRowSeparator(.hidden)
                .listRowBackground(Color.clear)
                .swipeActions(edge: .trailing, allowsFullSwipe: false) {
                    Button(role: .destructive) {
                        deleteMail(message, kind: kind)
                    } label: {
                        Label("Delete", systemImage: "trash")
                    }
                    Button {
                        openMail(message, kind: kind, action: .reply)
                    } label: {
                        Label("Reply", systemImage: "arrowshape.turn.up.left")
                    }
                }
        } else {
            row
                .listRowInsets(EdgeInsets())
                .listRowSeparator(.hidden)
                .listRowBackground(Color.clear)
        }
    }

    private func calendarView(events: [CalendarPreviewEvent]) -> some View {
        VStack(spacing: 0) {
            header(
                title: "Today",
                accessibilityLabel: "Create Event",
                systemImage: "plus",
                action: { createEvent() }
            )
            Divider()
            if events.isEmpty {
                Text("No upcoming events in the next 6 hours")
                    .font(.system(size: 12))
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
                    .padding(.horizontal, 16)
                    .frame(maxWidth: .infinity, minHeight: 84)
            } else {
                ScrollView {
                    VStack(spacing: 6) {
                        ForEach(events) { event in
                            calendarEventCard(event)
                        }
                    }
                    .padding(8)
                }
                .frame(
                    height: min(
                        CGFloat(events.count) * 54 + 16,
                        Self.maxListHeight
                    )
                )
            }
        }
    }

    private func calendarEventCard(_ event: CalendarPreviewEvent) -> some View {
        HStack(spacing: 8) {
            Button {
                openEvent(event)
            } label: {
                VStack(alignment: .leading, spacing: 2) {
                    Text(event.title)
                        .font(.system(size: 13, weight: .semibold))
                        .lineLimit(2)
                    Text(event.timeLabel)
                        .font(.system(size: 11))
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            if let joinURL = event.joinURL {
                Button {
                    model.openURLInNewTab(joinURL)
                    onDismiss()
                } label: {
                    Text("Join")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(.white)
                        .padding(.horizontal, 9)
                        .padding(.vertical, 5)
                        .background(MyArcColors.primary, in: Capsule())
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Join \(event.title)")
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 8)
        .background(
            RoundedRectangle(cornerRadius: 9, style: .continuous)
                .fill(Color(rgb24: event.accentRGB24).opacity(0.22))
        )
    }

    private func header(
        title: String,
        accessibilityLabel: String,
        systemImage: String,
        action: @escaping @MainActor () -> Void
    ) -> some View {
        HStack {
            Text(title)
                .font(.system(size: 15, weight: .semibold))
            Spacer()
            Button(action: action) {
                Image(systemName: systemImage)
                    .font(.system(size: 14, weight: .medium))
                    .frame(width: 28, height: 28)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel(accessibilityLabel)
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 8)
    }

    private func loadPreview() async {
        guard canPreview, let tab = liveTab else {
            payload = nil
            isLoading = false
            return
        }
        isLoading = true
        let result = await FavoritePreviewExtractor().extract(from: tab)
        guard !Task.isCancelled else { return }
        payload = result
        isLoading = false
    }

    private func openMail(_ message: MailPreviewMessage, kind: PreviewKind, action: MailRowAction) {
        guard let tab = liveTab else { return }
        model.selectItem(item.id)
        let extractor = FavoritePreviewExtractor()
        Task { @MainActor in
            _ = await extractor.openMailRow(
                index: message.index,
                kind: kind,
                action: action,
                in: tab
            )
        }
        onDismiss()
    }

    private func deleteMail(_ message: MailPreviewMessage, kind: PreviewKind) {
        guard let tab = liveTab else { return }
        let extractor = FavoritePreviewExtractor()
        Task { @MainActor in
            let deleted = await extractor.openMailRow(
                index: message.index,
                kind: kind,
                action: .delete,
                in: tab
            )
            guard deleted, case .some(.mail(let mailKind, var messages)) = payload else {
                return
            }
            messages.removeAll { $0.index == message.index }
            payload = .mail(kind: mailKind, messages: messages)
        }
    }

    private func compose(kind: PreviewKind) {
        guard let tab = liveTab else { return }
        model.selectItem(item.id)
        let extractor = FavoritePreviewExtractor()
        Task { @MainActor in
            await extractor.composeMail(kind: kind, in: tab)
        }
        onDismiss()
    }

    private func openEvent(_ event: CalendarPreviewEvent) {
        guard let tab = liveTab else { return }
        model.selectItem(item.id)
        let extractor = FavoritePreviewExtractor()
        Task { @MainActor in
            _ = await extractor.openCalendarEvent(index: event.index, in: tab)
        }
        onDismiss()
    }

    private func createEvent() {
        guard let tab = liveTab else { return }
        model.selectItem(item.id)
        let extractor = FavoritePreviewExtractor()
        Task { @MainActor in
            await extractor.createCalendarEvent(in: tab)
        }
        onDismiss()
    }
}

@MainActor
private struct MailRowView: View {
    let message: MailPreviewMessage
    let showActions: Bool
    let onOpen: @MainActor () -> Void
    let onReply: @MainActor () -> Void
    let onDelete: @MainActor () -> Void

    @State private var isHovered = false

    var body: some View {
        HStack(spacing: 4) {
            Button(action: onOpen) {
                rowContent
            }
            .buttonStyle(.plain)

            if showActions && isHovered {
                HStack(spacing: 0) {
                    Button(action: onReply) {
                        Image(systemName: "arrowshape.turn.up.left")
                            .frame(width: 28, height: 28)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel("Reply")

                    Button(action: onDelete) {
                        Image(systemName: "trash")
                            .frame(width: 28, height: 28)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .foregroundStyle(MyArcColors.danger)
                    .accessibilityLabel("Delete")
                }
                .font(.system(size: 12))
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 8)
        .contentShape(Rectangle())
        .onHover { hovering in isHovered = hovering }
    }

    private var rowContent: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 5) {
                if message.unread {
                    Circle()
                        .fill(MyArcColors.primary)
                        .frame(width: 7, height: 7)
                        .accessibilityHidden(true)
                }
                Text(message.sender.isEmpty ? "Unknown" : message.sender)
                    .font(
                        .system(
                            size: 13,
                            weight: message.unread ? .semibold : .regular
                        )
                    )
                    .lineLimit(1)
                Spacer(minLength: 4)
                Text(message.time)
                    .font(.system(size: 11))
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            Text(message.subject)
                .font(.system(size: 13))
                .lineLimit(1)
            if !message.snippet.isEmpty {
                Text(message.snippet)
                    .font(.system(size: 11))
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .contentShape(Rectangle())
    }
}
