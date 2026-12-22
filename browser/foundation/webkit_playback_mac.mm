#include "myarc/webkit_playback_mac.h"

#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/sys_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/single_thread_task_runner.h"
#include "base/uuid.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "myarc/agent_profile.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/webkit_playback_prefs.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_constants.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

namespace myarc {
class WebKitPlaybackSession;
}  // namespace myarc

@interface MyarcWebKitPlaybackDelegate
    : NSObject <WKNavigationDelegate, WKUIDelegate>
- (instancetype)initWithSession:
    (base::WeakPtr<myarc::WebKitPlaybackSession>)session;
- (void)backToMyarc:(id)sender;
@end

namespace myarc {
namespace {

std::set<WebKitPlaybackHost*>& Hosts() {
  static base::NoDestructor<std::set<WebKitPlaybackHost*>> hosts;
  return *hosts;
}

// The site a user left WebKit playback on, per tab.
const char kDismissedKey[] = "myarc_webkit_playback_dismissed";

struct DismissedSite : public base::SupportsUserData::Data {
  explicit DismissedSite(std::string site) : site(std::move(site)) {}
  std::string site;
};

bool IsHttpScheme(NSURL* url) {
  NSString* scheme = url.scheme.lowercaseString;
  return [scheme isEqualToString:@"https"] || [scheme isEqualToString:@"http"];
}

// This Profile's own WebKit store: persistent per Profile on macOS 14+, never
// Safari's default store, and never written to disk for off-the-record
// Profiles.
WKWebsiteDataStore* DataStoreFor(Profile& profile) {
  if (profile.IsOffTheRecord()) {
    return [WKWebsiteDataStore nonPersistentDataStore];
  }
  if (@available(macOS 14.0, *)) {
    PrefService* prefs = profile.GetPrefs();
    base::Uuid uuid = base::Uuid::ParseLowercase(
        prefs->GetString(kWebKitPlaybackStoreIdPref));
    if (!uuid.is_valid()) {
      uuid = base::Uuid::GenerateRandomV4();
      prefs->SetString(kWebKitPlaybackStoreIdPref, uuid.AsLowercaseString());
    }
    NSUUID* identifier = [[NSUUID alloc]
        initWithUUIDString:base::SysUTF8ToNSString(uuid.AsLowercaseString())];
    if (identifier) {
      return [WKWebsiteDataStore dataStoreForIdentifier:identifier];
    }
  }
  return [WKWebsiteDataStore nonPersistentDataStore];
}

// Streaming sites check for Safari's token before offering FairPlay, so
// WebKit names itself as the installed Safari does.
NSString* ApplicationNameForUserAgent() {
  NSBundle* safari = [NSBundle bundleWithPath:@"/Applications/Safari.app"];
  NSString* version =
      [safari objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
  if (!version.length) {
    return @"myArc";
  }
  return [NSString stringWithFormat:@"Version/%@ Safari/605.1.15", version];
}

NSHTTPCookie* ToNSCookie(const net::CanonicalCookie& cookie) {
  NSMutableDictionary* properties = [NSMutableDictionary dictionary];
  properties[NSHTTPCookieName] = base::SysUTF8ToNSString(cookie.Name());
  properties[NSHTTPCookieValue] = base::SysUTF8ToNSString(cookie.Value());
  // A domain without a leading dot is host-only, as in Chromium.
  properties[NSHTTPCookieDomain] = base::SysUTF8ToNSString(cookie.Domain());
  properties[NSHTTPCookiePath] =
      base::SysUTF8ToNSString(cookie.Path().empty() ? "/" : cookie.Path());
  if (cookie.SecureAttribute()) {
    properties[NSHTTPCookieSecure] = @"TRUE";
  }
  if (cookie.IsHttpOnly()) {
    // NSHTTPCookie reads this key for isHTTPOnly; there is no constant.
    properties[@"HttpOnly"] = @"TRUE";
  }
  if (cookie.IsPersistent()) {
    properties[NSHTTPCookieExpires] =
        [NSDate dateWithTimeIntervalSince1970:cookie.ExpiryDate()
                                                  .InSecondsFSinceUnixEpoch()];
  } else {
    properties[NSHTTPCookieDiscard] = @"TRUE";
  }
  switch (cookie.SameSite()) {
    case net::CookieSameSite::STRICT_MODE:
      properties[NSHTTPCookieSameSitePolicy] = NSHTTPCookieSameSiteStrict;
      break;
    case net::CookieSameSite::LAX_MODE:
      properties[NSHTTPCookieSameSitePolicy] = NSHTTPCookieSameSiteLax;
      break;
    default:
      break;
  }
  return [NSHTTPCookie cookieWithProperties:properties];
}

}  // namespace

class WebKitPlaybackSession
    : public content::WebContentsObserver,
      public content::WebContentsUserData<WebKitPlaybackSession> {
 public:
  WebKitPlaybackSession(const WebKitPlaybackSession&) = delete;
  WebKitPlaybackSession& operator=(const WebKitPlaybackSession&) = delete;
  ~WebKitPlaybackSession() override { Teardown(); }

  NSView* container() const { return container_; }
  bool ending() const { return ending_; }
  uintptr_t id() const { return reinterpret_cast<uintptr_t>(this); }

  bool AllowsHost(const std::string& host) const {
    return HostInDomains(host, domains_);
  }

  void Start() {
    content::WebContents* contents = web_contents();
    was_muted_ = contents->IsAudioMuted();
    contents->SetAudioMuted(true);
    Profile* profile =
        Profile::FromBrowserContext(contents->GetBrowserContext());
    network::mojom::CookieManager* cookies =
        profile->GetDefaultStoragePartition()
            ->GetCookieManagerForBrowserProcess();
    if (!cookies) {
      Load();
      return;
    }
    cookies->GetAllCookies(base::BindOnce(&WebKitPlaybackSession::OnCookies,
                                          weak_factory_.GetWeakPtr()));
  }

  // Ends the session and shows the tab's Chromium page again. When the user
  // asked for it, the session doesn't restart by itself on this site.
  void End(bool by_user = false) {
    if (ending_) {
      return;
    }
    ending_ = true;
    if (web_contents()) {
      web_contents()->SetAudioMuted(was_muted_);
      if (by_user) {
        web_contents()->SetUserData(kDismissedKey,
                                    std::make_unique<DismissedSite>(site_));
      }
    }
    Teardown();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<content::WebContents> contents) {
                         if (contents) {
                           contents->RemoveUserData(UserDataKey());
                         }
                         WebKitPlaybackHost::SyncAll();
                       },
                       web_contents()->GetWeakPtr()));
  }

  void OpenInTab(const GURL& url) {
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || !web_contents()) {
      return;
    }
    tabs::TabInterface* tab =
        tabs::TabInterface::MaybeGetFromContents(web_contents());
    BrowserWindowInterface* browser =
        tab ? tab->GetBrowserWindowInterface() : nullptr;
    if (!browser) {
      return;
    }
    NavigateParams params(browser, url, ui::PAGE_TRANSITION_LINK);
    params.disposition = WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }

 private:
  friend class content::WebContentsUserData<WebKitPlaybackSession>;

  WebKitPlaybackSession(content::WebContents* contents,
                        GURL url,
                        std::string site)
      : content::WebContentsObserver(contents),
        content::WebContentsUserData<WebKitPlaybackSession>(*contents),
        url_(std::move(url)),
        site_(std::move(site)),
        domains_(WebKitPlaybackDomains(site_)) {
    Profile* profile =
        Profile::FromBrowserContext(contents->GetBrowserContext());
    WKWebViewConfiguration* config = [[WKWebViewConfiguration alloc] init];
    config.websiteDataStore = DataStoreFor(*profile);
    config.applicationNameForUserAgent = ApplicationNameForUserAgent();
    config.mediaTypesRequiringUserActionForPlayback =
        WKAudiovisualMediaTypeNone;
    config.preferences.elementFullscreenEnabled = YES;

    delegate_ = [[MyarcWebKitPlaybackDelegate alloc]
        initWithSession:weak_factory_.GetWeakPtr()];
    container_ = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 600)];
    container_.wantsLayer = YES;
    web_view_ = [[WKWebView alloc] initWithFrame:container_.bounds
                                   configuration:config];
    web_view_.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    web_view_.navigationDelegate = delegate_;
    web_view_.UIDelegate = delegate_;
    [container_ addSubview:web_view_];

    NSButton* back = [NSButton buttonWithTitle:@"Back to myArc"
                                        target:delegate_
                                        action:@selector(backToMyarc:)];
    back.bezelStyle = NSBezelStyleRounded;
    back.controlSize = NSControlSizeSmall;
    back.toolTip = @"Show this page in myArc again";
    back.translatesAutoresizingMaskIntoConstraints = NO;
    [container_ addSubview:back];
    [NSLayoutConstraint activateConstraints:@[
      [back.topAnchor constraintEqualToAnchor:container_.topAnchor constant:10],
      [back.trailingAnchor constraintEqualToAnchor:container_.trailingAnchor
                                          constant:-10],
    ]];
  }

  void OnCookies(const net::CookieList& cookies) {
    if (ending_ || !web_view_) {
      return;
    }
    std::vector<NSHTTPCookie*> copies;
    for (const net::CanonicalCookie& cookie : cookies) {
      if (cookie.IsPartitioned() || !HostInDomains(cookie.Domain(), domains_)) {
        continue;
      }
      if (NSHTTPCookie* copy = ToNSCookie(cookie)) {
        copies.push_back(copy);
      }
    }
    if (copies.empty()) {
      Load();
      return;
    }
    WKHTTPCookieStore* store =
        web_view_.configuration.websiteDataStore.httpCookieStore;
    auto remaining = std::make_shared<size_t>(copies.size());
    base::WeakPtr<WebKitPlaybackSession> weak = weak_factory_.GetWeakPtr();
    for (NSHTTPCookie* copy : copies) {
      [store setCookie:copy
          completionHandler:^{
            if (--*remaining == 0 && weak) {
              weak->Load();
            }
          }];
    }
  }

  void Load() {
    if (ending_ || !web_view_) {
      return;
    }
    NSURL* url = [NSURL URLWithString:base::SysUTF8ToNSString(url_.spec())];
    if (!url || !IsHttpScheme(url)) {
      End();
      return;
    }
    [web_view_ loadRequest:[NSURLRequest requestWithURL:url]];
  }

  // Detaches and stops the WebKit view. Safe to call more than once.
  void Teardown() {
    WebKitPlaybackHost::DetachEverywhere(id());
    if (web_view_) {
      web_view_.navigationDelegate = nil;
      web_view_.UIDelegate = nil;
      [web_view_ stopLoading];
      [web_view_ pauseAllMediaPlaybackWithCompletionHandler:nil];
      [web_view_ removeFromSuperview];
      web_view_ = nil;
    }
    [container_ removeFromSuperview];
    container_ = nil;
    delegate_ = nil;
    weak_factory_.InvalidateWeakPtrs();
  }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override {
    if (WebKitPlaybackSite(web_contents()->GetLastCommittedURL()) != site_) {
      End();
    }
  }

  void OnVisibilityChanged(content::Visibility visibility) override {
    if (visibility == content::Visibility::HIDDEN && web_view_) {
      [web_view_ pauseAllMediaPlaybackWithCompletionHandler:nil];
    }
  }

  void WebContentsDestroyed() override {
    ending_ = true;
    Teardown();
  }

  const GURL url_;
  const std::string site_;
  const std::vector<std::string> domains_;
  bool was_muted_ = false;
  bool ending_ = false;
  NSView* __strong container_ = nil;
  WKWebView* __strong web_view_ = nil;
  MyarcWebKitPlaybackDelegate* __strong delegate_ = nil;
  base::WeakPtrFactory<WebKitPlaybackSession> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(WebKitPlaybackSession);

