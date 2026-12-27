//! Profile-scoped, dependency-free RSS/Atom/JSON Feed subscription store
//! with bounded JSON snapshot persistence.

use std::collections::BTreeSet;
use std::fmt;

use crate::date::parse_day;
use crate::url::safe_http_url;
use crate::{Feed, MAX_TITLE_BYTES};

pub const SNAPSHOT_VERSION: u32 = 1;
pub const MAX_SUBSCRIPTIONS: usize = 256;
pub const MAX_SEEN_IDS_PER_FEED: usize = 500;
pub const MAX_READ_IDS_PER_FEED: usize = 500;
pub const MAX_STORE_BYTES: usize = 4 * 1024 * 1024;
pub const MAX_ID_BYTES: usize = 512;
pub const MAX_HEADER_BYTES: usize = 256;
/// The most posts a Live Folder lists.
pub const MAX_LIVE_ENTRIES: usize = 20;

pub type SubscriptionId = u64;

fn normalize_feed_url(raw: &str) -> Option<String> {
    let valid = safe_http_url(raw, None)?;
    let without_ref = valid.split('#').next().unwrap_or(&valid);
    Some(without_ref.to_string())
}

/// The key subscriptions are matched by: scheme and host lowercased, path and
/// query kept as written, fragment dropped. HTTP paths and queries can be
/// case-sensitive, so `/News` and `/news` stay distinct feeds.
pub(crate) fn url_key(raw: &str) -> Option<String> {
    let normalized = normalize_feed_url(raw)?;
    let (scheme, rest) = normalized.split_once("://")?;
    let authority_end = rest.find(['/', '?']).unwrap_or(rest.len());
    let mut key = String::with_capacity(normalized.len());
    key.push_str(&scheme.to_ascii_lowercase());
    key.push_str("://");
    key.push_str(&rest[..authority_end].to_ascii_lowercase());
    key.push_str(&rest[authority_end..]);
    Some(key)
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Subscription {
    pub id: SubscriptionId,
    pub feed_url: String,
    pub site_url: Option<String>,
    pub title: String,
    pub space_id: u64,
    pub etag: Option<String>,
    pub last_modified: Option<String>,
    pub last_fetched_secs: u64,
    pub unread_count: u32,
    pub seen_ids: Vec<String>,
    pub read_ids: Vec<String>,
    /// The viewer lists only unread posts of this feed.
    pub unread_only: bool,
    /// The sidebar lists this feed's latest posts under its row.
    pub expanded: bool,
}

/// A post as a Live Folder lists it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LiveEntry {
    pub id: String,
    pub title: String,
    pub link: String,
    pub unread: bool,
}

#[derive(Debug, PartialEq, Eq)]
pub enum StoreError {
    InvalidFeedUrl,
    LimitExceeded(&'static str),
    UnknownSubscription(SubscriptionId),
    UnsupportedVersion(u32),
    InvalidSnapshot(&'static str),
}

impl fmt::Display for StoreError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::InvalidFeedUrl => {
                f.write_str("Feed URL must be a valid http:// or https:// address")
            }
            Self::LimitExceeded(what) => write!(f, "Feed store limit exceeded: {what}"),
            Self::UnknownSubscription(id) => write!(f, "Subscription {id} does not exist"),
            Self::UnsupportedVersion(v) => {
                write!(f, "Unsupported feed store snapshot version {v}")
            }
            Self::InvalidSnapshot(msg) => write!(f, "Invalid feed store snapshot: {msg}"),
        }
    }
}

impl std::error::Error for StoreError {}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct FeedStore {
    next_id: SubscriptionId,
    subscriptions: Vec<Subscription>,
}

impl FeedStore {
    pub fn new() -> Self {
        Self {
            next_id: 1,
            subscriptions: Vec::new(),
        }
    }

    pub fn subscriptions(&self) -> &[Subscription] {
        &self.subscriptions
    }

    /// A store holding `subscriptions` as given, trimmed to fit
    /// [`MAX_STORE_BYTES`]. Callers keep IDs and URLs unique.
    pub(crate) fn from_parts(next_id: SubscriptionId, subscriptions: Vec<Subscription>) -> Self {
        let mut store = Self {
            next_id: next_id.max(1),
            subscriptions,
        };
        store.enforce_byte_budget();
        store
    }

    pub fn subscriptions_for_space(&self, space_id: u64) -> Vec<&Subscription> {
        self.subscriptions
            .iter()
            .filter(|s| s.space_id == space_id)
            .collect()
    }

    pub fn find_by_url(&self, feed_url: &str) -> Option<&Subscription> {
        self.position_by_url(feed_url)
            .map(|index| &self.subscriptions[index])
    }

    fn position_by_url(&self, feed_url: &str) -> Option<usize> {
        let key = url_key(feed_url)?;
        self.subscriptions
            .iter()
            .position(|s| url_key(&s.feed_url).as_deref() == Some(key.as_str()))
    }

    /// Unread items of the subscription at `feed_url`, or 0 when there is none.
    pub fn unread_count_by_url(&self, feed_url: &str) -> u32 {
        self.find_by_url(feed_url).map_or(0, |s| s.unread_count)
    }

    /// `record_fetch` for the subscription at `feed_url`, or None when there
    /// is none.
    pub fn record_fetch_by_url(
        &mut self,
        feed_url: &str,
        feed: &Feed,
        now_secs: u64,
    ) -> Option<u32> {
        let id = self.find_by_url(feed_url)?.id;
        self.record_fetch(id, feed, None, None, now_secs).ok()
    }

    /// Marks the subscription at `feed_url` read. Returns whether its unread
    /// count changed.
    pub fn mark_all_read_by_url(&mut self, feed_url: &str) -> bool {
        let Some(sub) = self.find_by_url(feed_url) else {
            return false;
        };
        if sub.unread_count == 0 {
            return false;
        }
        let id = sub.id;
        self.mark_all_read(id).is_ok()
    }

    /// Whether the viewer lists only the unread posts of the subscription at
    /// `feed_url`.
    pub fn unread_only_by_url(&self, feed_url: &str) -> bool {
        self.find_by_url(feed_url).is_some_and(|s| s.unread_only)
    }

    /// Sets whether the viewer lists only unread posts. Returns whether it
    /// changed, so callers can skip a write.
    pub fn set_unread_only_by_url(&mut self, feed_url: &str, unread_only: bool) -> bool {
        let Some(index) = self.position_by_url(feed_url) else {
            return false;
        };
        let sub = &mut self.subscriptions[index];
        let changed = sub.unread_only != unread_only;
        sub.unread_only = unread_only;
        changed
    }

    /// Whether the sidebar lists the posts of the subscription at `feed_url`.
    pub fn expanded_by_url(&self, feed_url: &str) -> bool {
        self.find_by_url(feed_url).is_some_and(|s| s.expanded)
    }

