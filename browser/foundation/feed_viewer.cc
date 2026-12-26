#include "myarc/feed_viewer.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/prefs/pref_service.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/url_loader_request_interceptor.h"
#include "content/public/browser/web_contents.h"
#include "crypto/random.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/data_pipe_producer.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "mojo/public/cpp/system/string_data_source.h"
#include "myarc/bridge.rs.h"
#include "myarc/feed_prefs.h"
#include "myarc/feed_viewer_policy.h"
#include "myarc/feeds_service.h"
#include "myarc/glass_mac.h"
#include "myarc/local_page_marker.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/http/http_content_disposition.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/content_decoding_interceptor.h"
#include "services/network/public/cpp/content_security_policy/content_security_policy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/rust/cxx/v1/cxx.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"

namespace myarc {
namespace {

FeedOpenInSplitHandler g_open_in_split_handler = nullptr;
FeedSubscribeHandler g_subscribe_handler = nullptr;

bool IsCandidateFeedMime(std::string_view mime_type) {
  return base::EqualsCaseInsensitiveASCII(mime_type, "application/rss+xml") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "application/atom+xml") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "application/rdf+xml") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "text/rss+xml") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "text/atom+xml") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "application/feed+json") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "application/xml") ||
         base::EqualsCaseInsensitiveASCII(mime_type, "text/xml");
}

bool IsAttachmentDownload(const network::mojom::URLResponseHead& head) {
  if (!head.headers) {
    return false;
  }
  std::optional<std::string> disposition =
      head.headers->GetNormalizedHeader("content-disposition");
  if (!disposition) {
    return false;
  }
  net::HttpContentDisposition parsed(*disposition, std::string());
  return parsed.is_attachment();
}

// Sends a response too large for the feed viewer on unchanged: first the bytes
// the throttle already read, then the rest as it arrives, no faster than the
// page takes it. Owns itself, because a navigation drops its throttles once
// the response starts, and goes away when the body ends or either side does.
class OversizedResponseRelay final : public network::mojom::URLLoaderClient {
 public:
  OversizedResponseRelay(const OversizedResponseRelay&) = delete;
  OversizedResponseRelay& operator=(const OversizedResponseRelay&) = delete;

  // `status` is set when the upstream already reported its completion.
  static void Start(
      std::vector<uint8_t> prefix,
      mojo::ScopedDataPipeConsumerHandle source,
      mojo::ScopedDataPipeProducerHandle destination,
      mojo::PendingRemote<network::mojom::URLLoader> upstream_loader,
      mojo::PendingReceiver<network::mojom::URLLoaderClient> upstream_client,
      mojo::Remote<network::mojom::URLLoaderClient> downstream,
      std::optional<network::URLLoaderCompletionStatus> status) {
    // Deletes itself in Pump(), MaybeComplete() or on a disconnect.
    new OversizedResponseRelay(
        std::move(prefix), std::move(source), std::move(destination),
        std::move(upstream_loader), std::move(upstream_client),
        std::move(downstream), std::move(status));
  }

  // network::mojom::URLLoaderClient (from the upstream loader):
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {}
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {}
  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {}
  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback callback) override {
    std::move(callback).Run();
  }
  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {
    downstream_->OnTransferSizeUpdated(transfer_size_diff);
  }
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    status_ = status;
    MaybeComplete();
  }

 private:
  OversizedResponseRelay(
      std::vector<uint8_t> prefix,
      mojo::ScopedDataPipeConsumerHandle source,
      mojo::ScopedDataPipeProducerHandle destination,
      mojo::PendingRemote<network::mojom::URLLoader> upstream_loader,
      mojo::PendingReceiver<network::mojom::URLLoaderClient> upstream_client,
      mojo::Remote<network::mojom::URLLoaderClient> downstream,
      std::optional<network::URLLoaderCompletionStatus> status)
      : prefix_(std::move(prefix)),
        source_(std::move(source)),
        destination_(std::move(destination)),
        upstream_loader_(std::move(upstream_loader)),
        upstream_client_(this, std::move(upstream_client)),
        downstream_(std::move(downstream)),
        status_(std::move(status)),
        source_watcher_(FROM_HERE, mojo::SimpleWatcher::ArmingPolicy::MANUAL),
        destination_watcher_(FROM_HERE,
                             mojo::SimpleWatcher::ArmingPolicy::MANUAL) {
    // Unretained is safe: this owns the pipes and the watchers.
    upstream_client_.set_disconnect_handler(
        base::BindOnce(&OversizedResponseRelay::OnUpstreamDisconnect,
                       base::Unretained(this)));
    downstream_.set_disconnect_handler(base::BindOnce(
        &OversizedResponseRelay::DeleteThis, base::Unretained(this)));
    source_watcher_.Watch(
        source_.get(),
        MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        base::BindRepeating(&OversizedResponseRelay::OnPipeReady,
                            base::Unretained(this)));
    destination_watcher_.Watch(
        destination_.get(),
        MOJO_HANDLE_SIGNAL_WRITABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        base::BindRepeating(&OversizedResponseRelay::OnPipeReady,
                            base::Unretained(this)));
    destination_watcher_.ArmOrNotify();
  }

  ~OversizedResponseRelay() override = default;

  void DeleteThis() { delete this; }

  void OnPipeReady(MojoResult) { Pump(); }

  // Moves one chunk, then waits for its turn again, so a fast download doesn't
  // hold up the sequence.
  void Pump() {
    const bool from_prefix = prefix_sent_ < prefix_.size();
    base::span<const uint8_t> chunk;
    if (from_prefix) {
      chunk = base::span(prefix_).subspan(prefix_sent_);
    } else {
      const MojoResult read =
          source_->BeginReadData(MOJO_BEGIN_READ_DATA_FLAG_NONE, chunk);
      if (read == MOJO_RESULT_SHOULD_WAIT) {
        source_watcher_.ArmOrNotify();
        return;
      }
      if (read != MOJO_RESULT_OK) {
        FinishBody();
        return;
      }
    }
    size_t written = 0;
    const MojoResult write =
        destination_->WriteData(chunk, MOJO_WRITE_DATA_FLAG_NONE, written);
    if (write != MOJO_RESULT_OK) {
      written = 0;
    }
    if (from_prefix) {
      prefix_sent_ += written;
      if (prefix_sent_ == prefix_.size()) {
        prefix_ = {};
        prefix_sent_ = 0;
      }
    } else {
      source_->EndReadData(written);
    }
    if (write != MOJO_RESULT_OK && write != MOJO_RESULT_SHOULD_WAIT) {
      DeleteThis();  // The page stopped reading.
      return;
    }
    destination_watcher_.ArmOrNotify();
  }

  void FinishBody() {
    source_watcher_.Cancel();
    destination_watcher_.Cancel();
    source_.reset();
    destination_.reset();
    MaybeComplete();
  }

  void OnUpstreamDisconnect() {
    if (!status_) {
      // Without a completion the body may be cut short, so don't call it OK.
      status_ = network::URLLoaderCompletionStatus(net::ERR_FAILED);
      MaybeComplete();
    }
  }

  void MaybeComplete() {
    if (source_.is_valid() || !status_) {
      return;
    }
    downstream_->OnComplete(*status_);
    DeleteThis();
  }

  std::vector<uint8_t> prefix_;
  size_t prefix_sent_ = 0;
  mojo::ScopedDataPipeConsumerHandle source_;
  mojo::ScopedDataPipeProducerHandle destination_;
  // Held so the upstream load isn't cancelled.
  mojo::PendingRemote<network::mojom::URLLoader> upstream_loader_;
  mojo::Receiver<network::mojom::URLLoaderClient> upstream_client_;
  mojo::Remote<network::mojom::URLLoaderClient> downstream_;
  std::optional<network::URLLoaderCompletionStatus> status_;
  // Last, so they stop watching before the pipes close.
  mojo::SimpleWatcher source_watcher_;
  mojo::SimpleWatcher destination_watcher_;
};

