#ifndef MYARC_PROFILE_SETTINGS_HELPER_H_
#define MYARC_PROFILE_SETTINGS_HELPER_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "ui/gfx/native_ui_types.h"

class Profile;

namespace myarc {

struct SearchEngineOption {
  int64_t id = 0;
  std::u16string name;
  bool is_default = false;
};

struct ProfileSearchState {
  bool profile_loaded = false;
  bool service_loaded = false;
  bool editable = false;
  bool suggestions = true;
  std::vector<SearchEngineOption> engines;
  // Kept alive by the caller while waiting for TemplateURLService to load.
  std::optional<base::CallbackListSubscription> on_loaded_subscription;
};

struct ProfileDownloadState {
  bool profile_loaded = false;
  bool managed = false;
  bool prompt_for_download = false;
  base::FilePath path;
  base::FilePath default_path;
};

enum class ProfileSettingsLink {
  kSearchEngines,
  kPrivacy,
  kPasswords,
  kCreditCards,
  kNotifications,
  kClearBrowsingData,
};

// Returns the loaded Profile for directory name `id`, or nullptr when it is
// not loaded, missing, or marked for deletion.
Profile* FindLoadedProfileById(const std::string& id);

// Whether the loaded Profile `id` has a browser window, private ones and ones
// hidden behind another Profile's included.
bool ProfileHasOpenWindows(const std::string& id);

// Loads the Profile for directory name `id` without opening a browser window.
// Calls `done(true)` once loaded, or `done(false)` if it cannot be loaded.
void EnsureProfileLoadedById(const std::string& id,
                             base::OnceCallback<void(bool)> done);

// Reads the search engine list and suggestions preference for `id`. When the
// Profile is loaded but TemplateURLService is still loading, triggers Load()
// and attaches `on_loaded` to `on_loaded_subscription`.
ProfileSearchState GetProfileSearchState(const std::string& id,
                                         base::OnceClosure on_loaded);

void SetProfileDefaultSearchEngine(const std::string& id, int64_t turl_id);
void SetProfileSearchSuggestions(const std::string& id, bool enabled);

ProfileDownloadState GetProfileDownloadState(const std::string& id);
void SetProfileDownloadPath(const std::string& id,
                            const base::FilePath& path,
                            bool prompt_for_download);
void PickProfileDownloadFolder(const std::string& id,
                               gfx::NativeWindow parent,
                               base::OnceClosure on_changed);

// Opens a Chromium settings page inside the selected Profile `id`, loading the
// Profile first if needed.
void OpenProfileSettingsLink(const std::string& id, ProfileSettingsLink link);

// Opens myArc's Spaces and Profiles documentation in `profile`.
void OpenProfilesLearnMore(Profile* profile);

}  // namespace myarc

#endif  // MYARC_PROFILE_SETTINGS_HELPER_H_
