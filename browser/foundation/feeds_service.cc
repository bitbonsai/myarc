#include "myarc/feeds_service.h"

#include <string>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/storage_partition.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace myarc {
namespace {

const void* const kFeedsServiceKey = &kFeedsServiceKey;
constexpr base::FilePath::CharType kFeedsFileName[] =
    FILE_PATH_LITERAL("myarc-feeds-v1.json");

void WriteFeedsFileBlocking(const base::FilePath& path, std::string json) {
  base::ImportantFileWriter::WriteFileAtomically(path, json);
}

// Background polling: the first round waits briefly for startup to settle, then
// every subscription is fetched again on a fixed period.
constexpr base::TimeDelta kStartupPollDelay = base::Seconds(3);
constexpr base::TimeDelta kPollPeriod = base::Minutes(15);
constexpr base::TimeDelta kFetchTimeout = base::Seconds(20);
constexpr int kMaxRedirects = 3;
constexpr size_t kMaxCachedFeeds = 64;
constexpr size_t kMaxCachedFeedBytesTotal = 32 * 1024 * 1024;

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
  const bool removed =
      foundation::feed_store_unsubscribe_url(*store_, std::string(feed_url));
  if (removed) {
    if (auto it = cached_feeds_.find(feed_url); it != cached_feeds_.end()) {
      cached_feeds_bytes_ -= it->second.body.size();
      cached_feeds_.erase(it);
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
  return it == latest_item_ids_.end() ? nullptr : &it->second;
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
  if (auto existing = cached_feeds_.find(key);
      existing != cached_feeds_.end()) {
    cached_feeds_bytes_ -= existing->second.body.size();
    cached_feeds_.erase(existing);
  }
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
  cached_feeds_bytes_ += body.size();
  cached_feeds_.emplace(
      key, CachedFeed{std::move(body),
                      mime_type.empty() ? "application/xml"
                                        : std::string(mime_type),
                      base::TimeTicks::Now()});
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
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (load_failed_) {
    return {};
  }
  const std::string url(feed_url);
  const uint32_t before = foundation::feed_store_unread_count(*store_, url);
  rust::Slice<const uint8_t> slice(body.data(), body.size());
  foundation::FeedFetchRecord record =
      foundation::feed_store_record_fetch(*store_, url, slice, NowUnixSecs());
  if (record.ok) {
    auto& ids = latest_item_ids_[url];
    ids.clear();
    for (const rust::String& id : record.item_ids) {
      ids.emplace_back(id);
    }
    SaveNow();
    if (record.unread != before) {
      NotifyUnreadChanged();
    }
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
  if (foundation::feed_store_unread_count(*store_, url) != before) {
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
  if (foundation::feed_store_unread_count(*store_, url) != before) {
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
    auto record = RecordFetch(feed_url, base::as_byte_span(*body));
    if (record.ok) {
      CacheFeedBody(feed_url, mime_type, std::move(*body));
    }
  }
  FetchNext();
}

void FeedsService::SaveNow() {
  if (ephemeral_ || load_failed_ || !io_runner_) {
    return;
  }
  std::string json(foundation::feed_store_save_json(*store_));
  // Never write a snapshot this build cannot reload.
  if (json.size() > foundation::feed_max_bytes()) {
    LOG(ERROR)
        << "Feed store exceeds the file size limit; preserving saved file.";
    return;
  }
  io_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&WriteFeedsFileBlocking, path_, std::move(json)));
}

std::string FeedsService::ExportJson() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::string(foundation::feed_store_save_json(*store_));
}

}  // namespace myarc