// Intercepts a candidate feed response, buffers up to `feed_max_bytes()`,
// delegates parsing/rendering to Rust, and streams either the rendered HTML
// viewer or the untouched original bytes back to Blink. A larger response goes
// to OversizedResponseRelay unchanged.
class FeedViewerURLLoaderThrottle final : public blink::URLLoaderThrottle,
                                          public network::mojom::URLLoaderClient {
 public:
  explicit FeedViewerURLLoaderThrottle(
      base::RepeatingCallback<content::WebContents*()> wc_getter)
      : wc_getter_(std::move(wc_getter)) {}

  ~FeedViewerURLLoaderThrottle() override = default;

  // blink::URLLoaderThrottle:
  void WillProcessResponse(const GURL& response_url,
                           network::mojom::URLResponseHead* response_head,
                           bool* defer) override {
    if (!response_head || !response_url.SchemeIsHTTPOrHTTPS()) {
      return;
    }
    if (response_head->headers && response_head->headers->response_code() != 200) {
      return;
    }
    if (IsAttachmentDownload(*response_head)) {
      return;
    }
    // Chromium's MIME sniffer rewrites application/rss+xml and
    // application/atom+xml to text/plain so Blink displays them instead of
    // downloading; check the raw Content-Type header as well.
    std::string effective_mime = response_head->mime_type;
    if (!IsCandidateFeedMime(effective_mime)) {
      std::string header_mime;
      if (response_head->headers &&
          response_head->headers->GetMimeType(&header_mime) &&
          IsCandidateFeedMime(header_mime)) {
        effective_mime = std::move(header_mime);
      } else {
        return;
      }
    }

    const auto decoding_types = response_head->client_side_content_decoding_types;
    std::optional<network::ContentDecodingInterceptor::DataPipePair>
        decode_pair;
    if (!decoding_types.empty()) {
      decode_pair = network::ContentDecodingInterceptor::CreateDataPipePair(
          network::ContentDecodingInterceptor::ClientType::kURLLoaderThrottle);
      if (!decode_pair) {
        return;
      }
    }

    response_url_ = response_url;
    response_head_ = response_head;
    original_mime_type_ = std::move(effective_mime);
    max_bytes_ = foundation::feed_max_bytes();

    mojo::PendingRemote<network::mojom::URLLoader> dummy_loader;
    std::ignore = dummy_loader.InitWithNewPipeAndPassReceiver();
    mojo::PendingReceiver<network::mojom::URLLoaderClient> new_client_receiver =
        downstream_client_.BindNewPipeAndPassReceiver();

    mojo::ScopedDataPipeConsumerHandle new_consumer;
    if (mojo::CreateDataPipe(nullptr, output_producer_, new_consumer) !=
        MOJO_RESULT_OK) {
      return;
    }

    mojo::PendingReceiver<network::mojom::URLLoaderClient>
        original_client_receiver;
    delegate_->InterceptResponse(std::move(dummy_loader),
                                 std::move(new_client_receiver),
                                 &original_loader_, &original_client_receiver,
                                 &new_consumer);

    // If the response still needs gzip/br/zstd decoding, decode it in the
    // sandboxed network service before buffering.
    if (!decoding_types.empty() && new_consumer.is_valid()) {
      auto endpoints = network::mojom::URLLoaderClientEndpoints::New(
          std::move(original_loader_), std::move(original_client_receiver));
      network::ContentDecodingInterceptor::InterceptOnNetworkService(
          *content::GetNetworkService(), decoding_types, endpoints,
          new_consumer, std::move(*decode_pair));
      original_loader_ = std::move(endpoints->url_loader);
      original_client_receiver = std::move(endpoints->url_loader_client);
      response_head_->client_side_content_decoding_types.clear();
    }

    // `new_consumer` now holds the (decoded) upstream body pipe.
    original_client_receiver_.Bind(std::move(original_client_receiver));
    original_client_receiver_.set_disconnect_handler(
        base::BindOnce(&FeedViewerURLLoaderThrottle::OnUpstreamDisconnect,
                       base::Unretained(this)));

    if (!new_consumer.is_valid()) {
      FinishAndResume();
      return;
    }

    *defer = true;
    upstream_body_ = std::move(new_consumer);
    // Unretained is safe: this owns the watcher.
    body_watcher_.Watch(
        upstream_body_.get(),
        MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        base::BindRepeating(&FeedViewerURLLoaderThrottle::OnBodyReady,
                            base::Unretained(this)));
    body_watcher_.ArmOrNotify();
  }

  const char* NameForLoggingWillProcessResponse() override {
    return "MyarcFeedViewer";
  }

  // network::mojom::URLLoaderClient (from original upstream loader):
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {}
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {}
  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {}
  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback callback) override {
    std::move(callback).Run();
  }
  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {}
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    upstream_status_ = status;
    upstream_complete_ = true;
    MaybeFinish();
  }

 private:
  void OnBodyReady(MojoResult) {
    base::span<const uint8_t> data;
    const MojoResult result =
        upstream_body_->BeginReadData(MOJO_BEGIN_READ_DATA_FLAG_NONE, data);
    if (result == MOJO_RESULT_SHOULD_WAIT) {
      body_watcher_.ArmOrNotify();
      return;
    }
    if (result != MOJO_RESULT_OK) {
      body_watcher_.Cancel();
      upstream_body_.reset();
      body_done_ = true;
      MaybeFinish();
      return;
    }
    if (buffer_.size() + data.size() > max_bytes_) {
      // Too large for the viewer. Leave this chunk in the pipe for the relay.
      upstream_body_->EndReadData(0);
      PassThroughAndResume();
      return;
    }
    buffer_.insert(buffer_.end(), data.begin(), data.end());
    upstream_body_->EndReadData(data.size());
    body_watcher_.ArmOrNotify();
  }

  // Hands the response to the relay with its head untouched, so the page gets
  // what it would without the viewer.
  void PassThroughAndResume() {
    body_watcher_.Cancel();
    std::optional<network::URLLoaderCompletionStatus> status;
    if (upstream_complete_) {
      status = upstream_status_;
    }
    OversizedResponseRelay::Start(
        std::exchange(buffer_, {}), std::move(upstream_body_),
        std::move(output_producer_), std::move(original_loader_),
        original_client_receiver_.Unbind(), std::move(downstream_client_),
        std::move(status));
    response_head_ = nullptr;
    delegate_->Resume();
  }

  void OnUpstreamDisconnect() {
    if (!upstream_complete_) {
      // Without a completion the body may be cut short, so don't call it OK.
      upstream_status_ = network::URLLoaderCompletionStatus(net::ERR_FAILED);
      upstream_complete_ = true;
      MaybeFinish();
    }
  }

  void MaybeFinish() {
    if (!body_done_ || !upstream_complete_) {
      return;
    }
    FinishAndResume();
  }

  void FinishAndResume() {
    std::string payload;
    std::string rendered_title;
    bool rendered_feed = false;
    // A fresh secret for this load; see FeedTabHelper::RunViewerCommand.
    const std::string command_token =
        base::HexEncodeLower(crypto::RandBytesAsArray<16>());

    if (upstream_status_.error_code == net::OK && !buffer_.empty()) {
      bool show_subscribe = false;
      bool is_subscribed = false;
      rust::Vec<rust::String> read_ids;
      bool unread_only = false;
      bool refuse_cookie_banners = true;
      if (wc_getter_) {
        if (content::WebContents* wc = wc_getter_.Run()) {
          if (Profile* profile =
                  Profile::FromBrowserContext(wc->GetBrowserContext())) {
            refuse_cookie_banners =
                profile->GetPrefs()->GetBoolean(kRefuseCookieBannersPref);
            FeedsService& feeds_service = FeedsService::ForProfile(*profile);
            if (!feeds_service.IsEphemeral()) {
              show_subscribe = true;
              is_subscribed = feeds_service.IsSubscribed(response_url_.spec());
            }
            if (is_subscribed) {
              // Updates the sidebar's unread counts for this subscription.
              foundation::FeedFetchRecord record =
                  feeds_service.RecordFetch(response_url_.spec(), buffer_);
              if (record.ok) {
                feeds_service.CacheFeedBody(
                    response_url_.spec(), original_mime_type_,
                    std::string(reinterpret_cast<const char*>(buffer_.data()),
                                buffer_.size()));
              }
              read_ids = std::move(record.read_ids);
              unread_only = record.unread_only;
              for (size_t i = 0; record.ok && i < record.item_ids.size(); ++i) {
                const std::string id(record.item_ids[i]);
                feed_item_ids_.push_back(id);
                if (i < record.item_links.size()) {
                  const GURL link(std::string(record.item_links[i]));
                  if (link.SchemeIsHTTPOrHTTPS()) {
                    feed_items_.emplace_back(link, id);
                  }
                }
              }
            }
          }
        }
      }
      rust::Slice<const uint8_t> slice(buffer_.data(), buffer_.size());
      foundation::FeedRenderResult result = foundation::render_feed_viewer(
          original_mime_type_, response_url_.spec(), slice, show_subscribe,
          is_subscribed, read_ids, unread_only, command_token,
          refuse_cookie_banners);
      if (result.ok) {
        payload = std::string(result.html);
        rendered_title = std::string(result.title);
        rendered_feed = true;
      }
    }

    if (rendered_feed && response_head_) {
      response_head_->mime_type = "text/html";
      response_head_->charset = "utf-8";
      response_head_->client_side_content_decoding_types.clear();
      if (response_head_->headers) {
        response_head_->headers->RemoveHeader("content-type");
        response_head_->headers->AddHeader("Content-Type",
                                           "text/html; charset=utf-8");
        response_head_->headers->RemoveHeader("content-security-policy");
        response_head_->headers->RemoveHeader(
            "content-security-policy-report-only");
        response_head_->headers->AddHeader("Content-Security-Policy",
                                           kFeedViewerCsp);
        response_head_->headers->RemoveHeader("content-length");
        response_head_->headers->RemoveHeader("content-encoding");
      }
      // Navigation enforces the parsed policies, not the raw header, so
      // parse the viewer's own policy in place of the feed's.
      if (!response_head_->parsed_headers) {
        response_head_->parsed_headers = network::mojom::ParsedHeaders::New();
      }
      response_head_->parsed_headers->content_security_policy =
          network::ParseContentSecurityPolicies(
              kFeedViewerCsp,
              network::mojom::ContentSecurityPolicyType::kEnforce,
              network::mojom::ContentSecurityPolicySource::kHTTP,
              response_url_);
    } else {
      payload.assign(reinterpret_cast<const char*>(buffer_.data()),
                     buffer_.size());
    }

    buffer_.clear();
    buffer_.shrink_to_fit();

    network::URLLoaderCompletionStatus status = upstream_status_;
    if (rendered_feed) {
      status = network::URLLoaderCompletionStatus(net::OK);
      status.decoded_body_length = base::ByteSize(payload.size());
    }

    if (output_producer_.is_valid() && !payload.empty()) {
      auto producer =
          std::make_unique<mojo::DataPipeProducer>(std::move(output_producer_));
      auto* producer_ptr = producer.get();
      auto data_source = std::make_unique<mojo::StringDataSource>(
          base::span(payload),
          mojo::StringDataSource::AsyncWritingMode::
              STRING_MAY_BE_INVALIDATED_BEFORE_COMPLETION);
      producer_ptr->Write(
          std::move(data_source),
          base::BindOnce(
              [](std::unique_ptr<mojo::DataPipeProducer> producer,
                 mojo::Remote<network::mojom::URLLoaderClient> client,
                 network::URLLoaderCompletionStatus completion,
                 MojoResult) {
                producer.reset();
                if (client.is_bound()) {
                  client->OnComplete(completion);
                }
              },
              std::move(producer), std::move(downstream_client_), status));
    } else {
      output_producer_.reset();
      if (downstream_client_.is_bound()) {
        downstream_client_->OnComplete(status);
      }
    }

    response_head_ = nullptr;
    if (rendered_feed && wc_getter_) {
      if (content::WebContents* wc = wc_getter_.Run()) {
        if (auto* helper = FeedTabHelper::FromWebContents(wc)) {
          helper->SetPendingFeedItems(std::move(feed_items_),
                                      std::move(feed_item_ids_));
          helper->PreparePendingFeedTransition(
              response_url_, std::move(rendered_title), command_token,
              base::BindOnce(
                  &FeedViewerURLLoaderThrottle::ResumeAfterTransition,
                  weak_factory_.GetWeakPtr()));
          return;
        }
      }
    }
    delegate_->Resume();
  }

  void ResumeAfterTransition() {
    if (delegate_) {
      delegate_->Resume();
    }
  }

  base::RepeatingCallback<content::WebContents*()> wc_getter_;
  GURL response_url_;
  raw_ptr<network::mojom::URLResponseHead> response_head_ = nullptr;
  std::string original_mime_type_;
  size_t max_bytes_ = 0;
  bool body_done_ = false;
  bool upstream_complete_ = false;
  std::vector<uint8_t> buffer_;
  std::vector<std::pair<GURL, std::string>> feed_items_;
  std::vector<std::string> feed_item_ids_;
  network::URLLoaderCompletionStatus upstream_status_{net::OK};

  mojo::PendingRemote<network::mojom::URLLoader> original_loader_;
  mojo::Receiver<network::mojom::URLLoaderClient> original_client_receiver_{
      this};
  mojo::Remote<network::mojom::URLLoaderClient> downstream_client_;
  mojo::ScopedDataPipeProducerHandle output_producer_;
  mojo::ScopedDataPipeConsumerHandle upstream_body_;
  // After the pipe, so it stops watching before the pipe closes.
  mojo::SimpleWatcher body_watcher_{FROM_HERE,
                                    mojo::SimpleWatcher::ArmingPolicy::MANUAL};
  base::WeakPtrFactory<FeedViewerURLLoaderThrottle> weak_factory_{this};
};

