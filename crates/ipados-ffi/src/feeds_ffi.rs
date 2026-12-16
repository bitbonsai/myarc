//! Feed store lifecycle, commands, parsing, rendering, discovery and OPML.

use myarc_feeds::merge::merge_feed_stores;
use myarc_feeds::{
    Feed, FeedItem, FeedKind, FeedStore, RenderOptions, Subscription, discover_feeds_in_html,
    export_opml, looks_like_feed as sniff, parse_feed, parse_opml as parse_outline,
    render_viewer_html,
};
use serde::{Deserialize, Serialize};

use crate::dto::{Changed, FeedMergeReportDto, MergeResponse};
use crate::{FfiResult, now_secs, parse_command, to_json};

fn decode_store(json: &str) -> Result<FeedStore, String> {
    FeedStore::decode_snapshot(json.as_bytes()).map_err(|error| error.to_string())
}

pub fn feeds_from_json(json: &str) -> Result<FeedStore, String> {
    decode_store(json)
}

pub fn encode_json(store: &FeedStore) -> String {
    store.encode_snapshot()
}

pub fn merge_json(base: Option<&str>, local: &str, remote: &str) -> FfiResult {
    let base = base.map(decode_store).transpose()?;
    let local = decode_store(local)?;
    let remote = decode_store(remote)?;
    let outcome = merge_feed_stores(base.as_ref(), &local, &remote);
    to_json(&MergeResponse {
        snapshot_json: outcome.store.encode_snapshot(),
        report: FeedMergeReportDto {
            subscriptions_added: outcome.report.subscriptions_added,
            subscriptions_removed: outcome.report.subscriptions_removed,
            conflicts_resolved: outcome.report.conflicts_resolved,
        },
    })
}

