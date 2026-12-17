import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import UIKit

// MARK: - Presentation policy

/// First-launch welcome flow policy and launch arguments.
public enum WelcomeOnboarding {
    public static let completedKey = "myarc.onboarding.completed"
    public static let cleanUITestArgument = "--myarc-uitest-clean"
    /// DEBUG only: force-present the welcome flow for visual verification.
    public static let showWelcomeArgument = "--myarc-show-welcome"
    /// DEBUG only: open the current Space's theme editor after launch.
    public static let showThemeEditorArgument = "--myarc-show-theme-editor"

    /// Whether the welcome flow should cover the browser at launch.
    public static func shouldPresent(
        defaults: UserDefaults = .standard,
        arguments: [String] = ProcessInfo.processInfo.arguments
    ) -> Bool {
        #if DEBUG
        if arguments.contains(showWelcomeArgument) { return true }
        #endif
        if arguments.contains(cleanUITestArgument) { return false }
        return !defaults.bool(forKey: completedKey)
    }

    public static func markCompleted(defaults: UserDefaults = .standard) {
        defaults.set(true, forKey: completedKey)
    }

    /// DEBUG only: whether to auto-open the Space theme editor for visual verification.
    public static func shouldShowThemeEditor(
        arguments: [String] = ProcessInfo.processInfo.arguments
    ) -> Bool {
        #if DEBUG
        return arguments.contains(showThemeEditorArgument)
        #else
        return false
        #endif
    }
}

// MARK: - Welcome flow

/// Three-step animated welcome: hello, Space color, and optional import/sync.
struct WelcomeOnboardingView: View {
    enum Step: Int, CaseIterable {
        case welcome, color, tabs
    }

    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var scheme
    let onFinish: () -> Void

    @State private var step: Step = .welcome
    @State private var forward = true
    @State private var draft = SpaceThemeDraft()
    @State private var didLoad = false
    @State private var appeared = false
    @State private var showArcImport = false
    @State private var syncEnabled = false

    private var motion: Animation {
        reduceMotion ? .easeInOut(duration: 0.2) : .spring(duration: 0.5, bounce: 0.22)
    }

    private var stepTransition: AnyTransition {
        guard !reduceMotion else { return .opacity }
        let offset: CGFloat = forward ? 60 : -60
        return .asymmetric(
            insertion: .offset(x: offset).combined(with: .opacity),
            removal: .offset(x: -offset).combined(with: .opacity))
    }

    /// Aurora stops: Dusk on the welcome step, then the picked Space colors.
    private var palette: [UInt32] {
        switch step {
        case .welcome:
            return [0x666789, 0x7C3AED, 0xF29BBB, 0x6DBAD9]
        case .color, .tabs:
            let second = draft.useGradient ? draft.color2 : Self.shift(draft.color, hue: 0.08)
            return [draft.color, second, Self.shift(draft.color, hue: -0.1), Self.lighten(second)]
        }
    }

