import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import UIKit

public struct BrowserRootView: View {
    @State private var viewModel: BrowserViewModel?
    @State private var failure: String?

    public init(viewModel: BrowserViewModel? = nil) {
        _viewModel = State(initialValue: viewModel)
    }

    public var body: some View {
        if let viewModel {
            BrowserShell().environmentObject(viewModel)
        } else if let failure {
            ContentUnavailableView("Workspace unavailable", systemImage: "exclamationmark.triangle",
                description: Text(failure))
        } else {
            ProgressView().task {
                do {
                    viewModel = try BrowserViewModel(registry: ProfileRegistry())
                } catch {
                    failure = error.localizedDescription
                }
            }
        }
    }
}

private struct BrowserShell: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var scheme
    @State private var pointerOutside = false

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
        let floating = shown && !docked
        let motion: Animation? = reduceMotion ? nil : .spring(duration: 0.26)
        ZStack(alignment: .leading) {
            WebContentCardView()
                .padding(8)
                .padding(.leading, docked ? width : 0)
                .accessibilityHidden(compact && shown)

            if floating {
                Color.black.opacity(compact ? 0.2 : 0.001)
                    .ignoresSafeArea()
                    .onTapGesture { dismissDrawer() }
            }
            if !model.isSidebarVisible {
                EdgeHoverPeekView(hover: {
                    pointerOutside = false
                    model.isSidebarPeeking = true
                }, swipe: {
                    if compact { model.isSidebarVisible = true }
                    else { model.isSidebarPeeking = true }
                })
                    .frame(width: 12)
                    .accessibilityElement()
                    .accessibilityLabel("Show Sidebar")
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
                .offset(x: shown ? 0 : -width)
                .allowsHitTesting(shown)
                .accessibilityHidden(!shown)
        }
        .mask { Rectangle().ignoresSafeArea(edges: .vertical) }
        .background { background(solid: false).ignoresSafeArea() }
        .animation(motion, value: docked)
        .animation(motion, value: shown)
        .onChange(of: compact) { _, isCompact in
            if isCompact { dismissDrawer() }
        }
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
        .overlay {
            if let peek = model.activePeek {
                PeekSheetView(
                    peek: peek,
                    websiteDataStore: model.activeSession.websiteDataStore
                )
                .id(peek.id)
            }
        }
        .overlay(alignment: .bottom) {
            if let toast = model.activeToast {
                Label(toast.text, systemImage: toast.isError ? "exclamationmark.triangle" : "checkmark")
                    .padding().background(.regularMaterial, in: Capsule()).padding()
                    .task(id: toast.id) {
                        do { try await Task.sleep(for: .seconds(3)) } catch { return }
                        if model.activeToast?.id == toast.id { model.activeToast = nil }
                    }
            }
        }
        .onAppear {
            model.ensurePeekRouterRegistered()
        }
        .onChange(of: model.activeSession.id) { _, _ in
            model.ensurePeekRouterRegistered()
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
            SpaceFooterView()
        }
        .padding(8)
        .frame(width: Self.width)
        .frame(maxHeight: .infinity)
    }
}

private struct SidebarListView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass

    var body: some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 4) {
                Text(model.snapshot.currentSpace.name)
                    .font(.headline).padding(8)
                rows(model.snapshot.spacePins)
                Divider()
                Text("Today").font(.caption).foregroundStyle(.secondary).padding(8)
                rows(model.snapshot.temporary)
            }
        }
    }

    private func rows(_ items: [ItemDTO]) -> some View {
        ForEach(items) { item in
            HStack(spacing: 0) {
                Button {
                    model.selectItem(item.id)
                    model.isSidebarPeeking = false
                    if sizeClass == .compact { model.isSidebarVisible = false }
                } label: {
                    let title = item.title.isEmpty ? item.canonicalUrl ?? "New Tab" : item.title
                    Text(item.name.isEmpty ? title : item.name)
                        .lineLimit(1).padding(.leading, 8)
                        .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
                        .contentShape(Rectangle())
                }
                Button("Close Tab", systemImage: "xmark") { model.closeItem(item.id) }
                    .labelStyle(.iconOnly).frame(width: 44, height: 44)
            }
            .buttonStyle(.plain)
            .background(.primary.opacity(item.id == model.snapshot.selectedItemId ? 0.1 : 0),
                in: RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow))
        }
    }
}