fn kind_name(kind: FeedKind) -> &'static str {
    match kind {
        FeedKind::Rss => "rss",
        FeedKind::Atom => "atom",
        FeedKind::JsonFeed => "jsonFeed",
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SubscriptionDto {
    id: u64,
    feed_url: String,
    site_url: Option<String>,
    title: String,
    space_id: u64,
    last_fetched_secs: u64,
    unread_count: u32,
    unread_only: bool,
}

impl From<&Subscription> for SubscriptionDto {
    fn from(sub: &Subscription) -> Self {
        Self {
            id: sub.id,
            feed_url: sub.feed_url.clone(),
            site_url: sub.site_url.clone(),
            title: sub.title.clone(),
            space_id: sub.space_id,
            last_fetched_secs: sub.last_fetched_secs,
            unread_count: sub.unread_count,
            unread_only: sub.unread_only,
        }
    }
}

/// One feed store command, tagged by `op`.
#[derive(Debug, Deserialize)]
#[serde(tag = "op", rename_all = "camelCase", rename_all_fields = "camelCase")]
pub enum FeedsCommand {
    Subscribe {
        feed_url: String,
        title: String,
        #[serde(default)]
        site_url: Option<String>,
        space_id: u64,
        #[serde(default)]
        now_secs: Option<u64>,
    },
    UnsubscribeByUrl {
        feed_url: String,
    },
    ListSubscriptions {
        #[serde(default)]
        space_id: Option<u64>,
    },
    MarkItemRead {
        feed_url: String,
        item_id: String,
    },
    MarkItemUnread {
        feed_url: String,
        item_id: String,
    },
    MarkAllReadByUrl {
        feed_url: String,
    },
    SetUnreadOnlyByUrl {
        feed_url: String,
        unread_only: bool,
    },
    UnreadCountByUrl {
        feed_url: String,
    },
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SubscribedReply {
    subscription_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct RemovedReply {
    removed: bool,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SubscriptionsReply {
    subscriptions: Vec<SubscriptionDto>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct UnreadReply {
    unread_count: u32,
}

pub fn dispatch(store: &mut FeedStore, command_json: &str) -> FfiResult {
    let command: FeedsCommand = parse_command(command_json)?;
    match command {
        FeedsCommand::Subscribe {
            feed_url,
            title,
            site_url,
            space_id,
            now_secs: now,
        } => {
            let subscription_id = store
                .subscribe(
                    &feed_url,
                    &title,
                    site_url.as_deref(),
                    space_id,
                    now.unwrap_or_else(now_secs),
                )
                .map_err(|error| error.to_string())?;
            to_json(&SubscribedReply { subscription_id })
        }
        FeedsCommand::UnsubscribeByUrl { feed_url } => to_json(&RemovedReply {
            removed: store.unsubscribe_by_url(&feed_url),
        }),
        FeedsCommand::ListSubscriptions { space_id } => {
            let subscriptions = match space_id {
                Some(space_id) => store
                    .subscriptions_for_space(space_id)
                    .into_iter()
                    .map(SubscriptionDto::from)
                    .collect(),
                None => store
                    .subscriptions()
                    .iter()
                    .map(SubscriptionDto::from)
                    .collect(),
            };
            to_json(&SubscriptionsReply { subscriptions })
        }
        FeedsCommand::MarkItemRead { feed_url, item_id } => to_json(&Changed {
            changed: store.mark_item_read(&feed_url, &item_id),
        }),
        FeedsCommand::MarkItemUnread { feed_url, item_id } => to_json(&Changed {
            changed: store.mark_item_unread(&feed_url, &item_id),
        }),
        FeedsCommand::MarkAllReadByUrl { feed_url } => to_json(&Changed {
            changed: store.mark_all_read_by_url(&feed_url),
        }),
        FeedsCommand::SetUnreadOnlyByUrl {
            feed_url,
            unread_only,
        } => to_json(&Changed {
            changed: store.set_unread_only_by_url(&feed_url, unread_only),
        }),
        FeedsCommand::UnreadCountByUrl { feed_url } => to_json(&UnreadReply {
            unread_count: store.unread_count_by_url(&feed_url),
        }),
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct KindReply {
    kind: Option<&'static str>,
}

pub fn looks_like_feed(content_type: &str, prefix: &[u8]) -> FfiResult {
    to_json(&KindReply {
        kind: sniff(content_type, prefix).map(kind_name),
    })
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct FeedItemDto {
    id: String,
    title: String,
    link: Option<String>,
    published: Option<String>,
    published_display: Option<String>,
    author: Option<String>,
    categories: Vec<String>,
    summary_text: Option<String>,
}

impl From<&FeedItem> for FeedItemDto {
    fn from(item: &FeedItem) -> Self {
        Self {
            id: item.id.clone(),
            title: item.title.clone(),
            link: item.link.clone(),
            published: item.published.clone(),
            published_display: item.published_display.clone(),
            author: item.author.clone(),
            categories: item.categories.clone(),
            summary_text: item.summary_text.clone(),
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct FeedDto {
    kind: &'static str,
    title: String,
    subtitle: Option<String>,
    site_url: Option<String>,
    feed_url: Option<String>,
    icon_url: Option<String>,
    updated: Option<String>,
    truncated: bool,
    items: Vec<FeedItemDto>,
}

impl From<&Feed> for FeedDto {
    fn from(feed: &Feed) -> Self {
        Self {
            kind: kind_name(feed.kind),
            title: feed.title.clone(),
            subtitle: feed.subtitle.clone(),
            site_url: feed.site_url.clone(),
            feed_url: feed.feed_url.clone(),
            icon_url: feed.icon_url.clone(),
            updated: feed.updated.clone(),
            truncated: feed.truncated,
            items: feed.items.iter().map(FeedItemDto::from).collect(),
        }
    }
}

#[derive(Default, Deserialize)]
#[serde(default, rename_all = "camelCase")]
struct RenderOptionsDto {
    show_subscribe_slot: bool,
    command_token: String,
    refuse_cookie_banners: bool,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct RenderReply {
    feed: FeedDto,
    html: String,
    /// The subscription's unread count after this fetch; `null` when the
    /// feed isn't subscribed.
    unread_count: Option<u32>,
}

/// Parses a fetched feed, records the fetch when `request_url` is subscribed
/// and renders the viewer page with that subscription's read state.
pub fn parse_and_render(
    store: &mut FeedStore,
    bytes: &[u8],
    request_url: Option<&str>,
    options_json: Option<&str>,
    now: u64,
) -> FfiResult {
    let options: RenderOptionsDto = match options_json {
        Some(json) => parse_command(json)?,
        None => RenderOptionsDto::default(),
    };
    let feed = parse_feed(bytes, request_url).map_err(|error| error.to_string())?;
    let unread_count = request_url.and_then(|url| store.record_fetch_by_url(url, &feed, now));
    let subscription = request_url.and_then(|url| store.find_by_url(url));
    let render = RenderOptions {
        show_subscribe_slot: options.show_subscribe_slot,
        is_subscribed: subscription.is_some(),
        read_ids: subscription
            .map(|sub| sub.read_ids.clone())
            .unwrap_or_default(),
        unread_only: subscription.is_some_and(|sub| sub.unread_only),
        command_token: options.command_token,
        refuse_cookie_banners: options.refuse_cookie_banners,
    };
    let raw_source = String::from_utf8_lossy(bytes);
    let html = render_viewer_html(&feed, &raw_source, &render);
    to_json(&RenderReply {
        feed: FeedDto::from(&feed),
        html,
        unread_count,
    })
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct DiscoveredDto {
    url: String,
    title: Option<String>,
    kind: &'static str,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct DiscoverReply {
    feeds: Vec<DiscoveredDto>,
}

pub fn discover_html(html: &[u8], page_url: &str) -> FfiResult {
    let bounded = &html[..html.len().min(myarc_feeds::discover::MAX_DISCOVER_BYTES)];
    let text = String::from_utf8_lossy(bounded);
    to_json(&DiscoverReply {
        feeds: discover_feeds_in_html(&text, page_url)
            .into_iter()
            .map(|feed| DiscoveredDto {
                url: feed.url,
                title: feed.title,
                kind: kind_name(feed.kind),
            })
            .collect(),
    })
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct OpmlEntryDto {
    feed_url: String,
    title: String,
    site_url: Option<String>,
    folder: Option<String>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct OpmlReply {
    entries: Vec<OpmlEntryDto>,
}

pub fn parse_opml(xml: &[u8]) -> FfiResult {
    let entries = parse_outline(xml).map_err(|error| error.to_string())?;
    to_json(&OpmlReply {
        entries: entries
            .into_iter()
            .map(|entry| OpmlEntryDto {
                feed_url: entry.feed_url,
                title: entry.title,
                site_url: entry.site_url,
                folder: entry.folder,
            })
            .collect(),
    })
}

/// The store's subscriptions as an OPML document (XML, not JSON).
pub fn export(store: &FeedStore) -> String {
    export_opml(store.subscriptions())
}
