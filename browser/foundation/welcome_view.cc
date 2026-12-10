#include "myarc/welcome_view.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "myarc/control_views.h"
#include "myarc/icons.h"
#include "ui/gfx/paint_vector_icon.h"
#include "myarc/welcome_layout.h"
#include "myarc/welcome_mark.h"
#include "myarc/welcome_palette.h"
#include "myarc/welcome_ribbon.h"
#include "myarc/welcome_timeline.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_utils.h"

namespace myarc {
namespace {

using welcome::kChoiceAt;
using welcome::kChoiceFade;
using welcome::kHeadlineAt;
using welcome::kHeadlineSlide;
using welcome::kMarkDock;
using welcome::kMarkDockAt;
using welcome::kMarkDrift;
using welcome::kMarkIn;
using welcome::kMarkRise;
using welcome::kWindowShown;

// myArc's own line, as on the myarc.dev hero.
constexpr char16_t kHeadline[] = u"myArc, forever yours.";
constexpr char16_t kImport[] = u"Import from Arc";
constexpr char16_t kImported[] = u"Imported from Arc";
constexpr char16_t kStart[] = u"Let\u2019s go";

// The logo's full display size; short windows shrink it to fit.
constexpr int kMarkSize = 120;
// The ribbon video's frames: the mark fills about two thirds of them, so
// they show this big, centred on the logo's box, to match its size.
constexpr int kRibbonSize = 180;
constexpr int kButtonWidth = 200;
constexpr int kButtonHeight = 42;
constexpr int kButtonRadius = static_cast<int>(controls::kHero.radius);
// The base in dark mode, myarc.dev's dark page.
constexpr uint32_t kMidnightDark = 0x0B1420;

// The logo plays the site hero's rise-art and drift keyframes, the drift
// shortened, and the headline slides in while a blurred copy of it fades
// out, so its blur clears.
constexpr float kMarkRiseBy = 20;   // 1.25rem
constexpr float kMarkDriftBy = 14;  // .875rem
// The site turns it 1° too; a turn resamples the logo, so it stays upright.
constexpr float kMarkTurn = 0;  // degrees
constexpr float kHeadlineSlideBy = 56;
constexpr float kHeadlineBlur = 12;
constexpr base::TimeDelta kSharpIn = base::Milliseconds(200);
constexpr base::TimeDelta kBlurIn = base::Milliseconds(300);
// The site's ease runs as this many straight legs on the compositor.
constexpr int kEaseLegs = 10;

constexpr base::TimeDelta kReducedFade = base::Milliseconds(150);
constexpr base::TimeDelta kThemeFade = base::Milliseconds(350);
constexpr base::TimeDelta kExit = base::Milliseconds(350);
constexpr float kExitSlide = 64;

// myarc.dev's ease, cubic-bezier(.2, .7, .2, 1).
double SiteEase(double t) {
  static const gfx::CubicBezier ease(0.2, 0.7, 0.2, 1);
  return ease.Solve(std::clamp(t, 0.0, 1.0));
}

constexpr SkColor Rgb(uint32_t rgb, SkAlpha alpha = SK_AlphaOPAQUE) {
  return SkColorSetARGB(alpha, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF,
                        rgb & 0xFF);
}

constexpr SkColor kInk = Rgb(welcome::kIvory);

gfx::FontList Font(int delta, gfx::Font::Weight weight) {
  return gfx::FontList().Derive(delta, gfx::Font::NORMAL, weight);
}

std::unique_ptr<views::Label> Headline() {
  auto label = std::make_unique<views::Label>(kHeadline);
  label->SetFontList(Font(17, gfx::Font::Weight::BOLD));
  label->SetAutoColorReadabilityEnabled(false);
  label->SetBackgroundColor(SK_ColorTRANSPARENT);
  // It paints to a translucent layer.
  label->SetSubpixelRenderingEnabled(false);
  label->SetEnabledColor(kInk);
  return label;
}

// LabelButton hides its label, so set the font on its Label child.
void SetButtonFont(views::LabelButton& button, const gfx::FontList& font) {
  for (views::View* child : button.children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      label->SetFontList(font);
      label->SetSubpixelRenderingEnabled(false);
    }
  }
}

// The ribbon logo, decoded once from its 512 px PNG, kMarkSize DIP wide.
// Each display scale gets its own copy downsampled from the PNG with a
// high-quality filter, so the edges stay smooth at 1x and 2x alike.
const gfx::ImageSkia& Mark() {
  static const gfx::ImageSkia* const mark = [] {
    const SkBitmap bitmap = gfx::PNGCodec::Decode(base::span(kWelcomeMarkPng));
    if (bitmap.isNull()) {
      return new gfx::ImageSkia();
    }
    return new gfx::ImageSkia(gfx::ImageSkiaOperations::CreateResizedImage(
        gfx::ImageSkia::CreateFromBitmap(
            bitmap, static_cast<float>(bitmap.width()) / kMarkSize),
        skia::ImageOperations::RESIZE_BEST, gfx::Size(kMarkSize, kMarkSize)));
  }();
  return *mark;
}

// The logo `up` DIP up and turned `turn` degrees about its centre.
gfx::Transform MarkAt(float up, float turn) {
  const float half = kMarkSize / 2.f;
  gfx::Transform transform = gfx::Transform::MakeTranslation(0, -up);
  transform.Translate(half, half);
  transform.Rotate(turn);
  transform.Translate(-half, -half);
  return transform;
}

// macOS views buttons ignore Return and take focus only with Full Keyboard
// Access; the welcome needs both.
class SheetButton : public views::LabelButton {
  METADATA_HEADER(SheetButton, views::LabelButton)