    /// Sets whether the sidebar lists the feed's posts. Returns whether it
    /// changed, so callers can skip a write.
    pub fn set_expanded_by_url(&mut self, feed_url: &str, expanded: bool) -> bool {
        let Some(index) = self.position_by_url(feed_url) else {
            return false;
        };
        let sub = &mut self.subscriptions[index];
        let changed = sub.expanded != expanded;
        sub.expanded = expanded;
        changed
    }

    /// Whether `item_id` of the subscription at `feed_url` was read.
    pub fn is_item_read(&self, feed_url: &str, item_id: &str) -> bool {
        let id = normalize_item_id(item_id);
        self.find_by_url(feed_url)
            .is_some_and(|s| s.read_ids.contains(&id))
    }

    /// The latest posts of `feed` for the Live Folder of the subscription at
    /// `feed_url`, at most [`MAX_LIVE_ENTRIES`] and newest day first. A feed
    /// with an undated post keeps its own order. Posts without a link are
    /// left out, since there is no page to open.
    pub fn live_entries(&self, feed_url: &str, feed: &Feed) -> Vec<LiveEntry> {
        let Some(sub) = self.find_by_url(feed_url) else {
            return Vec::new();
        };
        let mut posts: Vec<_> = feed
            .items
            .iter()
            .filter_map(|item| {
                let link = item.link.as_deref()?;
                let day = item.published.as_deref().and_then(parse_day);
                Some((day, link, item))
            })
            .collect();
        if posts.iter().all(|(day, ..)| day.is_some()) {
            // Stable, so posts of one day keep the feed's order.
            posts.sort_by_key(|(day, ..)| std::cmp::Reverse(*day));
        }
        let mut ids = BTreeSet::new();
        posts
            .into_iter()
            .filter_map(|(_, link, item)| {
                let id = normalize_item_id(&item.id);
                ids.insert(id.clone()).then(|| LiveEntry {
                    unread: !sub.read_ids.contains(&id),
                    id,
                    title: item.title.split_whitespace().collect::<Vec<_>>().join(" "),
                    link: link.to_string(),
                })
            })
            .take(MAX_LIVE_ENTRIES)
            .collect()
    }

    pub fn is_subscribed(&self, feed_url: &str) -> bool {
        self.find_by_url(feed_url).is_some()
    }

    /// Subscribes to `feed_url` in `space_id`. Idempotent: if already
    /// subscribed, returns the existing subscription's ID without duplicating.
    pub fn subscribe(
        &mut self,
        feed_url: &str,
        title: &str,
        site_url: Option<&str>,
        space_id: u64,
        now_secs: u64,
    ) -> Result<SubscriptionId, StoreError> {
        let canonical = normalize_feed_url(feed_url).ok_or(StoreError::InvalidFeedUrl)?;
        if let Some(index) = self.position_by_url(&canonical) {
            return Ok(self.subscriptions[index].id);
        }
        if self.subscriptions.len() >= MAX_SUBSCRIPTIONS {
            return Err(StoreError::LimitExceeded("subscriptions"));
        }
        let id = self.next_id.max(1);
        self.next_id = id.checked_add(1).ok_or(StoreError::LimitExceeded("ids"))?;

        let clean_title = sanitize_short_text(title, MAX_TITLE_BYTES).unwrap_or_else(|| {
            crate::url::display_host(&canonical).unwrap_or_else(|| "Feed".to_string())
        });
        let clean_site = site_url.and_then(|u| safe_http_url(u, Some(&canonical)));

        self.subscriptions.push(Subscription {
            id,
            feed_url: canonical,
            site_url: clean_site,
            title: clean_title,
            space_id,
            etag: None,
            last_modified: None,
            last_fetched_secs: now_secs,
            unread_count: 0,
            seen_ids: Vec::new(),
            read_ids: Vec::new(),
            unread_only: false,
            expanded: false,
        });
        self.enforce_byte_budget();
        if self.encode_snapshot().len() > MAX_STORE_BYTES {
            self.subscriptions.pop();
            self.next_id = id;
            return Err(StoreError::LimitExceeded("snapshot bytes"));
        }
        Ok(id)
    }

    pub fn unsubscribe(&mut self, id: SubscriptionId) -> Result<(), StoreError> {
        let Some(pos) = self.subscriptions.iter().position(|s| s.id == id) else {
            return Err(StoreError::UnknownSubscription(id));
        };
        self.subscriptions.remove(pos);
        Ok(())
    }

    pub fn unsubscribe_by_url(&mut self, feed_url: &str) -> bool {
        let Some(key) = url_key(feed_url) else {
            return false;
        };
        let before = self.subscriptions.len();
        self.subscriptions
            .retain(|s| url_key(&s.feed_url).as_deref() != Some(key.as_str()));
        self.subscriptions.len() != before
    }

    /// Updates a subscription from a freshly fetched & parsed `Feed`,
    /// returning the updated unread count.
    pub fn record_fetch(
        &mut self,
        id: SubscriptionId,
        feed: &Feed,
        etag: Option<&str>,
        last_modified: Option<&str>,
        now_secs: u64,
    ) -> Result<u32, StoreError> {
        let Some(sub) = self.subscriptions.iter_mut().find(|s| s.id == id) else {
            return Err(StoreError::UnknownSubscription(id));
        };
        if let Some(t) = sanitize_short_text(&feed.title, MAX_TITLE_BYTES) {
            sub.title = t;
        }
        if let Some(site) = &feed.site_url {
            sub.site_url = Some(site.clone());
        }
        if let Some(e) = etag.and_then(|v| sanitize_short_text(v, MAX_HEADER_BYTES)) {
            sub.etag = Some(e);
        }
        if let Some(lm) = last_modified.and_then(|v| sanitize_short_text(v, MAX_HEADER_BYTES)) {
            sub.last_modified = Some(lm);
        }
        sub.last_fetched_secs = now_secs;

        let mut unread: u32 = 0;
        let mut new_seen = Vec::with_capacity(feed.items.len().min(MAX_SEEN_IDS_PER_FEED));
        for item in feed.items.iter().take(MAX_SEEN_IDS_PER_FEED) {
            let item_id = normalize_item_id(&item.id);
            if !sub.read_ids.iter().any(|r| r == &item_id) {
                unread = unread.saturating_add(1);
            }
            new_seen.push(item_id);
        }
        sub.seen_ids = new_seen;
        sub.unread_count = unread;
        self.enforce_byte_budget();
        // Trimming to the byte budget can drop IDs and recount.
        Ok(self
            .subscriptions
            .iter()
            .find(|s| s.id == id)
            .map_or(unread, |s| s.unread_count))
    }

    /// Marks one item (by ID or URL) as read and decrements `unread_count`.
    pub fn mark_item_read(&mut self, feed_url: &str, item_id: &str) -> bool {
        let Some(index) = self.position_by_url(feed_url) else {
            return false;
        };
        let sub = &mut self.subscriptions[index];
        let id = normalize_item_id(item_id);
        if id.is_empty() || sub.read_ids.contains(&id) {
            return false;
        }
        if sub.read_ids.len() >= MAX_READ_IDS_PER_FEED {
            sub.read_ids.remove(0);
        }
        sub.read_ids.push(id);
        recount_unread(sub);
        self.enforce_byte_budget();
        true
    }

