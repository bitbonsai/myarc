#ifndef MYARC_LOCAL_COMMAND_UPDATER_H_
#define MYARC_LOCAL_COMMAND_UPDATER_H_

#include <map>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/observer_list.h"
#include "chrome/browser/command_observer.h"

namespace myarc {

// Chromium's CommandActionUpdater keeps enabled state on ActionItems, so it
// silently drops every command without one, which is all of IDC_MYARC_*. This
// keeps the state of those commands here and leaves mapped ones to
// `NativeUpdater`. Executing them stays with BrowserCommandController: the
// native updater refuses commands it has no action for.
//
// Only for updaters with a fixed command set. CommandUpdaterImpl registers
// commands on first use, so every command would land here instead.
template <typename NativeUpdater>
class LocalCommandUpdater : public NativeUpdater {
 public:
  using NativeUpdater::NativeUpdater;

  // A local command is supported once its state has been set. Observing one
  // does not register it, since a supported command that was never enabled
  // cannot run.
  bool SupportsCommand(int id) const override {
    return NativeUpdater::SupportsCommand(id) || enabled_.contains(id);
  }

  bool IsCommandEnabled(int id) const override {
    if (NativeUpdater::SupportsCommand(id)) {
      return NativeUpdater::IsCommandEnabled(id);
    }
    const auto it = enabled_.find(id);
    return it != enabled_.end() && it->second;
  }

  bool UpdateCommandEnabled(int id, bool state) override {
    if (NativeUpdater::SupportsCommand(id)) {
      return NativeUpdater::UpdateCommandEnabled(id, state);
    }
    const auto [it, inserted] = enabled_.try_emplace(id, state);
    if (!inserted) {
      if (it->second == state) {
        return true;
      }
      it->second = state;
    }
    if (const auto found = observers_.find(id); found != observers_.end()) {
      for (CommandObserver& observer : found->second) {
        observer.EnabledStateChangedForCommand(id, state);
      }
    }
    return true;
  }

  void DisableAllCommands() override {
    NativeUpdater::DisableAllCommands();
    // Copied: an observer may update commands.
    const auto commands = enabled_;
    for (const auto& [id, enabled] : commands) {
      UpdateCommandEnabled(id, false);
    }
  }

  std::vector<int> GetAllIds() const override {
    std::vector<int> ids = NativeUpdater::GetAllIds();
    for (const auto& [id, enabled] : enabled_) {
      ids.push_back(id);
    }
    return ids;
  }

  void AddCommandObserver(int id, CommandObserver* observer) override {
    if (NativeUpdater::SupportsCommand(id)) {
      NativeUpdater::AddCommandObserver(id, observer);
    } else {
      observers_[id].AddObserver(observer);
    }
  }

  void RemoveCommandObserver(int id, CommandObserver* observer) override {
    if (NativeUpdater::SupportsCommand(id)) {
      NativeUpdater::RemoveCommandObserver(id, observer);
    } else if (const auto it = observers_.find(id); it != observers_.end()) {
      it->second.RemoveObserver(observer);
    }
  }

  void RemoveCommandObserver(CommandObserver* observer) override {
    NativeUpdater::RemoveCommandObserver(observer);
    for (auto& [id, observers] : observers_) {
      observers.RemoveObserver(observer);
    }
  }

 private:
  base::flat_map<int, bool> enabled_;
  // As in CommandUpdaterImpl, whose observers are not CheckedObservers.
  std::map<int, base::ObserverList<CommandObserver>::UncheckedAndDanglingUntriaged>
      observers_;
};

}  // namespace myarc

#endif  // MYARC_LOCAL_COMMAND_UPDATER_H_