bool CanUseWebKitPlayback(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile || profile->IsGuestSession() || profile->IsSystemProfile() ||
      IsAgentProfileDir(profile->GetBaseName().AsUTF8Unsafe())) {
    return false;
  }
  if (WebKitPlaybackSite(web_contents->GetLastCommittedURL()).empty()) {
    return false;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (!browser) {
    return false;
  }
  if (BrowserWorkspaceAdapter* adapter =
          BrowserWorkspaceAdapter::ForBrowser(*browser)) {
    const uint64_t item =
        BrowserWorkspaceAdapter::ItemIdForContents(*web_contents);
    if (item && adapter->IsTabSharedWithAgent(item)) {
      return false;
    }
  }
  return true;
}

bool StartWebKitPlayback(content::WebContents* web_contents) {
  if (!CanUseWebKitPlayback(web_contents)) {
    return false;
  }
  if (auto* session = WebKitPlaybackSession::FromWebContents(web_contents)) {
    return !session->ending();
  }
  const GURL url = web_contents->GetLastCommittedURL();
  WebKitPlaybackSession::CreateForWebContents(web_contents, url,
                                              WebKitPlaybackSite(url));
  WebKitPlaybackSession::FromWebContents(web_contents)->Start();
  WebKitPlaybackHost::SyncAll();
  return true;
}

