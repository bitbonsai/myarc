#ifndef MYARC_SHORTCUT_PRIORITY_TRACKER_H_
#define MYARC_SHORTCUT_PRIORITY_TRACKER_H_

#include <optional>

#include "base/time/time.h"

namespace myarc {

// Tracks a single deferred "Prefer Websites" shortcut press per browser window.
// When a website consumes the first keypress, a second non-repeat press of the
// same shortcut within `kDoubleTapWindow` overrides the website and runs
// myArc's command instead.
class ShortcutPriorityTracker {
 public:
  static constexpr base::TimeDelta kDoubleTapWindow = base::Milliseconds(600);

  ShortcutPriorityTracker() = default;
  ShortcutPriorityTracker(const ShortcutPriorityTracker&) = delete;
  ShortcutPriorityTracker& operator=(const ShortcutPriorityTracker&) = delete;
  ~ShortcutPriorityTracker() = default;

  // Pure read-only check so macOS callers that query `WillExecuteCommand` more
  // than once for the same keydown observe the same result.
  bool IsDoubleTapArmed(int command_id, base::TimeTicks now) const;

  void ArmDeferredWebsiteShortcut(int command_id, base::TimeTicks now);
  void Disarm();

 private:
  std::optional<int> armed_command_id_;
  base::TimeTicks armed_at_;
};

}  // namespace myarc

#endif  // MYARC_SHORTCUT_PRIORITY_TRACKER_H_