    var body: some View {
        ZStack {
            ZStack {
                Rectangle()
                    .fill(.ultraThinMaterial)
                    .opacity(0.62)
                AuroraBackdrop(palette: palette, dark: scheme == .dark, animated: !reduceMotion)
                    .opacity(scheme == .dark ? 0.34 : 0.26)
                Color.black.opacity(scheme == .dark ? 0.28 : 0.10)
            }
            .ignoresSafeArea()

            VStack(spacing: 20) {
                ZStack {
                    stepContent
                        .id(step)
                        .transition(stepTransition)
                }
                .frame(maxWidth: 460)
                .padding(28)
                .background {
                    ZStack {
                        glassShape.fill(.ultraThinMaterial)
                        glassShape.fill(
                            scheme == .dark
                                ? Color(red: 0.08, green: 0.09, blue: 0.14).opacity(0.76)
                                : Color(UIColor.systemBackground).opacity(0.68)
                        )
                    }
                }
                .overlay {
                    glassShape.strokeBorder(
                        .white.opacity(scheme == .dark ? 0.18 : 0.55), lineWidth: 1)
                }
                .shadow(color: .black.opacity(scheme == .dark ? 0.42 : 0.18), radius: 34, y: 16)
                .clipShape(glassShape)

                StepDots(count: Step.allCases.count, index: step.rawValue)
            }
            .padding(24)
            .scaleEffect(appeared || reduceMotion ? 1 : 0.94)
            .opacity(appeared ? 1 : 0)
        }
        .accessibilityElement(children: .contain)
        .accessibilityAddTraits(.isModal)
        .accessibilityIdentifier("myarc.welcome")
        .sheet(isPresented: $showArcImport) {
            ArcImportSheet().environmentObject(model)
        }
        .onAppear {
            if !didLoad {
                draft = SpaceThemeDraft(space: model.snapshot.currentSpace)
                syncEnabled = model.syncCoordinator?.enabled
                    ?? UserDefaults.standard.bool(forKey: ICloudSyncCoordinator.enabledKey)
                didLoad = true
            }
            withAnimation(reduceMotion ? .easeOut(duration: 0.2) : .spring(duration: 0.6, bounce: 0.25)) {
                appeared = true
            }
        }
        .onChange(of: syncEnabled) { _, enabled in
            guard didLoad else { return }
            if let coordinator = model.syncCoordinator {
                if coordinator.enabled != enabled { coordinator.enabled = enabled }
            } else {
                UserDefaults.standard.set(enabled, forKey: ICloudSyncCoordinator.enabledKey)
            }
        }
    }

    private var glassShape: RoundedRectangle {
        RoundedRectangle(cornerRadius: 28, style: .continuous)
    }

    @ViewBuilder private var stepContent: some View {
        switch step {
        case .welcome: welcomeStep
        case .color: colorStep
        case .tabs: tabsStep
        }
    }

    // MARK: Steps

    private var welcomeStep: some View {
        VStack(spacing: 18) {
            MyArcMark(palette: palette, animated: !reduceMotion)
                .frame(width: 96, height: 96)
                .accessibilityHidden(true)
            VStack(spacing: 8) {
                Text("Welcome to myArc")
                    .font(.largeTitle.weight(.bold))
                    .multilineTextAlignment(.center)
                Text("Spaces, Profiles, and your sidebar. Synced via iCloud Drive, no account required.")
                    .font(.body)
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
                    .fixedSize(horizontal: false, vertical: true)
            }
            primaryButton("Get Started", id: "myarc.welcome.getStarted") { go(to: .color) }
                .padding(.top, 6)
        }
    }