void StopWebKitPlayback(content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }
  if (auto* session = WebKitPlaybackSession::FromWebContents(web_contents)) {
    session->End(/*by_user=*/true);
  }
}

bool WasWebKitPlaybackDismissed(content::WebContents* web_contents) {
  if (!web_contents) {
    return false;
  }
  auto* dismissed =
      static_cast<DismissedSite*>(web_contents->GetUserData(kDismissedKey));
  return dismissed &&
         dismissed->site ==
             WebKitPlaybackSite(web_contents->GetLastCommittedURL());
}

bool IsWebKitPlaybackActive(content::WebContents* web_contents) {
  auto* session = web_contents
                      ? WebKitPlaybackSession::FromWebContents(web_contents)
                      : nullptr;
  return session && !session->ending();
}

WebKitPlaybackHost::WebKitPlaybackHost(views::WebView* web_view)
    : web_view_(web_view) {
  SetVisible(false);
  host_ = AddChildView(std::make_unique<views::NativeViewHost>());
  attached_subscription_ =
      web_view_->AddWebContentsAttachedCallback(base::BindRepeating(
          &WebKitPlaybackHost::OnWebContentsChanged, base::Unretained(this)));
  detached_subscription_ =
      web_view_->AddWebContentsDetachedCallback(base::BindRepeating(
          &WebKitPlaybackHost::OnWebContentsChanged, base::Unretained(this)));
  observation_.Observe(web_view_);
  Hosts().insert(this);
}

