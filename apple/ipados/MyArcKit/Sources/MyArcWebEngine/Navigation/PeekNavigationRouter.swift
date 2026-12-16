import Foundation
import MyArcCoreFFI
import UIKit
import WebKit

/// Routes link activations through Rust's Peek policy and reports Peek/new-tab intent
/// back to the shell without owning any UI.
@MainActor
public final class PeekNavigationRouter: WebTabNavigationIntercepting, @unchecked Sendable {
    public var settings: PeekSettingsDTO
    public var settingsProvider: (@MainActor () -> PeekSettingsDTO)?
    public var activeProfileIDProvider: (@MainActor () -> UUID?)?
    public var onOpenInNewTab: @MainActor (URL) -> Void
    public var onOpenInPeek: @MainActor (URL, UInt64) -> Void

    public init(
        settings: PeekSettingsDTO = .init(),
        onOpenInNewTab: @escaping @MainActor (URL) -> Void = { _ in },
        onOpenInPeek: @escaping @MainActor (URL, UInt64) -> Void = { _, _ in }
    ) {
        self.settings = settings
        self.onOpenInNewTab = onOpenInNewTab
        self.onOpenInPeek = onOpenInPeek
    }

    public init(
        settingsProvider: @escaping @MainActor () -> PeekSettingsDTO,
        onOpenInNewTab: @escaping @MainActor (URL) -> Void = { _ in },
        onOpenInPeek: @escaping @MainActor (URL, UInt64) -> Void = { _, _ in }
    ) {
        self.settings = .init()
        self.settingsProvider = settingsProvider
        self.onOpenInNewTab = onOpenInNewTab
        self.onOpenInPeek = onOpenInPeek
    }

    public func disposition(
        source: PlacementDTO,
        from: URL?,
        to: URL,
        modifier: ModifierDTO = .none,
        settings: PeekSettingsDTO? = nil
    ) throws -> PeekRouteDTO {
        try disposition(
            source: Self.sourceDTO(for: source),
            from: from,
            to: to,
            modifier: modifier,
            settings: settings
        )
    }

    public func disposition(
        source: SourceDTO,
        from: URL?,
        to: URL,
        modifier: ModifierDTO = .none,
        settings: PeekSettingsDTO? = nil
    ) throws -> PeekRouteDTO {
        try WorkspaceEngine.routePeekNavigation(
            source: source,
            fromScheme: from?.scheme ?? "",
            fromSite: from.map(RegistrableDomain.siteKey(for:)) ?? "",
            toScheme: to.scheme ?? "",
            toSite: RegistrableDomain.siteKey(for: to),
            modifier: modifier,
            settings: settings ?? currentSettings()
        )
    }

    public func webTab(
        _ controller: WebTabController,
        decidePolicyFor navigationAction: WKNavigationAction
    ) -> WKNavigationActionPolicy? {
        guard navigationAction.navigationType == .linkActivated,
            navigationAction.targetFrame?.isMainFrame != false,
            let targetURL = navigationAction.request.url,
            Self.isWebURL(targetURL)
        else { return nil }

        let disposition = route(
            controller: controller,
            targetURL: targetURL,
            modifier: modifier(for: navigationAction)
        )
        switch disposition {
        case .currentTab:
            return nil
        case .newTab:
            onOpenInNewTab(targetURL)
            return .cancel
        case .peek:
            onOpenInPeek(targetURL, controller.itemId)
            return .cancel
        }
    }

    public func webTab(
        _ controller: WebTabController,
        handleNewWindow navigationAction: WKNavigationAction
    ) -> Bool {
        if let provider = activeProfileIDProvider {
            guard let activeProfileID = provider(), controller.profileID == activeProfileID else {
                return false
            }
        }
        guard let targetURL = navigationAction.request.url, Self.isWebURL(targetURL) else {
            return false
        }
        let disposition = route(
            controller: controller,
            targetURL: targetURL,
            modifier: modifier(for: navigationAction)
        )
        switch disposition {
        case .peek:
            onOpenInPeek(targetURL, controller.itemId)
        case .newTab, .currentTab:
            onOpenInNewTab(targetURL)
        }
        return true
    }

    private func route(
        controller: WebTabController,
        targetURL: URL,
        modifier: ModifierDTO
    ) -> PeekRouteDTO {
        let fromURL = controller.webView.url ?? controller.presentation.currentURL ?? controller.canonicalURL
        return (try? disposition(
            source: controller.placement,
            from: fromURL,
            to: targetURL,
            modifier: modifier
        )) ?? .currentTab
    }

    private func currentSettings() -> PeekSettingsDTO {
        settingsProvider?() ?? settings
    }

    private func modifier(for navigationAction: WKNavigationAction) -> ModifierDTO {
        let flags: UIKeyModifierFlags
        if #available(iOS 18.4, *) {
            flags = navigationAction.modifierFlags
        } else {
            flags = []
        }
        if flags.contains(.command) { return .newTab }
        if flags.contains(.shift) { return .shift }
        return .none
    }

    private static func isWebURL(_ url: URL) -> Bool {
        guard let scheme = url.scheme?.lowercased() else { return false }
        return scheme == "http" || scheme == "https"
    }

    private static func sourceDTO(for placement: PlacementDTO) -> SourceDTO {
        switch placement {
        case .temporary: return .temporary
        case .pin: return .pinned
        case .favorite: return .favorite
        }
    }
}
