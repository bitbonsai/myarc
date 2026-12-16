import SwiftUI
import UIKit
import UniformTypeIdentifiers

struct SidebarHeaderView: View {
    @EnvironmentObject private var model: BrowserViewModel
    @State private var showSiteControls = false
    @State private var showFeedDiscovery = false

    var body: some View {
        let page = model.activeTabController?.presentation
        let current = page?.currentURL ?? model.selectedItem?.canonicalUrl.flatMap(URL.init(string:))
        let url = current.flatMap { $0.host?.isEmpty == false ? $0 : nil }
        let loading = page?.isLoading == true
        let discoveredFeeds = model.activeDiscoveredFeeds
        let sidebarShown = model.isSidebarVisible || model.isSidebarPeeking
        VStack(spacing: 4) {
            HStack(spacing: 0) {
                Button("Toggle Sidebar", systemImage: "sidebar.left", action: model.toggleSidebar)
                    .accessibilityIdentifier(sidebarShown ? "myarc.sidebar.toggle" : "myarc.sidebar.toggle.hidden")
                    .accessibilityHidden(!sidebarShown)
                Spacer()
                Button("Back", systemImage: "chevron.left", action: model.goBack)
                    .disabled(page?.canGoBack != true)
                Button("Forward", systemImage: "chevron.right", action: model.goForward)
                    .disabled(page?.canGoForward != true)
                Button(loading ? "Stop" : "Reload",
                    systemImage: loading ? "xmark" : "arrow.clockwise", action: model.reloadOrStop)
                    .disabled(page == nil)
                Button("Site Controls", systemImage: "slider.horizontal.3") {
                    showSiteControls.toggle()
                }
                .accessibilityIdentifier("myarc.header.siteControls")
                .popover(isPresented: $showSiteControls, arrowEdge: .leading) {
                    SiteControlsPopover()
                        .environmentObject(model)
                }
            }
            .labelStyle(.iconOnly)
            .buttonStyle(HeaderButtonStyle())

            HStack(spacing: 0) {
                Button {
                    model.openCommandBar(mode: .editCurrentURL)
                } label: {
                    Text(url?.host ?? "Search or Enter URL")
                        .lineLimit(1)
                        .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
                        .padding(.leading, 12)
                        .contentShape(Rectangle())
                }
                .accessibilityIdentifier("myarc.header.addressPill")
                if !discoveredFeeds.isEmpty {
                    Button("Feeds on this Page", systemImage: "dot.radiowaves.up.forward") {
                        showFeedDiscovery = true
                    }
                    .labelStyle(.iconOnly)
                    .buttonStyle(HeaderButtonStyle())
                    .foregroundStyle(
                        discoveredFeeds.contains { model.feedService.unreadCount(for: $0.url) > 0 }
                            ? MyArcColors.primary : Color.secondary)
                    .popover(isPresented: $showFeedDiscovery) {
                        FeedDiscoverySheet(feeds: discoveredFeeds)
                            .environmentObject(model)
                    }
                }
                Button("Copy URL", systemImage: "doc.on.doc") {
                    guard let url else { return }
                    UIPasteboard.general.setItems([[
                        UTType.url.identifier: url,
                        UTType.plainText.identifier: url.absoluteString,
                    ]])
                    model.showToast("URL copied")
                }
                .labelStyle(.iconOnly)
                .buttonStyle(HeaderButtonStyle())
                .disabled(url == nil)
            }
            .font(.subheadline)
            .background(.primary.opacity(0.07))
            .overlay(alignment: .bottom) {
                if loading {
                    ProgressView(value: page?.estimatedProgress ?? 0)
                        .progressViewStyle(.linear)
                        .tint(MyArcColors.primary)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow))
        }
        .buttonStyle(.plain)
    }
}

private struct HeaderButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var enabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .frame(width: 44, height: 44)
            .contentShape(Rectangle())
            .opacity(enabled ? (configuration.isPressed ? 0.6 : 1) : MyArcColors.disabledOpacity)
    }
}