 public:
  SheetButton(PressedCallback callback, const std::u16string& text, int radius,
              WelcomeView& welcome, char16_t key)
      : views::LabelButton(std::move(callback), text),
        welcome_(&welcome), key_(key) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    SetHorizontalAlignment(gfx::ALIGN_CENTER);
    // The welcome keeps its contrast while another app is active, as on a
    // first launch from the Finder.
    SetAppearDisabledInInactiveWidget(false);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), radius);
    // Keep Return and Tab working from arrival, without drawing a harsh focus
    // ring until the user actually traverses with the keyboard.
    if (views::FocusRing* ring = views::FocusRing::Get(this)) {
      ring->SetHasFocusPredicate(base::BindRepeating([](const views::View* v) {
        const views::FocusManager* manager = v->GetFocusManager();
        return v->HasFocus() && manager &&
               manager->focus_change_reason() ==
                   views::FocusManager::FocusChangeReason::kFocusTraversal;
      }));
    }
  }

  bool OnKeyPressed(const ui::KeyEvent& event) override {
    return welcome_->OnKeyPressed(event) ||
           views::LabelButton::OnKeyPressed(event);
  }
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    auto layout = views::LabelButton::CalculateProposedLayout(size_bounds);
    if (!size_bounds.is_fully_bounded()) {
      return layout;
    }
    const int text_width = std::min(
        label()->GetPreferredSize().width(),
        std::max(0, layout.host_size.width() - 32 - 8 - KeycapWidth()));
    const int group_width = text_width + 8 + KeycapWidth();
    for (auto& child : layout.child_layouts) {
      if (child.child_view == label()) {
        child.bounds.set_x((layout.host_size.width() - group_width) / 2);
        child.bounds.set_width(text_width);
      }
    }
    return layout;
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const gfx::Rect badge(label()->bounds().right() + 8,
                          (height() - 20) / 2, KeycapWidth(), 20);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x14));
    canvas->DrawRoundRect(gfx::RectF(badge), 4, flags);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x26));
    gfx::RectF rim(badge);
    rim.Inset(0.5f);
    canvas->DrawRoundRect(rim, 3.5f, flags);
    const SkColor ink = SkColorSetA(SK_ColorWHITE, GetEnabled() ? 0xBF : 0x66);
    if (key_) {
      canvas->DrawStringRectWithFlags(std::u16string(1, key_),
          Font(0, gfx::Font::Weight::MEDIUM), ink, badge,
          gfx::Canvas::TEXT_ALIGN_CENTER);
    } else {
      canvas->DrawImageInt(gfx::CreateVectorIcon(kCornerDownLeftIcon, 14, ink),
                           badge.x() + (badge.width() - 14) / 2,
                           badge.y() + 3);
    }
  }

  // Keeps Return from reaching the window's accelerators first.
  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override {
    return event.key_code() == ui::VKEY_RETURN ||
           views::LabelButton::SkipDefaultKeyEventProcessing(event);
  }

 private:
  int KeycapWidth() const { return key_ ? 20 : 24; }

  const raw_ptr<WelcomeView> welcome_;
  const char16_t key_;
};

