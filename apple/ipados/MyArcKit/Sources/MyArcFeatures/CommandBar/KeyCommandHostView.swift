import SwiftUI
import UIKit

public enum BrowserKeyCommand: Equatable, Sendable {
    case newTab
    case focusAddressBar
    case closeTab
    case reopenClosedTab
    case toggleSidebar
    case togglePin
    case clearUnpinnedTabs
    case copyCurrentURL
    case reload
    case back
    case forward
    case nextRecentTab
    case previousRecentTab
    case nextSpace
    case previousSpace
    case addSplitView
    case toggleExpandSplit
    case selectFavorite(Int)
    case selectSpace(Int)
    case openSettings
    case escape
    case commitRecentTab
}

@MainActor
public final class KeyCommandHostController: UIViewController {
    public var onCommand: ((BrowserKeyCommand) -> Void)?
    public var isRecentSwitcherPresented: Bool = false

    private var entries: [(UIKeyCommand, BrowserKeyCommand)] = []
    private var commandsByKey: [String: BrowserKeyCommand] = [:]
    private var hostedContent: UIHostingController<AnyView>?
    private lazy var chooseRecentTabCommand = makeCommand(
        input: "\r", modifiers: [], title: "Choose Recent Tab", command: .commitRecentTab)

    public init(onCommand: ((BrowserKeyCommand) -> Void)? = nil) {
        self.onCommand = onCommand
        super.init(nibName: nil, bundle: nil)
        buildCommands()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }

    public override var canBecomeFirstResponder: Bool { true }

    public override func loadView() {
        let view = UIView()
        view.backgroundColor = .clear
        self.view = view
    }

    public override var keyCommands: [UIKeyCommand]? {
        var commands = entries.map(\.0)
        if isRecentSwitcherPresented {
            commands.append(chooseRecentTabCommand)
        }
        return commands
    }

    public override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        hostedContent?.view.setNeedsLayout()
        hostedContent?.view.layoutIfNeeded()
    }

    public func embed(_ host: UIHostingController<AnyView>) {
        hostedContent = host
        addChild(host)
        host.view.backgroundColor = .clear
        host.view.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(host.view)
        NSLayoutConstraint.activate([
            host.view.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            host.view.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            host.view.topAnchor.constraint(equalTo: view.topAnchor),
            host.view.bottomAnchor.constraint(equalTo: view.bottomAnchor),
        ])
        host.didMove(toParent: self)
    }

    public func syncEnvironment(
        horizontalSizeClass: UserInterfaceSizeClass?,
        verticalSizeClass: UserInterfaceSizeClass?,
        colorScheme: ColorScheme
    ) {
        guard let hostedContent else { return }
        switch horizontalSizeClass {
        case .compact: hostedContent.traitOverrides.horizontalSizeClass = .compact
        case .regular: hostedContent.traitOverrides.horizontalSizeClass = .regular
        default: hostedContent.traitOverrides.remove(UITraitHorizontalSizeClass.self)
        }
        switch verticalSizeClass {
        case .compact: hostedContent.traitOverrides.verticalSizeClass = .compact
        case .regular: hostedContent.traitOverrides.verticalSizeClass = .regular
        default: hostedContent.traitOverrides.remove(UITraitVerticalSizeClass.self)
        }
        hostedContent.traitOverrides.userInterfaceStyle = colorScheme == .dark ? .dark : .light
    }

    public func updateHostedContent(_ content: AnyView) {
        hostedContent?.rootView = content
    }

    @discardableResult
    public func dispatchKeyCommand(_ sender: UIKeyCommand) -> Bool {
        let key = Self.key(input: sender.input ?? "", modifiers: sender.modifierFlags)
        if key == Self.key(input: "\r", modifiers: []) {
            guard isRecentSwitcherPresented else { return false }
            onCommand?(.commitRecentTab)
            return true
        }
        guard let command = commandsByKey[key] else { return false }
        onCommand?(command)
        return true
    }

    private func buildCommands() {
        func add(
            _ input: String, _ modifiers: UIKeyModifierFlags, _ title: String,
            _ command: BrowserKeyCommand
        ) {
            let key = makeCommand(input: input, modifiers: modifiers, title: title, command: command)
            entries.append((key, command))
            commandsByKey[Self.key(input: input, modifiers: modifiers)] = command
        }
        add("t", .command, "New Tab", .newTab)
        add("l", .command, "Focus Address Bar", .focusAddressBar)
        add("w", .command, "Close Tab", .closeTab)
        add("t", [.command, .shift], "Reopen Closed Tab", .reopenClosedTab)
        add("s", .command, "Toggle Sidebar", .toggleSidebar)
        add("d", .command, "Pin / Unpin Current Tab", .togglePin)
        add("k", [.command, .shift], "Clear Unpinned Tabs", .clearUnpinnedTabs)
        add("c", [.command, .shift], "Copy Current URL", .copyCurrentURL)
        add("r", .command, "Reload Page", .reload)
        add("[", .command, "Back", .back)
        add("]", .command, "Forward", .forward)
        add("\t", .control, "Next Recent Tab", .nextRecentTab)
        add("\t", [.control, .shift], "Previous Recent Tab", .previousRecentTab)
        add(UIKeyCommand.inputRightArrow, .control, "Next Space", .nextSpace)
        add(UIKeyCommand.inputLeftArrow, .control, "Previous Space", .previousSpace)
        add(UIKeyCommand.inputRightArrow, [.alternate, .command], "Next Space", .nextSpace)
        add(UIKeyCommand.inputLeftArrow, [.alternate, .command], "Previous Space", .previousSpace)
        add("=", [.control, .shift], "Add Split View", .addSplitView)
        add("s", [.alternate, .command], "Toggle Split Expand", .toggleExpandSplit)
        for index in 1...9 {
            add("\(index)", .command, "Select Favorite \(index)", .selectFavorite(index))
            add("\(index)", .control, "Select Space \(index)", .selectSpace(index))
        }
        add(",", .command, "Open Settings", .openSettings)
        add(UIKeyCommand.inputEscape, [], "Dismiss", .escape)
    }

    private func makeCommand(
        input: String, modifiers: UIKeyModifierFlags, title: String,
        command: BrowserKeyCommand
    ) -> UIKeyCommand {
        let key = UIKeyCommand(
            title: title, image: nil, action: #selector(handleKeyCommand(_:)),
            input: input, modifierFlags: modifiers)
        key.discoverabilityTitle = title
        key.wantsPriorityOverSystemBehavior = true
        return key
    }

    private static func key(input: String, modifiers: UIKeyModifierFlags) -> String {
        "\(input)|\(modifiers.rawValue)"
    }

    @objc private func handleKeyCommand(_ sender: UIKeyCommand) {
        _ = dispatchKeyCommand(sender)
    }
}