WebKitPlaybackHost::~WebKitPlaybackHost() {
  Hosts().erase(this);
  Detach();
}

void WebKitPlaybackHost::SetCornerRadii(const gfx::RoundedCornersF& radii) {
  radii_ = radii;
  if (attached_id_) {
    host_->SetNativeViewCornerRadii(radii_);
  }
}

void WebKitPlaybackHost::Sync() {
  content::WebContents* contents =
      web_view_ ? web_view_->web_contents() : nullptr;
  WebKitPlaybackSession* session =
      contents ? WebKitPlaybackSession::FromWebContents(contents) : nullptr;
  if (session && (session->ending() || !session->container())) {
    session = nullptr;
  }
  const uintptr_t id = session ? session->id() : 0;
  if (id != attached_id_) {
    Detach();
    if (session && GetWidget()) {
      // A session shows in one pane at a time.
      DetachEverywhere(id);
      host_->Attach(gfx::NativeView(session->container()));
      host_->SetNativeViewCornerRadii(radii_);
      attached_id_ = id;
    }
  }
  FollowWebView();
  SetVisible(attached_id_ != 0);
}

// static
void WebKitPlaybackHost::SyncAll() {
  const std::set<WebKitPlaybackHost*> hosts = Hosts();
  for (WebKitPlaybackHost* host : hosts) {
    if (Hosts().contains(host)) {
      host->Sync();
    }
  }
}

