#include "myarc/page_load_progress_bar.h"

#include <algorithm>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkTileMode.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/controls/webview/webview.h"

namespace myarc {
namespace {

constexpr base::TimeDelta kFrameInterval = base::Milliseconds(16);
constexpr double kInitialTarget = 0.14;
constexpr double kTrickleCeiling = 0.30;
constexpr double kLoadingCeiling = 0.94;

}  // namespace

PageLoadProgressBar::PageLoadProgressBar(views::WebView* web_view)
    : web_view_(web_view) {
  SetCanProcessEventsWithinSubtree(false);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  SetVisible(false);

  attached_subscription_ =
      web_view_->AddWebContentsAttachedCallback(base::BindRepeating(
          &PageLoadProgressBar::OnWebContentsAttached, base::Unretained(this)));
  detached_subscription_ =
      web_view_->AddWebContentsDetachedCallback(base::BindRepeating(
          &PageLoadProgressBar::OnWebContentsDetached, base::Unretained(this)));
  Observe(web_view_->web_contents());
  SyncToCurrentWebContents();
}

PageLoadProgressBar::~PageLoadProgressBar() {
  timer_.Stop();
}

void PageLoadProgressBar::SetTopCornerRadii(float top_left, float top_right) {
  if (top_left_radius_ == top_left && top_right_radius_ == top_right) {
    return;
  }
  top_left_radius_ = std::max(0.0f, top_left);
  top_right_radius_ = std::max(0.0f, top_right);
  if (GetVisible()) {
    SchedulePaint();
  }
}

void PageLoadProgressBar::OnPaint(gfx::Canvas* canvas) {
  if (opacity_ <= 0.001f || displayed_progress_ <= 0.001 || width() <= 0 ||
      height() <= 0) {
    return;
  }

  const float bar_w =
      std::clamp(static_cast<float>(width() * displayed_progress_), 12.0f,
                 static_cast<float>(width()));
  constexpr float kCoreH = 2.0f;
  const float glow_h = static_cast<float>(height());

  // Clip to the exact top corner curvature of the page card so neither the
  // beam nor its downward neon glow overhangs the rounded corners.
  gfx::ScopedCanvas clip_scope(canvas);
  const float max_r = std::max(top_left_radius_, top_right_radius_);
  if (max_r > 0.0f) {
    const SkVector corner_radii[4] = {
        {top_left_radius_, top_left_radius_},
        {top_right_radius_, top_right_radius_},
        {0.0f, 0.0f},
        {0.0f, 0.0f},
    };
    SkRRect clip_rrect;
    clip_rrect.setRectRadii(
        SkRect::MakeXYWH(0.0f, 0.0f, static_cast<float>(width()),
                         std::max(glow_h, max_r * 2.0f)),
        corner_radii);
    canvas->sk_canvas()->clipRRect(clip_rrect, /*doAntiAlias=*/true);
  }

  // Soft downward Tron neon glow aura anchored to the left edge so the full
  // crossed path stays illuminated (no left fade-out, no white tip).
  if (!gfx::Animation::PrefersReducedMotion() && opacity_ > 0.05f) {
    // 1. Subtle downward vertical bleed along the entire lit beam from x = 0.
    const SkPoint v_pts[] = {{0.0f, 0.0f}, {0.0f, glow_h}};
    const SkColor4f v_colors[] = {
        {0.08f, 0.64f, 1.0f, 0.34f * opacity_},
        {0.05f, 0.56f, 1.0f, 0.11f * opacity_},
        {0.05f, 0.56f, 1.0f, 0.0f},
    };
    const SkScalar v_pos[] = {0.0f, 0.48f, 1.0f};
    cc::PaintFlags glow_flags;
    glow_flags.setAntiAlias(true);
    glow_flags.setShader(cc::PaintShader::MakeLinearGradient(
        v_pts, v_colors, v_pos, 3, SkTileMode::kClamp));
    canvas->DrawRoundRect(gfx::RectF(0.0f, 0.0f, bar_w, glow_h), glow_h / 2.0f,
                          glow_flags);

    // 2. Elongated elliptical Tron light halo trailing behind the leading tip.
    const float halo_rx = std::min(64.0f, bar_w * 0.65f);
    const float halo_ry = glow_h;
    if (halo_rx > 4.0f) {
      gfx::ScopedCanvas scoped(canvas);
      canvas->sk_canvas()->translate(bar_w - 2.0f, 1.0f);
      canvas->sk_canvas()->scale(halo_rx / halo_ry, 1.0f);
      const SkColor4f halo_colors[] = {
          {0.18f, 0.80f, 1.0f, 0.56f * opacity_},
          {0.06f, 0.58f, 1.0f, 0.20f * opacity_},
          {0.06f, 0.58f, 1.0f, 0.0f},
      };
      const SkScalar halo_pos[] = {0.0f, 0.55f, 1.0f};
      cc::PaintFlags halo_flags;
      halo_flags.setAntiAlias(true);
      halo_flags.setShader(cc::PaintShader::MakeRadialGradient(
          SkPoint::Make(0.0f, 0.0f), halo_ry, halo_colors, halo_pos, 3,
          SkTileMode::kClamp));
      canvas->DrawCircle(gfx::PointF(0.0f, 0.0f), halo_ry, halo_flags);
    }
  }

  // Translucent Tron light beam anchored to the left edge: solid electric blue
  // from x = 0 brightening to vivid cyan-blue at the leading tip (no white).
  const gfx::RectF bar(0.0f, 0.0f, bar_w, kCoreH);
  const float radius = kCoreH / 2.0f;
  const SkPoint pts[] = {{0.0f, 0.0f}, {bar_w, 0.0f}};
  const SkColor4f colors[] = {
      {0.043f, 0.525f, 0.996f, 0.78f * opacity_},
      {0.07f, 0.64f, 1.0f, 0.88f * opacity_},
      {0.18f, 0.80f, 1.0f, 0.98f * opacity_},
  };
  const SkScalar pos[] = {0.0f, 0.72f, 1.0f};

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setShader(cc::PaintShader::MakeLinearGradient(
      pts, colors, pos, 3, SkTileMode::kClamp));
  canvas->DrawRoundRect(bar, radius, flags);
}

void PageLoadProgressBar::DidStartLoading() {
  loading_ = true;
  finishing_ = false;
  opacity_ = 1.0f;
  const double current =
      web_contents() ? web_contents()->GetLoadProgress() : 0.0;
  target_progress_ = std::clamp(std::max(current, kInitialTarget),
                                kInitialTarget, kLoadingCeiling);
  if (gfx::Animation::PrefersReducedMotion()) {
    displayed_progress_ = target_progress_;
  } else if (!GetVisible() || displayed_progress_ >= 0.98) {
    displayed_progress_ = 0.04;
  }
  SetVisible(true);
  SchedulePaint();
  StartAnimation();
}

void PageLoadProgressBar::LoadProgressChanged(double progress) {
  if (!loading_ && progress > 0.0 && progress < 1.0) {
    DidStartLoading();
  }
  if (!loading_) {
    return;
  }
  const double clamped = std::clamp(progress, kInitialTarget, kLoadingCeiling);
  target_progress_ = std::max(target_progress_, clamped);
  if (gfx::Animation::PrefersReducedMotion()) {
    displayed_progress_ = target_progress_;
    SchedulePaint();
  } else {
    StartAnimation();
  }
}

void PageLoadProgressBar::DidStopLoading() {
  if (!loading_ && !GetVisible()) {
    return;
  }
  loading_ = false;
  if (gfx::Animation::PrefersReducedMotion()) {
    HideImmediate();
    return;
  }
  finishing_ = true;
  target_progress_ = 1.0;
  StartAnimation();
}

void PageLoadProgressBar::OnWebContentsAttached(views::WebView* web_view) {
  Observe(web_view->web_contents());
  SyncToCurrentWebContents();
}

void PageLoadProgressBar::OnWebContentsDetached(views::WebView* web_view) {
  Observe(nullptr);
  HideImmediate();
}

void PageLoadProgressBar::SyncToCurrentWebContents() {
  content::WebContents* contents = web_contents();
  if (!contents || !contents->IsLoading()) {
    HideImmediate();
    return;
  }
  loading_ = true;
  finishing_ = false;
  opacity_ = 1.0f;
  const double progress = std::clamp(
      std::max(contents->GetLoadProgress(), kInitialTarget), kInitialTarget,
      kLoadingCeiling);
  displayed_progress_ = progress;
  target_progress_ = progress;
  SetVisible(true);
  SchedulePaint();
  StartAnimation();
}

void PageLoadProgressBar::StartAnimation() {
  if (gfx::Animation::PrefersReducedMotion()) {
    return;
  }
  if (!timer_.IsRunning()) {
    timer_.Start(FROM_HERE, kFrameInterval, this, &PageLoadProgressBar::OnTick);
  }
}

void PageLoadProgressBar::OnTick() {
  if (loading_) {
    // Gentle trickle while waiting for a slow server response so the bar
    // never feels stuck after Cmd+R.
    if (target_progress_ < kTrickleCeiling) {
      target_progress_ = std::min(
          kTrickleCeiling,
          target_progress_ + (kTrickleCeiling - target_progress_) * 0.015);
    }
    const double delta = target_progress_ - displayed_progress_;
    if (delta > 0.0005) {
      displayed_progress_ += std::max(0.002, delta * 0.18);
      displayed_progress_ = std::min(displayed_progress_, target_progress_);
    }
    SchedulePaint();
    return;
  }

  if (finishing_) {
    if (displayed_progress_ < 0.995) {
      const double delta = 1.0 - displayed_progress_;
      displayed_progress_ += std::max(0.025, delta * 0.34);
      if (displayed_progress_ >= 0.995) {
        displayed_progress_ = 1.0;
      }
      SchedulePaint();
      return;
    }
    // Smooth opacity fade-out once the bar reaches 100%.
    opacity_ -= 0.075f;
    if (opacity_ <= 0.0f) {
      HideImmediate();
      return;
    }
    SchedulePaint();
    return;
  }

  timer_.Stop();
}

void PageLoadProgressBar::HideImmediate() {
  timer_.Stop();
  loading_ = false;
  finishing_ = false;
  displayed_progress_ = 0.0;
  target_progress_ = 0.0;
  opacity_ = 0.0f;
  SetVisible(false);
}

BEGIN_METADATA(PageLoadProgressBar)
END_METADATA

}  // namespace myarc
