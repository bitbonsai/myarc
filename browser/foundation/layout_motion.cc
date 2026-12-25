#include "myarc/layout_motion.h"

#include <algorithm>
#include <utility>

#include "ui/gfx/animation/tween.h"

namespace myarc {

namespace {

// The sidebar's own hide and show, from tab_strip_animations.cc.
constexpr base::TimeDelta kCollapse = base::Milliseconds(100);
constexpr base::TimeDelta kExpand = base::Milliseconds(120);
constexpr gfx::Tween::Type kMove = gfx::Tween::ACCEL_5_70_DECEL_90;

// The address bar fades out, then its strip grows or shrinks while it fades
// in at its new place, starting 35% of the way.
constexpr base::TimeDelta kFadeOut = base::Milliseconds(90);
constexpr base::TimeDelta kStrip = base::Milliseconds(200);
constexpr base::TimeDelta kFadeInDelay = base::Milliseconds(70);
constexpr base::TimeDelta kFadeIn = base::Milliseconds(140);
constexpr gfx::Tween::Type kFade = gfx::Tween::LINEAR_OUT_SLOW_IN;

double Ease(gfx::Tween::Type type,
            base::TimeDelta elapsed,
            base::TimeDelta duration) {
  return gfx::Tween::CalculateValue(type,
                                    std::clamp(elapsed / duration, 0.0, 1.0));
}

// Hidden on the left with no toolbar above the page, the sidebar takes the
// caption buttons with it.
double HiddenSidebarCaptionButtons(const PageTop& top) {
  return std::max(top.lights, top.toolbar);
}

}  // namespace

LayoutMotion::LayoutMotion(views::View* view,
                           const PageTop& from,
                           const PageTop& to,
                           bool sidebar_hidden,
                           base::OnceClosure apply,
                           base::RepeatingClosure update,
                           base::OnceClosure end)
    : views::AnimationDelegateViews(view),
      from_(from),
      to_(to),
      sidebar_hidden_(sidebar_hidden),
      apply_(std::move(apply)),
      update_(std::move(update)),
      end_(std::move(end)),
      animation_(base::TimeDelta(),
                 gfx::LinearAnimation::kDefaultFrameRate,
                 this) {}

LayoutMotion::~LayoutMotion() = default;

void LayoutMotion::Start() {
  if (!moves_toolbar() && sidebar_hidden_) {
    // Nothing leaves; only the page's top edge moves.
    Arrive();
    return;
  }
  Play(moves_toolbar() ? kFadeOut : kCollapse);
}

LayoutFrame LayoutMotion::GetFrame() const {
  const base::TimeDelta elapsed = duration_ * animation_.GetCurrentValue();
  LayoutFrame frame{.top = arriving_ ? to_ : from_, .from = from_, .to = to_};
  if (moves_toolbar()) {
    if (arriving_) {
      frame.top.toolbar = gfx::Tween::DoubleValueBetween(
          Ease(kMove, elapsed, kStrip), from_.toolbar, to_.toolbar);
      frame.address_bar = Ease(kFade, elapsed - kFadeInDelay, kFadeIn);
    } else {
      frame.address_bar = 1.0 - Ease(kFade, elapsed, kFadeOut);
    }
  } else if (sidebar_hidden_) {
    frame.top.lights = gfx::Tween::DoubleValueBetween(
        Ease(kMove, elapsed, kExpand), from_.lights, to_.lights);
  } else {
    // While no sidebar covers the caption buttons, the page stays below them.
    const double progress =
        Ease(kMove, elapsed, arriving_ ? kExpand : kCollapse);
    frame.sidebar = arriving_ ? progress : 1.0 - progress;
    frame.top.lights = gfx::Tween::DoubleValueBetween(
        progress, arriving_ ? 1.0 : from_.lights, arriving_ ? to_.lights : 1.0);
  }
  if (sidebar_hidden_) {
    frame.caption_buttons = HiddenSidebarCaptionButtons(frame.top);
  }
  return frame;
}

void LayoutMotion::AnimationProgressed(const gfx::Animation* animation) {
  update_.Run();
}

void LayoutMotion::AnimationEnded(const gfx::Animation* animation) {
  if (arriving_) {
    std::move(end_).Run();
    return;
  }
  Arrive();
}

void LayoutMotion::Arrive() {
  arriving_ = true;
  // Swapping the layout moves focus, which can run arbitrary code.
  auto self = weak_factory_.GetWeakPtr();
  std::move(apply_).Run();
  if (self) {
    Play(moves_toolbar() ? kFadeInDelay + kFadeIn : kExpand);
  }
}

void LayoutMotion::Play(base::TimeDelta duration) {
  duration_ = duration;
  animation_.SetDuration(duration);
  animation_.Start();
  update_.Run();
}

}  // namespace myarc
