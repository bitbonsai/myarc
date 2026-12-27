//! Deterministic merge of two feed stores for file-based sync.
//!
//! Subscriptions match by feed URL (scheme and host case-insensitive), never
//! by `SubscriptionId`, which each device assigns on its own. Read state only
//! grows: a post read on either device stays read. The merged store numbers
//! its subscriptions afresh.

#![forbid(unsafe_code)]

use std::collections::{BTreeMap, BTreeSet};

use crate::store::{
    FeedStore, MAX_READ_IDS_PER_FEED, MAX_SEEN_IDS_PER_FEED, MAX_SUBSCRIPTIONS, Subscription,
    recount_unread, url_key,
};

/// What a merge changed, relative to the local store.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct FeedMergeReport {
    /// Subscriptions in the result that the local store lacked.
    pub subscriptions_added: usize,
    /// Local subscriptions the result dropped, because remote unsubscribed.
    pub subscriptions_removed: usize,
    /// Settings both sides changed differently (local wins), or an
    /// unsubscribe overridden by a settings change on the other side.
    pub conflicts_resolved: usize,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct FeedMergeOutcome {
    pub store: FeedStore,
    pub report: FeedMergeReport,
}

/// Merges `local` and `remote` against their common ancestor `base`, or as a
/// union when `base` is `None` (the first sync between two devices).
pub fn merge_feed_stores(
    base: Option<&FeedStore>,
    local: &FeedStore,
    remote: &FeedStore,
) -> FeedMergeOutcome {
    let base_subs = base.map(|base| by_key(base.subscriptions()));
    let local_subs = by_key(local.subscriptions());
    let remote_subs = by_key(remote.subscriptions());
    let mut report = FeedMergeReport::default();

    let mut seen = BTreeSet::new();
    let order: Vec<String> = local
        .subscriptions()
        .iter()
        .chain(remote.subscriptions())
        .map(key_of)
        .filter(|key| seen.insert(key.clone()))
        .collect();

    let mut merged: Vec<Subscription> = Vec::new();
    for key in &order {
        let base_sub = base_subs.as_ref().and_then(|subs| subs.get(key).copied());
        let local_sub = local_subs.get(key).copied();
        let remote_sub = remote_subs.get(key).copied();
        let result = match (local_sub, remote_sub) {
            (Some(local), Some(remote)) => {
                Some(merge_subscription(base_sub, local, remote, &mut report))
            }
            (Some(side), None) | (None, Some(side)) => match base_sub {
                None => Some(side.clone()),
                // Unsubscribed on the other side: that wins unless this side
                // changed the subscription's settings since the base.
                Some(base) if settings_changed(base, side) => {
                    report.conflicts_resolved += 1;
                    Some(side.clone())
                }
                Some(_) => None,
            },
            (None, None) => None,
        };
        merged.extend(result);
    }
    // Local subscriptions come first, so a full store drops remote additions.
    merged.truncate(MAX_SUBSCRIPTIONS);

    let merged_keys: BTreeSet<String> = merged.iter().map(key_of).collect();
    report.subscriptions_added = merged_keys
        .iter()
        .filter(|key| !local_subs.contains_key(*key))
        .count();
    report.subscriptions_removed = local_subs
        .keys()
        .filter(|key| !merged_keys.contains(*key))
        .count();

    for (index, sub) in merged.iter_mut().enumerate() {
        sub.id = index as u64 + 1;
    }
    let next_id = merged.len() as u64 + 1;
    FeedMergeOutcome {
        store: FeedStore::from_parts(next_id, merged),
        report,
    }
}

fn key_of(sub: &Subscription) -> String {
    url_key(&sub.feed_url).unwrap_or_else(|| sub.feed_url.clone())
}

fn by_key(subs: &[Subscription]) -> BTreeMap<String, &Subscription> {
    let mut map = BTreeMap::new();
    for sub in subs {
        map.entry(key_of(sub)).or_insert(sub);
    }
    map
}

/// The settings a user sets on purpose. Fetches and reading change other
/// fields all the time and don't count against an unsubscribe.
fn settings_changed(base: &Subscription, side: &Subscription) -> bool {
    base.unread_only != side.unread_only || base.space_id != side.space_id
}

fn pick<V: Copy + PartialEq>(
    base: Option<V>,
    local: V,
    remote: V,
    report: &mut FeedMergeReport,
) -> V {
    if local == remote {
        return local;
    }
    match base {
        Some(base) if local == base => remote,
        Some(base) if remote == base => local,
        _ => {
            report.conflicts_resolved += 1;
            local
        }
    }
}

