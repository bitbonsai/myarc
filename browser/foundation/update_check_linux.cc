#include "myarc/update_check_linux.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/storage_partition.h"
#include "myarc/running_version.h"
#include "myarc/test_buildflags.h"
#include "myarc/toast.h"
#include "net/http/http_request_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "ui/base/base_window.h"
#include "ui/base/window_open_disposition.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace myarc {
namespace {

const char kReleaseUrl[] = "https://myarc.dev/download/release.json";
const char kDownloadUrl[] = "https://myarc.dev/download/#linux";
const char kReleaseJsonContentType[] = "application/json";
// The listing holds one download section per platform, each with its own
// version; this is the Linux one.
const char kLinuxTarget[] = "linux";

constexpr base::TimeDelta kStartupDelay = base::Seconds(15);
constexpr base::TimeDelta kFetchTimeout = base::Seconds(10);
// A release listing is a few hundred bytes; anything bigger is not one.
constexpr size_t kMaxReleaseJsonBytes = 64 * 1024;

#if BUILDFLAG(MYARC_TEST_HOOKS)
// --myarc-test-update-feed=<url> points the check at a local release.json and
// skips the startup delay, so a hooks build can check right after launch.
const char kTestFeedSwitch[] = "myarc-test-update-feed";
#endif

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("myarc_update_check", R"(
      semantics {
        sender: "myArc update check"
        description:
          "Reads the published myArc release listing to find out whether a "
          "newer Linux build is available, so the window can offer its "
          "download. The same listing the download page is built from."
        trigger:
          "Once per run, about 15 seconds after the first window starts, and "
          "when the user presses Check for Updates in Settings. Never during "
          "launch, and never in a build without a release label."
        data:
          "None beyond the request itself. No cookies, credentials, profile "
          "or page data are sent."
        destination: WEBSITE
      }
      policy {
        cookies_allowed: NO
        setting: "Not configurable yet; removing the build stops the check."
        policy_exception_justification: "Not implemented."
      })");

// The Linux version `body` announces when it is a release listing with a Linux
// build, or empty. The listing keeps one "version" per download section, so the
// Linux one sits inside "linux".
std::string OfferedLinuxVersion(std::string_view body) {
  const std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(body, base::JSON_PARSE_RFC);
  if (!root) {
    return std::string();
  }
  const base::DictValue* linux_dict = root->FindDict(kLinuxTarget);
  if (!linux_dict) {
    return std::string();
  }
  const std::string* version = linux_dict->FindString("version");
  if (!version) {
    version = root->FindString("version");
  }
  return version ? *version : std::string();
}

// Once per run, so a second window neither repeats the fetch nor the toast.
bool* Checked() {
  static bool checked = false;
  return &checked;
}

using LoaderSlot = std::unique_ptr<network::SimpleURLLoader>;

// Keep the loader of the check after launch and of the one from Settings alive
// until its callback; apart, so neither drops the other. NoDestructor so the
// process exit has nothing to tear down.
LoaderSlot* LaunchLoader() {
  static base::NoDestructor<LoaderSlot> loader;
  return loader.get();
}

LoaderSlot* SettingsLoader() {
  static base::NoDestructor<LoaderSlot> loader;
  return loader.get();
}

void ShowUpdateToast(BrowserWindowInterface& browser,
                     const std::string& version);

// Takes the Linux version the listing offers, or an empty string when it could
// not be read.
using ListingCallback = base::OnceCallback<void(std::string offered)>;

void OnFetched(LoaderSlot* slot,
               ListingCallback callback,
               std::optional<std::string> body) {
  LoaderSlot& loader = *slot;
  const auto* info = loader ? loader->ResponseInfo() : nullptr;
  const int code = info && info->headers ? info->headers->response_code() : 0;
  loader.reset();
  std::move(callback).Run(body && code >= 200 && code < 300
                              ? OfferedLinuxVersion(*body)
                              : std::string());
}

void ReadListing(Profile& profile, LoaderSlot* slot, ListingCallback callback) {
  GURL url(kReleaseUrl);
#if BUILDFLAG(MYARC_TEST_HOOKS)
  const std::string override_url =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          kTestFeedSwitch);
  if (!override_url.empty()) {
    url = GURL(override_url);
  }
#endif
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    std::move(callback).Run(std::string());
    return;
  }

  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->method = "GET";
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->headers.SetHeader(net::HttpRequestHeaders::kAccept,
                             kReleaseJsonContentType);
  LoaderSlot& loader = *slot;
  loader =
      network::SimpleURLLoader::Create(std::move(request), kTrafficAnnotation);
  loader->SetTimeoutDuration(kFetchTimeout);
  loader->DownloadToString(
      profile.GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess()
          .get(),
      base::BindOnce(&OnFetched, base::Unretained(slot), std::move(callback)),
      kMaxReleaseJsonBytes);
}

