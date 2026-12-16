import Foundation
import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine

/// Runs the foreground Auto Archive pass every five minutes, at launch, and
/// whenever the scene becomes active.
@MainActor
public final class AutoArchiveScheduler {
    public static let passInterval: TimeInterval = 300
    public static let maxElapsedSecs: UInt64 = 600

    private weak var model: BrowserViewModel?
    private let clock = ContinuousClock()
    private var lastPass: ContinuousClock.Instant?
    private var timerTask: Task<Void, Never>?

    public init(model: BrowserViewModel) {
        self.model = model
    }

    public func start() {
        guard timerTask == nil else { return }
        runPass()
        timerTask = Task { [weak self] in
            while !Task.isCancelled {
                do {
                    try await Task.sleep(for: .seconds(Self.passInterval))
                } catch {
                    break
                }
                guard let self else { return }
                self.runPass()
            }
        }
    }

    public func stop() {
        timerTask?.cancel()
        timerTask = nil
    }

    /// Runs one Auto Archive pass. `elapsedSecs` overrides the monotonic gap
    /// for tests; production passes measure their own gap, capped at 600 s.
    public func runPass(elapsedSecs override: UInt64? = nil) {
        let now = clock.now
        let elapsed: UInt64
        if let override {
            elapsed = min(override, Self.maxElapsedSecs)
        } else if let lastPass {
            let seconds = (now - lastPass).components.seconds
            elapsed = seconds <= 0 ? 0 : min(UInt64(seconds), Self.maxElapsedSecs)
        } else {
            elapsed = 0
        }
        lastPass = now

        guard let model else { return }
        let session = model.activeSession
        let snapshot = session.sidebarSnapshot

        var selected = Set<UInt64>()
        if let selectedId = snapshot.selectedItemId {
            selected.insert(selectedId)
            if let split = snapshot.splits.first(where: {
                $0.left == selectedId || $0.right == selectedId
            }) {
                selected.insert(split.left)
                selected.insert(split.right)
            }
        }
        let mediaPlaying = model.webPool.liveTabs.compactMap { key, controller -> UInt64? in
            guard key.profileID == session.id, controller.presentation.isAudible else { return nil }
            return key.itemId
        }

        do {
            let reply = try session.workspace.autoArchive(
                elapsedSecs: elapsed,
                nowSecs: UInt64(max(0, Date().timeIntervalSince1970)),
                selectedIds: selected.sorted(),
                mediaPlayingIds: mediaPlaying.sorted()
            )
            for itemId in reply.archivedIds {
                model.webPool.closeLiveTab(itemId: itemId, profileID: session.id)
            }
            try session.refreshSnapshot()
            try session.persistWorkspace()
        } catch {
            model.showToast(error.localizedDescription, isError: true)
        }
    }
}
