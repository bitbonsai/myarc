#include "myarc/feeds_service.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "content/public/browser/storage_partition.h"
#include "myarc/toast.h"
#include "ui/base/base_window.h"
#include "ui/views/widget/widget.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/sqlite/sqlite3.h"
#include "url/gurl.h"

namespace myarc {
namespace {

const void* const kFeedsServiceKey = &kFeedsServiceKey;
constexpr base::FilePath::CharType kFeedsFileName[] =
    FILE_PATH_LITERAL("myarc-feeds-v1.json");
constexpr base::FilePath::CharType kFeedsCacheDbName[] =
    FILE_PATH_LITERAL("myarc-feeds-cache.db");

bool WriteFeedsFileBlocking(const base::FilePath& path, std::string json) {
  return base::ImportantFileWriter::WriteFileAtomically(path, json);
}

// Background polling: the first round waits briefly for startup to settle, then
// every subscription is fetched again on a fixed period.
constexpr base::TimeDelta kStartupPollDelay = base::Seconds(3);
constexpr base::TimeDelta kPollPeriod = base::Minutes(15);
constexpr base::TimeDelta kFetchTimeout = base::Seconds(20);
constexpr int kMaxRedirects = 3;
constexpr size_t kMaxCachedFeeds = 64;
constexpr size_t kMaxCachedFeedBytesTotal = 32 * 1024 * 1024;
// The length the feed store cuts item IDs to (MAX_ID_BYTES in crates/feeds).
constexpr size_t kMaxItemIdBytes = 512;
// Item IDs held across all subscriptions. One feed has at most 500 IDs, so a
// single feed always fits.
constexpr size_t kMaxLatestItemIdBytesTotal = 4 * 1024 * 1024;

struct ScopedSqliteDb {
  sqlite3* db = nullptr;
  ~ScopedSqliteDb() {
    if (db) {
      sqlite3_close(db);
    }
  }
};

struct ScopedSqliteStmt {
  sqlite3_stmt* stmt = nullptr;
  ~ScopedSqliteStmt() {
    if (stmt) {
      sqlite3_finalize(stmt);
    }
  }
};

bool OpenFeedsCacheDb(const base::FilePath& path, ScopedSqliteDb& out) {
  const std::string utf8 = path.AsUTF8Unsafe();
  if (sqlite3_open_v2(utf8.c_str(), &out.db,
                      SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                      nullptr) != SQLITE_OK ||
      !out.db) {
    return false;
  }
  sqlite3_busy_timeout(out.db, 2000);
  const char* kInitSql =
      "PRAGMA journal_mode=WAL;"
      "PRAGMA synchronous=NORMAL;"
      "CREATE TABLE IF NOT EXISTS feeds_cache ("
      "  url TEXT PRIMARY KEY NOT NULL,"
      "  mime_type TEXT NOT NULL,"
      "  body BLOB NOT NULL,"
      "  fetched_at INTEGER NOT NULL"
      ");";
  if (sqlite3_exec(out.db, kInitSql, nullptr, nullptr, nullptr) != SQLITE_OK) {
    sqlite3_close(out.db);
    out.db = nullptr;
    base::DeleteFile(path);
    return false;
  }
  return true;
}

std::vector<FeedsService::LoadedCacheRow> LoadFeedCacheBlocking(
    base::FilePath path,
    size_t max_feed_bytes) {
  std::vector<FeedsService::LoadedCacheRow> rows;
  if (!base::PathExists(path)) {
    return rows;
  }
  ScopedSqliteDb handle;
  if (!OpenFeedsCacheDb(path, handle)) {
    return rows;
  }
  ScopedSqliteStmt stmt;
  const char* kSelectSql =
      "SELECT url, mime_type, body, fetched_at FROM feeds_cache "
      "ORDER BY fetched_at DESC LIMIT ?1;";
  if (sqlite3_prepare_v2(handle.db, kSelectSql, -1, &stmt.stmt, nullptr) !=
      SQLITE_OK) {
    return rows;
  }
  sqlite3_bind_int64(stmt.stmt, 1, static_cast<sqlite3_int64>(kMaxCachedFeeds));
  size_t total_bytes = 0;
  while (sqlite3_step(stmt.stmt) == SQLITE_ROW) {
    const unsigned char* url_ptr = sqlite3_column_text(stmt.stmt, 0);
    const int url_len = sqlite3_column_bytes(stmt.stmt, 0);
    const unsigned char* mime_ptr = sqlite3_column_text(stmt.stmt, 1);
    const int mime_len = sqlite3_column_bytes(stmt.stmt, 1);
    const void* body_ptr = sqlite3_column_blob(stmt.stmt, 2);
    const int body_len = sqlite3_column_bytes(stmt.stmt, 2);
    const int64_t fetched_at = sqlite3_column_int64(stmt.stmt, 3);
    if (!url_ptr || url_len <= 0 || !body_ptr || body_len <= 0) {
      continue;
    }
    const size_t body_size = static_cast<size_t>(body_len);
    if (body_size > max_feed_bytes ||
        total_bytes + body_size > kMaxCachedFeedBytesTotal) {
      continue;
    }
    FeedsService::LoadedCacheRow row;
    row.url.assign(reinterpret_cast<const char*>(url_ptr),
                   static_cast<size_t>(url_len));
    if (mime_ptr && mime_len > 0) {
      row.mime_type.assign(reinterpret_cast<const char*>(mime_ptr),
                           static_cast<size_t>(mime_len));
    }
    row.body.assign(reinterpret_cast<const char*>(body_ptr), body_size);
    row.fetched_at_unix = fetched_at > 0 ? static_cast<uint64_t>(fetched_at) : 0;
    total_bytes += body_size;
    rows.push_back(std::move(row));
  }
  return rows;
}

void UpsertFeedCacheBlocking(base::FilePath path,
                             std::string url,
                             std::string mime_type,
                             std::string body,
                             uint64_t fetched_at_unix) {
  ScopedSqliteDb handle;
  if (!OpenFeedsCacheDb(path, handle)) {
    return;
  }
  ScopedSqliteStmt stmt;
  const char* kUpsertSql =
      "INSERT OR REPLACE INTO feeds_cache (url, mime_type, body, fetched_at) "
      "VALUES (?1, ?2, ?3, ?4);";
  if (sqlite3_prepare_v2(handle.db, kUpsertSql, -1, &stmt.stmt, nullptr) ==
      SQLITE_OK) {
    sqlite3_bind_text(stmt.stmt, 1, url.data(), static_cast<int>(url.size()),
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.stmt, 2, mime_type.data(),
                      static_cast<int>(mime_type.size()), SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt.stmt, 3, body.data(), static_cast<int>(body.size()),
                      SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt.stmt, 4, static_cast<sqlite3_int64>(fetched_at_unix));
    sqlite3_step(stmt.stmt);
  }
  // Keep table bounded to kMaxCachedFeeds newest rows.
  ScopedSqliteStmt prune;
  const char* kPruneSql =
      "DELETE FROM feeds_cache WHERE url NOT IN ("
      "  SELECT url FROM feeds_cache ORDER BY fetched_at DESC LIMIT ?1"
      ");";
  if (sqlite3_prepare_v2(handle.db, kPruneSql, -1, &prune.stmt, nullptr) ==
      SQLITE_OK) {
    sqlite3_bind_int64(prune.stmt, 1,
                       static_cast<sqlite3_int64>(kMaxCachedFeeds));
    sqlite3_step(prune.stmt);
  }
}

void DeleteFeedCacheBlocking(base::FilePath path, std::string url) {
  if (!base::PathExists(path)) {
    return;
  }
  ScopedSqliteDb handle;
  if (!OpenFeedsCacheDb(path, handle)) {
    return;
  }
  ScopedSqliteStmt stmt;
  const char* kDeleteSql = "DELETE FROM feeds_cache WHERE url = ?1;";
  if (sqlite3_prepare_v2(handle.db, kDeleteSql, -1, &stmt.stmt, nullptr) ==
      SQLITE_OK) {
    sqlite3_bind_text(stmt.stmt, 1, url.data(), static_cast<int>(url.size()),
                      SQLITE_TRANSIENT);
    sqlite3_step(stmt.stmt);
  }
}

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("myarc_feed_poll", R"(
      semantics {
        sender: "myArc feed subscriptions"
        description:
          "Fetches each RSS, Atom or JSON Feed the user subscribed to, so the "
          "sidebar shows unread counts and feed titles before a feed is "
          "opened."
        trigger:
          "Shortly after the browser starts, then every 15 minutes, for "
          "each subscription of a regular Profile."
        data:
          "None beyond the request itself. No cookies or credentials are "
          "sent."
        destination: WEBSITE
      }
      policy {
        cookies_allowed: NO
        setting: "Unsubscribe from the feed."
        policy_exception_justification: "Not implemented."
      })");

uint64_t NowUnixSecs() {
  const int64_t secs = base::Time::Now().InSecondsFSinceUnixEpoch();
  return secs > 0 ? static_cast<uint64_t>(secs) : 0;
}

}  // namespace

// static
FeedsService& FeedsService::ForProfile(Profile& profile) {
  auto* existing =
      static_cast<FeedsService*>(profile.GetUserData(kFeedsServiceKey));
  if (existing) {
    return *existing;
  }
  auto created = base::WrapUnique(new FeedsService(profile));
  FeedsService* ptr = created.get();
  profile.SetUserData(kFeedsServiceKey, std::move(created));
  return *ptr;
}

FeedsService::FeedsService(Profile& profile)
    : ephemeral_(profile.IsOffTheRecord() || profile.IsGuestSession()),
      profile_(&profile),
      store_(foundation::feed_store_new()) {
  if (!ephemeral_) {
    path_ = profile.GetPath().Append(kFeedsFileName);
    cache_db_path_ = profile.GetPath().Append(kFeedsCacheDbName);
    io_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN});
    base::File file(path_, base::File::FLAG_OPEN | base::File::FLAG_READ);
    if (file.IsValid()) {
      std::string raw;
      load_failed_ =
          !base::ReadFileToStringWithMaxSize(path_, &raw,
                                             foundation::feed_max_bytes()) ||
          !foundation::feed_store_load_json(
              *store_,
              rust::Slice<const uint8_t>(
                  reinterpret_cast<const uint8_t*>(raw.data()), raw.size()));
    } else {
      load_failed_ = file.error_details() != base::File::FILE_ERROR_NOT_FOUND;
    }
    if (load_failed_) {
      LOG(ERROR) << "Feed store could not be loaded. Subscriptions are "
                    "read-only; recover "
                 << path_ << " and restart myArc.";
    }
    // Hydrate the in-memory feed cache from SQLite off the UI thread so
    // subscribed feeds open immediately even right after cold launch.
    if (!load_failed_) {
      io_runner_->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&LoadFeedCacheBlocking, cache_db_path_,
                         foundation::feed_max_bytes()),
          base::BindOnce(&FeedsService::OnCacheLoaded,
                         weak_factory_.GetWeakPtr()));
    }
    // Private and Guest stores never touch the network on their own.
    startup_poll_.Start(
        FROM_HERE, kStartupPollDelay,
        base::BindOnce(&FeedsService::PollAll, weak_factory_.GetWeakPtr()));
    poll_timer_.Start(FROM_HERE, kPollPeriod,
                      base::BindRepeating(&FeedsService::PollAll,
                                          weak_factory_.GetWeakPtr()));
  }
}