    /// Marks one item (by ID or URL) as unread again and recounts
    /// `unread_count`. Returns whether the item was read.
    pub fn mark_item_unread(&mut self, feed_url: &str, item_id: &str) -> bool {
        let Some(index) = self.position_by_url(feed_url) else {
            return false;
        };
        let sub = &mut self.subscriptions[index];
        let id = normalize_item_id(item_id);
        let Some(pos) = sub.read_ids.iter().position(|r| *r == id) else {
            return false;
        };
        sub.read_ids.remove(pos);
        recount_unread(sub);
        true
    }

    /// Marks every currently seen item in subscription `id` as read.
    /// Current seen IDs are prioritized in the bounded `read_ids` list so a
    /// full history never evicts an article that is still in the feed.
    pub fn mark_all_read(&mut self, id: SubscriptionId) -> Result<(), StoreError> {
        let Some(sub) = self.subscriptions.iter_mut().find(|s| s.id == id) else {
            return Err(StoreError::UnknownSubscription(id));
        };
        let keep_seen: Vec<String> = if sub.seen_ids.len() > MAX_READ_IDS_PER_FEED {
            sub.seen_ids[sub.seen_ids.len() - MAX_READ_IDS_PER_FEED..].to_vec()
        } else {
            sub.seen_ids.clone()
        };
        let older_budget = MAX_READ_IDS_PER_FEED.saturating_sub(keep_seen.len());
        let mut older: Vec<String> = sub
            .read_ids
            .iter()
            .filter(|r| !keep_seen.iter().any(|s| s == *r))
            .cloned()
            .collect();
        if older.len() > older_budget {
            older.drain(..older.len() - older_budget);
        }
        older.extend(keep_seen);
        sub.read_ids = older;
        recount_unread(sub);
        self.enforce_byte_budget();
        Ok(())
    }

    /// Trims the oldest seen and read IDs until the encoded snapshot fits
    /// [`MAX_STORE_BYTES`], so a valid store can never write a file its own
    /// decoder rejects. The newest IDs are the ones a fetch just saw, so they
    /// survive. Subscriptions that lost IDs get their `unread_count` recounted.
    fn enforce_byte_budget(&mut self) {
        let mut len = self.encode_snapshot().len();
        let mut trimmed = vec![false; self.subscriptions.len()];
        while len > MAX_STORE_BYTES {
            let over = len - MAX_STORE_BYTES;
            let mut freed = 0usize;
            for seen in [true, false] {
                for (index, sub) in self.subscriptions.iter_mut().enumerate() {
                    if freed >= over {
                        break;
                    }
                    let ids = if seen {
                        &mut sub.seen_ids
                    } else {
                        &mut sub.read_ids
                    };
                    while freed < over && !ids.is_empty() {
                        freed += ids.remove(0).len() + 3;
                        trimmed[index] = true;
                    }
                }
                if freed >= over {
                    break;
                }
            }
            for (sub, _) in self
                .subscriptions
                .iter_mut()
                .zip(&trimmed)
                .filter(|(_, trimmed)| **trimmed)
            {
                recount_unread(sub);
            }
            let next = self.encode_snapshot().len();
            if freed == 0 || next >= len {
                break;
            }
            len = next;
        }
    }

    pub fn encode_snapshot(&self) -> String {
        let mut out = String::with_capacity(256 + self.subscriptions.len() * 256);
        out.push_str("{\"version\":");
        out.push_str(&SNAPSHOT_VERSION.to_string());
        out.push_str(",\"next_id\":");
        out.push_str(&self.next_id.max(1).to_string());
        out.push_str(",\"subscriptions\":[");
        for (idx, sub) in self.subscriptions.iter().enumerate() {
            if idx > 0 {
                out.push(',');
            }
            out.push_str("{\"id\":");
            out.push_str(&sub.id.to_string());
            out.push_str(",\"feed_url\":");
            push_json_string(&mut out, &sub.feed_url);
            if let Some(site) = &sub.site_url {
                out.push_str(",\"site_url\":");
                push_json_string(&mut out, site);
            }
            out.push_str(",\"title\":");
            push_json_string(&mut out, &sub.title);
            out.push_str(",\"space_id\":");
            out.push_str(&sub.space_id.to_string());
            if let Some(etag) = &sub.etag {
                out.push_str(",\"etag\":");
                push_json_string(&mut out, etag);
            }
            if let Some(lm) = &sub.last_modified {
                out.push_str(",\"last_modified\":");
                push_json_string(&mut out, lm);
            }
            out.push_str(",\"last_fetched_secs\":");
            out.push_str(&sub.last_fetched_secs.to_string());
            if sub.unread_only {
                out.push_str(",\"unread_only\":true");
            }
            if sub.expanded {
                out.push_str(",\"expanded\":true");
            }
            out.push_str(",\"unread_count\":");
            out.push_str(&sub.unread_count.to_string());
            out.push_str(",\"seen_ids\":[");
            for (i, s) in sub.seen_ids.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                push_json_string(&mut out, s);
            }
            out.push_str("],\"read_ids\":[");
            for (i, r) in sub.read_ids.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                push_json_string(&mut out, r);
            }
            out.push_str("]}");
        }
        out.push_str("]}");
        out
    }

    pub fn decode_snapshot(input: &[u8]) -> Result<Self, StoreError> {
        if input.len() > MAX_STORE_BYTES {
            return Err(StoreError::LimitExceeded("snapshot bytes"));
        }
        let text =
            std::str::from_utf8(input).map_err(|_| StoreError::InvalidSnapshot("invalid UTF-8"))?;
        let mut p = SnapshotParser::new(text);
        let root = p.parse_document()?;

        let version = root
            .get_u64("version")?
            .ok_or(StoreError::InvalidSnapshot("missing version"))?;
        let version = u32::try_from(version).unwrap_or(u32::MAX);
        if version != SNAPSHOT_VERSION {
            return Err(StoreError::UnsupportedVersion(version));
        }

        let mut next_id = root.get_u64("next_id")?.unwrap_or(1).max(1);
        let entries = root
            .get_array("subscriptions")?
            .ok_or(StoreError::InvalidSnapshot("missing subscriptions"))?;
        if entries.len() > MAX_SUBSCRIPTIONS {
            return Err(StoreError::LimitExceeded("subscriptions"));
        }
        let mut ids = BTreeSet::new();
        let mut urls = BTreeSet::new();
        let mut subscriptions = Vec::with_capacity(entries.len());
        for entry in entries {
            let sub = decode_subscription(entry)?;
            if !ids.insert(sub.id) {
                return Err(StoreError::InvalidSnapshot("duplicate subscription id"));
            }
            next_id = next_id.max(sub.id.saturating_add(1));
            // Older builds could store one feed under two spellings of its
            // URL; the first one wins.
            if urls.insert(url_key(&sub.feed_url)) {
                subscriptions.push(sub);
            }
        }
        Ok(Self {
            next_id,
            subscriptions,
        })
    }
}

