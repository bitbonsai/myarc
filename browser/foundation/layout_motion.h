#ifndef MYARC_LAYOUT_MOTION_H_
#define MYARC_LAYOUT_MOTION_H_

#include <optional>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/views/animation/animation_delegate_views.h"

namespace myarc {

// What the page card's top edge clears, each from 0 (nothing) to 1 (all).
struct PageTop {
  // The caption buttons, which a sidebar docked right leaves above the page.
  double lights = 0.0;
  // The toolbar's strip above the page.
  double toolbar = 0.0;

  bool operator==(const PageTop&) const = default;
};

// One frame of a View > Browser Layout switch, for the browser's layout.
struct LayoutFrame {
  // Share of the sidebar's width on screen. The page keeps its settled width
  // and only moves.
  double sidebar = 1.0;
  PageTop top;
  // Where the switch starts and ends, so the page can keep one height.
  PageTop from;
  PageTop to;
  // Opacity of the navigation buttons and URL pill, while they switch place.
  std::optional<double> address_bar;
  // Opacity of the caption buttons, while a hidden sidebar's come or go.
  std::optional<double> caption_buttons;
};

// Plays one switch: the old layout leaves, `apply` swaps in the new one, and
// it arrives. `update` runs for each frame. `end` runs last and may delete
// this. The sidebar's own hidden state never changes.
class LayoutMotion : public views::AnimationDelegateViews {
 public:
  LayoutMotion(views::View* view,
               const PageTop& from,
               const PageTop& to,
               bool sidebar_hidden,
               base::OnceClosure apply,
               base::RepeatingClosure update,
               base::OnceClosure end);
  LayoutMotion(const LayoutMotion&) = delete;
  LayoutMotion& operator=(const LayoutMotion&) = delete;
  ~LayoutMotion() override;

  void Start();
  LayoutFrame GetFrame() const;

  // views::AnimationDelegateViews:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

 private:
  bool moves_toolbar() const { return from_.toolbar != to_.toolbar; }
  void Arrive();
  void Play(base::TimeDelta duration);

  const PageTop from_;
  const PageTop to_;
  const bool sidebar_hidden_;
  base::OnceClosure apply_;
  base::RepeatingClosure update_;
  base::OnceClosure end_;
  // The new layout is in place.
  bool arriving_ = false;
  base::TimeDelta duration_;
  gfx::LinearAnimation animation_;
  base::WeakPtrFactory<LayoutMotion> weak_factory_{this};
};

}  // namespace myarc

#endif  // MYARC_LAYOUT_MOTION_H_
