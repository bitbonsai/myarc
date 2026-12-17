import MyArcCoreFFI
import MyArcWebEngine
import SwiftUI
import UIKit

// MARK: - Visibility state

/// Pure selection and visibility rules for the docked sidebar Mini Player.
///
/// The card shows for an audible live tab in the active profile. A tab the user paused from
/// the card stays docked ("held") so it can be resumed, until it is dismissed or stops being
/// live. Dismissing an audible tab hides it until that tab goes quiet, so a later play brings
/// the card back.
public struct MiniPlayerState: Equatable, Sendable {
    public struct Candidate: Equatable, Sendable {
        public let itemId: UInt64
        public let isAudible: Bool

        public init(itemId: UInt64, isAudible: Bool) {
            self.itemId = itemId
            self.isAudible = isAudible
        }
    }

    public private(set) var heldItemId: UInt64?
    public private(set) var dismissedItemIds: Set<UInt64> = []

    public init() {}

    /// The tab the card represents, or `nil` when the card is hidden. Background tabs win over
    /// the selected tab, matching desktop ranking; ties resolve by lowest item id.
    public func visibleItemId(candidates: [Candidate], selectedItemId: UInt64?) -> UInt64? {
        if let held = heldItemId, !dismissedItemIds.contains(held),
            candidates.contains(where: { $0.itemId == held })
        {
            return held
        }
        let audible = candidates
            .filter { $0.isAudible && !dismissedItemIds.contains($0.itemId) }
            .map(\.itemId)
            .sorted()
        return audible.first { $0 != selectedItemId } ?? audible.first
    }

    /// Keeps `itemId` docked after the user paused it from the card.
    public mutating func hold(_ itemId: UInt64) {
        heldItemId = itemId
        dismissedItemIds.remove(itemId)
    }

    public mutating func dismiss(_ itemId: UInt64) {
        if heldItemId == itemId { heldItemId = nil }
        dismissedItemIds.insert(itemId)
    }

    /// Drops holds on closed tabs and dismissals on tabs that went quiet.
    public mutating func reconcile(candidates: [Candidate]) {
        if let held = heldItemId, !candidates.contains(where: { $0.itemId == held }) {
            heldItemId = nil
        }
        let audible = Set(candidates.filter(\.isAudible).map(\.itemId))
        dismissedItemIds.formIntersection(audible)
    }
}

// MARK: - Model glue

extension BrowserViewModel {
    /// Live tabs of the active profile that still exist in its workspace, sorted by item id.
    var miniPlayerCandidates: [MiniPlayerState.Candidate] {
        let profileID = activeSession.id
        return webPool.liveTabs
            .compactMap { key, controller -> MiniPlayerState.Candidate? in
                guard key.profileID == profileID, item(key.itemId) != nil else { return nil }
                return MiniPlayerState.Candidate(
                    itemId: key.itemId, isAudible: controller.presentation.isAudible)
            }
            .sorted { $0.itemId < $1.itemId }
    }

    /// Item shown by the docked Mini Player, or `nil` when it is hidden.
    public var miniPlayerItemId: UInt64? {
        miniPlayer.visibleItemId(
            candidates: miniPlayerCandidates, selectedItemId: snapshot.selectedItemId)
    }

    private func miniPlayerController(_ itemId: UInt64) -> WebTabController? {
        webPool.liveTabs[ProfileTabKey(profileID: activeSession.id, itemId: itemId)]
    }

    /// Pauses audible media in the tab (keeping the card docked) or resumes what it paused.
    public func toggleMiniPlayerPlayback(_ itemId: UInt64) {
        guard let controller = miniPlayerController(itemId) else { return }
        let pausing = controller.presentation.isAudible
        if pausing { miniPlayer.hold(itemId) }
        Self.setMediaPlayback(paused: pausing, in: controller)
    }

    /// Pauses the tab's media and hides the card until that tab plays again.
    public func dismissMiniPlayer(_ itemId: UInt64) {
        if let controller = miniPlayerController(itemId), controller.presentation.isAudible {
            Self.setMediaPlayback(paused: true, in: controller)
        }
        miniPlayer.dismiss(itemId)
    }

    // Arguments: `pause` (Bool). Runs in an isolated world; the DOM media elements are shared.
    private static let mediaToggleSource = """
    const nodes = Array.from(document.querySelectorAll('audio, video'))
    if (pause) {
      const playing = nodes.filter((el) => !el.paused && !el.ended)
      for (const el of playing) {
        el.dataset.myarcMiniPaused = '1'
        el.pause()
      }
      return playing.length > 0 ? 'paused' : 'none'
    }
    let targets = nodes.filter((el) => el.dataset.myarcMiniPaused === '1')
    if (targets.length === 0) {
      targets = nodes.filter((el) => el.paused && !el.ended && el.currentSrc).slice(0, 1)
    }
    for (const el of targets) {
      delete el.dataset.myarcMiniPaused
      try {
        const started = el.play()
        if (started && started.catch) started.catch(() => {})
      } catch (_) {}
    }
    return targets.length > 0 ? 'playing' : 'none'
    """

