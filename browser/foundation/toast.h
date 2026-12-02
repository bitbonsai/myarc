#ifndef MYARC_TOAST_H_
#define MYARC_TOAST_H_

#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"

namespace gfx {
struct VectorIcon;
}  // namespace gfx

namespace views {
class Widget;
}  // namespace views

namespace myarc {

// Specification for a unified top-right myArc frosted-glass toast.
// Visual tokens match MyarcSparkleUserDriver: dark glass (#18181D), ambient
// blue/violet glow, top sheen, 1px specular rim, and #0A84FF / glass buttons.
struct ToastSpec {
  ToastSpec();
  ToastSpec(ToastSpec&&);
  ToastSpec& operator=(ToastSpec&&);
  ~ToastSpec();

  // Optional stable id for deduplication (e.g. "copied_url",
  // "default_browser", "update_ready"). Re-showing the same id updates and
  // restarts the existing toast in place.
  std::string id;

  // Primary message text (semibold #F5F5F7).
  std::u16string title;

  // Optional muted detail shown beside `title` (regular #BABAC2).
  std::u16string subtitle;

  // Optional trailing icon shown inside a subtle glass well (for passive
  // confirmations like Copied Current URL). Must outlive the toast.
  raw_ptr<const gfx::VectorIcon> trailing_icon = nullptr;

  // Optional secondary glass button (e.g. "Later").
  std::u16string secondary_label;
  base::OnceClosure on_secondary;

  // Optional primary #0A84FF button (e.g. "Make Default", "Relaunch").
  std::u16string primary_label;
  base::OnceClosure on_primary;

  // Whether to show a close (X) button.
  bool show_close = false;

  // Invoked if dismissed via close button, timeout, replacement, or window
  // teardown without primary or secondary being pressed.
  base::OnceClosure on_dismiss;

  // Auto-dismiss duration. Use base::TimeDelta::Max() (or zero) to keep the
  // toast visible until the user acts or DismissToast* is called.
  base::TimeDelta duration = base::Milliseconds(2000);
};

// Shows a toast anchored to `parent`'s top-right corner. Concurrent toasts
// with distinct ids stack vertically without overlapping. UI sequence only.
void ShowToast(views::Widget* parent, ToastSpec spec);

// Dismisses the toast with `id` on `parent`, if showing.
void DismissToast(views::Widget* parent, std::string_view id);

// Dismisses any toast with `id` across all browser windows.
void DismissToastById(std::string_view id);

// Returns true if a toast (matching `id`, or any toast when `id` is empty)
// is currently visible on `parent`.
bool IsToastShowing(views::Widget* parent, std::string_view id = {});

// Convenience wrapper for the "Copied Current URL" / "Copied N Links" toast.
void ShowCopiedUrlToast(views::Widget* parent,
                        bool hold = false,
                        int links = 1);

}  // namespace myarc

#endif  // MYARC_TOAST_H_