FeedsService::~FeedsService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool FeedsService::IsSubscribed(std::string_view feed_url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return foundation::feed_store_is_subscribed(*store_, std::string(feed_url));
}

foundation::MutationResult FeedsService::Subscribe(std::string_view feed_url,
                                                   std::string_view title,
                                                   std::string_view site_url,
                                                   uint64_t space_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_) {
    return {false, 0,
            "Feed store could not be loaded. Recover the file and "
            "restart myArc before changing subscriptions."};
  }
  auto result = foundation::feed_store_subscribe(
      *store_, std::string(feed_url), std::string(title), std::string(site_url),
      space_id, NowUnixSecs());
  if (result.ok) {
    SaveNow();
  }
  return result;
}

bool FeedsService::UnsubscribeByUrl(std::string_view feed_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_) {
    return false;
  }
  live_entries_.erase(SubscriptionUrl(feed_url));
  const bool removed =
      foundation::feed_store_unsubscribe_url(*store_, std::string(feed_url));
  if (removed) {
    if (auto it = cached_feeds_.find(feed_url); it != cached_feeds_.end()) {
      cached_feeds_bytes_ -= it->second.body.size();
      cached_feeds_.erase(it);
    }
    // The store matches URLs without their fragment, so one subscription can
    // have entries under several spellings.
    for (auto it = latest_item_ids_.begin(); it != latest_item_ids_.end();) {
      if (IsSubscribed(it->first)) {
        ++it;
        continue;
      }
      latest_item_ids_bytes_ -= it->second.bytes;
      it = latest_item_ids_.erase(it);
    }
    if (!ephemeral_ && io_runner_ && !cache_db_path_.empty()) {
      io_runner_->PostTask(
          FROM_HERE, base::BindOnce(&DeleteFeedCacheBlocking, cache_db_path_,
                                    std::string(feed_url)));
    }
    SaveNow();
  }
  return removed;
}

