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
                Button(action: model.toggleSidebar) {
                    LucideIcon(.panelLeft)
                }
                .accessibilityLabel("Toggle Sidebar")
                .accessibilityIdentifier(sidebarShown ? "myarc.sidebar.toggle" : "myarc.sidebar.toggle.hidden")
                .accessibilityHidden(!sidebarShown)
                Spacer()
                Button(action: model.goBack) {
                    LucideIcon(.chevronLeft)
                }
                .accessibilityLabel("Back")
                .disabled(page?.canGoBack != true)
                Button(action: model.goForward) {
                    LucideIcon(.chevronRight)
                }
                .accessibilityLabel("Forward")
                .disabled(page?.canGoForward != true)
                Button(action: model.reloadOrStop) {
                    LucideIcon(loading ? .x : .rotateCw)
                }
                .accessibilityLabel(loading ? "Stop" : "Reload")
                .disabled(page == nil)
                Button {
                    showSiteControls.toggle()
                } label: {
                    LucideIcon(.slidersHorizontal)
                }
                .accessibilityLabel("Site Controls")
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
                    Button {
                        showFeedDiscovery = true
                    } label: {
                        LucideIcon(.rss)
                    }
                    .accessibilityLabel("Feeds on this Page")
                    .buttonStyle(HeaderButtonStyle())
                    .foregroundStyle(
                        discoveredFeeds.contains { model.feedService.unreadCount(for: $0.url) > 0 }
                            ? MyArcColors.primary : Color.secondary)
                    .popover(isPresented: $showFeedDiscovery) {
                        FeedDiscoverySheet(feeds: discoveredFeeds)
                            .environmentObject(model)
                    }
                }
                Button {
                    guard let url else { return }
                    UIPasteboard.general.setItems([[
                        UTType.url.identifier: url,
                        UTType.plainText.identifier: url.absoluteString,
                    ]])
                    model.showToast("URL copied")
                } label: {
                    LucideIcon(.copy)
                }
                .accessibilityLabel("Copy URL")
                .buttonStyle(HeaderButtonStyle())
                .disabled(url == nil)
            }
            .font(.subheadline)
            .frame(height: 44)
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
        .accessibilityElement(children: .contain)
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
