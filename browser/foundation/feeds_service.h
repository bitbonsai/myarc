#ifndef MYARC_FEEDS_SERVICE_H_
#define MYARC_FEEDS_SERVICE_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "myarc/bridge.rs.h"
#include "third_party/rust/cxx/v1/cxx.h"
#include "url/gurl.h"

class Profile;
namespace base {
class SequencedTaskRunner;
}
namespace network {
class SimpleURLLoader;
}

namespace myarc {

// Profile-scoped RSS/Atom/JSON Feed subscription store.
// Never redirects OTR/Guest Profiles to GetOriginalProfile(): private windows
// get an ephemeral, non-persisted store with zero leakage.
// A persisted store fetches every subscription in the background, shortly
// after startup and then every 15 minutes, one feed at a time, so unread
// counts and titles are current before the user opens a feed.
class FeedsService final : public base::SupportsUserData::Data {
 public:
  struct CachedFeed {
    std::string body;
    std::string mime_type;
    base::TimeTicks fetched_at;
  };
  struct LoadedCacheRow {
    std::string url;
    std::string mime_type;
    std::string body;
    uint64_t fetched_at_unix = 0;
  };

  // A post in a feed's Live Folder, the posts under its sidebar row.
  struct LiveEntry {
    std::string id;
    std::u16string title;
    GURL url;
    bool unread = false;
    bool operator==(const LiveEntry&) const = default;
  };

  static FeedsService& ForProfile(Profile& profile);
  ~FeedsService() override;

  bool IsEphemeral() const { return ephemeral_; }
  bool LoadFailed() const { return load_failed_; }
  bool SaveFailed() const { return save_failed_; }
  void RetrySave();
  bool IsSubscribed(std::string_view feed_url) const;

  foundation::MutationResult Subscribe(std::string_view feed_url,
                                       std::string_view title,
                                       std::string_view site_url,
                                       uint64_t space_id);
  bool UnsubscribeByUrl(std::string_view feed_url);

  // Unread items of the subscription at `feed_url`, or 0 when there is none.
  uint32_t UnreadCount(std::string_view feed_url) const;
  // The item IDs the last fetch of `feed_url` found, each cut to the length the
  // store keeps. Null before a fetch, or once newer feeds used up the budget.
  const std::vector<std::string>* LatestItemIds(
      std::string_view feed_url) const;
  // Most recent in-memory response body for a subscribed feed, or null.
  const CachedFeed* GetCachedFeed(std::string_view feed_url) const;
  // Updates the in-memory response cache for a subscribed feed.
  void CacheFeedBody(std::string_view feed_url,
                     std::string_view mime_type,
                     std::string body);
  // Queues a non-blocking background refresh for a single subscribed feed.
  void RefreshFeed(std::string_view feed_url);
  // Whether the sidebar lists the feed's latest posts under its row, kept per
  // feed. Opening a feed with nothing cached fetches it. Observers hear about
  // a change.
  bool IsExpanded(std::string_view feed_url) const;
  void SetExpanded(std::string_view feed_url, bool expanded);
  // The latest posts of an expanded feed, from its cached body. Empty for any
  // other feed, and before its first fetch.
  std::vector<LiveEntry> LiveEntries(std::string_view feed_url);
  // Records a body just fetched and caches it before observers hear about it,
  // so what they read is the new one. Not ok as for RecordFetch.
  foundation::FeedFetchRecord RecordAndCacheFetch(std::string_view feed_url,
                                                  std::string_view mime_type,
                                                  std::string body);
  // Records the cached `body` of a subscribed feed. Not ok when the feed
  // isn't subscribed or doesn't parse.
  foundation::FeedFetchRecord RecordFetch(std::string_view feed_url,
                                          base::span<const uint8_t> body);
  bool MarkItemRead(std::string_view feed_url, std::string_view item_id);
  // Undoes MarkItemRead. Returns whether the item was read.
  bool MarkItemUnread(std::string_view feed_url, std::string_view item_id);
  // Whether the viewer lists only this feed's unread items, kept per feed.
  // Returns whether it changed.
  bool SetUnreadOnly(std::string_view feed_url, bool unread_only);
  // Marks every subscription in `feed_urls` read. Returns whether any
  // unread count changed.
  bool MarkAllRead(const std::vector<std::string>& feed_urls);
  // Runs `callback` after any unread count changes, or a fetch finds other
  // items than the last one did.
  base::CallbackListSubscription AddUnreadObserver(
      base::RepeatingClosure callback);

  // Encodes the live feed subscription store as JSON, or nullopt when the
  // store failed to load.
  std::optional<std::string> ExportJson() const;

 private:
  explicit FeedsService(Profile& profile);

  void SaveNow();
  void OnSaved(uint64_t generation, bool ok);
  void NotifyUnreadChanged();
  // Sets `changed` when observers need to hear about this fetch.
  foundation::FeedFetchRecord RecordFetchInternal(
      std::string_view feed_url,
      base::span<const uint8_t> body,
      bool* changed);
  // Keeps `ids` as the latest of `feed_url`, dropping the feeds recorded
  // longest ago while all of them exceed the byte budget.
  void SetLatestItemIds(const std::string& feed_url,
                        std::vector<std::string> ids);
  void OnCacheLoaded(std::vector<LoadedCacheRow> rows);
  // The subscription's own spelling of `feed_url`, which keys live_entries_.
  std::string SubscriptionUrl(std::string_view feed_url) const;
  // Brings the feed's parsed posts up to date with the read state. Returns
  // whether any changed.
  bool UpdateLiveUnread(std::string_view feed_url);
  // Queues every subscription for a background fetch.
  void PollAll();
  // Starts the next queued fetch unless one is running.
  void FetchNext();
  void OnFetched(std::string feed_url, std::optional<std::string> body);

  bool ephemeral_ = false;
  // Preserve an unreadable/corrupt snapshot until the user recovers it.
  bool load_failed_ = false;
  bool dirty_ = false;
  bool save_failed_ = false;
  uint64_t save_generation_ = 0;
  raw_ptr<Profile> profile_;
  base::FilePath path_;
  base::FilePath cache_db_path_;
  scoped_refptr<base::SequencedTaskRunner> io_runner_;
  rust::Box<foundation::FeedStore> store_;
  base::RepeatingClosureList unread_observers_;
  base::OneShotTimer startup_poll_;
  base::RepeatingTimer poll_timer_;
  base::circular_deque<std::string> poll_queue_;
  struct LatestIds {
    std::vector<std::string> ids;
    size_t bytes = 0;
    uint64_t sequence = 0;
  };
  std::map<std::string, LatestIds, std::less<>> latest_item_ids_;
  size_t latest_item_ids_bytes_ = 0;
  uint64_t latest_item_ids_sequence_ = 0;
  std::map<std::string, CachedFeed, std::less<>> cached_feeds_;
  size_t cached_feeds_bytes_ = 0;
  // Parsed posts of expanded feeds, filled on demand and dropped with a new
  // body.
  std::map<std::string, std::vector<LiveEntry>, std::less<>> live_entries_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
  base::WeakPtrFactory<FeedsService> weak_factory_{this};

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace myarc

#endif  // MYARC_FEEDS_SERVICE_H_