uint32_t FeedsService::UnreadCount(std::string_view feed_url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return foundation::feed_store_unread_count(*store_, std::string(feed_url));
}

const std::vector<std::string>* FeedsService::LatestItemIds(
    std::string_view feed_url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = latest_item_ids_.find(feed_url);
  return it == latest_item_ids_.end() ? nullptr : &it->second.ids;
}

void FeedsService::SetLatestItemIds(const std::string& feed_url,
                                    std::vector<std::string> ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  size_t bytes = feed_url.size();
  for (const std::string& id : ids) {
    bytes += sizeof(std::string) + id.size();
  }
  LatestIds& entry = latest_item_ids_[feed_url];
  latest_item_ids_bytes_ += bytes - entry.bytes;
  entry = {std::move(ids), bytes, ++latest_item_ids_sequence_};
  while (latest_item_ids_bytes_ > kMaxLatestItemIdBytesTotal &&
         latest_item_ids_.size() > 1) {
    // The entry just stored has the highest sequence, so it is never dropped.
    auto oldest = std::ranges::min_element(
        latest_item_ids_, {},
        [](const auto& item) { return item.second.sequence; });
    latest_item_ids_bytes_ -= oldest->second.bytes;
    latest_item_ids_.erase(oldest);
  }
}

const FeedsService::CachedFeed* FeedsService::GetCachedFeed(
    std::string_view feed_url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = cached_feeds_.find(feed_url);
  return it == cached_feeds_.end() ? nullptr : &it->second;
}

