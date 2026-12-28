// Checks that commands without a Chromium ActionItem keep their enabled state
// over the real CommandActionUpdater.

#include "myarc/local_command_updater.h"

#include <algorithm>
#include <iostream>
#include <utility>
#include <vector>

#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/command_action_updater.h"
#include "myarc/command_ids.h"
#include "ui/actions/actions.h"

namespace {

bool failed = false;

void Expect(bool ok, const char* what) {
  if (!ok) {
    failed = true;
    std::cerr << "FAIL: " << what << "\n";
  }
}

class Recorder : public CommandObserver {
 public:
  void EnabledStateChangedForCommand(int id, bool enabled) override {
    changes.emplace_back(id, enabled);
  }
  std::vector<std::pair<int, bool>> changes;
};

}  // namespace

int main() {
  auto root = actions::ActionItem::Builder()
                  .AddChildren(actions::ActionItem::Builder()
                                   .SetActionId(kActionBack)
                                   .SetEnabled(false))
                  .Build();

  // The bug: the stock updater drops myArc's commands.
  chrome::CommandActionUpdater stock(root.get());
  Expect(!stock.UpdateCommandEnabled(IDC_MYARC_OPEN_LIBRARY, true) &&
             !stock.IsCommandEnabled(IDC_MYARC_OPEN_LIBRARY),
         "stock updater drops unmapped commands");

  myarc::LocalCommandUpdater<chrome::CommandActionUpdater> updater(root.get());
  // Every myArc command, first to last.
  for (int id = IDC_MYARC_TOGGLE_PIN; id <= IDC_MYARC_CLOSE_DUPLICATE_TABS;
       ++id) {
    Expect(!updater.SupportsCommand(id), "unsupported before its first update");
    Expect(!updater.IsCommandEnabled(id), "disabled before its first update");
    Expect(updater.UpdateCommandEnabled(id, true), "enable accepted");
    Expect(updater.SupportsCommand(id), "supported once set");
    Expect(updater.IsCommandEnabled(id), "enabled once enabled");
    Expect(updater.UpdateCommandEnabled(id, false), "disable accepted");
    Expect(updater.SupportsCommand(id), "still supported while disabled");
    Expect(!updater.IsCommandEnabled(id), "disabled once disabled");
  }

  // Mapped commands still live on their ActionItem.
  auto* back = actions::ActionManager::Get().FindAction(kActionBack, root.get());
  Expect(back != nullptr, "back action exists");
  Expect(updater.UpdateCommandEnabled(IDC_BACK, true), "back update accepted");
  Expect(back && back->GetEnabled(), "back action enabled");
  Expect(updater.IsCommandEnabled(IDC_BACK), "back command enabled");

  // An enabled myArc command never falls into a stock action.
  updater.UpdateCommandEnabled(IDC_MYARC_OPEN_LIBRARY, true);
  Expect(!updater.ExecuteCommand(IDC_MYARC_OPEN_LIBRARY),
         "stock execution refuses unmapped commands");

  Recorder recorder;
  updater.AddCommandObserver(IDC_MYARC_VIEW_MEDIA, &recorder);
  updater.UpdateCommandEnabled(IDC_MYARC_VIEW_MEDIA, true);
  updater.UpdateCommandEnabled(IDC_MYARC_VIEW_MEDIA, true);
  Expect(recorder.changes ==
             std::vector<std::pair<int, bool>>{{IDC_MYARC_VIEW_MEDIA, true}},
         "observer hears each change once");

  const std::vector<int> ids = updater.GetAllIds();
  Expect(std::ranges::count(ids, IDC_MYARC_OPEN_LIBRARY) == 1 &&
             std::ranges::count(ids, IDC_BACK) == 1,
         "all ids lists both kinds once");

  updater.DisableAllCommands();
  Expect(!updater.IsCommandEnabled(IDC_MYARC_OPEN_LIBRARY) &&
             !updater.IsCommandEnabled(IDC_MYARC_VIEW_MEDIA) &&
             !updater.IsCommandEnabled(IDC_BACK),
         "disable all covers both kinds");
  Expect(recorder.changes.size() == 2 && !recorder.changes.back().second,
         "observer hears disable all");

  updater.RemoveCommandObserver(&recorder);
  updater.UpdateCommandEnabled(IDC_MYARC_VIEW_MEDIA, true);
  Expect(recorder.changes.size() == 2, "removed observer hears nothing");

  // Observing alone must not register a command as supported and disabled.
  updater.AddCommandObserver(IDC_MYARC_CLOSE_DUPLICATE_TABS + 1, &recorder);
  Expect(!updater.SupportsCommand(IDC_MYARC_CLOSE_DUPLICATE_TABS + 1),
         "observing does not register a command");
  updater.RemoveCommandObserver(IDC_MYARC_CLOSE_DUPLICATE_TABS + 1, &recorder);

  if (failed) {
    return 1;
  }
  std::cout << "PASS: local_command_updater_check\n";
  return 0;
}