@MainActor
private final class HostedTransactionBridge: ObservableObject {
    @Published var disablesAnimations = false
}

private struct HostedTransactionWrapper<Content: View>: View {
    @ObservedObject var bridge: HostedTransactionBridge
    let content: Content

    var body: some View {
        content.transaction { transaction in
            if bridge.disablesAnimations {
                transaction.disablesAnimations = true
            }
        }
    }
}

public struct KeyCommandHostView<Content: View>: UIViewControllerRepresentable {
    public var isRecentSwitcherPresented: Bool
    public var onCommand: (BrowserKeyCommand) -> Void
    public var content: Content

    public init(
        isRecentSwitcherPresented: Bool = false,
        onCommand: @escaping (BrowserKeyCommand) -> Void,
        @ViewBuilder content: () -> Content
    ) {
        self.isRecentSwitcherPresented = isRecentSwitcherPresented
        self.onCommand = onCommand
        self.content = content()
    }

    @MainActor
    public final class Coordinator {
        fileprivate let transactionBridge = HostedTransactionBridge()
    }

    public func makeCoordinator() -> Coordinator { Coordinator() }

    public func makeUIViewController(context: Context) -> KeyCommandHostController {
        let controller = KeyCommandHostController(onCommand: onCommand)
        controller.isRecentSwitcherPresented = isRecentSwitcherPresented
        let bridge = context.coordinator.transactionBridge
        if bridge.disablesAnimations != context.transaction.disablesAnimations {
            bridge.disablesAnimations = context.transaction.disablesAnimations
        }
        controller.embed(
            UIHostingController(
                rootView: AnyView(HostedTransactionWrapper(bridge: bridge, content: content))
            )
        )
        controller.syncEnvironment(
            horizontalSizeClass: context.environment.horizontalSizeClass,
            verticalSizeClass: context.environment.verticalSizeClass,
            colorScheme: context.environment.colorScheme
        )
        return controller
    }

    public func updateUIViewController(
        _ uiViewController: KeyCommandHostController, context: Context
    ) {
        uiViewController.onCommand = onCommand
        uiViewController.isRecentSwitcherPresented = isRecentSwitcherPresented
        if context.coordinator.transactionBridge.disablesAnimations
            != context.transaction.disablesAnimations
        {
            context.coordinator.transactionBridge.disablesAnimations =
                context.transaction.disablesAnimations
        }
        uiViewController.syncEnvironment(
            horizontalSizeClass: context.environment.horizontalSizeClass,
            verticalSizeClass: context.environment.verticalSizeClass,
            colorScheme: context.environment.colorScheme
        )
    }
}