void FeedsService::CacheFeedBody(std::string_view feed_url,
                                 std::string_view mime_type,
                                 std::string body) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || body.empty() || body.size() > foundation::feed_max_bytes() ||
      !IsSubscribed(feed_url)) {
    return;
  }
  const std::string key(feed_url);
  const std::string resolved_mime =
      mime_type.empty() ? "application/xml" : std::string(mime_type);
  if (auto existing = cached_feeds_.find(key);
      existing != cached_feeds_.end()) {
    if (existing->second.body == body &&
        existing->second.mime_type == resolved_mime) {
      existing->second.fetched_at = base::TimeTicks::Now();
      return;
    }
    cached_feeds_bytes_ -= existing->second.body.size();
    cached_feeds_.erase(existing);
  }
  live_entries_.erase(SubscriptionUrl(feed_url));
  while (!cached_feeds_.empty() &&
         (cached_feeds_.size() >= kMaxCachedFeeds ||
          cached_feeds_bytes_ + body.size() > kMaxCachedFeedBytesTotal)) {
    auto oldest = cached_feeds_.begin();
    for (auto it = cached_feeds_.begin(); it != cached_feeds_.end(); ++it) {
      if (it->second.fetched_at < oldest->second.fetched_at) {
        oldest = it;
      }
    }
    cached_feeds_bytes_ -= oldest->second.body.size();
    cached_feeds_.erase(oldest);
  }
  if (io_runner_ && !cache_db_path_.empty()) {
    io_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&UpsertFeedCacheBlocking, cache_db_path_, key,
                       resolved_mime, body, NowUnixSecs()));
  }
  cached_feeds_bytes_ += body.size();
  cached_feeds_.emplace(
      key, CachedFeed{std::move(body), resolved_mime, base::TimeTicks::Now()});
}