BEGIN_METADATA(SheetButton)
END_METADATA

bool IsDark(const views::View& view) {
  const ui::ColorProvider* provider = view.GetColorProvider();
  return provider &&
         color_utils::IsDark(provider->GetColor(ui::kColorSysSurface));
}

// A view on its own layer that takes no events.
void OnLayer(views::View& view) {
  view.SetPaintToLayer();
  view.layer()->SetFillsBoundsOpaquely(false);
  view.SetCanProcessEventsWithinSubtree(false);
}

// One of the background's blurred fields: a radial gradient filling its
// square bounds, on its own layer so the compositor drifts it.
class Field : public views::View {
  METADATA_HEADER(Field, views::View)

 public:
  explicit Field(const welcome::Field& field) : field_(field) {
    OnLayer(*this);
  }

  const welcome::Field& field() const { return field_; }

  void OnPaint(gfx::Canvas* canvas) override {
    const float radius = width() / 2.f;
    if (radius <= 0) {
      return;
    }
    SkColor4f color = SkColor4f::FromColor(Rgb(field_.rgb));
    color.fA = field_.alpha;
    SkColor4f mid = color;
    mid.fA = field_.alpha * welcome::kFieldMid;
    SkColor4f clear = color;
    clear.fA = 0;
    const SkColor4f colors[] = {color, mid, clear};
    const float stops[] = {0, welcome::kFieldMidStop, 1};
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setShader(cc::PaintShader::MakeRadialGradient(
        SkPoint::Make(radius, radius), radius, colors, stops, 3,
        SkTileMode::kClamp));
    canvas->DrawRect(gfx::RectF(GetLocalBounds()), flags);
  }

 private:
  const welcome::Field field_;
};

BEGIN_METADATA(Field)
END_METADATA

// An imported Space's theme over the whole window, diagonal like the
// sidebar's tint.
class Theme : public views::View {
  METADATA_HEADER(Theme, views::View)

 public:
  Theme() { OnLayer(*this); }

  void SetTint(SidebarTint tint) {
    tint_ = tint;
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    if (!tint_) {
      return;
    }
    cc::PaintFlags flags;
    flags.setShader(gfx::CreateGradientShader(
        gfx::Point(), gfx::Point(width(), height()), tint_->start, tint_->end));
    canvas->DrawRect(gfx::RectF(GetLocalBounds()), flags);
  }

 private:
  std::optional<SidebarTint> tint_;
};

BEGIN_METADATA(Theme)
END_METADATA

// Whether Esc in `view`'s window closes the welcome: only when focus isn't in
// an editable field or in the page, where Esc keeps its own meaning.
bool EscSkipsTour(const views::View& view) {
  const views::FocusManager* focus = view.GetFocusManager();
  for (const views::View* focused = focus ? focus->GetFocusedView() : nullptr;
       focused; focused = focused->parent()) {
    if (views::IsViewClass<views::Textfield>(focused) ||
        views::IsViewClass<views::WebView>(focused)) {
      return false;
    }
  }
  return true;
}

}  // namespace

