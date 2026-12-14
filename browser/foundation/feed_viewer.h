#ifndef MYARC_FEED_VIEWER_H_
#define MYARC_FEED_VIEWER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/gurl.h"

namespace blink {
class URLLoaderThrottle;
}  // namespace blink

namespace content {
class NavigationHandle;
class NavigationThrottleRegistry;
class URLLoaderRequestInterceptor;
class WebContents;
}  // namespace content

namespace network {
struct ResourceRequest;
}  // namespace network

namespace myarc {

struct DiscoveredFeed {
  GURL url;
  std::string title;
  std::string mime_type;
};

// Tracks whether a tab is currently displaying the built-in myArc Feed Viewer
// so user-initiated article clicks open in Split View beside the feed, and
// discovers advertised RSS/Atom/JSON Feeds on normal web pages.
class FeedTabHelper final : public content::WebContentsObserver,
                            public content::WebContentsUserData<FeedTabHelper> {
 public:
  ~FeedTabHelper() override;

  // Records that the next committing navigation to `url` was rendered by the
  // built-in feed viewer. When `animate_transition` is true, snapshots the
  // outgoing page (if any) before the feed commits, starts the X-axis slide
  // transition, and invokes `on_ready`.
  // `command_token` is the secret the viewer puts in its command fragments.
  void PreparePendingFeedTransition(const GURL& url,
                                    std::string title,
                                    std::string command_token,
                                    base::OnceClosure on_ready,
                                    bool animate_transition = true);

  // Returns the active feed URL if the currently committed primary main-frame
  // document is a rendered myArc Feed Viewer page.
  const std::optional<GURL>& active_feed_url() const {
    return active_feed_url_;
  }
  const std::string& active_feed_title() const { return active_feed_title_; }
  const std::vector<DiscoveredFeed>& discovered_feeds() const {
    return discovered_feeds_;
  }

  // The link and ID of each item of the feed about to commit, recorded when
  // it is a subscription, so opening an item marks it read, plus all rendered
  // item IDs (including items without HTTP(S) links) for change detection.
  void SetPendingFeedItems(std::vector<std::pair<GURL, std::string>> items,
                           std::vector<std::string> all_item_ids);
  // Marks the item linking to `article_url` in the active feed read.
  void MarkArticleRead(const GURL& article_url);
  // Marks the item with `item_id` in the active feed read or unread, for the
  // viewer's check button.
  void SetItemRead(std::string_view item_id, bool read);
  // Remembers whether the viewer lists only the active feed's unread items.
  void SetUnreadOnly(bool unread_only);
  // Tells an unread-only list it is back in view, such as after the pane
  // of the post opened beside it closed, so posts read meanwhile leave it.
  void ListBackInView();
  // Tells the list the pane of the post beside it closed, so that post no
  // longer holds its card in an unread-only list.
  void PostPaneClosed();
  // Opening a post beside the feed hides and shows the feed for a moment;
  // call this first so that doesn't count as the list coming back into view.
  void KeepListInView();

  static bool IsShowingFeed(content::WebContents* web_contents);

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void OnVisibilityChanged(content::Visibility visibility) override;

 private:
  friend class content::WebContentsUserData<FeedTabHelper>;

  explicit FeedTabHelper(content::WebContents* web_contents);
  void OnFeedsDiscovered(const GURL& page_url, base::Value result);
  // Runs a "myarc-<token>-<command>" fragment the viewer's own buttons sent.
  void RunViewerCommand(content::NavigationHandle& navigation_handle);
  // Whether the last background fetch of the active feed found a post this
  // page didn't render.
  bool HasPostsNotShown() const;
  void OnFeedsUnreadChanged();

  bool keep_in_view_ = false;
  std::optional<GURL> pending_feed_url_;
  std::string pending_feed_title_;
  std::string pending_feed_token_;
  std::optional<GURL> active_feed_url_;
  std::string active_feed_title_;
  std::string active_feed_token_;
  std::vector<std::pair<GURL, std::string>> pending_feed_items_;
  std::vector<std::pair<GURL, std::string>> active_feed_items_;
  std::vector<std::string> pending_feed_item_ids_;
  std::vector<std::string> active_feed_item_ids_;
  std::vector<DiscoveredFeed> discovered_feeds_;
  base::CallbackListSubscription unread_subscription_;
  base::WeakPtrFactory<FeedTabHelper> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// Returns feeds advertised via <link rel="alternate"> on `web_contents`.
const std::vector<DiscoveredFeed>& GetDiscoveredFeeds(
    content::WebContents* web_contents);

// Returns true if `web_contents` advertises at least one feed that the active
// Profile is already subscribed to.
bool HasSubscribedDiscoveredFeed(content::WebContents* web_contents);

// Returns true if a subscribed feed advertised by `web_contents` has unread
// items.
bool HasUnreadSubscribedDiscoveredFeed(content::WebContents* web_contents);

// Invokes the registered subscribe handler (persists subscription + updates
// the current Space's "Feeds" folder).
void TriggerFeedSubscribe(content::WebContents* contents,
                          const GURL& feed_url,
                          const std::string& title,
                          bool subscribe);

// Creates a URLLoaderThrottle that intercepts top-level RSS, Atom, and JSON
// Feed responses and renders them into the themed myArc Feed Viewer HTML.
std::unique_ptr<blink::URLLoaderThrottle> MaybeCreateFeedViewerThrottle(
    const network::ResourceRequest& request,
    const base::RepeatingCallback<content::WebContents*()>& wc_getter);

// Creates a URLLoaderRequestInterceptor that serves subscribed feeds instantly
// from FeedsService's in-memory cache (skipping the network round-trip unless
// the user explicitly reloads with LOAD_BYPASS_CACHE) and refreshes stale
// entries in the background.
std::unique_ptr<content::URLLoaderRequestInterceptor>
MaybeCreateCachedFeedInterceptor(content::FrameTreeNodeId frame_tree_node_id);

// Callback registered by BrowserWorkspaceAdapter/BrowserView to open an
// article clicked inside the Feed Viewer in Split View beside the feed tab.
using FeedOpenInSplitHandler = void (*)(content::WebContents* feed_contents,
                                        const GURL& article_url);
void SetFeedOpenInSplitHandler(FeedOpenInSplitHandler handler);

// Callback registered to persist a subscription and file it in the Space's
// "Feeds" folder when the user clicks Subscribe / Subscribed in the viewer.
using FeedSubscribeHandler = void (*)(content::WebContents* feed_contents,
                                      const GURL& feed_url,
                                      const std::string& title,
                                      bool subscribe);
void SetFeedSubscribeHandler(FeedSubscribeHandler handler);

// Adds a NavigationThrottle that routes user-initiated article clicks inside
// the Feed Viewer to Split View via the registered handler.
void MaybeAddFeedSplitThrottle(content::NavigationThrottleRegistry& registry);

}  // namespace myarc

#endif  // MYARC_FEED_VIEWER_H_