void FeedsService::OnCacheLoaded(std::vector<LoadedCacheRow> rows) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || load_failed_) {
    return;
  }
  const uint64_t now_unix = NowUnixSecs();
  const base::TimeTicks now_ticks = base::TimeTicks::Now();
  bool expanded = false;
  for (auto& row : rows) {
    if (!IsSubscribed(row.url) || cached_feeds_.contains(row.url) ||
        row.body.empty()) {
      continue;
    }
    if (cached_feeds_.size() >= kMaxCachedFeeds ||
        cached_feeds_bytes_ + row.body.size() > kMaxCachedFeedBytesTotal) {
      break;
    }
    const uint64_t age_secs =
        (row.fetched_at_unix > 0 && now_unix >= row.fetched_at_unix)
            ? (now_unix - row.fetched_at_unix)
            : 3600;
    const base::TimeTicks fetched_at =
        now_ticks - base::Seconds(static_cast<int64_t>(age_secs));
    cached_feeds_bytes_ += row.body.size();
    if (IsExpanded(row.url)) {
      live_entries_.erase(SubscriptionUrl(row.url));
      expanded = true;
    }
    cached_feeds_.emplace(
        std::move(row.url),
        CachedFeed{std::move(row.body),
                   row.mime_type.empty() ? "application/xml"
                                         : std::move(row.mime_type),
                   fetched_at});
  }
  // The sidebar drew its Live Folders before their posts were read.
  if (expanded) {
    NotifyUnreadChanged();
  }
}

std::string FeedsService::SubscriptionUrl(std::string_view feed_url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::string(foundation::feed_store_subscription_url(
      *store_, std::string(feed_url)));
}

bool FeedsService::IsExpanded(std::string_view feed_url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return foundation::feed_store_is_expanded(*store_, std::string(feed_url));
}

void FeedsService::SetExpanded(std::string_view feed_url, bool expanded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_ || !foundation::feed_store_set_expanded(
                          *store_, std::string(feed_url), expanded)) {
    return;
  }
  const std::string url = SubscriptionUrl(feed_url);
  if (!expanded) {
    live_entries_.erase(url);
  } else if (!GetCachedFeed(url) && !GetCachedFeed(feed_url)) {
    RefreshFeed(url);
  }
  SaveNow();
  NotifyUnreadChanged();
}