WelcomeView::WelcomeView(ActionCallback action)
    : action_(std::move(action)),
      reduced_motion_(gfx::Animation::PrefersReducedMotion()) {
  SetPaintToLayer();
  layer()->SetMasksToBounds(true);
  GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  GetViewAccessibility().SetName(std::u16string(kHeadline));

  size_t i = 0;
  for (const welcome::Field& spec : welcome::kFields) {
    fields_[i++] = AddChildView(std::make_unique<Field>(spec));
  }
  theme_ = AddChildView(std::make_unique<Theme>());
  theme_->layer()->SetOpacity(0);

  content_ = AddChildView(std::make_unique<views::View>());
  content_->SetPaintToLayer();
  content_->layer()->SetFillsBoundsOpaquely(false);

  // The 3D ribbon's video when it's there, its last frame alone under Reduce
  // Motion, and the PNG otherwise.
  gfx::ImageSkia first;
#if BUILDFLAG(IS_MAC)
  if (reduced_motion_) {
    first = WelcomeRibbon::LastFrame();
  } else if ((ribbon_ = WelcomeRibbon::Load())) {
    first = ribbon_->Next();
    if (first.isNull()) {
      ribbon_.reset();
    }
  }
#endif  // BUILDFLAG(IS_MAC)
  mark_view_size_ = first.isNull() ? kMarkSize : kRibbonSize;
  auto mark = std::make_unique<views::ImageView>(
      ui::ImageModel::FromImageSkia(first.isNull() ? Mark() : first));
  mark->SetImageSize(gfx::Size(mark_view_size_, mark_view_size_));
  mark->GetViewAccessibility().SetIsIgnored(true);
  mark_ = content_->AddChildView(std::move(mark));
  OnLayer(*mark_);

  // The blurred copy sits under the headline and fades out as it sharpens.
  headline_blur_ = content_->AddChildView(Headline());
  headline_blur_->GetViewAccessibility().SetIsIgnored(true);
  OnLayer(*headline_blur_);
  headline_blur_->layer()->SetLayerBlur(kHeadlineBlur);
  headline_ = content_->AddChildView(Headline());
  headline_->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
  OnLayer(*headline_);

  const auto pressed = [](WelcomeView* view, Action action) {
    view->Press(action);
  };
  import_ = content_->AddChildView(std::make_unique<SheetButton>(
      base::BindRepeating(pressed, base::Unretained(this), Action::kImport),
      kImport, kButtonRadius, *this, u'A'));
  import_->SetVisible(false);
  dia_ = content_->AddChildView(std::make_unique<SheetButton>(
      base::BindRepeating(pressed, base::Unretained(this), Action::kImportDia),
      u"Import from Dia", kButtonRadius, *this, u'D'));
  dia_->SetVisible(false);
  start_ = content_->AddChildView(std::make_unique<SheetButton>(
      base::BindRepeating(pressed, base::Unretained(this),
                          Action::kStartBrowsing),
      kStart, kButtonRadius, *this, 0));
  // Let's go starts as the sole primary blue button; ShowImportFromArc()
  // promotes Import from Arc above it when Arc is detected on this Mac.
  for (views::LabelButton* button : {import_.get(), dia_.get(), start_.get()}) {
    button->SetBackground(controls::CreateButtonBackground(
        controls::Kind::kPrimary, controls::kHero, /*dark=*/true));
    button->SetEnabledTextColors(SK_ColorWHITE);
    button->SetTextColor(views::Button::STATE_DISABLED,
                         SkColorSetA(SK_ColorWHITE, 0x99));
    button->SetPreferredSize(gfx::Size(kButtonWidth, kButtonHeight));
    button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 16)));
    SetButtonFont(*button, Font(1, gfx::Font::Weight::SEMIBOLD));
    button->SetPaintToLayer();
    button->layer()->SetFillsBoundsOpaquely(false);
  }

  // Under Reduce Motion the logo starts in its spot above the headline.
  mark_docked_ = reduced_motion_;
  // Before Play(): only the background shows.
  for (views::View* view : std::initializer_list<views::View*>{
           mark_, headline_blur_, headline_, import_, dia_, start_}) {
    view->layer()->SetOpacity(0);
  }
  if (!reduced_motion_) {
    mark_->layer()->SetTransform(MarkAt(-kMarkRiseBy, 0));
    const gfx::Transform left =
        gfx::Transform::MakeTranslation(-kHeadlineSlideBy, 0);
    headline_->layer()->SetTransform(left);
    headline_blur_->layer()->SetTransform(left);
  }
}

