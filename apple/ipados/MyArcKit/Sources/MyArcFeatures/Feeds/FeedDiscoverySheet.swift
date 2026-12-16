import MyArcCoreFFI
import SwiftUI

public struct FeedDiscoverySheet: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss
    public let feeds: [DiscoveredFeedDTO]

    public init(feeds: [DiscoveredFeedDTO]) {
        self.feeds = feeds
    }

    public var body: some View {
        NavigationStack {
            List(feeds, id: \.url) { feed in
                let subscribed = model.isFeedSubscribed(feed.url)
                HStack(spacing: 8) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(displayTitle(feed))
                            .font(.subheadline.weight(.medium))
                            .lineLimit(1)
                        Text(displaySubtitle(feed.url))
                            .font(.caption)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                    Spacer(minLength: 8)
                    Button("Open Feed") {
                        model.openDiscoveredFeed(feed)
                        dismiss()
                    }
                    .font(.caption.weight(.medium))
                    .buttonStyle(.bordered)
                    Button(subscribed ? "Subscribed" : "Subscribe") {
                        model.toggleFeedSubscription(feed)
                    }
                    .font(.caption.weight(.semibold))
                    .buttonStyle(.borderedProminent)
                }
                .padding(.vertical, 2)
            }
            .navigationTitle(feeds.count == 1 ? "Feed on this Site" : "Feeds on this Site")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Close") { dismiss() }
                }
            }
        }
        .frame(minWidth: 340, idealWidth: 420, minHeight: 220, idealHeight: 320)
    }

    private func displayTitle(_ feed: DiscoveredFeedDTO) -> String {
        if let title = feed.title?.trimmingCharacters(in: .whitespacesAndNewlines),
            !title.isEmpty
        {
            return title
        }
        return URL(string: feed.url)?.host ?? feed.url
    }

    private func displaySubtitle(_ raw: String) -> String {
        guard let url = URL(string: raw) else { return raw }
        let host = url.host ?? raw
        let path = url.path
        return path.isEmpty || path == "/" ? host : host + path
    }
}