void Fetch(base::WeakPtr<BrowserWindowInterface> browser, std::string running) {
  if (!browser || browser_shutdown::HasShutdownStarted()) {
    return;
  }
  Profile* profile = browser->GetProfile();
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }
  ReadListing(
      *profile, LaunchLoader(),
      base::BindOnce(
          [](base::WeakPtr<BrowserWindowInterface> browser, std::string running,
             std::string offered) {
            if (browser && IsNewerVersion(offered, running)) {
              ShowUpdateToast(*browser, offered);
            }
          },
          browser, std::move(running)));
}

void ShowUpdateToast(BrowserWindowInterface& browser,
                     const std::string& version) {
  ui::BaseWindow* window = browser.GetWindow();
  views::Widget* parent =
      window
          ? views::Widget::GetWidgetForNativeWindow(window->GetNativeWindow())
          : nullptr;
  if (!parent) {
    return;
  }
  ToastSpec spec;
  spec.id = "update_available";
  spec.title = u"myArc " + base::UTF8ToUTF16(version) + u" is available";
  spec.primary_label = u"Download";
  spec.on_primary = base::BindOnce(
      [](base::WeakPtr<BrowserWindowInterface> target) {
        if (!target) {
          return;
        }
        // The download page, not the DMG: the listing is the source of truth
        // for what Linux users get.
        NavigateParams params(target.get(), GURL(kDownloadUrl),
                              ui::PAGE_TRANSITION_LINK);
        params.disposition = WindowOpenDisposition::kNewForegroundTab;
        Navigate(&params);
      },
      browser.GetWeakPtr());
  spec.show_close = true;
  spec.duration = base::Seconds(15);
  ShowToast(parent, std::move(spec));
}

}  // namespace

void MaybeCheckForUpdate(BrowserWindowInterface& browser) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (*Checked() || RunningVersion().empty() || !browser.GetProfile() ||
      browser.GetProfile()->IsOffTheRecord() ||
      browser_shutdown::HasShutdownStarted()) {
    return;
  }
  *Checked() = true;

  base::TimeDelta delay = kStartupDelay;
  std::string running(RunningVersion());
#if BUILDFLAG(MYARC_TEST_HOOKS)
  const bool test_feed =
      base::CommandLine::ForCurrentProcess()->HasSwitch(kTestFeedSwitch);
  if (test_feed) {
    delay = base::TimeDelta();
  }
#endif
  // A window that is gone by then drops the check instead of holding it open.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&Fetch, browser.GetWeakPtr(), std::move(running)), delay);
}

void CheckForUpdateNow(
    Profile& profile,
    base::OnceCallback<void(UpdateCheckResult, const std::string&)> callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (RunningVersion().empty()) {
    std::move(callback).Run(UpdateCheckResult::kNoRelease, std::string());
    return;
  }
  if (profile.IsOffTheRecord() || browser_shutdown::HasShutdownStarted()) {
    std::move(callback).Run(UpdateCheckResult::kFailed, std::string());
    return;
  }
  ReadListing(
      profile, SettingsLoader(),
      base::BindOnce(
          [](base::OnceCallback<void(UpdateCheckResult, const std::string&)>
                 callback,
             std::string offered) {
            const UpdateCheckResult result =
                offered.empty() ? UpdateCheckResult::kFailed
                : IsNewerVersion(offered, RunningVersion())
                    ? UpdateCheckResult::kAvailable
                    : UpdateCheckResult::kUpToDate;
            std::move(callback).Run(result, offered);
          },
          std::move(callback)));
}

void OpenUpdateDownload(Profile& profile) {
  NavigateParams params(&profile, GURL(kDownloadUrl),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = WindowOpenDisposition::kNewForegroundTab;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);
}

}  // namespace myarc