WelcomeView::~WelcomeView() = default;

void WelcomeView::Play(base::TimeTicks start) {
  if (playing_) {
    return;
  }
  playing_ = true;
  // The logo's spot above the headline comes from the layout.
  if (needs_layout()) {
    DeprecatedLayoutImmediately();
  }
  views::AnimationBuilder builder;
  builder.SetPreemptionStrategy(
      ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET);
  if (reduced_motion_) {
    // Nothing moves: the logo, the headline and the choice fade in
    // together.
    views::AnimationSequenceBlock& fade =
        builder.Once().SetDuration(kReducedFade);
    for (views::View* view : std::initializer_list<views::View*>{
             mark_, headline_, import_, dia_, start_}) {
      fade.SetOpacity(view->layer(), 1, gfx::Tween::EASE_OUT);
    }
    return;
  }
  // welcome_timeline.h's times, from `start`.
  const base::TimeDelta elapsed = base::TimeTicks::Now() - start;
  const auto at = [elapsed](base::TimeDelta t) {
    return std::max(base::TimeDelta(), t - elapsed);
  };
  // Each At() ends the block before it, so `block` is always the newest.
  views::AnimationSequenceBlock* block = &builder.Once();
  ui::Layer* mark = mark_->layer();
  ui::Layer* headline = headline_->layer();
  ui::Layer* blurred = headline_blur_->layer();
  // The site's ease, leg by leg: the logo's rise and the headline's slide.
  for (int leg = 0; leg < kEaseLegs; ++leg) {
    const double from = static_cast<double>(leg) / kEaseLegs;
    const float eased = static_cast<float>(SiteEase((leg + 1.0) / kEaseLegs));
    block = &block->At(at(kMarkIn + kMarkRise * from))
                 .SetDuration(kMarkRise / kEaseLegs)
                 .SetOpacity(mark, eased)
                 .SetTransform(mark, MarkAt(-kMarkRiseBy * (1 - eased), 0));
    const gfx::Transform slide =
        gfx::Transform::MakeTranslation(-kHeadlineSlideBy * (1 - eased), 0);
    block = &block->At(at(kHeadlineAt + kHeadlineSlide * from))
                 .SetDuration(kHeadlineSlide / kEaseLegs)
                 .SetTransform(headline, slide)
                 .SetTransform(blurred, slide);
  }
  // The ribbon plays once as the logo comes in and rests on its last frame.
  if (ribbon_) {
    ribbon_start_timer_.Start(FROM_HERE, at(kMarkIn), this,
                              &WelcomeView::StartRibbon);
  }
  // One drift, up and turned, then back.
  block = &block->At(at(kMarkIn + kMarkRise))
               .SetDuration(kMarkDrift / 2)
               .SetTransform(mark, MarkAt(kMarkDriftBy, kMarkTurn),
                             gfx::Tween::EASE_IN_OUT)
               .Then()
               .SetDuration(kMarkDrift / 2)
               .SetTransform(mark, MarkAt(0, 0), gfx::Tween::EASE_IN_OUT);
  // Then it moves up to the top of the stack above the headline, and stays
  // there.
  mark_docked_ = true;
  block = &block->At(at(kMarkDockAt))
               .SetDuration(kMarkDock)
               .SetTransform(mark, MarkDocked(), gfx::Tween::EASE_IN_OUT);
  // The blur clears: the blurred copy comes in, then gives way to the sharp
  // one.
  block = &block->At(at(kHeadlineAt))
               .SetDuration(kBlurIn)
               .SetOpacity(blurred, 0.9f, gfx::Tween::EASE_OUT)
               .Then()
               .SetDuration(kHeadlineSlide - kBlurIn)
               .SetOpacity(blurred, 0, gfx::Tween::EASE_IN);
  block = &block->At(at(kHeadlineAt + kSharpIn))
               .SetDuration(kHeadlineSlide - kSharpIn)
               .SetOpacity(headline, 1, gfx::Tween::EASE_OUT);
  // The choice fades in as the headline lands. It only fades, so it never
  // moves while it can be pressed.
  block = &block->At(at(kChoiceAt)).SetDuration(kChoiceFade);
  for (views::View* view :
       std::initializer_list<views::View*>{import_, dia_, start_}) {
    block->SetOpacity(view->layer(), 1, gfx::Tween::EASE_OUT);
  }
  // The fields hold still until the window shows, so the blob's copy of
  // them hands off with no jump.
  drift_timer_.Start(
      FROM_HERE, at(kWindowShown),
      base::BindOnce(&WelcomeView::StartDrift, base::Unretained(this)));
}