/// Reads one subscription. `id` and `feed_url` are required and any other key
/// may be missing, but a value of the wrong type fails the snapshot, so a
/// damaged file is reported instead of being saved back without the entry.
fn decode_subscription(entry: &JVal) -> Result<Subscription, StoreError> {
    let JVal::Obj(obj) = entry else {
        return Err(StoreError::InvalidSnapshot("subscription is not an object"));
    };
    let id = obj
        .get_u64("id")?
        .filter(|id| *id > 0)
        .ok_or(StoreError::InvalidSnapshot("subscription has no usable id"))?;
    let feed_url = obj
        .get_str("feed_url")?
        .and_then(|url| safe_http_url(url, None))
        .ok_or(StoreError::InvalidSnapshot(
            "subscription has no usable feed_url",
        ))?;
    let title = obj
        .get_str("title")?
        .and_then(|t| sanitize_short_text(t, MAX_TITLE_BYTES))
        .unwrap_or_else(|| {
            crate::url::display_host(&feed_url).unwrap_or_else(|| "Feed".to_string())
        });
    let site_url = obj
        .get_str("site_url")?
        .and_then(|u| safe_http_url(u, Some(&feed_url)));
    let header = |key| -> Result<Option<String>, StoreError> {
        Ok(obj
            .get_str(key)?
            .and_then(|v| sanitize_short_text(v, MAX_HEADER_BYTES)))
    };
    Ok(Subscription {
        id,
        site_url,
        title,
        space_id: obj.get_u64("space_id")?.unwrap_or(0),
        etag: header("etag")?,
        last_modified: header("last_modified")?,
        last_fetched_secs: obj.get_u64("last_fetched_secs")?.unwrap_or(0),
        unread_count: u32::try_from(obj.get_u64("unread_count")?.unwrap_or(0))
            .map_err(|_| StoreError::InvalidSnapshot("unread_count is out of range"))?,
        seen_ids: obj.get_id_list("seen_ids", MAX_SEEN_IDS_PER_FEED)?,
        read_ids: obj.get_id_list("read_ids", MAX_READ_IDS_PER_FEED)?,
        unread_only: obj.get_bool("unread_only")?.unwrap_or(false),
        expanded: obj.get_bool("expanded")?.unwrap_or(false),
        feed_url,
    })
}

pub(crate) fn recount_unread(sub: &mut Subscription) {
    sub.unread_count = sub
        .seen_ids
        .iter()
        .filter(|s| !sub.read_ids.iter().any(|r| r == *s))
        .count() as u32;
}

fn sanitize_short_text(raw: &str, max_bytes: usize) -> Option<String> {
    let cleaned: String = raw.trim().chars().filter(|c| !c.is_control()).collect();
    let truncated = truncate_utf8(&cleaned, max_bytes);
    if truncated.is_empty() {
        None
    } else {
        Some(truncated.to_string())
    }
}

pub(crate) fn truncate_utf8(s: &str, max_bytes: usize) -> &str {
    if s.len() <= max_bytes {
        return s;
    }
    let mut end = max_bytes;
    while end > 0 && !s.is_char_boundary(end) {
        end -= 1;
    }
    &s[..end]
}

/// The form an item ID is stored and compared in: trimmed and at most
/// [`MAX_ID_BYTES`]. Normalizing twice changes nothing.
pub(crate) fn normalize_item_id(raw: &str) -> String {
    truncate_utf8(raw.trim(), MAX_ID_BYTES)
        .trim_end()
        .to_string()
}

fn push_json_string(out: &mut String, s: &str) {
    out.push('"');
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => {
                use std::fmt::Write;
                let _ = write!(out, "\\u{:04x}", c as u32);
            }
            c => out.push(c),
        }
    }
    out.push('"');
}

// Minimal bounded JSON parser for FeedStore snapshots.
enum JVal {
    Null,
    Bool(bool),
    U64(u64),
    Str(String),
    Arr(Vec<JVal>),
    Obj(JObj),
}

struct JObj(Vec<(String, JVal)>);

const WRONG_TYPE: StoreError = StoreError::InvalidSnapshot("value has the wrong type");

/// Each getter returns `None` for a missing key and fails on a wrong type.
impl JObj {
    fn get(&self, key: &str) -> Option<&JVal> {
        self.0.iter().find(|(k, _)| k == key).map(|(_, v)| v)
    }
    fn get_u64(&self, key: &str) -> Result<Option<u64>, StoreError> {
        match self.get(key) {
            None => Ok(None),
            Some(JVal::U64(n)) => Ok(Some(*n)),
            Some(_) => Err(WRONG_TYPE),
        }
    }
    fn get_bool(&self, key: &str) -> Result<Option<bool>, StoreError> {
        match self.get(key) {
            None => Ok(None),
            Some(JVal::Bool(value)) => Ok(Some(*value)),
            Some(_) => Err(WRONG_TYPE),
        }
    }
    fn get_str(&self, key: &str) -> Result<Option<&str>, StoreError> {
        match self.get(key) {
            None => Ok(None),
            Some(JVal::Str(s)) => Ok(Some(s.as_str())),
            Some(_) => Err(WRONG_TYPE),
        }
    }
    fn get_array(&self, key: &str) -> Result<Option<&[JVal]>, StoreError> {
        match self.get(key) {
            None => Ok(None),
            Some(JVal::Arr(a)) => Ok(Some(a.as_slice())),
            Some(_) => Err(WRONG_TYPE),
        }
    }
    fn get_id_list(&self, key: &str, cap: usize) -> Result<Vec<String>, StoreError> {
        let ids = self.get_array(key)?.unwrap_or_default();
        if ids.len() > cap {
            return Err(StoreError::LimitExceeded("item ids"));
        }
        ids.iter()
            .map(|v| match v {
                JVal::Str(s) => Ok(normalize_item_id(s)),
                _ => Err(WRONG_TYPE),
            })
            .collect()
    }
}

struct SnapshotParser<'a> {
    s: &'a str,
    b: &'a [u8],
    pos: usize,
}

