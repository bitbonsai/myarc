import Foundation
import MyArcCoreC

public enum FeedKindDTO: String, Codable, Equatable, Sendable {
    case rss, atom, jsonFeed
}

public struct FeedMergeReportDTO: Codable, Equatable, Sendable {
    public let subscriptionsAdded: Int
    public let subscriptionsRemoved: Int
    public let conflictsResolved: Int
}

public struct SubscriptionDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let feedUrl: String
    public let siteUrl: String?
    public let title: String
    public let spaceId: UInt64
    public let lastFetchedSecs: UInt64
    public let unreadCount: UInt32
    public let unreadOnly: Bool
}

public struct FeedItemDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: String
    public let title: String
    public let link: String?
    public let published: String?
    public let publishedDisplay: String?
    public let author: String?
    public let categories: [String]
    public let summaryText: String?
}

public struct FeedDTO: Codable, Equatable, Sendable {
    public let kind: FeedKindDTO
    public let title: String
    public let subtitle: String?
    public let siteUrl: String?
    public let feedUrl: String?
    public let iconUrl: String?
    public let updated: String?
    public let truncated: Bool
    public let items: [FeedItemDTO]
}

public struct RenderOptionsDTO: Codable, Equatable, Sendable {
    public let showSubscribeSlot: Bool
    public let commandToken: String
    public let refuseCookieBanners: Bool

    public init(showSubscribeSlot: Bool = false, commandToken: String = "", refuseCookieBanners: Bool = false)
    {
        self.showSubscribeSlot = showSubscribeSlot
        self.commandToken = commandToken
        self.refuseCookieBanners = refuseCookieBanners
    }
}

public struct RenderedFeedDTO: Codable, Equatable, Sendable {
    public let feed: FeedDTO
    public let html: String
    public let unreadCount: UInt32?
}

public struct DiscoveredFeedDTO: Codable, Equatable, Sendable {
    public let url: String
    public let title: String?
    public let kind: FeedKindDTO
}

public struct OpmlEntryDTO: Codable, Equatable, Sendable {
    public let feedUrl: String
    public let title: String
    public let siteUrl: String?
    public let folder: String?
}

// Rust serializes access with a mutex. This instance owns the handle until deinit.
public final class FeedsEngine: @unchecked Sendable {
    private let handle: OpaquePointer

    public init() throws {
        handle = try makeHandle { _ in myarc_feeds_new() }
    }

    public init(json: String) throws {
        handle = try makeHandle { try myarc_feeds_from_json(checked(json), $0) }
    }

    deinit { myarc_feeds_free(handle) }

    public func encodeJSON() throws -> String {
        try consume(myarc_feeds_encode_json(handle))
    }

    private func dispatch<T: Decodable>(_ command: some Encodable, as: T.Type = T.self) throws -> T {
        try decode(myarc_feeds_dispatch(handle, encode(command)))
    }

    public static func mergeJSON(base: String? = nil, local: String, remote: String) throws -> MergeResultDTO<
        FeedMergeReportDTO
    > {
        try decode(myarc_feeds_merge_json(base.map(checked), checked(local), checked(remote)))
    }

    public static func looksLikeFeed(contentType: String, prefix: Data) throws -> FeedKindDTO? {
        struct Reply: Decodable { let kind: FeedKindDTO? }
        return try prefix.withUnsafeBytes { bytes in
            try decode(
                myarc_feeds_looks_like_feed(
                    checked(contentType), bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count),
                as: Reply.self
            ).kind
        }
    }

    public func parseAndRender(
        _ data: Data, requestUrl: String? = nil, options: RenderOptionsDTO = .init(), nowSecs: UInt64
    ) throws -> RenderedFeedDTO {
        try data.withUnsafeBytes { bytes in
            try decode(
                myarc_feeds_parse_and_render(
                    handle, bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count,
                    requestUrl.map(checked), encode(options), nowSecs))
        }
    }