void WelcomeView::StartDrift() {
  if (drifting_ || !playing_ || reduced_motion_ || width() <= 0 ||
      drift_timer_.IsRunning()) {
    return;
  }
  drifting_ = true;
  // A slow loop around where each field starts, easing at each turn.
  for (views::View* view : fields_) {
    const welcome::Field& spec = views::AsViewClass<Field>(view)->field();
    const float dx = spec.reach * width();
    const float dy = spec.reach * height();
    const std::array<gfx::Transform, 4> stops = {
        gfx::Transform::MakeTranslation(dx, dy / 2),
        gfx::Transform::MakeTranslation(0, dy),
        gfx::Transform::MakeTranslation(-dx, dy / 2),
        gfx::Transform(),
    };
    const base::TimeDelta leg = base::Seconds(spec.period / stops.size());
    views::AnimationBuilder builder;
    builder.SetPreemptionStrategy(
        ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET);
    views::AnimationSequenceBlock* block = &builder.Repeatedly();
    bool first = true;
    for (const gfx::Transform& stop : stops) {
      if (!std::exchange(first, false)) {
        block = &block->Then();
      }
      block->SetDuration(leg).SetTransform(view->layer(), stop,
                                           gfx::Tween::EASE_IN_OUT);
    }
  }
}

void WelcomeView::StartRibbon() {
  ribbon_timer_.Start(FROM_HERE, WelcomeRibbon::FrameInterval(), this,
                      &WelcomeView::NextRibbonFrame);
}

void WelcomeView::NextRibbonFrame() {
  const gfx::ImageSkia frame = ribbon_ ? ribbon_->Next() : gfx::ImageSkia();
  if (frame.isNull()) {
    // The last frame stays.
    ribbon_timer_.Stop();
    ribbon_.reset();
    return;
  }
  mark_->SetImage(ui::ImageModel::FromImageSkia(frame));
}

void WelcomeView::ShowImportFromArc() {
  ShowImportButton(*import_);
}

void WelcomeView::ShowImportFromDia() {
  ShowImportButton(*dia_);
}

void WelcomeView::ShowImportButton(views::LabelButton& button) {
  if (!import_->GetEnabled() || exiting_) {
    return;
  }
  const bool move_focus = start_->HasFocus();
  button.SetVisible(true);
  dia_->SetBackground(controls::CreateButtonBackground(
      controls::Kind::kSecondary, controls::kHero, /*dark=*/true));
  start_->SetBackground(controls::CreateButtonBackground(
      controls::Kind::kQuiet, controls::kHero, /*dark=*/true));
  start_->SetEnabledTextColors(kInk);
  InvalidateLayout();
  if (move_focus) {
    GetDefaultFocusableChild()->RequestFocus();
  }
}