class FeedSplitNavigationThrottle final : public content::NavigationThrottle {
 public:
  explicit FeedSplitNavigationThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}

  ~FeedSplitNavigationThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override {
    content::NavigationHandle* handle = navigation_handle();
    if (!g_open_in_split_handler || !handle || !handle->IsInPrimaryMainFrame() ||
        !handle->HasUserGesture() || !handle->IsRendererInitiated()) {
      return PROCEED;
    }
    const GURL& url = handle->GetURL();
    if (!url.SchemeIsHTTPOrHTTPS()) {
      return PROCEED;
    }
    content::WebContents* wc = handle->GetWebContents();
    auto* helper = wc ? FeedTabHelper::FromWebContents(wc) : nullptr;
    if (!helper || !helper->active_feed_url().has_value()) {
      return PROCEED;
    }
    if (url == *helper->active_feed_url()) {
      return PROCEED;
    }
    helper->MarkArticleRead(url);
    g_open_in_split_handler(wc, url);
    return CANCEL_AND_IGNORE;
  }

  const char* GetNameForLogging() override {
    return "MyarcFeedSplitNavigationThrottle";
  }
};

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(FeedTabHelper);

FeedTabHelper::FeedTabHelper(content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<FeedTabHelper>(*web_contents) {
  if (Profile* profile =
          Profile::FromBrowserContext(web_contents->GetBrowserContext())) {
    unread_subscription_ = FeedsService::ForProfile(*profile).AddUnreadObserver(
        base::BindRepeating(&FeedTabHelper::OnFeedsUnreadChanged,
                            weak_factory_.GetWeakPtr()));
  }
}

FeedTabHelper::~FeedTabHelper() = default;

void FeedTabHelper::PreparePendingFeedTransition(const GURL& url,
                                                 std::string title,
                                                 std::string command_token,
                                                 base::OnceClosure on_ready,
                                                 bool animate_transition) {
  pending_feed_url_ = url;
  pending_feed_title_ = std::move(title);
  pending_feed_token_ = std::move(command_token);

  const GURL current_url = web_contents()->GetLastCommittedURL();
  content::RenderWidgetHostView* rwhv =
      web_contents()->GetRenderWidgetHostView();
  if (!animate_transition || current_url.is_empty() || current_url == url ||
      !rwhv) {
    std::move(on_ready).Run();
    return;
  }

  base::WeakPtr<content::WebContents> weak_contents =
      web_contents()->GetWeakPtr();
  rwhv->CopyFromSurface(
      gfx::Rect(), gfx::Size(), base::Milliseconds(250),
      base::BindOnce(
          [](base::WeakPtr<content::WebContents> contents,
             base::OnceClosure ready,
             const content::CopyFromSurfaceResult& result) {
            if (contents && result.has_value()) {
              myarc::AnimateCardShuffle(contents->GetNativeView(),
                                        result->bitmap,
                                        /*reverse=*/false);
            }
            if (ready) {
              std::move(ready).Run();
            }
          },
          weak_contents, std::move(on_ready)));
}

void FeedTabHelper::SetPendingFeedItems(
    std::vector<std::pair<GURL, std::string>> items,
    std::vector<std::string> all_item_ids) {
  pending_feed_items_ = std::move(items);
  pending_feed_item_ids_ = std::move(all_item_ids);
}

void FeedTabHelper::MarkArticleRead(const GURL& article_url) {
  if (!active_feed_url_.has_value()) {
    return;
  }
  const auto item = std::ranges::find(active_feed_items_, article_url,
                                      &std::pair<GURL, std::string>::first);
  if (item == active_feed_items_.end()) {
    return;
  }
  if (Profile* profile =
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())) {
    FeedsService::ForProfile(*profile).MarkItemRead(active_feed_url_->spec(),
                                                    item->second);
  }
}

