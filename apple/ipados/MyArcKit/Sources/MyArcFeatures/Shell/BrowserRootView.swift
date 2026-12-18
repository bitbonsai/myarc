import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import UIKit

public struct BrowserRootView: View {
    @State private var viewModel: BrowserViewModel?
    @State private var failure: String?
    private let rootURL: URL?
    private let managesAutoArchive: Bool

    public init(
        viewModel: BrowserViewModel? = nil,
        rootURL: URL? = nil,
        managesAutoArchive: Bool = true
    ) {
        _viewModel = State(initialValue: viewModel)
        self.rootURL = rootURL
        self.managesAutoArchive = managesAutoArchive
    }

    public var body: some View {
        if let viewModel {
            BrowserRootHost(model: viewModel, managesAutoArchive: managesAutoArchive)
        } else if let failure {
            ContentUnavailableView("Workspace unavailable", systemImage: "exclamationmark.triangle",
                description: Text(failure))
        } else {
            ProgressView().task {
                do {
                    let registry = try ProfileRegistry(rootURL: rootURL)
                    let coordinator = ICloudSyncCoordinator(registry: registry)
                    let model = BrowserViewModel(
                        registry: registry, syncCoordinator: coordinator)
                    model.onTriggerSyncNow = { await coordinator.syncNow() }
                    viewModel = model
                } catch {
                    failure = error.localizedDescription
                }
            }
        }
    }
}

private struct BrowserRootHost: View {
    @ObservedObject var model: BrowserViewModel
    let managesAutoArchive: Bool

    var body: some View {
        KeyCommandHostView(
            isRecentSwitcherPresented: model.isRecentTabsSwitcherPresented,
            onCommand: { command in model.perform(command) },
            content: {
                BrowserShell(managesAutoArchive: managesAutoArchive)
                    .environmentObject(model)
            }
        )
    }
}

private struct BrowserShell: View {
    @EnvironmentObject private var model: BrowserViewModel
    let managesAutoArchive: Bool
    @Environment(\.horizontalSizeClass) private var sizeClass
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var scheme
    @Environment(\.scenePhase) private var scenePhase
    @State private var pointerOutside = false
    @State private var archiveScheduler: AutoArchiveScheduler?
    @State private var showWelcome = WelcomeOnboarding.shouldPresent()
    @State private var debugThemeEditorSpace: SpaceDTO?

    private let width = SidebarPanel.width
    private var compact: Bool { sizeClass == .compact }
    private var shown: Bool { model.isSidebarVisible || model.isSidebarPeeking }
    private var docked: Bool { model.isSidebarVisible && !compact }

    private func background(solid: Bool) -> some View {
        let space = model.snapshot.currentSpace
        return SpaceThemeBackgroundView(tint: SidebarTintEngine.tint(
            dark: scheme == .dark, theme: space.theme, color2: space.themeColor2,
            grain: Int(space.themeGrain), angleDegrees: space.themeAngle.map(Int.init),
            isAgentDefault: space.agent, solid: solid))
    }

    var body: some View {
        shellContent
            .onChange(of: compact) { _, isCompact in
                if isCompact { dismissDrawer() }
            }
    }

    private var shellContent: some View {
        content
            .overlay { transientOverlays }
            .overlay(alignment: .bottom) { toastOverlay }
            .overlay { welcomeOverlay }
            .sheet(item: $debugThemeEditorSpace) { space in
                SpaceThemeEditorSheet(space: space, profileID: model.activeSession.id)
                    .environmentObject(model)
            }
            .task {
                // DEBUG-only visual verification hook (`--myarc-show-theme-editor`).
                guard WelcomeOnboarding.shouldShowThemeEditor() else { return }
                do { try await Task.sleep(for: .seconds(1)) } catch { return }
                debugThemeEditorSpace = model.snapshot.currentSpace
            }
            .sheet(isPresented: $model.isLibraryPresented) {
                LibrarySheetView().environmentObject(model)
            }
            .sheet(isPresented: $model.isSettingsPresented) {
                SettingsSheetView().environmentObject(model)
            }
            .onAppear {
                model.ensurePeekRouterRegistered()
                if managesAutoArchive {
                    Task { @MainActor in await model.refreshSubscribedFeedsInBackground() }
                }
            }
            .onChange(of: model.activeSession.id) { _, _ in
                model.ensurePeekRouterRegistered()
            }
            .task {
                guard managesAutoArchive, archiveScheduler == nil else { return }
                let scheduler = AutoArchiveScheduler(model: model)
                archiveScheduler = scheduler
                scheduler.start()
            }
            .onChange(of: scenePhase) { _, phase in
                if phase == .active, managesAutoArchive {
                    archiveScheduler?.runPass()
                    Task { @MainActor in
                        await model.triggerSyncNow()
                        await model.refreshSubscribedFeedsInBackground()
                    }
                }
            }
            .onDisappear {
                archiveScheduler?.stop()
                archiveScheduler = nil
            }
    }

