#ifndef MYARC_MINI_PLAYER_CONTROLLER_H_
#define MYARC_MINI_PLAYER_CONTROLLER_H_

#include <map>
#include <memory>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "myarc/mini_player.h"

class TabStripModel;
class TabStripModelChange;

namespace content {
class WebContents;
}

namespace myarc {

class BrowserWorkspaceAdapter;

// Lives with a normal window's workspace, independently of sidebar rebuilds.
class MiniPlayerController {
 public:
  MiniPlayerController(BrowserWorkspaceAdapter& workspace, TabStripModel& tabs);
  ~MiniPlayerController();

  void SetUpdate(PlayerUpdate update);
  void TabsChanged(const TabStripModelChange& change);
  void WorkspaceChanged(bool swapped_out);

 private:
  class Source;
  void Watch(content::WebContents* page);
  void ScheduleUpdate();
  void Refresh();

  const raw_ref<BrowserWorkspaceAdapter> workspace_;
  const raw_ref<TabStripModel> tabs_;
  std::map<content::WebContents*, std::unique_ptr<Source>> sources_;
  PlayerUpdate update_;
  uint64_t sequence_ = 0;
  bool swapped_out_ = false;
  bool blank_ = false;
  bool scheduled_ = false;
  base::WeakPtrFactory<MiniPlayerController> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_MINI_PLAYER_CONTROLLER_H_
