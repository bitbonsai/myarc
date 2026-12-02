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
// banner for 10 seconds before it stops. A banner of none of these gets a
// labelled Reject, or else its preferences open, every optional toggle goes
// off and the choice saves. That saves only in preferences this opened, once
// no toggle is left on, so a misread page is left alone rather than accepted.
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
  const clickable = (el) => el && !done.has(el) && !el.disabled && visible(el)
  const click = (el) => {
    done.add(el)
    el.click()
  }

  // Banners of no known consent manager. A control counts only inside an
  // element of under 4,000 characters that talks about cookies or consent.
  const known = '#onetrust-banner-sdk, #didomi-host, #CybotCookiebotDialog, ' +
    '#usercentrics-root, #usercentrics-cmp-ui, #qc-cmp2-ui, #truste-consent-track'
  const rejectLabel = /^(reject|decline|deny|refuse)( all)?( cookies)?$|^(only|use only) (the )?(necessary|essential|required)( cookies)?$|^(necessary|essential|required)( cookies)? only$|^continue without (accepting|agreeing)$/i
  const manageLabel = /^(manage|customi[sz]e|change|adjust|set)( my| your)?( cookie| privacy)? (preferences|settings|options|choices)$|^(cookie|privacy) (preferences|settings)$/i
  const saveLabel = /^(save|confirm|apply|submit)( (and|&) (close|exit|continue))?( my)?( cookie)?( (preferences|settings|choices|selection))?( (and|&) (close|exit))?$/i
  const cookieUi = (el) => {
    for (let node = el.parentElement, depth = 0; node && depth < 8;
         node = node.parentElement, ++depth) {
      const text = node.textContent || ''
      if (text.length > 4000) return null
      if (/cookie|consent/i.test(text)) return node
    }
    return null
  }
  // Some banners open their preferences from a label for a hidden checkbox.
  const controls = () =>
    [...document.querySelectorAll('button, [role="button"], a, label, input[type="button"], input[type="submit"]')]
      .filter((el) => visible(el) && !el.disabled)
  const text = (el) => (el.value || label(el)).replace(/\s+/g, ' ')
  const findControl = (pattern) =>
    controls().find((el) => pattern.test(text(el)) && cookieUi(el))
  // Toggles left on, except the checkbox that keeps the preferences open
  // and the essential cookies', which can't go off even when not disabled.
  let opener = null
  const essential = (toggle) => {
    for (let node = toggle.parentElement; node; node = node.parentElement) {
      const text = node.textContent || ''
      if (text.length > 600) return false
      if (/[a-z]{4}/i.test(text)) {
        return /essential|necessary|required|strictly/i.test(text)
      }
    }
    return false
  }
  const optionalToggles = (root) =>
    [...root.querySelectorAll(
      'input[type="checkbox"]:checked:not(:disabled), ' +
      '[role="switch"][aria-checked="true"]:not([aria-disabled="true"])')]
      .filter((toggle) => toggle !== opener && !essential(toggle))
  let opened = false
  const fallback = () => {
    if (q(known)) return
    const reject = findControl(rejectLabel)
    if (reject) {
      if (clickable(reject)) click(reject)
      return
    }
    const save = opened && findControl(saveLabel)
    if (save) {
      const root = cookieUi(save)
      const on = optionalToggles(root)
      // Turn them off now; the next sweep saves once none is left on.
      if (on.length) {
        on.forEach((toggle) => toggle.click())
        return
      }
      if (clickable(save)) click(save)
      return
    }
    const manage = !opened && findControl(manageLabel)
    if (manage && clickable(manage)) {
      opened = true
      opener = manage.control || null
      click(manage)
    }
  }

  const sweep = () => {
    for (const find of finders) {
      const el = find()
      if (clickable(el)) click(el)
    }
    fallback()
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