impl<'a> SnapshotParser<'a> {
    fn new(s: &'a str) -> Self {
        Self {
            s,
            b: s.as_bytes(),
            pos: 0,
        }
    }
    fn ws(&mut self) {
        while self.pos < self.b.len() && self.b[self.pos].is_ascii_whitespace() {
            self.pos += 1;
        }
    }
    fn parse_document(&mut self) -> Result<JObj, StoreError> {
        let root = self.parse_val(0)?;
        self.ws();
        if self.pos != self.b.len() {
            return Err(StoreError::InvalidSnapshot("trailing bytes after JSON"));
        }
        match root {
            JVal::Obj(o) => Ok(o),
            _ => Err(StoreError::InvalidSnapshot("expected root object")),
        }
    }
    fn parse_val(&mut self, depth: usize) -> Result<JVal, StoreError> {
        if depth > 10 {
            return Err(StoreError::InvalidSnapshot("nesting too deep"));
        }
        self.ws();
        let ch = *self
            .b
            .get(self.pos)
            .ok_or(StoreError::InvalidSnapshot("unexpected end of JSON"))?;
        match ch {
            b'{' => {
                self.pos += 1;
                let mut pairs = Vec::new();
                self.ws();
                if self.b.get(self.pos) == Some(&b'}') {
                    self.pos += 1;
                    return Ok(JVal::Obj(JObj(pairs)));
                }
                loop {
                    self.ws();
                    let k = self.parse_str()?;
                    self.ws();
                    if self.b.get(self.pos) != Some(&b':') {
                        return Err(StoreError::InvalidSnapshot("expected ':'"));
                    }
                    self.pos += 1;
                    let v = self.parse_val(depth + 1)?;
                    pairs.push((k, v));
                    self.ws();
                    match self.b.get(self.pos) {
                        Some(&b',') => self.pos += 1,
                        Some(&b'}') => {
                            self.pos += 1;
                            return Ok(JVal::Obj(JObj(pairs)));
                        }
                        _ => return Err(StoreError::InvalidSnapshot("expected ',' or '}'")),
                    }
                }
            }
            b'[' => {
                self.pos += 1;
                let mut items = Vec::new();
                self.ws();
                if self.b.get(self.pos) == Some(&b']') {
                    self.pos += 1;
                    return Ok(JVal::Arr(items));
                }
                loop {
                    items.push(self.parse_val(depth + 1)?);
                    self.ws();
                    match self.b.get(self.pos) {
                        Some(&b',') => self.pos += 1,
                        Some(&b']') => {
                            self.pos += 1;
                            return Ok(JVal::Arr(items));
                        }
                        _ => return Err(StoreError::InvalidSnapshot("expected ',' or ']'")),
                    }
                }
            }
            b'"' => Ok(JVal::Str(self.parse_str()?)),
            b'0'..=b'9' => {
                let start = self.pos;
                while self.pos < self.b.len() && self.b[self.pos].is_ascii_digit() {
                    self.pos += 1;
                }
                let n = self.s[start..self.pos]
                    .parse::<u64>()
                    .map_err(|_| StoreError::InvalidSnapshot("invalid integer"))?;
                Ok(JVal::U64(n))
            }
            b't' if self.s[self.pos..].starts_with("true") => {
                self.pos += 4;
                Ok(JVal::Bool(true))
            }
            b'f' if self.s[self.pos..].starts_with("false") => {
                self.pos += 5;
                Ok(JVal::Bool(false))
            }
            b'n' if self.s[self.pos..].starts_with("null") => {
                self.pos += 4;
                Ok(JVal::Null)
            }
            _ => Err(StoreError::InvalidSnapshot("unexpected token")),
        }
    }
    fn parse_str(&mut self) -> Result<String, StoreError> {
        if self.b.get(self.pos) != Some(&b'"') {
            return Err(StoreError::InvalidSnapshot("expected string"));
        }
        self.pos += 1;
        let mut out = String::new();
        while self.pos < self.b.len() {
            let b = self.b[self.pos];
            if b == b'"' {
                self.pos += 1;
                return Ok(out);
            }
            if b == b'\\' {
                self.pos += 1;
                let esc = *self
                    .b
                    .get(self.pos)
                    .ok_or(StoreError::InvalidSnapshot("unterminated escape"))?;
                self.pos += 1;
                match esc {
                    b'"' => out.push('"'),
                    b'\\' => out.push('\\'),
                    b'/' => out.push('/'),
                    b'n' => out.push('\n'),
                    b'r' => out.push('\r'),
                    b't' => out.push('\t'),
                    b'u' if self.pos + 4 <= self.b.len() => {
                        let hex = std::str::from_utf8(&self.b[self.pos..self.pos + 4])
                            .map_err(|_| StoreError::InvalidSnapshot("bad \\u escape"))?;
                        let code = u16::from_str_radix(hex, 16)
                            .map_err(|_| StoreError::InvalidSnapshot("bad \\u escape"))?;
                        self.pos += 4;
                        if let Some(ch) = char::from_u32(u32::from(code)) {
                            out.push(ch);
                        }
                    }
                    _ => return Err(StoreError::InvalidSnapshot("invalid escape")),
                }
            } else {
                let ch = self.s[self.pos..].chars().next().unwrap();
                out.push(ch);
                self.pos += ch.len_utf8();
            }
        }
        Err(StoreError::InvalidSnapshot("unterminated string"))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::parse_feed;

    #[test]
    fn subscribe_fetch_read_and_snapshot_roundtrip() {
        let mut store = FeedStore::new();
        let id = store
            .subscribe(
                "https://example.test/rss.xml",
                "Example Blog",
                Some("https://example.test/"),
                1,
                1000,
            )
            .unwrap();
        // Idempotent re-subscribe returns same ID.
        assert_eq!(
            store
                .subscribe("https://example.test/rss.xml", "Other", None, 1, 1001)
                .unwrap(),
            id
        );
        assert!(store.is_subscribed("https://example.test/rss.xml"));

        let rss = br#"<rss version="2.0"><channel><title>Example Blog</title><item><guid>p1</guid><title>One</title></item><item><guid>p2</guid><title>Two</title></item></channel></rss>"#;
        let parsed = parse_feed(rss, Some("https://example.test/rss.xml")).unwrap();
        let unread = store
            .record_fetch(id, &parsed, Some("\"v1\""), None, 2000)
            .unwrap();
        assert_eq!(unread, 2);

        assert!(store.mark_item_read("https://example.test/rss.xml", "p1"));
        assert_eq!(store.subscriptions()[0].unread_count, 1);
        assert!(store.mark_item_unread("https://example.test/rss.xml", "p1"));
        assert_eq!(store.subscriptions()[0].unread_count, 2);
        assert!(store.mark_item_read("https://example.test/rss.xml", "p1"));

        let encoded = store.encode_snapshot();
        let decoded = FeedStore::decode_snapshot(encoded.as_bytes()).unwrap();
        assert_eq!(decoded, store);

        store.mark_all_read(id).unwrap();
        assert_eq!(store.subscriptions()[0].unread_count, 0);

        assert!(store.unsubscribe_by_url("https://example.test/rss.xml"));
        assert!(!store.is_subscribed("https://example.test/rss.xml"));
    }

    #[test]
    fn unread_by_url_ignores_fragment_and_marks_read() {
        let mut store = FeedStore::new();
        store
            .subscribe("https://example.test/rss.xml", "Blog", None, 1, 1000)
            .unwrap();
        let rss = br#"<rss version="2.0"><channel><title>Blog</title><item><guid>p1</guid><title>One</title></item><item><guid>p2</guid><title>Two</title></item></channel></rss>"#;
        let parsed = parse_feed(rss, Some("https://example.test/rss.xml")).unwrap();
        assert_eq!(
            store.record_fetch_by_url("https://example.test/rss.xml#top", &parsed, 2000),
            Some(2)
        );
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 2);
        assert_eq!(store.unread_count_by_url("https://other.test/rss.xml"), 0);
        assert!(store.mark_item_read("https://example.test/rss.xml#top", "p2"));
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 1);
        assert!(store.mark_all_read_by_url("https://example.test/rss.xml"));
        assert!(!store.mark_all_read_by_url("https://example.test/rss.xml"));
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 0);
        assert_eq!(
            store.record_fetch_by_url("https://other.test/rss.xml", &parsed, 3000),
            None
        );
    }

    #[test]
    fn mark_item_unread_restores_the_count_and_ignores_unread_items() {
        let mut store = FeedStore::new();
        store
            .subscribe("https://example.test/rss.xml", "Blog", None, 1, 1000)
            .unwrap();
        let rss = br#"<rss version="2.0"><channel><title>Blog</title><item><guid>p1</guid><title>One</title></item><item><guid>p2</guid><title>Two</title></item></channel></rss>"#;
        let parsed = parse_feed(rss, Some("https://example.test/rss.xml")).unwrap();
        store.record_fetch_by_url("https://example.test/rss.xml", &parsed, 2000);

        // Nothing is read yet, so there is nothing to undo.
        assert!(!store.mark_item_unread("https://example.test/rss.xml", "p1"));
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 2);

        assert!(store.mark_item_read("https://example.test/rss.xml#top", "p1"));
        assert!(store.mark_item_read("https://example.test/rss.xml", "p2"));
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 0);

        assert!(store.mark_item_unread("https://example.test/rss.xml#top", " p2 "));
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 1);
        assert_eq!(store.subscriptions()[0].read_ids, vec!["p1"]);
        // A second call, an unknown item and an unknown feed change nothing.
        assert!(!store.mark_item_unread("https://example.test/rss.xml", "p2"));
        assert!(!store.mark_item_unread("https://example.test/rss.xml", "nope"));
        assert!(!store.mark_item_unread("https://other.test/rss.xml", "p1"));
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 1);

        // A fetch keeps counting the item as unread.
        store.record_fetch_by_url("https://example.test/rss.xml", &parsed, 3000);
        assert_eq!(store.unread_count_by_url("https://example.test/rss.xml"), 1);
        assert!(store.mark_item_read("https://example.test/rss.xml", "p2"));
        assert!(store.mark_item_unread("https://example.test/rss.xml", "p1"));
        let decoded = FeedStore::decode_snapshot(store.encode_snapshot().as_bytes()).unwrap();
        assert_eq!(decoded, store);
        assert_eq!(
            decoded.unread_count_by_url("https://example.test/rss.xml"),
            1
        );
    }

    #[test]
    fn unread_only_is_per_feed_persisted_and_off_by_default() {
        let mut store = FeedStore::new();
        store
            .subscribe("https://example.test/rss.xml", "Blog", None, 1, 1000)
            .unwrap();
        store
            .subscribe("https://other.test/rss.xml", "Other", None, 1, 1000)
            .unwrap();
        assert!(!store.unread_only_by_url("https://example.test/rss.xml"));
        assert!(store.set_unread_only_by_url("https://example.test/rss.xml#top", true));
        // Setting the same value again, or for an unknown feed, changes nothing.
        assert!(!store.set_unread_only_by_url("https://example.test/rss.xml", true));
        assert!(!store.set_unread_only_by_url("https://nope.test/rss.xml", true));
        assert!(store.unread_only_by_url("https://example.test/rss.xml"));
        assert!(!store.unread_only_by_url("https://other.test/rss.xml"));
        assert!(!store.unread_only_by_url("https://nope.test/rss.xml"));

        let encoded = store.encode_snapshot();
        assert_eq!(encoded.matches("unread_only").count(), 1);
        let decoded = FeedStore::decode_snapshot(encoded.as_bytes()).unwrap();
        assert_eq!(decoded, store);
        assert!(decoded.unread_only_by_url("https://example.test/rss.xml"));

        assert!(store.set_unread_only_by_url("https://example.test/rss.xml", false));
        assert!(!store.encode_snapshot().contains("unread_only"));
    }

    #[test]
    fn expanded_is_per_feed_persisted_and_off_by_default() {
        const URL: &str = "https://example.test/rss.xml";
        let mut store = FeedStore::new();
        store.subscribe(URL, "Blog", None, 1, 1000).unwrap();
        assert!(!store.expanded_by_url(URL));
        assert!(!store.encode_snapshot().contains("expanded"));
        assert!(store.set_expanded_by_url("https://example.test/rss.xml#top", true));
        assert!(!store.set_expanded_by_url(URL, true));
        assert!(!store.set_expanded_by_url("https://nope.test/rss.xml", true));

        let decoded = FeedStore::decode_snapshot(store.encode_snapshot().as_bytes()).unwrap();
        assert_eq!(decoded, store);
        assert!(decoded.expanded_by_url(URL));
        assert_eq!(
            decode_entries(r#"{"id":1,"feed_url":"https://a.test/f","expanded":1}"#).err(),
            Some(WRONG_TYPE)
        );
    }

    #[test]
    fn live_entries_are_the_newest_linked_posts_with_their_read_state() {
        const URL: &str = "https://example.test/rss.xml";
        let mut store = FeedStore::new();
        store.subscribe(URL, "Blog", None, 1, 1000).unwrap();
        let rss = br#"<rss version="2.0"><channel><title>Blog</title>
            <item><guid>old</guid><title>Old</title><link>https://example.test/old</link><pubDate>Sun, 20 Dec 2026 00:00:00 GMT</pubDate></item>
            <item><guid>new</guid><title>New
              post</title><link>https://example.test/new</link><pubDate>Fri, 25 Dec 2026 00:00:00 GMT</pubDate></item>
            <item><guid>new</guid><title>Copy</title><link>https://example.test/copy</link><pubDate>Fri, 25 Dec 2026 00:00:00 GMT</pubDate></item>
            <item><guid isPermaLink="false">none</guid><title>No link</title><pubDate>Sat, 26 Dec 2026 00:00:00 GMT</pubDate></item>
            </channel></rss>"#;
        let feed = parse_feed(rss, Some(URL)).unwrap();
        store.record_fetch_by_url(URL, &feed, 2000);
        assert!(store.mark_item_read(URL, "old"));
        assert!(store.is_item_read(URL, " old "));
        assert!(!store.is_item_read(URL, "new"));
        let entry = |id: &str, title: &str, unread| LiveEntry {
            id: id.to_string(),
            title: title.to_string(),
            link: format!("https://example.test/{id}"),
            unread,
        };
        assert_eq!(
            store.live_entries("https://example.test/rss.xml#top", &feed),
            [entry("new", "New post", true), entry("old", "Old", false)]
        );
        assert!(
            store
                .live_entries("https://nope.test/rss.xml", &feed)
                .is_empty()
        );
    }

    #[test]
    fn live_entries_are_capped_and_undated_feeds_keep_their_order() {
        const URL: &str = "https://example.test/rss.xml";
        let mut store = FeedStore::new();
        store.subscribe(URL, "Blog", None, 1, 1000).unwrap();
        let mut rss = String::from("<rss version=\"2.0\"><channel><title>Blog</title>");
        for i in 0..MAX_LIVE_ENTRIES + 5 {
            // Only the last post has a date, which must not move it up.
            let date = if i == MAX_LIVE_ENTRIES + 4 {
                "<pubDate>Fri, 25 Dec 2026 00:00:00 GMT</pubDate>"
            } else {
                ""
            };
            rss.push_str(&format!(
                "<item><title>P{i}</title><link>https://example.test/{i}</link>{date}</item>"
            ));
        }
        rss.push_str("</channel></rss>");
        let feed = parse_feed(rss.as_bytes(), Some(URL)).unwrap();
        let entries = store.live_entries(URL, &feed);
        assert_eq!(entries.len(), MAX_LIVE_ENTRIES);
        assert_eq!(entries[0].title, "P0");
        assert_eq!(entries[MAX_LIVE_ENTRIES - 1].title, "P19");
    }

    #[test]
    fn a_missing_unread_only_reads_false_and_a_bad_one_is_refused() {
        let old = br#"{"version":1,"next_id":2,"subscriptions":[{"id":1,"feed_url":"https://a.test/f","title":"A","space_id":1}]}"#;
        assert!(!FeedStore::decode_snapshot(old).unwrap().subscriptions()[0].unread_only);
        for (value, read) in [
            ("true", Some(true)),
            ("false", Some(false)),
            ("\"yes\"", None),
            ("1", None),
            ("null", None),
            ("[]", None),
        ] {
            let entry =
                format!(r#"{{"id":1,"feed_url":"https://a.test/f","unread_only":{value}}}"#);
            assert_eq!(
                decode_entries(&entry).map(|store| store.subscriptions()[0].unread_only),
                read.ok_or(WRONG_TYPE),
                "{value}"
            );
        }
    }

    #[test]
    fn item_ids_past_the_limit_are_refused_not_cut() {
        for (key, cap) in [
            ("seen_ids", MAX_SEEN_IDS_PER_FEED),
            ("read_ids", MAX_READ_IDS_PER_FEED),
        ] {
            let entry = |ids: Vec<String>| {
                let ids = ids.join(",");
                format!(r#"{{"id":1,"feed_url":"https://a.test/f","{key}":[{ids}]}}"#)
            };
            let ids = |count: usize| (0..count).map(|n| format!("\"p{n}\"")).collect::<Vec<_>>();
            assert!(decode_entries(&entry(ids(cap))).is_ok());
            assert_eq!(
                decode_entries(&entry(ids(cap + 1))),
                Err(StoreError::LimitExceeded("item ids"))
            );
            // The last entry is checked like the first.
            let mut bad = ids(cap);
            bad[cap - 1] = String::from("7");
            assert_eq!(decode_entries(&entry(bad)), Err(WRONG_TYPE));
        }
    }

    const ENTRY: &str = r#"{"id":1,"feed_url":"https://a.test/f","title":"A"}"#;

    fn decode_entries(entries: &str) -> Result<FeedStore, StoreError> {
        let json = format!(r#"{{"version":1,"next_id":2,"subscriptions":[{entries}]}}"#);
        FeedStore::decode_snapshot(json.as_bytes())
    }

    #[test]
    fn trailing_bytes_after_the_snapshot_are_refused() {
        let encoded = FeedStore::new().encode_snapshot();
        assert!(FeedStore::decode_snapshot(format!("{encoded} \n").as_bytes()).is_ok());
        for tail in ["x", "}", "{}", "\0"] {
            assert_eq!(
                FeedStore::decode_snapshot(format!("{encoded}{tail}").as_bytes()),
                Err(StoreError::InvalidSnapshot("trailing bytes after JSON"))
            );
        }
    }

    #[test]
    fn a_version_past_u32_does_not_wrap_to_a_supported_one() {
        let json = br#"{"version":4294967297,"next_id":1,"subscriptions":[]}"#;
        assert_eq!(
            FeedStore::decode_snapshot(json),
            Err(StoreError::UnsupportedVersion(u32::MAX))
        );
    }

    #[test]
    fn duplicate_subscription_ids_are_refused() {
        let other = ENTRY.replace("a.test", "b.test");
        assert_eq!(
            decode_entries(&format!("{ENTRY},{other}")),
            Err(StoreError::InvalidSnapshot("duplicate subscription id"))
        );
        let distinct = other.replace("\"id\":1", "\"id\":7");
        let mut store = decode_entries(&format!("{ENTRY},{distinct}")).unwrap();
        assert_eq!(store.subscriptions().len(), 2);
        // The next ID follows the largest one, whatever `next_id` says.
        assert_eq!(
            store
                .subscribe("https://c.test/f", "C", None, 1, 1)
                .unwrap(),
            8
        );
    }

    #[test]
    fn malformed_entries_fail_instead_of_being_dropped() {
        assert!(decode_entries(ENTRY).is_ok());
        for bad in [
            "7",
            "null",
            "{}",
            r#"{"feed_url":"https://a.test/f"}"#,
            r#"{"id":0,"feed_url":"https://a.test/f"}"#,
            r#"{"id":"1","feed_url":"https://a.test/f"}"#,
            r#"{"id":1}"#,
            r#"{"id":1,"feed_url":"javascript:alert(1)"}"#,
            r#"{"id":1,"feed_url":"https://a.test/f","title":7}"#,
            r#"{"id":1,"feed_url":"https://a.test/f","space_id":"1"}"#,
            r#"{"id":1,"feed_url":"https://a.test/f","unread_count":4294967296}"#,
            r#"{"id":1,"feed_url":"https://a.test/f","seen_ids":"p1"}"#,
            r#"{"id":1,"feed_url":"https://a.test/f","read_ids":["p1",2]}"#,
        ] {
            assert!(
                matches!(decode_entries(bad), Err(StoreError::InvalidSnapshot(_))),
                "{bad}"
            );
        }
        for bad in [
            r#"{"version":1,"next_id":1}"#,
            r#"{"version":1,"next_id":1,"subscriptions":{}}"#,
            r#"{"version":1,"next_id":"1","subscriptions":[]}"#,
        ] {
            assert!(FeedStore::decode_snapshot(bad.as_bytes()).is_err(), "{bad}");
        }
    }

    #[test]
    fn more_subscriptions_than_the_limit_are_refused_not_cut() {
        let entries = |count: usize| {
            (1..=count)
                .map(|id| format!(r#"{{"id":{id},"feed_url":"https://a.test/{id}"}}"#))
                .collect::<Vec<_>>()
                .join(",")
        };
        assert!(decode_entries(&entries(MAX_SUBSCRIPTIONS)).is_ok());
        assert_eq!(
            decode_entries(&entries(MAX_SUBSCRIPTIONS + 1)),
            Err(StoreError::LimitExceeded("subscriptions"))
        );
    }

    #[test]
    fn long_and_padded_item_ids_match_across_parse_store_and_snapshot() {
        // Cut at 512 bytes inside a two-byte character, or right after a space.
        let split = format!("{}é-tail", "a".repeat(MAX_ID_BYTES - 1));
        let spaced = format!("{} tail", "b".repeat(MAX_ID_BYTES - 1));
        let json = format!(
            r#"{{"version":"https://jsonfeed.org/version/1.1","title":"T","items":[{{"id":"{split}"}},{{"id":"{spaced}"}},{{"id":" padded "}},{{"id":"  ","url":"https://a.test/post"}}]}}"#
        );
        let rss = format!(
            "<rss version=\"2.0\"><channel><title>T</title><item><guid>{split}</guid></item><item><guid>{spaced}</guid></item></channel></rss>"
        );
        let url = "https://a.test/f";
        for input in [json, rss] {
            let feed = parse_feed(input.as_bytes(), Some(url)).unwrap();
            for item in &feed.items {
                assert!(!item.id.is_empty() && item.id.len() <= MAX_ID_BYTES);
                assert_eq!(normalize_item_id(&item.id), item.id);
            }
            assert_eq!(feed.items[0].id, "a".repeat(MAX_ID_BYTES - 1));
            assert_eq!(feed.items[1].id, "b".repeat(MAX_ID_BYTES - 1));
            let mut store = FeedStore::new();
            store.subscribe(url, "T", None, 1, 1).unwrap();
            store.record_fetch_by_url(url, &feed, 2).unwrap();
            for item in &feed.items {
                assert!(store.mark_item_read(url, &item.id));
            }
            assert_eq!(store.unread_count_by_url(url), 0);
            let decoded = FeedStore::decode_snapshot(store.encode_snapshot().as_bytes()).unwrap();
            assert_eq!(decoded, store);
        }
    }

    #[test]
    fn feed_path_and_query_case_stay_distinct() {
        let mut store = FeedStore::new();
        let news = store
            .subscribe("https://example.test/News", "News", None, 1, 1000)
            .unwrap();
        let lower = store
            .subscribe("https://example.test/news", "news", None, 1, 1000)
            .unwrap();
        assert_ne!(news, lower);
        assert_eq!(store.subscriptions().len(), 2);
        assert_eq!(
            store
                .find_by_url("https://example.test/News#top")
                .unwrap()
                .id,
            news
        );
        assert_eq!(
            store.find_by_url("https://example.test/news").unwrap().id,
            lower
        );
        // Scheme and host case is still ignored.
        assert_eq!(
            store.find_by_url("HTTPS://EXAMPLE.TEST/News").unwrap().id,
            news
        );
        assert_eq!(
            store
                .subscribe("https://EXAMPLE.test/News", "News", None, 1, 1000)
                .unwrap(),
            news
        );
        let query = store
            .subscribe("https://example.test/feed?tag=News", "Q", None, 1, 1000)
            .unwrap();
        assert_ne!(
            query,
            store
                .subscribe("https://example.test/feed?tag=news", "q", None, 1, 1000)
                .unwrap()
        );

        assert!(store.unsubscribe_by_url("https://example.test/news"));
        assert_eq!(store.subscriptions().len(), 3);
        assert_eq!(
            store.find_by_url("https://example.test/News").unwrap().id,
            news
        );
        assert!(store.find_by_url("https://example.test/news").is_none());
    }

    #[test]
    fn oversized_seen_and_read_ids_still_roundtrip() {
        let mut store = FeedStore::new();
        let ids: Vec<String> = (0..MAX_SEEN_IDS_PER_FEED)
            .map(|n| format!("{n:0>width$}", width = MAX_ID_BYTES))
            .collect();
        let feed = Feed {
            kind: crate::FeedKind::Rss,
            title: "Example".to_string(),
            subtitle: None,
            site_url: None,
            feed_url: None,
            icon_url: None,
            updated: None,
            items: ids
                .iter()
                .map(|id| crate::FeedItem {
                    id: id.clone(),
                    title: "Post".to_string(),
                    link: None,
                    published: None,
                    published_display: None,
                    author: None,
                    categories: Vec::new(),
                    summary_text: None,
                    content_html: None,
                })
                .collect(),
            truncated: false,
        };
        for feed_index in 0..9 {
            let url = format!("https://example.test/{feed_index}/rss.xml");
            let id = store.subscribe(&url, "Example", None, 1, 1000).unwrap();
            store.record_fetch(id, &feed, None, None, 2000).unwrap();
            store.mark_all_read(id).unwrap();
        }
        let encoded = store.encode_snapshot();
        assert!(
            encoded.len() <= MAX_STORE_BYTES,
            "encoded {} bytes",
            encoded.len()
        );
        let decoded = FeedStore::decode_snapshot(encoded.as_bytes()).unwrap();
        assert_eq!(decoded, store);
        assert_eq!(decoded.subscriptions().len(), 9);
    }

    #[test]
    fn mark_all_read_keeps_current_articles_when_history_is_full() {
        let mut store = FeedStore::new();
        let id = store
            .subscribe("https://example.test/full.xml", "Full", None, 1, 1000)
            .unwrap();
        // Fill read_ids to capacity with old articles, then fetch 50 new ones.
        let sub = store.subscriptions.iter_mut().find(|s| s.id == id).unwrap();
        sub.read_ids = (0..MAX_READ_IDS_PER_FEED)
            .map(|n| format!("old-{n}"))
            .collect();
        // Put one current item at the very front of read_ids (would be evicted
        // by FIFO removal while marking the rest of seen_ids read).
        sub.read_ids[0] = "cur-0".to_string();
        let items: Vec<crate::FeedItem> = (0..50)
            .map(|n| crate::FeedItem {
                id: format!("cur-{n}"),
                title: "Post".to_string(),
                link: None,
                published: None,
                published_display: None,
                author: None,
                categories: Vec::new(),
                summary_text: None,
                content_html: None,
            })
            .collect();
        let feed = Feed {
            kind: crate::FeedKind::Rss,
            title: "Full".to_string(),
            subtitle: None,
            site_url: None,
            feed_url: None,
            icon_url: None,
            updated: None,
            items,
            truncated: false,
        };
        store.record_fetch(id, &feed, None, None, 2000).unwrap();
        store.mark_all_read(id).unwrap();
        // Refreshing the same feed must report 0 unread (cur-0 was not evicted).
        store.record_fetch(id, &feed, None, None, 3000).unwrap();
        let sub = store.subscriptions.iter().find(|s| s.id == id).unwrap();
        assert_eq!(sub.unread_count, 0);
        assert!(sub.read_ids.iter().any(|r| r == "cur-0"));
        assert!(sub.read_ids.len() <= MAX_READ_IDS_PER_FEED);
    }
}