// static
void WebKitPlaybackHost::DetachEverywhere(uintptr_t session_id) {
  if (!session_id) {
    return;
  }
  for (WebKitPlaybackHost* host : Hosts()) {
    if (host->attached_id_ == session_id) {
      host->Detach();
      host->SetVisible(false);
    }
  }
}

void WebKitPlaybackHost::AddedToWidget() {
  Sync();
}

void WebKitPlaybackHost::Layout(PassKey) {
  host_->SetBoundsRect(GetLocalBounds());
}

void WebKitPlaybackHost::OnViewBoundsChanged(views::View* observed_view) {
  FollowWebView();
}

void WebKitPlaybackHost::OnViewIsDeleting(views::View* observed_view) {
  observation_.Reset();
  attached_subscription_ = {};
  detached_subscription_ = {};
  web_view_ = nullptr;
  Detach();
  SetVisible(false);
}

void WebKitPlaybackHost::OnWebContentsChanged(views::WebView* web_view) {
  Sync();
}

void WebKitPlaybackHost::Detach() {
  if (attached_id_ && host_->native_view()) {
    host_->Detach();
  }
  attached_id_ = 0;
}

void WebKitPlaybackHost::FollowWebView() {
  if (web_view_) {
    SetBoundsRect(web_view_->bounds());
  }
}

BEGIN_METADATA(WebKitPlaybackHost)
END_METADATA

}  // namespace myarc

@implementation MyarcWebKitPlaybackDelegate {
  base::WeakPtr<myarc::WebKitPlaybackSession> _session;
}

- (instancetype)initWithSession:
    (base::WeakPtr<myarc::WebKitPlaybackSession>)session {
  if ((self = [super init])) {
    _session = std::move(session);
  }
  return self;
}

- (void)backToMyarc:(id)sender {
  if (_session) {
    _session->End(/*by_user=*/true);
  }
}

// Main-frame pages stay on the site's own domains. Anything else opens as a
// normal myArc tab.
- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationAction:(WKNavigationAction*)action
                    decisionHandler:
                        (void (^)(WKNavigationActionPolicy))decisionHandler {
  NSURL* url = action.request.URL;
  if (!_session || action.shouldPerformDownload) {
    decisionHandler(WKNavigationActionPolicyCancel);
    return;
  }
  if (action.targetFrame && !action.targetFrame.isMainFrame) {
    decisionHandler(WKNavigationActionPolicyAllow);
    return;
  }
  if (myarc::IsHttpScheme(url) &&
      _session->AllowsHost(base::SysNSStringToUTF8(url.host ?: @""))) {
    decisionHandler(WKNavigationActionPolicyAllow);
    return;
  }
  decisionHandler(WKNavigationActionPolicyCancel);
  if (myarc::IsHttpScheme(url)) {
    _session->OpenInTab(GURL(base::SysNSStringToUTF8(url.absoluteString)));
  }
}

// No downloads inside WebKit.
- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationResponse:(WKNavigationResponse*)response
                      decisionHandler:(void (^)(WKNavigationResponsePolicy))
                                          decisionHandler {
  decisionHandler(response.canShowMIMEType ? WKNavigationResponsePolicyAllow
                                           : WKNavigationResponsePolicyCancel);
}

// Pop-ups open as myArc tabs, never as a second WebKit view.
- (WKWebView*)webView:(WKWebView*)webView
    createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
               forNavigationAction:(WKNavigationAction*)action
                    windowFeatures:(WKWindowFeatures*)windowFeatures {
  NSURL* url = action.request.URL;
  if (_session && myarc::IsHttpScheme(url)) {
    _session->OpenInTab(GURL(base::SysNSStringToUTF8(url.absoluteString)));
  }
  return nil;
}

// No camera or microphone.
- (void)webView:(WKWebView*)webView
    requestMediaCapturePermissionForOrigin:(WKSecurityOrigin*)origin
                          initiatedByFrame:(WKFrameInfo*)frame
                                      type:(WKMediaCaptureType)type
                           decisionHandler:
                               (void (^)(WKPermissionDecision))decisionHandler {
  decisionHandler(WKPermissionDecisionDeny);
}

@end