/// `other`'s entries missing from `primary`, then `primary`, keeping the last
/// `cap`: the newest entries, with `primary`'s order intact.
fn bounded_union(primary: &[String], other: &[String], cap: usize) -> Vec<String> {
    let in_primary: BTreeSet<&str> = primary.iter().map(String::as_str).collect();
    let mut seen = BTreeSet::new();
    let mut out: Vec<String> = Vec::with_capacity(primary.len() + other.len());
    for id in other.iter().filter(|id| !in_primary.contains(id.as_str())) {
        if seen.insert(id.as_str()) {
            out.push(id.clone());
        }
    }
    for id in primary {
        if seen.insert(id.as_str()) {
            out.push(id.clone());
        }
    }
    let excess = out.len().saturating_sub(cap);
    out.drain(..excess);
    out
}

/// Read IDs of both sides, at most `cap`. Read IDs of posts still in the feed
/// (`seen`) come first, so a long history of old reads never pushes a post
/// just read on the other device back to unread. Older history fills what is
/// left, newest first. The union order is kept.
fn merge_read_ids(local: &[String], remote: &[String], seen: &[String], cap: usize) -> Vec<String> {
    let union = bounded_union(local, remote, usize::MAX);
    let seen: BTreeSet<&str> = seen.iter().map(String::as_str).collect();
    let current = union.iter().filter(|id| seen.contains(id.as_str())).count();
    let mut skip_current = current.saturating_sub(cap);
    let older = union.len() - current;
    let mut skip_older = older.saturating_sub(cap - current.min(cap));
    union
        .into_iter()
        .filter(|id| {
            let skip = if seen.contains(id.as_str()) {
                &mut skip_current
            } else {
                &mut skip_older
            };
            if *skip > 0 {
                *skip -= 1;
                false
            } else {
                true
            }
        })
        .collect()
}

