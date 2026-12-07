#include "myarc/shortcut_priority_tracker.h"

namespace myarc {

bool ShortcutPriorityTracker::IsDoubleTapArmed(int command_id,
                                               base::TimeTicks now) const {
  if (!armed_command_id_ || *armed_command_id_ != command_id) {
    return false;
  }
  if (now < armed_at_) {
    return false;
  }
  return (now - armed_at_) <= kDoubleTapWindow;
}

void ShortcutPriorityTracker::ArmDeferredWebsiteShortcut(int command_id,
                                                         base::TimeTicks now) {
  armed_command_id_ = command_id;
  armed_at_ = now;
}

void ShortcutPriorityTracker::Disarm() {
  armed_command_id_.reset();
  armed_at_ = base::TimeTicks();
}

}  // namespace myarc