    private var colorStep: some View {
        VStack(alignment: .leading, spacing: 16) {
            header(
                title: "Pick Your Space Color",
                subtitle: "Every Space gets its own tint. Change it anytime from the Space menu.")
            LazyVGrid(
                columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 9), spacing: 8
            ) {
                ForEach(SidebarTintEngine.themePresets, id: \.self) { preset in
                    swatch(preset)
                }
            }
            SpaceThemeColorPadView(draft: draft) { change in
                var next = draft
                change(&next)
                draft = next
            }
            HStack {
                secondaryButton("Back") { go(to: .welcome) }
                Spacer()
                primaryButton("Continue", id: "myarc.welcome.continue") {
                    model.setSpaceTheme(spaceId: model.snapshot.currentSpace.id, state: draft)
                    go(to: .tabs)
                }
            }
        }
    }

    private var tabsStep: some View {
        VStack(alignment: .leading, spacing: 16) {
            header(
                title: "Sync Your Workspace",
                subtitle: "Optional and off by default. You can change this anytime in Settings.")
            optionCard(
                icon: "icloud",
                title: "Sync with iCloud Drive",
                subtitle: "Sync Spaces, Favorites, and pinned tabs with myArc on Mac via your private iCloud Drive. Cookies and logins stay on-device."
            ) {
                Toggle("Enable iCloud Drive Sync", isOn: $syncEnabled)
                    .labelsHidden()
                    .tint(MyArcColors.primary)
                    .accessibilityIdentifier("myarc.welcome.sync")
            }
            HStack(spacing: 6) {
                Text("Moving from Arc?")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
                Button("Import StorableSidebar.json from Files…") { showArcImport = true }
                    .font(.footnote.weight(.medium))
                    .buttonStyle(.plain)
                    .foregroundStyle(MyArcColors.primary)
                    .accessibilityIdentifier("myarc.welcome.import")
            }
            .padding(.horizontal, 4)
            HStack {
                secondaryButton("Back") { go(to: .color) }
                Spacer()
                primaryButton("Start Browsing", id: "myarc.welcome.startBrowsing") {
                    WelcomeOnboarding.markCompleted()
                    UINotificationFeedbackGenerator().notificationOccurred(.success)
                    onFinish()
                }
            }
        }
    }

    // MARK: Pieces

    private func go(to next: Step) {
        // Let the outgoing step pick up the new direction before it animates out.
        forward = next.rawValue > step.rawValue
        Task { @MainActor in
            withAnimation(motion) { step = next }
        }
    }

    private func header(title: String, subtitle: String) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(title).font(.title2.weight(.bold))
            Text(subtitle)
                .font(.subheadline)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    private func swatch(_ preset: UInt32) -> some View {
        let selected = draft.color == preset
        return Button {
            withAnimation(reduceMotion ? nil : .spring(duration: 0.3)) { draft.color = preset }
            UISelectionFeedbackGenerator().selectionChanged()
        } label: {
            Circle()
                .fill(Color(rgb24: preset))
                .frame(width: 28, height: 28)
                .overlay { Circle().strokeBorder(.black.opacity(0.08), lineWidth: 0.5) }
                .padding(3)
                .overlay {
                    if selected {
                        Circle().strokeBorder(MyArcColors.primary, lineWidth: 2)
                    }
                }
                .scaleEffect(selected && !reduceMotion ? 1.08 : 1)
                .frame(minWidth: 36, minHeight: 36)
                .contentShape(Circle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(String(format: "Color %06X", preset))
        .accessibilityAddTraits(selected ? .isSelected : [])
    }

    private func optionCard<Accessory: View>(
        icon: String, title: String, subtitle: String,
        @ViewBuilder accessory: () -> Accessory
    ) -> some View {
        HStack(spacing: 14) {
            Image(systemName: icon)
                .font(.title3)
                .foregroundStyle(MyArcColors.primary)
                .frame(width: 40, height: 40)
                .background(.primary.opacity(0.06), in: RoundedRectangle(
                    cornerRadius: 10, style: .continuous))
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 2) {
                Text(title).font(.headline)
                Text(subtitle)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Spacer(minLength: 8)
            accessory()
        }
        .padding(14)
        .background(.primary.opacity(0.05), in: RoundedRectangle(
            cornerRadius: MyArcRadii.favoriteTile, style: .continuous))
        .accessibilityElement(children: .contain)
    }

    private func primaryButton(
        _ title: String, id: String, action: @escaping () -> Void
    ) -> some View {
        Button(action: action) {
            Text(title)
                .font(.headline)
                .padding(.horizontal, 22)
                .frame(minHeight: 44)
        }
        .buttonStyle(.borderedProminent)
        .buttonBorderShape(.capsule)
        .tint(MyArcColors.primary)
        .accessibilityIdentifier(id)
    }

    private func secondaryButton(_ title: String, action: @escaping () -> Void) -> some View {
        Button(title, action: action)
            .buttonStyle(.borderless)
            .frame(minHeight: 44)
    }

    // MARK: Color helpers

    static func shift(_ rgb24: UInt32, hue delta: Double) -> UInt32 {
        let (h, s, b) = SpaceThemeColorPad.hsb(rgb24)
        return SpaceThemeColorPad.rgb(
            hue: h + delta, saturation: max(0.35, s), brightness: max(0.45, b))
    }

    static func lighten(_ rgb24: UInt32) -> UInt32 {
        let (h, s, b) = SpaceThemeColorPad.hsb(rgb24)
        return SpaceThemeColorPad.rgb(hue: h, saturation: s * 0.6, brightness: min(1, b + 0.2))
    }
}

// MARK: - Aurora backdrop

/// Slowly drifting multi-stop gradient blobs. Crossfades when the palette changes.
private struct AuroraBackdrop: View {
    let palette: [UInt32]
    let dark: Bool
    let animated: Bool

    var body: some View {
        ZStack {
            AuroraCanvas(palette: palette, dark: dark, animated: animated)
                .id(palette)
                .transition(.opacity)
        }
        .animation(.easeInOut(duration: 0.45), value: palette)
    }
}

private struct AuroraCanvas: View {
    let palette: [UInt32]
    let dark: Bool
    let animated: Bool

    var body: some View {
        TimelineView(.animation(minimumInterval: 1.0 / 30.0, paused: !animated)) { timeline in
            let t = animated ? timeline.date.timeIntervalSinceReferenceDate : 0
            Canvas { context, size in
                let rect = CGRect(origin: .zero, size: size)
                let colors = palette.map { Color(rgb24: $0) }
                let first = colors.first ?? .purple
                let last = colors.last ?? .blue
                context.fill(Path(rect), with: .linearGradient(
                    Gradient(colors: [first, last]),
                    startPoint: .zero, endPoint: CGPoint(x: size.width, y: size.height)))
                let extent = max(size.width, size.height)
                for (index, color) in colors.enumerated() {
                    let phase = Double(index) * 1.9
                    let x = size.width * (0.5 + 0.34 * cos(t * 0.09 + phase))
                    let y = size.height * (0.5 + 0.3 * sin(t * 0.12 + phase * 1.3))
                    let radius = extent * (0.42 + 0.06 * sin(t * 0.17 + phase))
                    let blob = CGRect(x: x - radius, y: y - radius, width: radius * 2, height: radius * 2)
                    context.fill(Path(ellipseIn: blob), with: .radialGradient(
                        Gradient(colors: [color.opacity(0.85), color.opacity(0)]),
                        center: CGPoint(x: x, y: y), startRadius: 0, endRadius: radius))
                }
                context.fill(Path(rect), with: .color(dark ? .black.opacity(0.32) : .white.opacity(0.12)))
            }
        }
        .accessibilityHidden(true)
    }
}

// MARK: - Mark & dots

/// Official myArc knot mark with a gentle floating glow entrance.
private struct MyArcMark: View {
    let palette: [UInt32]
    let animated: Bool
    @State private var entered = false
    @State private var floating = false

    var body: some View {
        let glowColor = palette.first.map { Color(rgb24: $0) } ?? MyArcColors.primary
        ZStack {
            Circle()
                .fill(glowColor.opacity(floating ? 0.42 : 0.24))
                .blur(radius: 22)
                .scaleEffect(floating ? 1.15 : 0.92)
            Image("MyArcWelcomeMark", bundle: .main)
                .resizable()
                .aspectRatio(contentMode: .fit)
                .shadow(color: .black.opacity(0.32), radius: 14, y: 8)
                .offset(y: floating ? -3 : 3)
        }
        .scaleEffect(entered || !animated ? 1 : 0.72)
        .opacity(entered || !animated ? 1 : 0)
        .onAppear {
            guard animated else {
                entered = true
                return
            }
            withAnimation(.spring(duration: 0.7, bounce: 0.32)) {
                entered = true
            }
            withAnimation(.easeInOut(duration: 2.6).repeatForever(autoreverses: true)) {
                floating = true
            }
        }
    }
}

private struct StepDots: View {
    let count: Int
    let index: Int

    var body: some View {
        HStack(spacing: 6) {
            ForEach(0..<count, id: \.self) { dot in
                Capsule()
                    .fill(.white.opacity(dot == index ? 0.95 : 0.45))
                    .frame(width: dot == index ? 22 : 7, height: 7)
            }
        }
        .animation(.spring(duration: 0.35), value: index)
        .accessibilityElement()
        .accessibilityLabel("Step \(index + 1) of \(count)")
    }
}