void FeedTabHelper::SetItemRead(std::string_view item_id, bool read) {
  if (!active_feed_url_.has_value()) {
    return;
  }
  if (Profile* profile =
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())) {
    FeedsService& service = FeedsService::ForProfile(*profile);
    if (read) {
      service.MarkItemRead(active_feed_url_->spec(), item_id);
    } else {
      service.MarkItemUnread(active_feed_url_->spec(), item_id);
    }
  }
}

void FeedTabHelper::SetUnreadOnly(bool unread_only) {
  if (!active_feed_url_.has_value()) {
    return;
  }
  if (Profile* profile =
          Profile::FromBrowserContext(web_contents()->GetBrowserContext())) {
    FeedsService::ForProfile(*profile).SetUnreadOnly(active_feed_url_->spec(),
                                                     unread_only);
  }
}

void FeedTabHelper::KeepListInView() {
  keep_in_view_ = true;
  // Visibility changes of the split being built arrive before this task.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<FeedTabHelper> helper) {
                       if (helper) {
                         helper->keep_in_view_ = false;
                       }
                     },
                     weak_factory_.GetWeakPtr()));
}

void FeedTabHelper::OnVisibilityChanged(content::Visibility visibility) {
  // The feed's tab shows again after another tab, Space or window state.
  if (visibility != content::Visibility::VISIBLE || keep_in_view_) {
    return;
  }
  // A background fetch found posts this page didn't render: load it again so
  // they show, instead of only refiltering the old list.
  if (HasPostsNotShown()) {
    web_contents()->GetController().Reload(content::ReloadType::NORMAL,
                                           /*check_for_repost=*/false);
    return;
  }
  ListBackInView();
}