    public static func discoverHTML(_ html: Data, pageUrl: String) throws -> [DiscoveredFeedDTO] {
        struct Reply: Decodable { let feeds: [DiscoveredFeedDTO] }
        return try html.withUnsafeBytes { bytes in
            try decode(
                myarc_feeds_discover_html(
                    bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count, checked(pageUrl)),
                as: Reply.self
            ).feeds
        }
    }

    public static func parseOPML(_ xml: Data) throws -> [OpmlEntryDTO] {
        struct Reply: Decodable { let entries: [OpmlEntryDTO] }
        return try xml.withUnsafeBytes { bytes in
            try decode(
                myarc_feeds_parse_opml(bytes.bindMemory(to: UInt8.self).baseAddress, bytes.count),
                as: Reply.self
            ).entries
        }
    }

    public func exportOPML() throws -> String {
        try consume(myarc_feeds_export_opml(handle))
    }

    @discardableResult
    public func subscribe(
        feedUrl: String, title: String, siteUrl: String? = nil, spaceId: UInt64, nowSecs: UInt64? = nil
    ) throws -> UInt64 {
        struct Request: Encodable {
            let op = "subscribe"
            let feedUrl: String
            let title: String
            let siteUrl: String?
            let spaceId: UInt64
            let nowSecs: UInt64?
        }
        struct Reply: Decodable { let subscriptionId: UInt64 }
        return try dispatch(
            Request(feedUrl: feedUrl, title: title, siteUrl: siteUrl, spaceId: spaceId, nowSecs: nowSecs),
            as: Reply.self
        ).subscriptionId
    }

    @discardableResult
    public func unsubscribeByUrl(feedUrl: String) throws -> Bool {
        struct Request: Encodable {
            let op = "unsubscribeByUrl"
            let feedUrl: String
        }
        struct Reply: Decodable { let removed: Bool }
        return try dispatch(Request(feedUrl: feedUrl), as: Reply.self).removed
    }

    public func listSubscriptions(spaceId: UInt64? = nil) throws -> [SubscriptionDTO] {
        struct Request: Encodable {
            let op = "listSubscriptions"
            let spaceId: UInt64?
        }
        struct Reply: Decodable { let subscriptions: [SubscriptionDTO] }
        return try dispatch(Request(spaceId: spaceId), as: Reply.self).subscriptions
    }

    @discardableResult
    public func markItemRead(feedUrl: String, itemId: String) throws -> Bool {
        struct Request: Encodable {
            let op = "markItemRead"
            let feedUrl: String
            let itemId: String
        }
        return try dispatch(Request(feedUrl: feedUrl, itemId: itemId), as: Changed.self).changed
    }

    @discardableResult
    public func markItemUnread(feedUrl: String, itemId: String) throws -> Bool {
        struct Request: Encodable {
            let op = "markItemUnread"
            let feedUrl: String
            let itemId: String
        }
        return try dispatch(Request(feedUrl: feedUrl, itemId: itemId), as: Changed.self).changed
    }

    @discardableResult
    public func markAllReadByUrl(feedUrl: String) throws -> Bool {
        struct Request: Encodable {
            let op = "markAllReadByUrl"
            let feedUrl: String
        }
        return try dispatch(Request(feedUrl: feedUrl), as: Changed.self).changed
    }

    @discardableResult
    public func setUnreadOnlyByUrl(feedUrl: String, unreadOnly: Bool) throws -> Bool {
        struct Request: Encodable {
            let op = "setUnreadOnlyByUrl"
            let feedUrl: String
            let unreadOnly: Bool
        }
        return try dispatch(Request(feedUrl: feedUrl, unreadOnly: unreadOnly), as: Changed.self).changed
    }

    public func unreadCountByUrl(feedUrl: String) throws -> UInt32 {
        struct Request: Encodable {
            let op = "unreadCountByUrl"
            let feedUrl: String
        }
        struct Reply: Decodable { let unreadCount: UInt32 }
        return try dispatch(Request(feedUrl: feedUrl), as: Reply.self).unreadCount
    }
}