    private var content: some View {
        let floating = shown && !docked
        let motion: Animation? = reduceMotion ? nil : .spring(duration: 0.26)
        return ZStack(alignment: .leading) {
            VStack(spacing: 0) {
                Group {
                    if let split = model.activeSplit {
                        SplitWebContainerView(split: split)
                    } else {
                        WebContentCardView()
                    }
                }
                .padding(.leading, docked ? 2 : 10)
                .padding(.trailing, 10)
                .padding(.bottom, 10)
                .padding(.top, 10)
            }
            .padding(.leading, docked ? width : 0)
            .accessibilityHidden(compact && shown)

            if floating {
                Color.black.opacity(compact ? 0.2 : 0.001)
                    .ignoresSafeArea()
                    .onTapGesture { dismissDrawer() }
            }
            if !model.isSidebarVisible {
                ZStack(alignment: .leading) {
                    EdgeHoverPeekView(hover: {
                        pointerOutside = false
                        model.isSidebarPeeking = true
                    }, swipe: {
                        model.isSidebarVisible = true
                        model.isSidebarPeeking = false
                    }, tap: {
                        model.toggleSidebar()
                    })
                    .frame(width: 22)

                    if !shown {
                        Capsule(style: .continuous)
                            .fill(Color.primary.opacity(0.28))
                            .frame(width: 3.5, height: 46)
                            .padding(.leading, 3.5)
                            .shadow(color: .black.opacity(0.18), radius: 2, x: 0, y: 1)
                            .allowsHitTesting(false)
                    }
                }
                .frame(width: 22, height: 120)
                .contentShape(Rectangle())
                .accessibilityElement()
                .accessibilityLabel("Show Sidebar")
                .accessibilityIdentifier(!shown ? "myarc.sidebar.toggle" : "myarc.sidebar.toggle.hidden")
                .accessibilityHidden(shown)
                .accessibilityAddTraits(.isButton)
                .accessibilityAction { model.toggleSidebar() }
            }

            SidebarPanel()
                .background {
                    if floating {
                        background(solid: true)
                            .background(.regularMaterial)
                            .ignoresSafeArea(edges: .vertical)
                            .shadow(color: .black.opacity(0.16), radius: 12, x: 4)
                    }
                }
                .contentShape(Rectangle())
                .simultaneousGesture(
                    DragGesture(minimumDistance: 24)
                        .onEnded { value in
                            guard shown,
                                  value.translation.width < -52,
                                  abs(value.translation.width) > abs(value.translation.height) * 1.4
                            else { return }
                            dismissDrawer()
                        }
                )
                .offset(x: shown ? 0 : -width)
                .allowsHitTesting(shown)
                .accessibilityHidden(!shown)
        }
        .mask { Rectangle().ignoresSafeArea(edges: .vertical) }
        .background { background(solid: false).ignoresSafeArea() }
        .animation(motion, value: docked)
        .animation(motion, value: shown)
        // Track the stationary shell, not the moving boundary between strip and panel.
        .onContinuousHover { phase in
            guard model.isSidebarPeeking else { return }
            switch phase {
            case .active(let point): pointerOutside = !(0..<width).contains(point.x)
            case .ended: pointerOutside = true
            }
        }
        .onChange(of: model.isSidebarPeeking) { _, peeking in
            if !peeking { pointerOutside = false }
        }
        .task(id: model.isSidebarPeeking && pointerOutside) {
            guard model.isSidebarPeeking && pointerOutside else { return }
            do { try await Task.sleep(for: .milliseconds(180)) } catch { return }
            if pointerOutside { model.isSidebarPeeking = false }
        }
    }

    @ViewBuilder private var transientOverlays: some View {
        if let peek = model.activePeek {
            PeekSheetView(
                peek: peek,
                websiteDataStore: model.activeSession.websiteDataStore
            )
            .id(peek.id)
        }
        if model.isCommandBarPresented {
            CommandBarView(
                browser: model,
                mode: model.commandBarMode,
                initialQuery: model.commandBarInitialQuery
            )
            .id(model.commandBarRevision)
            .zIndex(10)
        }
        if model.isRecentTabsSwitcherPresented {
            RecentTabsSwitcherView()
        }
    }

    @ViewBuilder private var welcomeOverlay: some View {
        if showWelcome {
            WelcomeOnboardingView {
                withAnimation(reduceMotion ? .easeOut(duration: 0.2) : .spring(duration: 0.55)) {
                    showWelcome = false
                }
            }
            .transition(reduceMotion ? .opacity : .opacity.combined(with: .scale(scale: 1.04)))
            .zIndex(100)
        }
    }

    @ViewBuilder private var toastOverlay: some View {
        if let toast = model.activeToast {
            Label(toast.text, systemImage: toast.isError ? "exclamationmark.triangle" : "checkmark")
                .padding().background(.regularMaterial, in: Capsule()).padding()
                .task(id: toast.id) {
                    do { try await Task.sleep(for: .seconds(3)) } catch { return }
                    if model.activeToast?.id == toast.id { model.activeToast = nil }
                }
        }
    }

    private func dismissDrawer() {
        pointerOutside = false
        model.isSidebarVisible = false
        model.isSidebarPeeking = false
    }
}

struct SidebarPanel: View {
    static let width: CGFloat = 256
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        VStack(spacing: 8) {
            SidebarHeaderView()
            VStack(spacing: 8) {
                FavoritesGridView()
                SidebarListView()
            }
            .frame(maxHeight: .infinity)
            .contentShape(Rectangle())
            .simultaneousGesture(
                DragGesture(minimumDistance: 40).onEnded { value in
                    let dx = value.translation.width
                    guard abs(dx) > abs(value.translation.height), abs(dx) > 50 else { return }
                    var moved = false
                    withAnimation(reduceMotion ? nil : .spring(duration: 0.3)) {
                        moved = model.cycleSpace(forward: dx < 0)
                    }
                    if moved {
                        UISelectionFeedbackGenerator().selectionChanged()
                    }
                }
            )
            VStack(spacing: 0) {
                MiniPlayerCardView()
                SpaceFooterView()
            }
        }
        .padding(8)
        .frame(width: Self.width)
        .frame(maxHeight: .infinity)
    }
}


