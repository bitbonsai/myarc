#include "myarc/profile_settings_helper.h"

#include <memory>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"

namespace myarc {

namespace {

constexpr char kLearnMoreUrl[] = "https://myarc.dev/docs/spaces-and-profiles/";

base::FilePath ResolveProfilePath(const std::string& id) {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager || id.empty()) {
    return {};
  }
  const base::FilePath path =
      manager->user_data_dir().Append(base::FilePath::FromUTF8Unsafe(id));
  if (!manager->GetProfileAttributesStorage().GetProfileAttributesWithPath(
          path) ||
      IsProfileDirectoryMarkedForDeletion(path)) {
    return {};
  }
  return path;
}

void OpenLinkInProfile(Profile* profile, ProfileSettingsLink link) {
  if (!profile) {
    return;
  }
  switch (link) {
    case ProfileSettingsLink::kSearchEngines:
      chrome::ShowSettingsSubPageForProfile(profile,
                                            chrome::kSearchEnginesSubPage);
      return;
    case ProfileSettingsLink::kPrivacy:
      chrome::ShowSettingsSubPageForProfile(profile, chrome::kPrivacySubPage);
      return;
    case ProfileSettingsLink::kPasswords: {
      BrowserWindowInterface* browser =
          ProfileBrowserCollection::GetForProfile(profile)->FindTabbedBrowser();
      if (!browser) {
        browser = CreateBrowserWindow(BrowserWindowCreateParams(profile, true));
      }
      if (browser) {
        chrome::ShowPasswordManager(browser);
      }
      return;
    }
    case ProfileSettingsLink::kCreditCards:
      chrome::ShowSettingsSubPageForProfile(profile, chrome::kPaymentsSubPage);
      return;
    case ProfileSettingsLink::kNotifications:
      chrome::ShowContentSettingsExceptionsForProfile(
          profile, ContentSettingsType::NOTIFICATIONS);
      return;
    case ProfileSettingsLink::kClearBrowsingData:
      chrome::ShowSettingsSubPageForProfile(profile,
                                            chrome::kClearBrowserDataSubPage);
      return;
  }
}

// Owns itself while the folder picker is open.
class DownloadFolderPicker : public ui::SelectFileDialog::Listener {
 public:
  DownloadFolderPicker(std::string profile_id,
                       base::FilePath initial_dir,
                       gfx::NativeWindow parent,
                       base::OnceClosure on_changed)
      : profile_id_(std::move(profile_id)),
        initial_dir_(std::move(initial_dir)),
        parent_(parent),
        on_changed_(std::move(on_changed)) {}
  DownloadFolderPicker(const DownloadFolderPicker&) = delete;
  DownloadFolderPicker& operator=(const DownloadFolderPicker&) = delete;
  ~DownloadFolderPicker() override {
    if (dialog_) {
      dialog_->ListenerDestroyed();
    }
  }

  void Open() {
    dialog_ = ui::SelectFileDialog::Create(
        this, std::make_unique<ChromeSelectFilePolicy>(nullptr));
    dialog_->SelectFile(ui::SelectFileDialog::SELECT_FOLDER,
                        u"Select Download Location", initial_dir_, nullptr, 0,
                        base::FilePath::StringType(), parent_);
  }

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {
    SetProfileDownloadPath(profile_id_, file.path(),
                           /*prompt_for_download=*/false);
    if (on_changed_) {
      std::move(on_changed_).Run();
    }
    delete this;
  }

  void FileSelectionCanceled() override { delete this; }

 private:
  const std::string profile_id_;
  const base::FilePath initial_dir_;
  const gfx::NativeWindow parent_;
  base::OnceClosure on_changed_;
  scoped_refptr<ui::SelectFileDialog> dialog_;
};

}  // namespace

Profile* FindLoadedProfileById(const std::string& id) {
  const base::FilePath path = ResolveProfilePath(id);
  ProfileManager* manager = g_browser_process->profile_manager();
  return path.empty() || !manager ? nullptr : manager->GetProfileByPath(path);
}

bool ProfileHasOpenWindows(const std::string& id) {
  Profile* profile = FindLoadedProfileById(id);
  if (!profile) {
    return false;
  }
  auto* browsers = ProfileBrowserCollection::GetForProfile(profile);
  return browsers &&
         (!browsers->IsEmpty() || browsers->GetOffTheRecordBrowserCount() > 0);
}

void EnsureProfileLoadedById(const std::string& id,
                             base::OnceCallback<void(bool)> done) {
  if (FindLoadedProfileById(id)) {
    std::move(done).Run(true);
    return;
  }
  const base::FilePath path = ResolveProfilePath(id);
  ProfileManager* manager = g_browser_process->profile_manager();
  if (path.empty() || !manager) {
    std::move(done).Run(false);
    return;
  }
  auto [on_loaded, on_fail] = base::SplitOnceCallback(std::move(done));
  if (!manager->LoadProfileByPath(
          path, /*incognito=*/false,
          base::BindOnce(
              [](base::OnceCallback<void(bool)> cb, Profile* profile) {
                std::move(cb).Run(profile != nullptr);
              },
              std::move(on_loaded)))) {
    std::move(on_fail).Run(false);
  }
}