std::vector<FeedsService::LiveEntry> FeedsService::LiveEntries(
    std::string_view feed_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsExpanded(feed_url)) {
    return {};
  }
  const std::string url = SubscriptionUrl(feed_url);
  if (auto it = live_entries_.find(url); it != live_entries_.end()) {
    return it->second;
  }
  const CachedFeed* cached = GetCachedFeed(url);
  if (!cached) {
    cached = GetCachedFeed(feed_url);
  }
  if (!cached) {
    return {};
  }
  std::vector<LiveEntry> entries;
  for (const foundation::FeedLiveEntry& entry :
       foundation::feed_store_live_entries(
           *store_, url,
           rust::Slice<const uint8_t>(
               reinterpret_cast<const uint8_t*>(cached->body.data()),
               cached->body.size()))) {
    GURL link{std::string(entry.link)};
    if (link.is_valid() && link.SchemeIsHTTPOrHTTPS()) {
      entries.push_back({.id = std::string(entry.id),
                         .title = base::UTF8ToUTF16(std::string(entry.title)),
                         .url = std::move(link),
                         .unread = entry.unread});
    }
  }
  return live_entries_.emplace(url, std::move(entries)).first->second;
}

bool FeedsService::UpdateLiveUnread(std::string_view feed_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto it = live_entries_.find(SubscriptionUrl(feed_url));
  if (it == live_entries_.end()) {
    return false;
  }
  bool changed = false;
  for (LiveEntry& entry : it->second) {
    const bool unread =
        !foundation::feed_store_is_item_read(*store_, it->first, entry.id);
    changed |= entry.unread != unread;
    entry.unread = unread;
  }
  return changed;
}

void FeedsService::RefreshFeed(std::string_view feed_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || load_failed_ || !IsSubscribed(feed_url)) {
    return;
  }
  const std::string url(feed_url);
  for (const auto& queued : poll_queue_) {
    if (queued == url) {
      return;
    }
  }
  poll_queue_.push_front(url);
  FetchNext();
}

foundation::FeedFetchRecord FeedsService::RecordFetch(
    std::string_view feed_url,
    base::span<const uint8_t> body) {
  bool changed = false;
  foundation::FeedFetchRecord record =
      RecordFetchInternal(feed_url, body, &changed);
  if (changed) {
    NotifyUnreadChanged();
  }
  return record;
}

foundation::FeedFetchRecord FeedsService::RecordAndCacheFetch(
    std::string_view feed_url,
    std::string_view mime_type,
    std::string body) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::vector<LiveEntry> before = LiveEntries(feed_url);
  bool changed = false;
  foundation::FeedFetchRecord record =
      RecordFetchInternal(feed_url, base::as_byte_span(body), &changed);
  if (record.ok) {
    CacheFeedBody(feed_url, mime_type, std::move(body));
    // A retitled post keeps its ID and the unread count, but shows in the
    // Live Folder.
    changed |= LiveEntries(feed_url) != before;
  }
  if (changed) {
    NotifyUnreadChanged();
  }
  return record;
}

foundation::FeedFetchRecord FeedsService::RecordFetchInternal(
    std::string_view feed_url,
    base::span<const uint8_t> body,
    bool* changed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  *changed = false;
  if (load_failed_) {
    return {};
  }
  const std::string url(feed_url);
  const uint32_t before = foundation::feed_store_unread_count(*store_, url);
  rust::Slice<const uint8_t> slice(body.data(), body.size());
  foundation::FeedFetchRecord record =
      foundation::feed_store_record_fetch(*store_, url, slice, NowUnixSecs());
  if (record.ok) {
    std::vector<std::string> ids;
    ids.reserve(record.item_ids.size());
    for (rust::String& id : record.item_ids) {
      const std::string_view bounded = base::TruncateUTF8ToByteSize(
          std::string_view(id.data(), id.size()), kMaxItemIdBytes);
      ids.emplace_back(bounded);
      // The viewer compares its IDs with these, so both need the same cut.
      if (bounded.size() < id.size()) {
        id = rust::String(ids.back());
      }
    }
    // A rolling feed can swap one unread item for another, which leaves the
    // count alone but gives an open viewer something new to show.
    const std::vector<std::string>* latest = LatestItemIds(url);
    *changed = record.unread != before || !latest || *latest != ids;
    SetLatestItemIds(url, std::move(ids));
    SaveNow();
  }
  return record;
}

