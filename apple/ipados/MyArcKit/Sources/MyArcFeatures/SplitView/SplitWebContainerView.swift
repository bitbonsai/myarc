import MyArcCoreFFI
import MyArcStorage
import MyArcWebEngine
import SwiftUI

struct SplitWebContainerView: View {
    @EnvironmentObject private var model: BrowserViewModel
    let split: SplitDTO?

    init(split: SplitDTO? = nil) {
        self.split = split
    }

    var body: some View {
        if let active = split ?? model.activeSplit {
            SplitWebContent(split: active)
        } else {
            WebContentCardView()
        }
    }
}

private struct SplitWebContent: View {
    @EnvironmentObject private var model: BrowserViewModel
    let split: SplitDTO

    private static let compactWidth: CGFloat = 580

    var body: some View {
        GeometryReader { geometry in
            let metrics = model.metrics(for: split)
            let width = geometry.size.width
            let stacked = width < Self.compactWidth

            if stacked {
                let available = max(0, geometry.size.height - SplitPaneMetrics.dividerWidth)
                let ratio = metrics.clampedRatio(for: geometry.size.height)
                VStack(spacing: 0) {
                    pane(.left, focused: metrics.focusedPane == 0)
                        .frame(height: available * ratio)
                    SplitDividerView(split: split, vertical: false, availableHeight: available, availableWidth: width)
                        .frame(height: SplitPaneMetrics.dividerWidth)
                    pane(.right, focused: metrics.focusedPane == 1)
                        .frame(height: available * (1 - ratio))
                }
            } else {
                let available = max(0, width - SplitPaneMetrics.dividerWidth)
                let ratio = metrics.clampedRatio(for: width)
                HStack(spacing: 0) {
                    pane(.left, focused: metrics.focusedPane == 0)
                        .frame(width: available * ratio)
                    SplitDividerView(split: split, vertical: true, availableHeight: geometry.size.height, availableWidth: available)
                        .frame(width: SplitPaneMetrics.dividerWidth)
                    pane(.right, focused: metrics.focusedPane == 1)
                        .frame(width: available * (1 - ratio))
                }
            }
        }
    }

    @ViewBuilder
    private func pane(_ side: SplitSideDTO, focused: Bool) -> some View {
        let itemId = split.item(for: side)
        let tab = model.webPool.liveTabs[ProfileTabKey(profileID: model.activeSession.id, itemId: itemId)]
        VStack(spacing: 0) {
            SplitPaneHeaderView(split: split, side: side, isFocused: focused)
            if let tab {
                WebContentCardView(tab: tab, cornerRadius: 0) {
                    model.focusSplitPane(side, for: split)
                }
            } else {
                Color.primary.opacity(0.04)
                    .contentShape(Rectangle())
                    .onTapGesture {
                        model.focusSplitPane(side, for: split)
                    }
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: MyArcRadii.pageCard))
        .overlay(
            RoundedRectangle(cornerRadius: MyArcRadii.pageCard)
                .strokeBorder(
                    focused ? MyArcColors.primary.opacity(0.6) : Color.clear,
                    lineWidth: 1.5
                )
                .allowsHitTesting(false)
        )
        .contentShape(Rectangle())
    }
}

private struct SplitDividerView: View {
    @EnvironmentObject private var model: BrowserViewModel
    let split: SplitDTO
    let vertical: Bool
    let availableHeight: CGFloat
    let availableWidth: CGFloat
    @State private var isHovered = false
    @State private var dragStartRatio: CGFloat?

    var body: some View {
        let highlighted = isHovered || dragStartRatio != nil
        ZStack {
            Color.clear
            if vertical {
                Capsule()
                    .fill(.secondary.opacity(highlighted ? 0.65 : 0.25))
                    .frame(width: 3, height: 32)
            } else {
                Capsule()
                    .fill(.secondary.opacity(highlighted ? 0.65 : 0.25))
                    .frame(width: 32, height: 3)
            }
        }
        .frame(maxWidth: vertical ? SplitPaneMetrics.dividerWidth : .infinity,
               maxHeight: vertical ? .infinity : SplitPaneMetrics.dividerWidth)
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .gesture(
            DragGesture(minimumDistance: 2, coordinateSpace: .global)
                .onChanged { value in
                    let extent = vertical ? availableWidth : availableHeight
                    let total = extent + SplitPaneMetrics.dividerWidth
                    let start = dragStartRatio ?? model.metrics(for: split).clampedRatio(for: total)
                    if dragStartRatio == nil { dragStartRatio = start }
                    let delta = (vertical ? value.translation.width : value.translation.height)
                        / max(extent, 1)
                    model.setSplitRatio(start + delta, for: split)
                }
                .onEnded { _ in dragStartRatio = nil }
        )
        .onTapGesture(count: 2) {
            model.resetSplitRatio(for: split)
        }
        .accessibilityElement()
        .accessibilityLabel("Split Divider")
        .accessibilityValue("\(Int(model.metrics(for: split).ratio * 100)) percent")
        .accessibilityAdjustableAction { direction in
            let current = model.metrics(for: split).ratio
            switch direction {
            case .increment: model.setSplitRatio(current + 0.05, for: split)
            case .decrement: model.setSplitRatio(current - 0.05, for: split)
            @unknown default: break
            }
        }
    }
}