ProfileSearchState GetProfileSearchState(const std::string& id,
                                         base::OnceClosure on_loaded) {
  ProfileSearchState state;
  Profile* profile = FindLoadedProfileById(id);
  if (!profile) {
    return state;
  }
  state.profile_loaded = true;
  if (PrefService* prefs = profile->GetPrefs()) {
    state.suggestions = prefs->GetBoolean(prefs::kSearchSuggestEnabled);
  }
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile);
  if (!service) {
    return state;
  }
  if (!service->loaded()) {
    if (on_loaded) {
      state.on_loaded_subscription =
          service->RegisterOnLoadedCallback(std::move(on_loaded));
    }
    service->Load();
    return state;
  }
  state.service_loaded = true;
  state.editable = !service->is_default_search_managed();
  const TemplateURL* current = service->GetDefaultSearchProvider();
  for (TemplateURL* turl : service->GetTemplateURLs()) {
    if (!turl) {
      continue;
    }
    const bool is_default = (turl == current);
    if (!is_default && !service->ShowInDefaultList(turl)) {
      continue;
    }
    state.engines.push_back(SearchEngineOption{
        .id = turl->id().value(),
        .name = turl->short_name(),
        .is_default = is_default,
    });
  }
  return state;
}

void SetProfileDefaultSearchEngine(const std::string& id, int64_t turl_id) {
  Profile* profile = FindLoadedProfileById(id);
  if (!profile) {
    return;
  }
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile);
  if (!service || !service->loaded() || service->is_default_search_managed()) {
    return;
  }
  for (TemplateURL* turl : service->GetTemplateURLs()) {
    if (turl && turl->id().value() == turl_id) {
      service->SetUserSelectedDefaultSearchProvider(turl);
      return;
    }
  }
}

void SetProfileSearchSuggestions(const std::string& id, bool enabled) {
  Profile* profile = FindLoadedProfileById(id);
  if (!profile || !profile->GetPrefs()) {
    return;
  }
  profile->GetPrefs()->SetBoolean(prefs::kSearchSuggestEnabled, enabled);
}

ProfileDownloadState GetProfileDownloadState(const std::string& id) {
  ProfileDownloadState state;
  Profile* profile = FindLoadedProfileById(id);
  if (!profile) {
    return state;
  }
  state.profile_loaded = true;
  DownloadPrefs* prefs = DownloadPrefs::FromBrowserContext(profile);
  if (!prefs) {
    return state;
  }
  state.managed = prefs->IsDownloadPathManaged();
  state.prompt_for_download = prefs->PromptForDownload();
  state.path = prefs->DownloadPath();
  state.default_path = prefs->GetDefaultDownloadDirectoryForProfile();
  return state;
}

void SetProfileDownloadPath(const std::string& id,
                            const base::FilePath& path,
                            bool prompt_for_download) {
  Profile* profile = FindLoadedProfileById(id);
  if (!profile) {
    return;
  }
  DownloadPrefs* prefs = DownloadPrefs::FromBrowserContext(profile);
  if (!prefs || prefs->IsDownloadPathManaged()) {
    return;
  }
  if (!path.empty()) {
    prefs->SetDownloadPath(path);
  }
  if (PrefService* pref_service = profile->GetPrefs()) {
    pref_service->SetBoolean(prefs::kPromptForDownload, prompt_for_download);
  }
}

void PickProfileDownloadFolder(const std::string& id,
                               gfx::NativeWindow parent,
                               base::OnceClosure on_changed) {
  const ProfileDownloadState state = GetProfileDownloadState(id);
  if (!state.profile_loaded || state.managed) {
    return;
  }
  const base::FilePath initial =
      state.path.empty() ? state.default_path : state.path;
  (new DownloadFolderPicker(id, initial, parent, std::move(on_changed)))
      ->Open();
}

void OpenProfileSettingsLink(const std::string& id, ProfileSettingsLink link) {
  if (Profile* profile = FindLoadedProfileById(id)) {
    OpenLinkInProfile(profile, link);
    return;
  }
  EnsureProfileLoadedById(
      id, base::BindOnce(
              [](std::string id, ProfileSettingsLink link, bool loaded) {
                if (loaded) {
                  OpenLinkInProfile(FindLoadedProfileById(id), link);
                }
              },
              id, link));
}

void OpenProfilesLearnMore(Profile* profile) {
  if (!profile) {
    return;
  }
  ShowSingletonTab(profile, GURL(kLearnMoreUrl));
}

}  // namespace myarc