bool FeedsService::MarkItemRead(std::string_view feed_url,
                                std::string_view item_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::string url(feed_url);
  const uint32_t before = foundation::feed_store_unread_count(*store_, url);
  if (load_failed_ || !foundation::feed_store_mark_item_read(
                          *store_, url, std::string(item_id))) {
    return false;
  }
  SaveNow();
  const bool live_changed = UpdateLiveUnread(url);
  if (live_changed ||
      foundation::feed_store_unread_count(*store_, url) != before) {
    NotifyUnreadChanged();
  }
  return true;
}

bool FeedsService::MarkItemUnread(std::string_view feed_url,
                                  std::string_view item_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::string url(feed_url);
  const uint32_t before = foundation::feed_store_unread_count(*store_, url);
  if (load_failed_ || !foundation::feed_store_mark_item_unread(
                          *store_, url, std::string(item_id))) {
    return false;
  }
  SaveNow();
  const bool live_changed = UpdateLiveUnread(url);
  if (live_changed ||
      foundation::feed_store_unread_count(*store_, url) != before) {
    NotifyUnreadChanged();
  }
  return true;
}

bool FeedsService::SetUnreadOnly(std::string_view feed_url, bool unread_only) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_ || !foundation::feed_store_set_unread_only(
                          *store_, std::string(feed_url), unread_only)) {
    return false;
  }
  SaveNow();
  return true;
}

bool FeedsService::MarkAllRead(const std::vector<std::string>& feed_urls) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_) {
    return false;
  }
  bool changed = false;
  for (const std::string& url : feed_urls) {
    changed |= foundation::feed_store_mark_all_read_url(*store_, url);
    changed |= UpdateLiveUnread(url);
  }
  if (changed) {
    SaveNow();
    NotifyUnreadChanged();
  }
  return changed;
}

base::CallbackListSubscription FeedsService::AddUnreadObserver(
    base::RepeatingClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return unread_observers_.Add(std::move(callback));
}

void FeedsService::NotifyUnreadChanged() {
  unread_observers_.Notify();
}

void FeedsService::PollAll() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || load_failed_ || !poll_queue_.empty() || loader_) {
    return;  // The last round is still running.
  }
  for (const rust::String& url : foundation::feed_store_feed_urls(*store_)) {
    poll_queue_.push_back(std::string(url));
  }
  FetchNext();
}

void FeedsService::FetchNext() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  while (!loader_ && !poll_queue_.empty()) {
    const GURL url(poll_queue_.front());
    std::string feed_url = std::move(poll_queue_.front());
    poll_queue_.pop_front();
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
        !IsSubscribed(feed_url)) {
      continue;
    }
    auto request = std::make_unique<network::ResourceRequest>();
    request->url = url;
    request->method = "GET";
    request->credentials_mode = network::mojom::CredentialsMode::kOmit;
    request->headers.SetHeader(
        net::HttpRequestHeaders::kAccept,
        "application/rss+xml, application/atom+xml, application/feed+json, "
        "application/xml;q=0.9, text/xml;q=0.9, */*;q=0.8");
    loader_ = network::SimpleURLLoader::Create(std::move(request),
                                               kTrafficAnnotation);
    loader_->SetTimeoutDuration(kFetchTimeout);
    loader_->SetOnRedirectCallback(base::BindRepeating(
        [](base::WeakPtr<FeedsService> self, int* redirects, const GURL&,
           const net::RedirectInfo& info,
           const network::mojom::URLResponseHead&, std::vector<std::string>*) {
          if (!self) {
            return;
          }
          if (++*redirects > kMaxRedirects ||
              !info.new_url.SchemeIsHTTPOrHTTPS()) {
            // Dropping the loader cancels it, which the callback allows.
            self->loader_.reset();
            base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(&FeedsService::FetchNext, self));
          }
        },
        weak_factory_.GetWeakPtr(), base::Owned(new int(0))));
    loader_->DownloadToString(
        profile_->GetDefaultStoragePartition()
            ->GetURLLoaderFactoryForBrowserProcess()
            .get(),
        base::BindOnce(&FeedsService::OnFetched, weak_factory_.GetWeakPtr(),
                       std::move(feed_url)),
        foundation::feed_max_bytes());
  }
}