    private static func setMediaPlayback(paused: Bool, in controller: WebTabController) {
        Task { @MainActor [weak controller] in
            guard let controller else { return }
            let webView = controller.webView
            let result = try? await webView.callAsyncJavaScript(
                mediaToggleSource,
                arguments: ["pause": paused],
                in: nil,
                contentWorld: .defaultClient)
            // Media in cross-origin frames is out of the page script's reach.
            if paused, (result as? String) != "paused" {
                await webView.pauseAllMediaPlayback()
            }
            await controller.refreshMediaPlaybackState()
        }
    }
}

// MARK: - View

/// Compact translucent card docked above the Space footer while a tab plays audio.
struct MiniPlayerCardView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var scheme
    @Environment(\.horizontalSizeClass) private var sizeClass

    var body: some View {
        let candidates = model.miniPlayerCandidates
        let visibleId = model.miniPlayer.visibleItemId(
            candidates: candidates, selectedItemId: model.snapshot.selectedItemId)
        VStack(spacing: 0) {
            if let visibleId, let item = model.item(visibleId),
                let controller = model.webPool.liveTabs[
                    ProfileTabKey(profileID: model.activeSession.id, itemId: visibleId)]
            {
                card(item: item, presentation: controller.presentation)
                    .padding(.bottom, 6)
                    .transition(
                        reduceMotion
                            ? .opacity
                            : .move(edge: .bottom).combined(with: .opacity)
                                .combined(with: .scale(scale: 0.96, anchor: .bottom)))
            }
        }
        .animation(reduceMotion ? .easeInOut(duration: 0.15) : .spring(duration: 0.34, bounce: 0.2),
            value: visibleId)
        .onChange(of: candidates) { _, next in
            model.miniPlayer.reconcile(candidates: next)
        }
        .onChange(of: model.activeSession.id) { _, _ in
            model.miniPlayer = MiniPlayerState()
        }
    }

    private func card(item: ItemDTO, presentation: TabPresentation) -> some View {
        let url = presentation.currentURL ?? item.canonicalUrl.flatMap(URL.init(string:))
        let title = Self.title(presentation: presentation, item: item, url: url)
        let host = Self.host(url)
        let playing = presentation.isAudible
        let shape = RoundedRectangle(cornerRadius: MyArcRadii.favoriteTile, style: .continuous)
        return HStack(spacing: 2) {
            Button {
                model.revealItem(item.id)
                if sizeClass == .compact { model.isSidebarVisible = false }
            } label: {
                HStack(spacing: 8) {
                    SidebarFaviconView(
                        url: url, faviconURL: presentation.faviconURL,
                        profileID: model.activeSession.id,
                        fallback: FaviconFetcher.monogram(for: url))
                        .frame(width: 28, height: 28)
                        .background(.primary.opacity(0.07), in: RoundedRectangle(
                            cornerRadius: 7, style: .continuous))
                    VStack(alignment: .leading, spacing: 1) {
                        Text(title)
                            .font(.subheadline.weight(.medium))
                            .lineLimit(1)
                            .truncationMode(.tail)
                        HStack(spacing: 4) {
                            if playing {
                                LucideIcon(.volume2, size: 10)
                                    .transition(.opacity)
                            }
                            Text(host.isEmpty ? (playing ? "Playing" : "Paused") : host)
                                .lineLimit(1)
                        }
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                    }
                    Spacer(minLength: 0)
                }
                .frame(minHeight: 44)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel("\(title), \(playing ? "playing" : "paused")")
            .accessibilityHint("Shows this tab")
            .accessibilityIdentifier("myarc.miniPlayer.reveal")

            Button {
                model.toggleMiniPlayerPlayback(item.id)
                UISelectionFeedbackGenerator().selectionChanged()
            } label: {
                LucideIcon(playing ? .pause : .play, size: 13)
                    .frame(width: 30, height: 30)
                    .background(.primary.opacity(0.08), in: Circle())
                    .frame(width: 36, height: 44)
                    .contentShape(Rectangle())
                    .contentTransition(.opacity)
            }
            .buttonStyle(.plain)
            .accessibilityLabel(playing ? "Pause" : "Play")
            .accessibilityIdentifier("myarc.miniPlayer.toggle")

            Button {
                model.dismissMiniPlayer(item.id)
            } label: {
                LucideIcon(.x, size: 12)
                    .foregroundStyle(.secondary)
                    .frame(width: 28, height: 44)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel("Close Mini Player")
            .accessibilityIdentifier("myarc.miniPlayer.close")
        }
        .padding(.leading, 8)
        .padding(.trailing, 4)
        .background(.ultraThinMaterial, in: shape)
        .overlay {
            shape.strokeBorder(.white.opacity(scheme == .dark ? 0.12 : 0.45), lineWidth: 0.5)
        }
        .shadow(color: .black.opacity(scheme == .dark ? 0.28 : 0.08), radius: 10, y: 3)
        .animation(reduceMotion ? nil : .spring(duration: 0.25), value: playing)
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("myarc.miniPlayer")
    }

    private static func title(presentation: TabPresentation, item: ItemDTO, url: URL?) -> String {
        if !presentation.title.isEmpty { return presentation.title }
        if !item.title.isEmpty { return item.title }
        if !item.name.isEmpty { return item.name }
        return host(url).isEmpty ? "Untitled" : host(url)
    }

    static func host(_ url: URL?) -> String {
        guard let host = url?.host(), !host.isEmpty else { return "" }
        return host.hasPrefix("www.") ? String(host.dropFirst(4)) : host
    }
}