void FeedTabHelper::OnFeedsUnreadChanged() {
  if (web_contents()->GetVisibility() != content::Visibility::VISIBLE ||
      keep_in_view_ || web_contents()->GetController().GetPendingEntry() ||
      !HasPostsNotShown()) {
    return;
  }
  // Notify the visible feed page instead of hard-reloading it under the user,
  // avoiding a flash right after a cached feed opens.
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  if (!rfh || !rfh->IsRenderFrameLive()) {
    return;
  }
  rfh->ExecuteJavaScriptInIsolatedWorld(
      u"document.dispatchEvent(new Event('myarc-feed-updated'))",
      base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

bool FeedTabHelper::HasPostsNotShown() const {
  if (!active_feed_url_.has_value() || active_feed_item_ids_.empty()) {
    return false;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  const std::vector<std::string>* latest =
      profile ? FeedsService::ForProfile(*profile).LatestItemIds(
                    active_feed_url_->spec())
              : nullptr;
  if (!latest) {
    return false;
  }
  return std::ranges::any_of(*latest, [this](const std::string& id) {
    return std::ranges::none_of(
        active_feed_item_ids_,
        [&id](const std::string& shown) { return shown == id; });
  });
}

void FeedTabHelper::PostPaneClosed() {
  if (!active_feed_url_.has_value()) {
    return;
  }
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  if (!rfh || !rfh->IsRenderFrameLive()) {
    return;
  }
  rfh->ExecuteJavaScriptInIsolatedWorld(
      u"document.dispatchEvent(new Event('myarc-post-closed'))",
      base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void FeedTabHelper::ListBackInView() {
  if (!active_feed_url_.has_value()) {
    return;
  }
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  if (!rfh || !rfh->IsRenderFrameLive()) {
    return;
  }
  // The viewer listens for this event; the isolated world shares the DOM.
  rfh->ExecuteJavaScriptInIsolatedWorld(
      u"document.dispatchEvent(new Event('myarc-list-in-view'))",
      base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

// static
bool FeedTabHelper::IsShowingFeed(content::WebContents* web_contents) {
  auto* helper = web_contents ? FromWebContents(web_contents) : nullptr;
  return helper && helper->active_feed_url().has_value();
}

void FeedTabHelper::RunViewerCommand(
    content::NavigationHandle& navigation_handle) {
  // Only the viewer's own buttons know this load's token, and they send
  // commands from a click. A link in the feed, or another page navigating
  // this one to a fragment, has neither.
  constexpr std::string_view kCommandPrefix = "myarc-";
  std::string_view command = navigation_handle.GetURL().ref();
  if (active_feed_token_.empty() || !navigation_handle.HasUserGesture() ||
      !base::StartsWith(command, kCommandPrefix)) {
    return;
  }
  command.remove_prefix(kCommandPrefix.size());
  if (!base::StartsWith(command, active_feed_token_) ||
      command.size() <= active_feed_token_.size() ||
      command[active_feed_token_.size()] != '-') {
    return;
  }
  command.remove_prefix(active_feed_token_.size() + 1);
  if (command == "copy-url") {
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
        .WriteText(base::UTF8ToUTF16(active_feed_url_->spec()));
    return;
  }
  if (command == "feed-back") {
    base::WeakPtr<content::WebContents> weak_contents =
        web_contents()->GetWeakPtr();
    auto go_back = [](base::WeakPtr<content::WebContents> contents) {
      if (!contents) {
        return;
      }
      content::NavigationController& nav = contents->GetController();
      const int current = nav.GetCurrentEntryIndex();
      if (current >= 2) {
        nav.GoToIndex(current - 2);
      } else if (nav.CanGoBack()) {
        nav.GoBack();
      }
    };
    if (content::RenderWidgetHostView* rwhv =
            web_contents()->GetRenderWidgetHostView()) {
      rwhv->CopyFromSurface(
          gfx::Rect(), gfx::Size(), base::Milliseconds(250),
          base::BindOnce(
              [](base::WeakPtr<content::WebContents> contents,
                 const content::CopyFromSurfaceResult& result) {
                if (!contents) {
                  return;
                }
                if (result.has_value()) {
                  myarc::AnimateCardShuffle(contents->GetNativeView(),
                                            result->bitmap,
                                            /*reverse=*/true);
                }
                content::NavigationController& nav = contents->GetController();
                const int current = nav.GetCurrentEntryIndex();
                if (current >= 2) {
                  nav.GoToIndex(current - 2);
                } else if (nav.CanGoBack()) {
                  nav.GoBack();
                }
              },
              weak_contents));
    } else {
      go_back(weak_contents);
    }
    return;
  }
  // The viewer's check button: "read:<escaped item ID>" or
  // "unread:<escaped item ID>". The ID goes to Rust as a str, so it must be
  // UTF-8.
  constexpr std::string_view kReadPrefix = "read:";
  constexpr std::string_view kUnreadPrefix = "unread:";
  const bool read = base::StartsWith(command, kReadPrefix);
  if (read || base::StartsWith(command, kUnreadPrefix)) {
    const std::string item_id = base::UnescapeBinaryURLComponent(
        command.substr(read ? kReadPrefix.size() : kUnreadPrefix.size()));
    if (base::IsStringUTF8(item_id)) {
      SetItemRead(item_id, read);
    }
    return;
  }
  // The viewer's eye button: "only-unread:1" or "only-unread:0".
  if (command == "only-unread:1" || command == "only-unread:0") {
    SetUnreadOnly(command == "only-unread:1");
    return;
  }
  // The viewer's More menu item: "mark-all-read".
  if (command == "mark-all-read") {
    if (Profile* profile = Profile::FromBrowserContext(
            web_contents()->GetBrowserContext())) {
      FeedsService::ForProfile(*profile).MarkAllRead(
          {active_feed_url_->spec()});
    }
    return;
  }
  // The viewer's More menu item: "refuse-cookies:1" or "refuse-cookies:0".
  if (command == "refuse-cookies:1" || command == "refuse-cookies:0") {
    if (Profile* profile = Profile::FromBrowserContext(
            web_contents()->GetBrowserContext())) {
      profile->GetPrefs()->SetBoolean(kRefuseCookieBannersPref,
                                      command == "refuse-cookies:1");
    }
    return;
  }
  if (g_subscribe_handler) {
    if (command == "subscribe") {
      g_subscribe_handler(web_contents(), *active_feed_url_, active_feed_title_,
                          true);
    } else if (command == "unsubscribe") {
      g_subscribe_handler(web_contents(), *active_feed_url_, active_feed_title_,
                          false);
    }
  }
}

void FeedTabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }
  if (navigation_handle->IsSameDocument()) {
    if (active_feed_url_.has_value()) {
      RunViewerCommand(*navigation_handle);
    }
    return;
  }
  if (pending_feed_url_.has_value() &&
      navigation_handle->GetURL() == *pending_feed_url_) {
    active_feed_url_ = pending_feed_url_;
    active_feed_title_ = std::move(pending_feed_title_);
    active_feed_token_ = std::move(pending_feed_token_);
    active_feed_items_ = std::move(pending_feed_items_);
    active_feed_item_ids_ = std::move(pending_feed_item_ids_);
    pending_feed_url_.reset();
    pending_feed_title_.clear();
    pending_feed_token_.clear();
    pending_feed_items_.clear();
    pending_feed_item_ids_.clear();
  } else {
    pending_feed_url_.reset();
    pending_feed_title_.clear();
    pending_feed_token_.clear();
    pending_feed_items_.clear();
    pending_feed_item_ids_.clear();
    active_feed_url_.reset();
    active_feed_title_.clear();
    active_feed_token_.clear();
    active_feed_items_.clear();
    active_feed_item_ids_.clear();
  }
  if (!discovered_feeds_.empty()) {
    discovered_feeds_.clear();
    web_contents()->NotifyNavigationStateChanged(content::INVALIDATE_TYPE_URL);
  }
  if (navigation_handle->IsServedFromBackForwardCache() &&
      !active_feed_url_.has_value()) {
    DocumentOnLoadCompletedInPrimaryMainFrame();
  }
}

void FeedTabHelper::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (active_feed_url_.has_value()) {
    return;
  }
  const GURL page_url = web_contents()->GetLastCommittedURL();
  if (!page_url.SchemeIsHTTPOrHTTPS() || IsLocalPage(page_url)) {
    return;
  }
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  if (!rfh || !rfh->IsRenderFrameLive()) {
    return;
  }
  constexpr char16_t kDiscoverFeedsScript[] =
      u"(() => {"
      u"  const out = [];"
      u"  const seen = new Set();"
      u"  const ok = new Set(['application/rss+xml','application/atom+xml',"
      u"    'application/feed+json','application/rdf+xml','text/rss+xml',"
      u"    'text/atom+xml','application/json+feed']);"
      u"  const links = document.querySelectorAll('link[rel][href]');"
      u"  for (const el of links) {"
      u"    if (out.length >= 8) break;"
      u"    const rels = (el.getAttribute('rel') || '').toLowerCase().split(/\\s+/);"
      u"    if (!rels.includes('alternate')) continue;"
      u"    const rawType = (el.getAttribute('type') || '').toLowerCase().split(';')[0].trim();"
      u"    if (!ok.has(rawType)) continue;"
      u"    const href = el.href;"
      u"    if (!href || seen.has(href)) continue;"
      u"    seen.add(href);"
      u"    out.push([href, (el.getAttribute('title') || '').trim(), rawType]);"
      u"  }"
      u"  if (out.length === 0) {"
      u"    const feedRe = /(?:\\/(?:rss|feed|atom|index)\\.xml|\\/feed\\.json|\\/(?:rss|feed|atom)\\/?)$/i;"
      u"    for (const a of document.querySelectorAll('a[href]')) {"
      u"      if (out.length >= 8) break;"
      u"      const href = a.href;"
      u"      if (!href || seen.has(href)) continue;"
      u"      let parsed;"
      u"      try { parsed = new URL(href); } catch { continue; }"
      u"      if (parsed.origin !== window.location.origin) continue;"
      u"      if (!feedRe.test(parsed.pathname)) continue;"
      u"      seen.add(href);"
      u"      const p = parsed.pathname.toLowerCase();"
      u"      const t = p.includes('atom') ? 'application/atom+xml' : (p.endsWith('.json') ? 'application/feed+json' : 'application/rss+xml');"
      u"      out.push([href, (a.textContent || '').trim(), t]);"
      u"    }"
      u"  }"
      u"  return out;"
      u"})()";
  rfh->ExecuteJavaScriptInIsolatedWorld(
      kDiscoverFeedsScript,
      base::BindOnce(&FeedTabHelper::OnFeedsDiscovered,
                     weak_factory_.GetWeakPtr(), page_url),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void FeedTabHelper::OnFeedsDiscovered(const GURL& page_url,
                                      base::Value result) {
  if (active_feed_url_.has_value() ||
      web_contents()->GetLastCommittedURL() != page_url ||
      !result.is_list()) {
    return;
  }
  std::vector<DiscoveredFeed> feeds;
  for (const base::Value& entry : result.GetList()) {
    if (!entry.is_list()) {
      continue;
    }
    const auto& pair = entry.GetList();
    if (pair.size() < 3 || !pair[0].is_string() || !pair[1].is_string() ||
        !pair[2].is_string()) {
      continue;
    }
    GURL feed_url(pair[0].GetString());
    if (!feed_url.is_valid() || !feed_url.SchemeIsHTTPOrHTTPS() ||
        IsLocalPage(feed_url)) {
      continue;
    }
    DiscoveredFeed item;
    item.url = std::move(feed_url);
    base::TruncateUTF8ToByteSize(
        pair[1].GetString(), foundation::feed_max_title_bytes(), &item.title);
    item.mime_type = pair[2].GetString();
    feeds.push_back(std::move(item));
    if (feeds.size() >= 8) {
      break;
    }
  }
  if (feeds.empty() && discovered_feeds_.empty()) {
    return;
  }
  discovered_feeds_ = std::move(feeds);
  web_contents()->NotifyNavigationStateChanged(content::INVALIDATE_TYPE_URL);
}

const std::vector<DiscoveredFeed>& GetDiscoveredFeeds(
    content::WebContents* web_contents) {
  static const base::NoDestructor<std::vector<DiscoveredFeed>> kEmpty;
  if (!web_contents) {
    return *kEmpty;
  }
  FeedTabHelper* helper = FeedTabHelper::FromWebContents(web_contents);
  return helper ? helper->discovered_feeds() : *kEmpty;
}

bool HasSubscribedDiscoveredFeed(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  const auto& feeds = GetDiscoveredFeeds(web_contents);
  if (feeds.empty()) {
    return false;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return false;
  }
  FeedsService& service = FeedsService::ForProfile(*profile);
  for (const auto& feed : feeds) {
    if (service.IsSubscribed(feed.url.spec())) {
      return true;
    }
  }
  return false;
}

bool HasUnreadSubscribedDiscoveredFeed(content::WebContents* web_contents) {
  Profile* profile =
      web_contents
          ? Profile::FromBrowserContext(web_contents->GetBrowserContext())
          : nullptr;
  if (!profile) {
    return false;
  }
  FeedsService& service = FeedsService::ForProfile(*profile);
  for (const auto& feed : GetDiscoveredFeeds(web_contents)) {
    if (service.UnreadCount(feed.url.spec()) > 0) {
      return true;
    }
  }
  return false;
}

void TriggerFeedSubscribe(content::WebContents* contents,
                          const GURL& feed_url,
                          const std::string& title,
                          bool subscribe) {
  if (g_subscribe_handler && contents) {
    g_subscribe_handler(contents, feed_url, title, subscribe);
  }
}

std::unique_ptr<blink::URLLoaderThrottle> MaybeCreateFeedViewerThrottle(
    const network::ResourceRequest& request,
    const base::RepeatingCallback<content::WebContents*()>& wc_getter) {
  if (request.destination != network::mojom::RequestDestination::kDocument ||
      !request.url.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }
  return std::make_unique<FeedViewerURLLoaderThrottle>(wc_getter);
}

namespace {

constexpr base::TimeDelta kCachedFeedRefreshAge = base::Seconds(60);

class CachedFeedURLLoaderRequestInterceptor final
    : public content::URLLoaderRequestInterceptor {
 public:
  explicit CachedFeedURLLoaderRequestInterceptor(
      content::FrameTreeNodeId frame_tree_node_id)
      : frame_tree_node_id_(frame_tree_node_id) {}

  ~CachedFeedURLLoaderRequestInterceptor() override = default;

  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      content::BrowserContext* browser_context,
      LoaderCallback callback) override {
    if (tentative_resource_request.destination !=
            network::mojom::RequestDestination::kDocument ||
        tentative_resource_request.method != "GET" ||
        !tentative_resource_request.url.SchemeIsHTTPOrHTTPS() ||
        (tentative_resource_request.load_flags & net::LOAD_BYPASS_CACHE)) {
      std::move(callback).Run({});
      return;
    }
    Profile* profile = Profile::FromBrowserContext(browser_context);
    if (!profile) {
      std::move(callback).Run({});
      return;
    }
    FeedsService& feeds_service = FeedsService::ForProfile(*profile);
    if (feeds_service.IsEphemeral()) {
      std::move(callback).Run({});
      return;
    }
    const std::string url_spec = tentative_resource_request.url.spec();
    const FeedsService::CachedFeed* cached =
        feeds_service.GetCachedFeed(url_spec);
    if (!cached || cached->body.empty()) {
      std::move(callback).Run({});
      return;
    }

    const bool refuse_cookie_banners =
        profile->GetPrefs()->GetBoolean(kRefuseCookieBannersPref);
    const auto bytes = base::as_byte_span(cached->body);
    foundation::FeedFetchRecord record =
        feeds_service.RecordFetch(url_spec, bytes);
    std::vector<std::pair<GURL, std::string>> feed_items;
    std::vector<std::string> feed_item_ids;
    for (size_t i = 0; record.ok && i < record.item_ids.size(); ++i) {
      const std::string id(record.item_ids[i]);
      feed_item_ids.push_back(id);
      if (i < record.item_links.size()) {
        const GURL link(std::string(record.item_links[i]));
        if (link.SchemeIsHTTPOrHTTPS()) {
          feed_items.emplace_back(link, id);
        }
      }
    }

    const std::string command_token =
        base::HexEncodeLower(crypto::RandBytesAsArray<16>());
    rust::Slice<const uint8_t> slice(bytes.data(), bytes.size());
    foundation::FeedRenderResult result = foundation::render_feed_viewer(
        cached->mime_type, url_spec, slice, /*show_subscribe=*/true,
        /*is_subscribed=*/true, record.read_ids, record.unread_only,
        command_token, refuse_cookie_banners);
    if (!result.ok) {
      std::move(callback).Run({});
      return;
    }

    // Quietly refresh stale cached feeds in the background without blocking.
    if (base::TimeTicks::Now() - cached->fetched_at > kCachedFeedRefreshAge) {
      feeds_service.RefreshFeed(url_spec);
    }

    std::string html(result.html);
    std::string title(result.title);
    const GURL feed_url = tentative_resource_request.url;
    if (content::WebContents* wc =
            content::WebContents::FromFrameTreeNodeId(frame_tree_node_id_)) {
      if (auto* helper = FeedTabHelper::FromWebContents(wc)) {
        helper->SetPendingFeedItems(std::move(feed_items),
                                    std::move(feed_item_ids));
        helper->PreparePendingFeedTransition(feed_url, std::move(title),
                                             command_token, base::DoNothing(),
                                             /*animate_transition=*/false);
      }
    }

    std::move(callback).Run(base::BindOnce(
        [](GURL url, std::string payload,
           const network::ResourceRequest&,
           mojo::PendingReceiver<network::mojom::URLLoader>,
           mojo::PendingRemote<network::mojom::URLLoaderClient> client_remote) {
          mojo::Remote<network::mojom::URLLoaderClient> client(
              std::move(client_remote));
          auto head = network::mojom::URLResponseHead::New();
          head->mime_type = "text/html";
          head->charset = "utf-8";
          head->content_length = static_cast<int64_t>(payload.size());
          head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
              "HTTP/1.1 200 OK");
          head->headers->AddHeader("Content-Type", "text/html; charset=utf-8");
          head->headers->AddHeader("Content-Security-Policy", kFeedViewerCsp);
          head->parsed_headers = network::mojom::ParsedHeaders::New();
          head->parsed_headers->content_security_policy =
              network::ParseContentSecurityPolicies(
                  kFeedViewerCsp,
                  network::mojom::ContentSecurityPolicyType::kEnforce,
                  network::mojom::ContentSecurityPolicySource::kHTTP, url);

          mojo::ScopedDataPipeProducerHandle producer_handle;
          mojo::ScopedDataPipeConsumerHandle consumer_handle;
          if (mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle) !=
              MOJO_RESULT_OK) {
            client->OnComplete(
                network::URLLoaderCompletionStatus(net::ERR_INSUFFICIENT_RESOURCES));
            return;
          }
          client->OnReceiveResponse(std::move(head), std::move(consumer_handle),
                                    std::nullopt);
          network::URLLoaderCompletionStatus status(net::OK);
          status.decoded_body_length = base::ByteSize(payload.size());
          auto producer = std::make_unique<mojo::DataPipeProducer>(
              std::move(producer_handle));
          auto* producer_ptr = producer.get();
          auto data_source = std::make_unique<mojo::StringDataSource>(
              base::span(payload),
              mojo::StringDataSource::AsyncWritingMode::
                  STRING_MAY_BE_INVALIDATED_BEFORE_COMPLETION);
          producer_ptr->Write(
              std::move(data_source),
              base::BindOnce(
                  [](std::unique_ptr<mojo::DataPipeProducer> producer,
                     mojo::Remote<network::mojom::URLLoaderClient> client,
                     network::URLLoaderCompletionStatus completion,
                     MojoResult) {
                    producer.reset();
                    if (client.is_bound()) {
                      client->OnComplete(completion);
                    }
                  },
                  std::move(producer), std::move(client), status));
        },
        feed_url, std::move(html)));
  }

 private:
  content::FrameTreeNodeId frame_tree_node_id_;
};

}  // namespace

std::unique_ptr<content::URLLoaderRequestInterceptor>
MaybeCreateCachedFeedInterceptor(content::FrameTreeNodeId frame_tree_node_id) {
  return std::make_unique<CachedFeedURLLoaderRequestInterceptor>(
      frame_tree_node_id);
}

void SetFeedOpenInSplitHandler(FeedOpenInSplitHandler handler) {
  g_open_in_split_handler = handler;
}

void SetFeedSubscribeHandler(FeedSubscribeHandler handler) {
  g_subscribe_handler = handler;
}

void MaybeAddFeedSplitThrottle(content::NavigationThrottleRegistry& registry) {
  if (!g_open_in_split_handler) {
    return;
  }
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame()) {
    return;
  }
  if (!FeedTabHelper::IsShowingFeed(handle.GetWebContents())) {
    return;
  }
  registry.AddThrottle(std::make_unique<FeedSplitNavigationThrottle>(registry));
}

}  // namespace myarc
