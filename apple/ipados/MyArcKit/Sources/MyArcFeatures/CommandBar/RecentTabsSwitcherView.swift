import MyArcWebEngine
import SwiftUI
import UIKit

public struct RecentTabsSwitcherView: View {
    @EnvironmentObject private var model: BrowserViewModel

    public init() {}

    public var body: some View {
        ZStack {
            Color.black.opacity(0.08)
                .ignoresSafeArea()
                .onTapGesture { model.cancelRecentTabSwitcher() }
            HStack(spacing: 10) {
                ForEach(model.recentTabsSwitcherItems) { item in
                    let selected = item.id == model.recentTabsSwitcherTargetId
                    Button {
                        model.selectRecentTab(id: item.id)
                    } label: {
                        VStack(spacing: 6) {
                            RecentTabFaviconView(
                                url: item.url, profileID: model.activeSession.id)
                            Text(item.title)
                                .font(.caption.weight(selected ? .semibold : .regular))
                                .lineLimit(2)
                                .multilineTextAlignment(.center)
                            Text(item.host)
                                .font(.caption2)
                                .foregroundStyle(.secondary)
                                .lineLimit(1)
                        }
                        .padding(8)
                        .frame(width: 108, height: 94)
                        .background(
                            RoundedRectangle(cornerRadius: MyArcRadii.pageCard, style: .continuous)
                                .fill(
                                    selected
                                        ? MyArcColors.primary.opacity(0.18)
                                        : Color.primary.opacity(0.06))
                        )
                        .overlay(
                            RoundedRectangle(cornerRadius: MyArcRadii.pageCard, style: .continuous)
                                .strokeBorder(
                                    selected ? MyArcColors.primary : Color.clear, lineWidth: 1.5)
                        )
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                }
            }
            .padding(14)
            .background(
                .regularMaterial,
                in: RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous)
            )
            .overlay(
                RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous)
                    .strokeBorder(.primary.opacity(0.1), lineWidth: 0.5)
            )
            .shadow(color: .black.opacity(0.22), radius: 24, x: 0, y: 12)
            .padding(16)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .accessibilityAddTraits(.isModal)
    }
}

private struct RecentTabFaviconView: View {
    let url: URL?
    let profileID: UUID

    @State private var image: UIImage?

    private var taskKey: String {
        "\(profileID.uuidString)|\(url?.absoluteString ?? "")"
    }

    var body: some View {
        Group {
            if let image {
                Image(uiImage: image)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
            } else {
                Text(FaviconFetcher.monogram(for: url))
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundStyle(.secondary)
            }
        }
        .frame(width: 28, height: 28)
        .clipShape(RoundedRectangle(cornerRadius: 6))
        .task(id: taskKey) {
            guard let url else {
                image = nil
                return
            }
            let result = await FaviconFetcher.shared.fetch(for: url, profileID: profileID)
            guard !Task.isCancelled else { return }
            switch result {
            case .imageData(let data, _):
                image = UIImage(data: data)
            case .monogram:
                image = nil
            }
        }
    }
}
