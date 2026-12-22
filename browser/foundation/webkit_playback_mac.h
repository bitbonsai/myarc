#ifndef MYARC_WEBKIT_PLAYBACK_MAC_H_
#define MYARC_WEBKIT_PLAYBACK_MAC_H_

#include <cstdint>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

namespace content {
class WebContents;
}  // namespace content

namespace views {
class NativeViewHost;
class WebView;
}  // namespace views

namespace myarc {

// Plays a page that needs FairPlay DRM with macOS WebKit, inside the tab's
// own pane, instead of sending the user to Safari.

// Whether the tab may use WebKit playback: an http(s) page with a
// registrable domain, not in the Agent Profile and not shared with an agent.
bool CanUseWebKitPlayback(content::WebContents* web_contents);

// Shows the tab's current page in WebKit, after copying the site's cookies
// from this Profile into this Profile's own WebKit store. Returns false when
// the tab isn't eligible.
bool StartWebKitPlayback(content::WebContents* web_contents);

// Returns the tab to its Chromium page.
void StopWebKitPlayback(content::WebContents* web_contents);

bool IsWebKitPlaybackActive(content::WebContents* web_contents);

// Whether the user left WebKit playback on this tab while it still shows the
// same site, so it shouldn't start again by itself.
bool WasWebKitPlaybackDismissed(content::WebContents* web_contents);

// One per page pane. Shows the WebKit view of the pane's current tab, if it
// has one, over the pane's web contents with the same bounds and corners.
class WebKitPlaybackHost : public views::View, public views::ViewObserver {
  METADATA_HEADER(WebKitPlaybackHost, views::View)

 public:
  explicit WebKitPlaybackHost(views::WebView* web_view);
  WebKitPlaybackHost(const WebKitPlaybackHost&) = delete;
  WebKitPlaybackHost& operator=(const WebKitPlaybackHost&) = delete;
  ~WebKitPlaybackHost() override;

  void SetCornerRadii(const gfx::RoundedCornersF& radii);

  // Attaches or detaches the WebKit view to match the pane's current tab.
  void Sync();
  static void SyncAll();
  // Detaches the session identified by `session_id` from whichever pane
  // shows it.
  static void DetachEverywhere(uintptr_t session_id);

  // views::View:
  void AddedToWidget() override;
  void Layout(PassKey) override;

 private:
  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  void OnWebContentsChanged(views::WebView* web_view);
  void Detach();
  void FollowWebView();

  raw_ptr<views::WebView> web_view_ = nullptr;
  raw_ptr<views::NativeViewHost> host_ = nullptr;
  // Identity of the attached session; never dereferenced.
  uintptr_t attached_id_ = 0;
  gfx::RoundedCornersF radii_;
  base::CallbackListSubscription attached_subscription_;
  base::CallbackListSubscription detached_subscription_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

}  // namespace myarc

#endif  // MYARC_WEBKIT_PLAYBACK_MAC_H_