fn merge_subscription(
    base: Option<&Subscription>,
    local: &Subscription,
    remote: &Subscription,
    report: &mut FeedMergeReport,
) -> Subscription {
    let remote_fresher = remote.last_fetched_secs > local.last_fetched_secs;
    let (fresh, stale) = if remote_fresher {
        (remote, local)
    } else {
        (local, remote)
    };
    let seen_ids = bounded_union(&fresh.seen_ids, &stale.seen_ids, MAX_SEEN_IDS_PER_FEED);
    let read_ids = merge_read_ids(
        &local.read_ids,
        &remote.read_ids,
        &seen_ids,
        MAX_READ_IDS_PER_FEED,
    );
    let mut sub = Subscription {
        id: local.id,
        feed_url: local.feed_url.clone(),
        site_url: fresh.site_url.clone(),
        title: fresh.title.clone(),
        space_id: pick(
            base.map(|base| base.space_id),
            local.space_id,
            remote.space_id,
            report,
        ),
        etag: fresh.etag.clone(),
        last_modified: fresh.last_modified.clone(),
        last_fetched_secs: fresh.last_fetched_secs,
        unread_count: 0,
        seen_ids,
        read_ids,
        unread_only: pick(
            base.map(|base| base.unread_only),
            local.unread_only,
            remote.unread_only,
            report,
        ),
        expanded: pick(
            base.map(|base| base.expanded),
            local.expanded,
            remote.expanded,
            report,
        ),
    };
    recount_unread(&mut sub);
    sub
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sub(url: &str, fetched: u64, seen: &[&str], read: &[&str]) -> Subscription {
        let mut sub = Subscription {
            id: 1,
            feed_url: url.to_string(),
            site_url: None,
            title: format!("Feed at {fetched}"),
            space_id: 1,
            etag: Some(format!("etag-{fetched}")),
            last_modified: None,
            last_fetched_secs: fetched,
            unread_count: 0,
            seen_ids: seen.iter().map(|id| id.to_string()).collect(),
            read_ids: read.iter().map(|id| id.to_string()).collect(),
            unread_only: false,
            expanded: false,
        };
        recount_unread(&mut sub);
        sub
    }

    fn store(subs: Vec<Subscription>) -> FeedStore {
        let mut subs = subs;
        for (index, sub) in subs.iter_mut().enumerate() {
            // Devices number their subscriptions independently.
            sub.id = 40 + index as u64;
        }
        FeedStore::from_parts(100, subs)
    }

    fn urls(store: &FeedStore) -> Vec<&str> {
        store
            .subscriptions()
            .iter()
            .map(|sub| sub.feed_url.as_str())
            .collect()
    }

    const A: &str = "https://a.test/feed";
    const B: &str = "https://b.test/feed";
    const C: &str = "https://c.test/feed";

    #[test]
    fn read_state_unions_across_devices() {
        let base = store(vec![sub(A, 10, &["1", "2", "3"], &[])]);
        let local = store(vec![sub(A, 10, &["1", "2", "3"], &["1"])]);
        let remote = store(vec![sub(A, 20, &["2", "3", "4"], &["3"])]);

        let outcome = merge_feed_stores(Some(&base), &local, &remote);
        let merged = &outcome.store.subscriptions()[0];
        assert_eq!(merged.read_ids, ["3", "1"]);
        assert_eq!(merged.seen_ids, ["1", "2", "3", "4"]);
        assert_eq!(merged.unread_count, 2);
        assert_eq!(merged.last_fetched_secs, 20);
        assert_eq!(merged.title, "Feed at 20");
        assert_eq!(merged.etag.as_deref(), Some("etag-20"));
        assert_eq!(merged.id, 1);
        assert_eq!(outcome.report, FeedMergeReport::default());
    }

    #[test]
    fn concurrent_subscribe_and_unsubscribe() {
        let base = store(vec![sub(A, 1, &[], &[]), sub(B, 1, &[], &[])]);
        // Local unsubscribes from A and subscribes to C; remote leaves A
        // alone but changes B's Space, which local unsubscribed from too.
        let local = store(vec![sub(C, 1, &[], &[])]);
        let mut remote_b = sub(B, 1, &[], &[]);
        remote_b.space_id = 7;
        let remote = store(vec![sub(A, 1, &[], &[]), remote_b]);

        let outcome = merge_feed_stores(Some(&base), &local, &remote);
        assert_eq!(urls(&outcome.store), [C, B]);
        assert_eq!(outcome.store.find_by_url(B).unwrap().space_id, 7);
        let ids: Vec<u64> = outcome.store.subscriptions().iter().map(|s| s.id).collect();
        assert_eq!(ids, [1, 2]);
        assert_eq!(
            outcome.report,
            FeedMergeReport {
                subscriptions_added: 1,
                subscriptions_removed: 0,
                conflicts_resolved: 1,
            }
        );

        // Seen from the other device: A goes, C arrives.
        let outcome = merge_feed_stores(Some(&base), &remote, &local);
        assert_eq!(urls(&outcome.store), [B, C]);
        assert_eq!(outcome.report.subscriptions_removed, 1);
        assert_eq!(outcome.report.subscriptions_added, 1);
    }

    #[test]
    fn first_sync_unions_and_matches_urls_case_insensitively() {
        let local = store(vec![sub(A, 1, &[], &[])]);
        let remote = store(vec![
            sub("HTTPS://A.TEST/feed", 2, &[], &[]),
            sub(B, 2, &[], &[]),
        ]);
        let outcome = merge_feed_stores(None, &local, &remote);
        assert_eq!(urls(&outcome.store), [A, B]);
    }

    #[test]
    fn settings_merge_three_way() {
        let base = store(vec![sub(A, 1, &[], &[])]);
        let mut local_a = sub(A, 1, &[], &[]);
        local_a.unread_only = true;
        let mut remote_a = sub(A, 1, &[], &[]);
        remote_a.space_id = 3;
        remote_a.expanded = true;
        let outcome = merge_feed_stores(
            Some(&base),
            &store(vec![local_a.clone()]),
            &store(vec![remote_a.clone()]),
        );
        let merged = &outcome.store.subscriptions()[0];
        assert!(merged.unread_only);
        assert!(merged.expanded);
        assert_eq!(merged.space_id, 3);
        assert_eq!(outcome.report.conflicts_resolved, 0);

        local_a.space_id = 4;
        let outcome = merge_feed_stores(Some(&base), &store(vec![local_a]), &store(vec![remote_a]));
        assert_eq!(outcome.store.subscriptions()[0].space_id, 4);
        assert_eq!(outcome.report.conflicts_resolved, 1);
    }

    #[test]
    fn seen_ids_stay_capped_to_the_newest() {
        let old: Vec<String> = (0..MAX_SEEN_IDS_PER_FEED)
            .map(|n| format!("old-{n}"))
            .collect();
        let new: Vec<String> = (0..MAX_SEEN_IDS_PER_FEED)
            .map(|n| format!("new-{n}"))
            .collect();
        let old_refs: Vec<&str> = old.iter().map(String::as_str).collect();
        let new_refs: Vec<&str> = new.iter().map(String::as_str).collect();
        let local = store(vec![sub(A, 1, &old_refs, &old_refs)]);
        let remote = store(vec![sub(A, 2, &new_refs, &[])]);

        let outcome = merge_feed_stores(None, &local, &remote);
        let merged = &outcome.store.subscriptions()[0];
        assert_eq!(merged.seen_ids, new);
        assert_eq!(merged.read_ids.len(), MAX_SEEN_IDS_PER_FEED);
        assert_eq!(merged.unread_count, MAX_SEEN_IDS_PER_FEED as u32);
    }

    #[test]
    fn full_local_read_history_keeps_posts_just_read_on_remote() {
        let current: Vec<String> = (0..50).map(|n| format!("cur-{n}")).collect();
        let current_refs: Vec<&str> = current.iter().map(String::as_str).collect();
        let old: Vec<String> = (0..MAX_READ_IDS_PER_FEED)
            .map(|n| format!("old-{n}"))
            .collect();
        let old_refs: Vec<&str> = old.iter().map(String::as_str).collect();
        let local = store(vec![sub(A, 1, &current_refs, &old_refs)]);
        let remote = store(vec![sub(A, 1, &current_refs, &current_refs[..10])]);

        for (local, remote) in [(&local, &remote), (&remote, &local)] {
            let outcome = merge_feed_stores(None, local, remote);
            let merged = &outcome.store.subscriptions()[0];
            assert_eq!(merged.read_ids.len(), MAX_READ_IDS_PER_FEED);
            for id in &current[..10] {
                assert!(merged.read_ids.contains(id), "{id} stays read");
            }
            // The oldest history makes room; the newest stays.
            assert!(!merged.read_ids.iter().any(|id| id == "old-0"));
            assert!(merged.read_ids.iter().any(|id| id == "old-499"));
            assert_eq!(merged.unread_count, 40);
        }
    }

    #[test]
    fn overlapping_read_histories_union_without_duplicates() {
        let local = store(vec![sub(A, 1, &["1", "2", "3", "4"], &["1", "2", "3"])]);
        let remote = store(vec![sub(A, 1, &["1", "2", "3", "4"], &["2", "3", "4"])]);
        let outcome = merge_feed_stores(None, &local, &remote);
        let merged = &outcome.store.subscriptions()[0];
        assert_eq!(merged.read_ids, ["4", "1", "2", "3"]);
        assert_eq!(merged.unread_count, 0);
    }

    #[test]
    fn unread_counts_follow_trimming_when_the_union_exceeds_the_byte_budget() {
        use crate::store::{MAX_ID_BYTES, MAX_STORE_BYTES};
        let feed = |side: &str, n: usize| {
            let ids: Vec<String> = (0..MAX_SEEN_IDS_PER_FEED)
                .map(|i| format!("{i:0>width$}", width = MAX_ID_BYTES))
                .collect();
            let refs: Vec<&str> = ids.iter().map(String::as_str).collect();
            sub(&format!("https://{side}.test/{n}"), 1, &refs, &[])
        };
        let local = store((0..9).map(|n| feed("local", n)).collect());
        let remote = store((0..9).map(|n| feed("remote", n)).collect());
        for side in [&local, &remote] {
            assert!(side.encode_snapshot().len() <= MAX_STORE_BYTES);
            assert_eq!(side.subscriptions().len(), 9);
        }

        let merged = merge_feed_stores(None, &local, &remote).store;
        assert!(merged.encode_snapshot().len() <= MAX_STORE_BYTES);
        assert_eq!(merged.subscriptions().len(), 18);
        let mut trimmed = false;
        for sub in merged.subscriptions() {
            let unread = sub
                .seen_ids
                .iter()
                .filter(|id| !sub.read_ids.contains(id))
                .count();
            assert_eq!(sub.unread_count as usize, unread, "{}", sub.feed_url);
            trimmed |= sub.seen_ids.len() < MAX_SEEN_IDS_PER_FEED;
        }
        assert!(trimmed, "the union had to be trimmed");
        let decoded = FeedStore::decode_snapshot(merged.encode_snapshot().as_bytes()).unwrap();
        assert_eq!(decoded, merged);
    }

    #[test]
    fn subscriptions_stay_capped_with_local_first() {
        let local_subs: Vec<Subscription> = (0..MAX_SUBSCRIPTIONS)
            .map(|n| sub(&format!("https://local.test/{n}"), 1, &[], &[]))
            .collect();
        let local = store(local_subs);
        let remote = store(vec![sub(A, 1, &[], &[])]);
        let outcome = merge_feed_stores(None, &local, &remote);
        assert_eq!(outcome.store.subscriptions().len(), MAX_SUBSCRIPTIONS);
        assert!(outcome.store.find_by_url(A).is_none());
        assert_eq!(outcome.report.subscriptions_added, 0);
    }

    #[test]
    fn merged_store_roundtrips_through_json() {
        let local = store(vec![sub(A, 5, &["1", "2"], &["1"])]);
        let remote = store(vec![sub(B, 6, &["x"], &[]), sub(A, 4, &["0"], &["2"])]);
        let merged = merge_feed_stores(None, &local, &remote).store;
        let decoded = FeedStore::decode_snapshot(merged.encode_snapshot().as_bytes())
            .expect("merged store decodes");
        assert_eq!(decoded, merged);
        assert_eq!(decoded.find_by_url(A).unwrap().unread_count, 1);

        // Merging a store with itself changes nothing.
        let again = merge_feed_stores(Some(&merged), &merged, &merged);
        assert_eq!(again.store, merged);
        assert_eq!(again.report, FeedMergeReport::default());
    }
}
