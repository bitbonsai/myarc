#include "myarc/feed_cookie_refuser.h"

#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "myarc/feed_prefs.h"

namespace myarc {
namespace {

// Runs in an isolated world, so it can't see or change the page's own
// scripts. It clicks the Reject button of OneTrust, Didomi, Cookiebot,
// Usercentrics, Quantcast, TrustArc and Sourcepoint, and watches for a late
// banner for 10 seconds before it stops.
constexpr char kRefuseScript[] = R"MYARC_JS((() => {
  // Clicks the Reject button of the common consent managers, then stops.
  // It reads the page only to find buttons and calls no page globals.
  const q = (selector, root = document) => root.querySelector(selector)
  const label = (el) => (el.textContent || '').trim()
  const byLabel = (root, pattern) =>
    [...root.querySelectorAll('button')].find((b) => pattern.test(label(b)))
  const finders = [
    // OneTrust: the banner's button, else the preference center's.
    () => q('#onetrust-reject-all-handler'),
    () => q('.ot-pc-refuse-all-handler'),
    // Didomi
    () => q('#didomi-notice-disagree-button') || q('.didomi-continue-without-agreeing'),
    // Cookiebot
    () => q('#CybotCookiebotDialogBodyButtonDecline') ||
      q('#CybotCookiebotDialogBodyLevelButtonLevelOptinDeclineAll'),
    // Usercentrics draws inside an open shadow root.
    () => {
      for (const host of [q('#usercentrics-root'), q('#usercentrics-cmp-ui')]) {
        const root = host && host.shadowRoot
        const deny = root && (q('[data-testid="uc-deny-all-button"]', root) || q('#deny', root))
        if (deny) return deny
      }
    },
    // Quantcast Choice: Reject on the first layer, else open More options,
    // where Reject all shows. "Reject and Pay" is a subscription, not a refusal.
    () => {
      const ui = q('#qc-cmp2-ui')
      return ui && byLabel(ui, /^(disagree|reject all|reject|decline)(?!.*pay)/i)
    },
    () => {
      const ui = q('#qc-cmp2-ui')
      return ui && !byLabel(ui, /^(disagree|reject|decline)/i) && byLabel(ui, /^more options/i)
    },
    // TrustArc
    () => q('#truste-consent-required'),
    // Sourcepoint draws its banner in an iframe; this runs in that frame too.
    () => q('button.sp_choice_type_REJECT_ALL') || q('button.sp_choice_type_13') ||
      q('button[title="Reject All"]') || q('button[title="Reject"]') ||
      q('button[title="Decline"]'),
    // OneTrust banners with no Reject on the first layer: open the preference
    // center, where the finder above picks up Reject all.
    () => !q('#onetrust-reject-all-handler') && q('#onetrust-banner-sdk') &&
      q('#onetrust-pc-btn-handler'),
  ]
  const done = new WeakSet()
  const visible = (el) => el.getClientRects().length > 0
  const sweep = () => {
    for (const find of finders) {
      const el = find()
      if (el && !done.has(el) && !el.disabled && visible(el)) {
        done.add(el)
        el.click()
      }
    }
  }
  let queued = false
  const observer = new MutationObserver(() => {
    if (queued) return
    queued = true
    requestAnimationFrame(() => {
      queued = false
      sweep()
    })
  })
  observer.observe(document, {
    childList: true,
    subtree: true,
    attributes: true,
    attributeFilter: ['class', 'style', 'hidden'],
  })
  sweep()
  // The observer can't see inside a shadow root, which Usercentrics draws its
  // banner in, so a timer sweeps too.
  const timer = setInterval(sweep, 300)
  setTimeout(() => {
    observer.disconnect()
    clearInterval(timer)
  }, 10000)
})()
)MYARC_JS";

class FeedCookieRefuser final
    : public content::WebContentsObserver,
      public content::WebContentsUserData<FeedCookieRefuser> {
 public:
  ~FeedCookieRefuser() override = default;

  // Every frame: Sourcepoint draws its banner in an iframe.
  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->HasCommitted() || handle->IsSameDocument() ||
        handle->IsErrorPage() || !handle->GetURL().SchemeIsHTTPOrHTTPS()) {
      return;
    }
    Profile* profile =
        Profile::FromBrowserContext(web_contents()->GetBrowserContext());
    if (!profile || !profile->GetPrefs()->GetBoolean(kRefuseCookieBannersPref)) {
      return;
    }
    if (content::RenderFrameHost* rfh = handle->GetRenderFrameHost()) {
      rfh->ExecuteJavaScriptInIsolatedWorld(
          base::UTF8ToUTF16(std::string_view(kRefuseScript)),
          base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
    }
  }

 private:
  friend class content::WebContentsUserData<FeedCookieRefuser>;

  explicit FeedCookieRefuser(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents),
        content::WebContentsUserData<FeedCookieRefuser>(*web_contents) {}

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(FeedCookieRefuser);

}  // namespace

void AttachFeedCookieRefuser(content::WebContents* web_contents) {
  if (web_contents) {
    FeedCookieRefuser::CreateForWebContents(web_contents);
  }
}

}  // namespace myarc