void WelcomeView::FinishIntro() {
  playing_ = true;
  // A press stops the ribbon where it is.
  ribbon_start_timer_.Stop();
  ribbon_timer_.Stop();
  ribbon_.reset();
  for (views::View* view : std::initializer_list<views::View*>{
           mark_, headline_blur_, headline_, import_, dia_, start_}) {
    view->layer()->GetAnimator()->StopAnimating();
  }
  mark_docked_ = true;
  mark_->layer()->SetTransform(MarkDocked());
  headline_blur_->layer()->SetOpacity(0);
  headline_blur_->layer()->SetTransform(gfx::Transform());
  headline_->layer()->SetTransform(gfx::Transform());
  for (views::View* view : std::initializer_list<views::View*>{
           mark_, headline_, import_, dia_, start_}) {
    view->layer()->SetOpacity(1);
  }
  if (drift_timer_.IsRunning()) {
    drift_timer_.Stop();
  }
  StartDrift();
}

void WelcomeView::CrossfadeTo(SidebarTint tint,
                              bool dia,
                              base::OnceClosure done) {
  FinishIntro();
  views::LabelButton* imported = dia ? dia_.get() : import_.get();
  const std::u16string text = dia ? u"Imported from Dia" : kImported;
  imported->SetText(text);
  imported->GetViewAccessibility().SetName(text);
  import_->SetEnabled(false);
  dia_->SetEnabled(false);
  InvalidateLayout();
  views::AsViewClass<Theme>(theme_.get())->SetTint(tint);
  const base::TimeDelta fade = reduced_motion_ ? kReducedFade : kThemeFade;
  // The fields give way to the theme.
  views::AnimationBuilder builder;
  builder.SetPreemptionStrategy(
      ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET);
  views::AnimationSequenceBlock& block = builder.Once().SetDuration(fade);
  block.SetOpacity(theme_->layer(), 1, gfx::Tween::EASE_OUT);
  for (views::View* field : fields_) {
    block.SetOpacity(field->layer(), 0, gfx::Tween::EASE_OUT);
  }
  theme_timer_.Start(FROM_HERE, fade, std::move(done));
}

base::TimeDelta WelcomeView::Exit() {
  if (exiting_) {
    return base::TimeDelta();
  }
  FinishIntro();
  theme_timer_.Stop();
  exiting_ = true;
  SetCanProcessEventsWithinSubtree(false);
  // Read again: Reduce Motion may have changed since the welcome showed.
  const bool reduced = gfx::Animation::PrefersReducedMotion();
  const base::TimeDelta duration = reduced ? kReducedFade : kExit;
  views::AnimationBuilder builder;
  builder.SetPreemptionStrategy(
      ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET);
  views::AnimationSequenceBlock& block =
      builder.Once().SetDuration(duration).SetOpacity(layer(), 0,
                                                      gfx::Tween::EASE_OUT);
  if (!reduced) {
    block.SetTransform(content_->layer(),
                       gfx::Transform::MakeTranslation(kExitSlide, 0),
                       gfx::Tween::EASE_OUT);
  }
  return duration;
}