void FeedsService::OnFetched(std::string feed_url,
                             std::optional<std::string> body) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto* info = loader_ ? loader_->ResponseInfo() : nullptr;
  const int code = info && info->headers ? info->headers->response_code() : 0;
  std::string mime_type = info ? info->mime_type : std::string();
  if (mime_type.empty() && info && info->headers) {
    info->headers->GetMimeType(&mime_type);
  }
  loader_.reset();
  // A feed unsubscribed meanwhile no longer records; RecordFetch checks.
  if (body && code >= 200 && code < 300) {
    if (auto existing = cached_feeds_.find(feed_url);
        existing != cached_feeds_.end() && existing->second.body == *body &&
        latest_item_ids_.contains(feed_url)) {
      // Unchanged body: bump freshness without rewriting SQLite or notifying.
      existing->second.fetched_at = base::TimeTicks::Now();
    } else {
      RecordAndCacheFetch(feed_url, mime_type, std::move(*body));
    }
  }
  FetchNext();
}

void FeedsService::RetrySave() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!dirty_ || ephemeral_ || load_failed_) {
    return;
  }
  save_failed_ = false;
  SaveNow();
}

void FeedsService::SaveNow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ephemeral_ || load_failed_ || !io_runner_) {
    return;
  }
  dirty_ = true;
  std::string json(foundation::feed_store_save_json(*store_));
  // Never write a snapshot this build cannot reload.
  if (json.size() > foundation::feed_max_bytes()) {
    LOG(ERROR)
        << "Feed store exceeds the file size limit; preserving saved file.";
    save_failed_ = true;
    NotifyUnreadChanged();
    return;
  }
  const uint64_t generation = ++save_generation_;
  io_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&WriteFeedsFileBlocking, path_, std::move(json)),
      base::BindOnce(&FeedsService::OnSaved, weak_factory_.GetWeakPtr(),
                     generation));
}

void FeedsService::OnSaved(uint64_t generation, bool ok) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::string toast_id = "feeds_save_failed_" + path_.AsUTF8Unsafe();
  if (!ok) {
    LOG(ERROR) << "Feed store write failed; changes remain in memory.";
    save_failed_ = true;
    NotifyUnreadChanged();
    if (profile_) {
      views::Widget* parent = nullptr;
      ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
          [&](BrowserWindowInterface* browser) {
            if (browser->GetProfile() == profile_ && browser->GetWindow()) {
              parent = views::Widget::GetWidgetForNativeWindow(
                  browser->GetWindow()->GetNativeWindow());
            }
            return !parent;
          });
      if (parent) {
        ToastSpec spec;
        spec.id = toast_id;
        spec.title = u"Couldn\u2019t save feeds";
        spec.subtitle = u"Changes remain in memory";
        spec.primary_label = u"Retry";
        spec.on_primary = base::BindOnce(&FeedsService::RetrySave,
                                         weak_factory_.GetWeakPtr());
        spec.show_close = true;
        spec.duration = base::TimeDelta::Max();
        ShowToast(parent, std::move(spec));
      }
    }
    return;
  }
  if (generation == save_generation_) {
    dirty_ = false;
    if (save_failed_) {
      save_failed_ = false;
      DismissToastById(toast_id);
      NotifyUnreadChanged();
    }
  }
}

std::optional<std::string> FeedsService::ExportJson() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_) {
    return std::nullopt;
  }
  return std::string(foundation::feed_store_save_json(*store_));
}

}  // namespace myarc
