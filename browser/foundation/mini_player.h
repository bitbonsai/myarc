#ifndef MYARC_MINI_PLAYER_H_
#define MYARC_MINI_PLAYER_H_

#include <string>

#include "base/functional/callback.h"
#include "ui/gfx/image/image.h"

namespace myarc {

enum class PlayerAction {
  kReveal,
  kPrevious,
  kToggle,
  kNext,
  kMute,
  kPip,
  kClose
};

struct MiniPlayerState {
  std::u16string title;
  gfx::Image icon;
  bool playing = false;
  bool muted = false;
  bool previous = false;
  bool next = false;
  bool can_toggle = false;
  bool can_pip = false;
  bool in_pip = false;
  base::RepeatingCallback<void(PlayerAction)> perform;
};

using PlayerUpdate = base::RepeatingCallback<void(MiniPlayerState)>;

}  // namespace myarc

#endif  // MYARC_MINI_PLAYER_H_