void WelcomeView::Layout(PassKey) {
  const int w = width();
  const int h = height();
  const float longer = std::max(w, h);
  for (views::View* view : fields_) {
    const welcome::Field& spec = views::AsViewClass<Field>(view)->field();
    const int radius = static_cast<int>(spec.radius * longer);
    view->SetBounds(static_cast<int>(spec.x * w) - radius,
                    static_cast<int>(spec.y * h) - radius, 2 * radius,
                    2 * radius);
  }
  theme_->SetBoundsRect(GetLocalBounds());
  content_->SetBoundsRect(GetLocalBounds());
  // The logo, the headline and the choice under it, centred together. The
  // logo is laid out at the centre, where it rises in, and moves up to the
  // stack's top.
  const gfx::Size headline = headline_->GetPreferredSize();
  const int buttons = 1 + import_->GetVisible() + dia_->GetVisible();
  const welcome::ColumnLayout column =
      welcome::LayoutColumn(h, headline.height(), buttons);
  // Ribbon frames overhang the visible logo evenly, including when shrunk.
  const int mark_size = mark_view_size_ * column.mark / kMarkSize;
  mark_->SetImageSize(gfx::Size(mark_size, mark_size));
  mark_->SetBounds((w - mark_size) / 2, (h - mark_size) / 2,
                   mark_size, mark_size);
  mark_top_ = column.top;
  int y = mark_top_ + column.mark + column.mark_gap;
  for (views::View* view :
       std::initializer_list<views::View*>{headline_, headline_blur_}) {
    view->SetBounds((w - headline.width()) / 2, y, headline.width(),
                    column.headline);
  }
  y += column.headline + column.choice_gap;
  for (views::LabelButton* button : {import_.get(), dia_.get(), start_.get()}) {
    if (button->GetVisible()) {
      button->SetBounds((w - kButtonWidth) / 2, y, kButtonWidth, column.button);
      y += column.button + column.button_gap;
    }
  }
  // Bounds or late Arc detection can invalidate a queued dock destination.
  ui::LayerAnimator* animator = mark_->layer()->GetAnimator();
  if (mark_docked_ && animator->GetTargetTransform() != MarkDocked()) {
    animator->StopAnimatingProperty(ui::LayerAnimationElement::TRANSFORM);
    mark_->layer()->SetTransform(MarkDocked());
  }
  StartDrift();
}

gfx::Transform WelcomeView::MarkDocked() const {
  // Only a whole-DIP move up from the centre, so the logo stays crisp.
  const int display_size = mark_->width() * kMarkSize / mark_view_size_;
  const int box = mark_->y() + (mark_->height() - display_size) / 2;
  return gfx::Transform::MakeTranslation(0, mark_top_ - box);
}

void WelcomeView::TakeFocus() {
  SetPaneFocusAndFocusDefault();
  GetViewAccessibility().AnnounceText(std::u16string(kHeadline));
}

uint32_t WelcomeView::BaseColor() const {
  return IsDark(*this) ? kMidnightDark : welcome::kMidnight;
}

bool WelcomeView::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator.key_code() == ui::VKEY_ESCAPE && EscSkipsTour(*this)) {
    Press(Action::kSkipTour);
    return true;
  }
  return views::AccessiblePaneView::AcceleratorPressed(accelerator);
}

views::View* WelcomeView::GetDefaultFocusableChild() {
  for (views::LabelButton* button : {import_.get(), dia_.get(), start_.get()}) {
    if (button->GetVisible() && button->GetEnabled()) {
      return button;
    }
  }
  return start_;
}

bool WelcomeView::OnKeyPressed(const ui::KeyEvent& event) {
  const auto* focus = GetFocusManager();
  if (exiting_ || !focus || !Contains(focus->GetFocusedView()) ||
      event.IsCommandDown() || event.IsControlDown() || event.IsAltDown()) {
    return false;
  }
  views::LabelButton* button = nullptr;
  Action action = Action::kStartBrowsing;
  switch (event.key_code()) {
    case ui::VKEY_A:
      button = import_;
      action = Action::kImport;
      break;
    case ui::VKEY_D:
      button = dia_;
      action = Action::kImportDia;
      break;
    case ui::VKEY_RETURN:
      button = start_;
      break;
    default:
      return false;
  }
  if (!button->GetVisible() || !button->GetEnabled()) {
    return false;
  }
  if (!event.is_repeat()) {
    Press(action);
  }
  return true;
}

void WelcomeView::OnPaint(gfx::Canvas* canvas) {
  canvas->DrawColor(Rgb(BaseColor()));
}

bool WelcomeView::OnMousePressed(const ui::MouseEvent& event) {
  if (!closes_on_click_) {
    return views::AccessiblePaneView::OnMousePressed(event);
  }
  Press(Action::kSkipTour);
  return true;
}

void WelcomeView::Press(Action action) {
  if (exiting_) {
    return;
  }
  FinishIntro();
  // A copy: the action may close the welcome and delete this view.
  auto run = action_;
  run.Run(action);
}

BEGIN_METADATA(WelcomeView)
END_METADATA

}  // namespace myarc
