#include "myarc/welcome_view.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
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
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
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
#include "ui/views/controls/styled_label.h"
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
constexpr char16_t kStart[] = u"Let\u2019s go";
constexpr char16_t kImportTitle[] = u"Import from another browser";
constexpr char16_t kImportSubtitle[] =
    u"Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, or HTML bookmarks";
constexpr char16_t kCliTitle[] = u"Install CLI & MCP";
constexpr char16_t kCliSubtitle[] =
    u"Isolated Agent Space for Claude Code, Codex & Cursor. ";
constexpr char16_t kLearnMore[] = u"Learn more \u2192";
constexpr char16_t kTryPrompt[] =
    u"Use myArc to read the title of example.com in an ephemeral tab, then "
    u"close it.";

// The logo's full display size; short windows shrink it to fit.
constexpr int kMarkSize = 120;
// The ribbon video's frames: the mark fills about two thirds of them, so
// they show this big, centred on the logo's box, to match its size.
constexpr int kRibbonSize = 180;
// Let's go, under the cards.
constexpr int kStartWidth = 204;
constexpr int kStartHeight = 44;
constexpr int kButtonRadius = static_cast<int>(controls::kHero.radius);
// The cards' column and their buttons.
constexpr int kColumnWidth = 500;
constexpr int kCardGap = 14;
constexpr int kStartGap = 28;
constexpr int kCardButtonHeight = 36;
constexpr int kCardButtonRadius = 9;
constexpr SkColor kInkDim = SkColorSetARGB(0xB8, 0xF5, 0xF2, 0xEC);
constexpr SkColor kLink = SkColorSetRGB(0x82, 0xB4, 0xFF);
constexpr SkColor kGreen = SkColorSetRGB(0x34, 0xD3, 0x99);
constexpr SkColor kDoneInk = SkColorSetRGB(0xA7, 0xF3, 0xD0);
constexpr SkColor kDoneFill = SkColorSetARGB(0x29, 0x34, 0xD3, 0x99);
// The picker's swap with the column.
constexpr base::TimeDelta kPickerSwap = base::Milliseconds(300);
constexpr float kPickerRise = 12;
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
constexpr base::TimeDelta kCopiedFor = base::Milliseconds(1400);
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
        std::max(0, layout.host_size.width() - 26 - 8 - KeycapWidth()));
    const int group_width = text_width + 8 + KeycapWidth();
    for (auto& child : layout.child_layouts) {
      if (child.child_view == label()) {
        child.bounds.set_x((layout.host_size.width() - group_width) / 2);
        child.bounds.set_width(text_width);
      }
    }
    return layout;
  }

  // Done buttons drop their key.
  void SetShowsKeycap(bool shows) {
    shows_keycap_ = shows;
    InvalidateLayout();
    SchedulePaint();
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    if (!shows_keycap_) {
      return;
    }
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
  int KeycapWidth() const {
    return shows_keycap_ ? (key_ ? 20 : 24) : -8;
  }

  const raw_ptr<WelcomeView> welcome_;
  const char16_t key_;
  bool shows_keycap_ = true;

 public:
  // Wide enough for the label and its key.
  int FitWidth() const {
    return 14 + label()->GetPreferredSize().width() +
           (shows_keycap_ ? 8 + KeycapWidth() : 0) + 12;
  }
};

BEGIN_METADATA(SheetButton)
END_METADATA

std::unique_ptr<views::Label> CardLabel(const std::u16string& text,
                                        int delta,
                                        gfx::Font::Weight weight,
                                        SkColor color) {
  auto label = std::make_unique<views::Label>(text);
  label->SetFontList(Font(delta, weight));
  label->SetAutoColorReadabilityEnabled(false);
  label->SetBackgroundColor(SK_ColorTRANSPARENT);
  label->SetSubpixelRenderingEnabled(false);
  label->SetEnabledColor(color);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  return label;
}

// A glass card: its icon, title and subtitle, and its button at the right.
class Card : public views::View {
  METADATA_HEADER(Card, views::View)

 public:
  Card(std::u16string icon,
       std::unique_ptr<views::Label> title,
       std::unique_ptr<views::View> subtitle,
       std::unique_ptr<SheetButton> button)
      : icon_(std::move(icon)) {
    SetNotifyEnterExitOnChild(true);
    title_ = AddChildView(std::move(title));
    subtitle_ = AddChildView(std::move(subtitle));
    button_ = AddChildView(std::move(button));
  }

  int HeightFor(int width) const {
    const int text = std::max(
        0, width - 18 - 40 - 16 - 16 - button_->FitWidth() - 18);
    const int body = title_->GetPreferredSize().height() + 4 +
                     subtitle_->GetHeightForWidth(text);
    return std::max(40, body) + 32;
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int width = available_size.width().is_bounded()
                          ? available_size.width().value()
                          : kColumnWidth;
    return gfx::Size(width, HeightFor(width));
  }

  void Layout(PassKey) override {
    const int button_width = button_->FitWidth();
    button_->SetBounds(width() - 18 - button_width,
                       (height() - kCardButtonHeight) / 2, button_width,
                       kCardButtonHeight);
    const int left = 18 + 40 + 16;
    const int text = std::max(0, button_->x() - 16 - left);
    const int title = title_->GetPreferredSize().height();
    const int subtitle = subtitle_->GetHeightForWidth(text);
    const int top = (height() - (title + 4 + subtitle)) / 2;
    title_->SetBounds(left, top, text, title);
    subtitle_->SetBounds(left, top + title + 4, text, subtitle);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    gfx::RectF card(GetLocalBounds());
    flags.setColor(SkColorSetA(SK_ColorWHITE, hovered_ ? 0x1D : 0x13));
    canvas->DrawRoundRect(card, 15, flags);
    card.Inset(0.5f);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(SkColorSetA(SK_ColorWHITE, hovered_ ? 0x38 : 0x24));
    canvas->DrawRoundRect(card, 14.5f, flags);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    const gfx::Rect icon(18, (height() - 40) / 2, 40, 40);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x17));
    canvas->DrawRoundRect(gfx::RectF(icon), 11, flags);
    canvas->DrawStringRectWithFlags(icon_, Font(2, gfx::Font::Weight::MEDIUM),
                                    kInk, icon,
                                    gfx::Canvas::TEXT_ALIGN_CENTER);
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    hovered_ = true;
    SchedulePaint();
  }
  void OnMouseExited(const ui::MouseEvent& event) override {
    hovered_ = false;
    SchedulePaint();
  }

 private:
  const std::u16string icon_;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::View> subtitle_ = nullptr;
  raw_ptr<SheetButton> button_ = nullptr;
  bool hovered_ = false;
};

BEGIN_METADATA(Card)
END_METADATA

// Shown once the CLI is installed: the prompt to try first, with Copy.
class TryPrompt : public views::View {
  METADATA_HEADER(TryPrompt, views::View)

 public:
  TryPrompt() {
#if BUILDFLAG(IS_MAC)
    const std::u16string head = u"Installed ~/.local/bin/myarc + agent skill";
#else
    const std::u16string head = u"Installed the myarc CLI + agent skill";
#endif
    head_ = AddChildView(
        CardLabel(head, -2, gfx::Font::Weight::SEMIBOLD, kGreen));
    prompt_ = AddChildView(CardLabel(
        base::StrCat({u"\u201C", kTryPrompt, u"\u201D"}), -1,
        gfx::Font::Weight::NORMAL, kInkDim));
    prompt_->SetMultiLine(true);
    copy_ = AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(&TryPrompt::Copy, base::Unretained(this)),
        u"Copy prompt"));
    copy_->SetFocusBehavior(FocusBehavior::ALWAYS);
    copy_->SetAppearDisabledInInactiveWidget(false);
    copy_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    copy_->SetBackground(controls::CreateButtonBackground(
        controls::Kind::kSecondary, controls::ButtonSize{22, 6.f, 9, 11},
        /*dark=*/true));
    copy_->SetEnabledTextColors(kInk);
    copy_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 9)));
    views::InstallRoundRectHighlightPathGenerator(copy_, gfx::Insets(), 6);
    SetButtonFont(*copy_, Font(-2, gfx::Font::Weight::NORMAL));
  }

  int HeightFor(int width) const {
    return 12 + 22 + 6 + prompt_->GetHeightForWidth(std::max(0, width - 32)) +
           12;
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kColumnWidth, HeightFor(kColumnWidth));
  }

  void Layout(PassKey) override {
    const int copy = copy_->GetPreferredSize().width();
    copy_->SetBounds(width() - 16 - copy, 12, copy, 22);
    head_->SetBounds(16, 12, std::max(0, copy_->x() - 24), 22);
    prompt_->SetBounds(16, 12 + 22 + 6, std::max(0, width() - 32),
                       prompt_->GetHeightForWidth(std::max(0, width() - 32)));
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    gfx::RectF box(GetLocalBounds());
    flags.setColor(SkColorSetARGB(0x8F, 0x0A, 0x0E, 0x18));
    canvas->DrawRoundRect(box, 12, flags);
    box.Inset(0.5f);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x1F));
    canvas->DrawRoundRect(box, 11.5f, flags);
  }

 private:
  void Copy() {
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
        .WriteText(kTryPrompt);
    copy_->SetText(u"Copied \u2713");
    copy_->GetViewAccessibility().AnnounceText(u"Prompt copied");
    InvalidateLayout();
    copied_timer_.Start(FROM_HERE, kCopiedFor,
                        base::BindOnce(
                            [](TryPrompt* prompt) {
                              prompt->copy_->SetText(u"Copy prompt");
                              prompt->InvalidateLayout();
                            },
                            base::Unretained(this)));
  }

  raw_ptr<views::Label> head_ = nullptr;
  raw_ptr<views::Label> prompt_ = nullptr;
  raw_ptr<views::LabelButton> copy_ = nullptr;
  base::OneShotTimer copied_timer_;
};

BEGIN_METADATA(TryPrompt)
END_METADATA

// Card and Let's go buttons: `kind`'s fill, or the done state's green.
void StyleButton(views::LabelButton& button,
                 controls::Kind kind,
                 controls::ButtonSize size) {
  button.SetBackground(
      controls::CreateButtonBackground(kind, size, /*dark=*/true));
  button.SetEnabledTextColors(SK_ColorWHITE);
  button.SetTextColor(views::Button::STATE_DISABLED,
                      SkColorSetA(SK_ColorWHITE, 0x99));
}

void StyleDone(views::LabelButton& button, const std::u16string& text) {
  button.SetText(text);
  button.GetViewAccessibility().SetName(text);
  button.SetBackground(
      views::CreateRoundedRectBackground(kDoneFill, kCardButtonRadius));
  button.SetEnabledTextColors(kDoneInk);
  button.SetTextColor(views::Button::STATE_DISABLED, kDoneInk);
  button.SetEnabled(false);
  views::AsViewClass<SheetButton>(&button)->SetShowsKeycap(false);
}

constexpr controls::ButtonSize kCardButton{kCardButtonHeight,
                                           kCardButtonRadius, 14, 13};
constexpr controls::ButtonSize kStartButton{kStartHeight, 12.f, 22, 14};

// One layer's end state for Ease().
struct Move {
  raw_ptr<ui::Layer> layer;
  float opacity;
  std::optional<gfx::Transform> transform;
};

// Moves the layers on the site's ease, as straight legs on the compositor.
void Ease(base::TimeDelta duration, const std::vector<Move>& moves) {
  std::vector<float> opacities;
  std::vector<gfx::Transform> transforms;
  for (const Move& move : moves) {
    opacities.push_back(move.layer->opacity());
    transforms.push_back(move.layer->transform());
  }
  views::AnimationBuilder builder;
  builder.SetPreemptionStrategy(
      ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET);
  views::AnimationSequenceBlock* block = &builder.Once();
  for (int leg = 0; leg < kEaseLegs; ++leg) {
    const double eased = SiteEase((leg + 1.0) / kEaseLegs);
    if (leg) {
      block = &block->Then();
    }
    block->SetDuration(duration / kEaseLegs);
    for (size_t i = 0; i < moves.size(); ++i) {
      ui::Layer* layer = moves[i].layer;
      block->SetOpacity(layer,
                        static_cast<float>(opacities[i] +
                                           (moves[i].opacity - opacities[i]) *
                                               eased));
      if (moves[i].transform) {
        block->SetTransform(layer,
                            gfx::Tween::TransformValueBetween(
                                eased, transforms[i], *moves[i].transform));
      }
    }
  }
}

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

WelcomeView::WelcomeView(ActionCallback action,
                         ImportPicker::ImportCallback import)
    : action_(std::move(action)),
      import_callback_(std::move(import)),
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
  choice_ = content_->AddChildView(std::make_unique<views::View>());
  choice_->SetPaintToLayer();
  choice_->layer()->SetFillsBoundsOpaquely(false);

  auto import_button = std::make_unique<SheetButton>(
      base::BindRepeating(&WelcomeView::OpenPicker, base::Unretained(this)),
      u"Import\u2026", kCardButtonRadius, *this, u'I');
  import_ = import_button.get();
  StyleButton(*import_, controls::Kind::kPrimary, kCardButton);
  auto import_title = CardLabel(kImportTitle, 1, gfx::Font::Weight::SEMIBOLD,
                                SK_ColorWHITE);
  import_title_ = import_title.get();
  auto import_subtitle =
      CardLabel(kImportSubtitle, -1, gfx::Font::Weight::NORMAL, kInkDim);
  import_subtitle->SetMultiLine(true);
  import_subtitle_ = import_subtitle.get();
  import_card_ = choice_->AddChildView(std::make_unique<Card>(
      u"\u21C4", std::move(import_title), std::move(import_subtitle),
      std::move(import_button)));
  import_card_->SetVisible(false);

  auto cli = std::make_unique<SheetButton>(
      base::BindRepeating(pressed, base::Unretained(this),
                          Action::kInstallCli),
      u"Install", kCardButtonRadius, *this, u'C');
  cli_ = cli.get();
  StyleButton(*cli_, controls::Kind::kSecondary, kCardButton);
  auto cli_title =
      CardLabel(kCliTitle, 1, gfx::Font::Weight::SEMIBOLD, SK_ColorWHITE);
  cli_title_ = cli_title.get();
  // Learn more opens a tab under the welcome, which stays.
  auto cli_subtitle = std::make_unique<views::StyledLabel>();
  cli_subtitle->SetText(base::StrCat({kCliSubtitle, kLearnMore}));
  cli_subtitle->SetDisplayedOnBackgroundColor(SkColorSetRGB(0x1A, 0x22, 0x30));
  const size_t link_at = std::u16string_view(kCliSubtitle).size();
  views::StyledLabel::RangeStyleInfo text_style;
  text_style.override_color = kInkDim;
  text_style.custom_font = Font(-1, gfx::Font::Weight::NORMAL);
  cli_subtitle->AddStyleRange(gfx::Range(0, link_at), text_style);
  views::StyledLabel::RangeStyleInfo link_style =
      views::StyledLabel::RangeStyleInfo::CreateForLink(base::BindRepeating(
          pressed, base::Unretained(this), Action::kLearnMore));
  link_style.override_color = kLink;
  link_style.custom_font = Font(-1, gfx::Font::Weight::MEDIUM);
  cli_subtitle->AddStyleRange(
      gfx::Range(link_at, link_at + std::u16string_view(kLearnMore).size()),
      link_style);
  cli_card_ = choice_->AddChildView(std::make_unique<Card>(
      u">_", std::move(cli_title), std::move(cli_subtitle), std::move(cli)));

  try_prompt_ = choice_->AddChildView(std::make_unique<TryPrompt>());
  try_prompt_->SetVisible(false);

  start_ = choice_->AddChildView(std::make_unique<SheetButton>(
      base::BindRepeating(pressed, base::Unretained(this),
                          Action::kStartBrowsing),
      kStart, kButtonRadius, *this, 0));
  // Let's go turns primary once an import lands.
  StyleButton(*start_, controls::Kind::kSecondary, kStartButton);
  start_->SetEnabledTextColors(kInk);
  for (views::LabelButton* button :
       {import_.get(), cli_.get(), start_.get()}) {
    button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 14)));
    SetButtonFont(*button, Font(button == start_ ? 1 : 0,
                                gfx::Font::Weight::SEMIBOLD));
  }

  picker_ = content_->AddChildView(std::make_unique<ImportPicker>(
      base::BindRepeating(
          [](WelcomeView* view, foundation::BrowserImportKind kind,
             const std::u16string& name) {
            view->ClosePicker();
            // A copy: the import may close the welcome.
            auto run = view->import_callback_;
            run.Run(kind, name);
          },
          base::Unretained(this)),
      base::BindRepeating(&WelcomeView::ClosePicker, base::Unretained(this))));
  picker_->SetPaintToLayer();
  picker_->layer()->SetFillsBoundsOpaquely(false);
  picker_->SetVisible(false);

  // Under Reduce Motion the logo starts in its spot above the headline.
  mark_docked_ = reduced_motion_;
  // Before Play(): only the background shows.
  for (views::View* view : std::initializer_list<views::View*>{
           mark_, headline_blur_, headline_, choice_}) {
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
    for (views::View* view :
         std::initializer_list<views::View*>{mark_, headline_, choice_}) {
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
  block = &block->At(at(kChoiceAt))
               .SetDuration(kChoiceFade)
               .SetOpacity(choice_->layer(), 1, gfx::Tween::EASE_OUT);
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

void WelcomeView::SetImportOffered(bool offered) {
  if (imported_ || exiting_) {
    return;
  }
  import_card_->SetVisible(offered);
  InvalidateLayout();
}

void WelcomeView::SetCliInstalling() {
  cli_->SetText(u"Installing\u2026");
  cli_->SetEnabled(false);
  InvalidateLayout();
}

void WelcomeView::SetCliInstalled(const std::string& error) {
  if (!error.empty()) {
    cli_->SetText(u"Retry");
    cli_->SetEnabled(true);
    cli_->GetViewAccessibility().AnnounceText(
        base::UTF8ToUTF16("Install failed: " + error));
    InvalidateLayout();
    return;
  }
  const bool had_focus = cli_->HasFocus();
  StyleDone(*cli_, u"Installed \u2713");
  cli_title_->SetText(u"CLI & MCP installed \u2713");
  try_prompt_->SetVisible(true);
  InvalidateLayout();
  if (had_focus) {
    GetDefaultFocusableChild()->RequestFocus();
  }
}

bool WelcomeView::PickerOpen() const {
  return picker_->GetVisible() && !picker_timer_.IsRunning();
}

void WelcomeView::OpenPicker() {
  if (exiting_ || imported_ || !import_card_->GetVisible() || PickerOpen()) {
    return;
  }
  FinishIntro();
  picker_->Reset();
  ShowPicker(true);
}

void WelcomeView::ClosePicker() {
  if (PickerOpen()) {
    ShowPicker(false);
  }
}

void WelcomeView::ShowPicker(bool show) {
  picker_timer_.Stop();
  const bool reduced = gfx::Animation::PrefersReducedMotion();
  const base::TimeDelta duration = reduced ? kReducedFade : kPickerSwap;
  const gfx::Transform lowered =
      gfx::Transform::MakeTranslation(0, reduced ? 0 : kPickerRise);
  if (show) {
    picker_->SetVisible(true);
    picker_->layer()->SetOpacity(0);
    picker_->layer()->SetTransform(lowered);
    InvalidateLayout();
  }
  // The column steps back while the picker shows, and takes no events.
  choice_->SetCanProcessEventsWithinSubtree(!show);
  const float column = show ? 0 : 1;
  Ease(duration, {{mark_->layer(), column, std::nullopt},
                  {headline_->layer(), column, std::nullopt},
                  {choice_->layer(), column, std::nullopt},
                  {picker_->layer(), show ? 1.f : 0.f,
                   show ? gfx::Transform() : lowered}});
  if (show) {
    picker_->FocusFirst();
    GetViewAccessibility().AnnounceText(u"Import from another browser");
    return;
  }
  picker_timer_.Start(FROM_HERE, duration,
                      base::BindOnce(
                          [](WelcomeView* view) {
                            view->picker_->SetVisible(false);
                            view->InvalidateLayout();
                          },
                          base::Unretained(this)));
  GetDefaultFocusableChild()->RequestFocus();
}

void WelcomeView::FinishIntro() {
  playing_ = true;
  // A press stops the ribbon where it is.
  ribbon_start_timer_.Stop();
  ribbon_timer_.Stop();
  ribbon_.reset();
  for (views::View* view : std::initializer_list<views::View*>{
           mark_, headline_blur_, headline_, choice_}) {
    view->layer()->GetAnimator()->StopAnimating();
  }
  mark_docked_ = true;
  mark_->layer()->SetTransform(MarkDocked());
  headline_blur_->layer()->SetOpacity(0);
  headline_blur_->layer()->SetTransform(gfx::Transform());
  headline_->layer()->SetTransform(gfx::Transform());
  // An open picker keeps the column hidden.
  const float column = PickerOpen() ? 0 : 1;
  for (views::View* view :
       std::initializer_list<views::View*>{mark_, headline_, choice_}) {
    view->layer()->SetOpacity(column);
  }
  if (drift_timer_.IsRunning()) {
    drift_timer_.Stop();
  }
  StartDrift();
}

void WelcomeView::CrossfadeTo(SidebarTint tint,
                              const std::u16string& source,
                              base::OnceClosure done) {
  ClosePicker();
  FinishIntro();
  imported_ = true;
  const std::u16string title = base::StrCat(
      {u"Imported from ", source.empty() ? u"another browser" : source,
       u" \u2713"});
  import_card_->SetVisible(true);
  import_title_->SetText(title);
  import_subtitle_->SetText(
      u"Spaces, Favorites, and pinned folders are ready.");
  StyleDone(*import_, u"Done \u2713");
  // Let's go is the next step now.
  StyleButton(*start_, controls::Kind::kPrimary, kStartButton);
  InvalidateLayout();
  start_->RequestFocus();
  GetViewAccessibility().AnnounceText(title);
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
  const int column_width = std::min(kColumnWidth, std::max(0, w - 72));
  const welcome::ColumnLayout column = welcome::LayoutColumn(
      h, headline.height(), LayoutChoice(column_width, /*apply=*/false));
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
  choice_->SetBounds((w - column_width) / 2, y, column_width, column.choice);
  LayoutChoice(column_width, /*apply=*/true);
  // The picker sits centred in the window, in the column's place.
  const gfx::Size picker = picker_->GetPreferredSize();
  const int picker_height = std::min(picker.height(), std::max(0, h - 48));
  picker_->SetBounds((w - picker.width()) / 2, (h - picker_height) / 2,
                     picker.width(), picker_height);
  // Bounds or a late card can invalidate a queued dock destination.
  ui::LayerAnimator* animator = mark_->layer()->GetAnimator();
  if (mark_docked_ && animator->GetTargetTransform() != MarkDocked()) {
    animator->StopAnimatingProperty(ui::LayerAnimationElement::TRANSFORM);
    mark_->layer()->SetTransform(MarkDocked());
  }
  StartDrift();
}

int WelcomeView::LayoutChoice(int width, bool apply) {
  int y = 0;
  for (views::View* card : {import_card_.get(), cli_card_.get()}) {
    if (!card->GetVisible()) {
      continue;
    }
    const int height = views::AsViewClass<Card>(card)->HeightFor(width);
    if (apply) {
      card->SetBounds(0, y, width, height);
    }
    y += height + kCardGap;
  }
  if (try_prompt_->GetVisible()) {
    const int height =
        views::AsViewClass<TryPrompt>(try_prompt_.get())->HeightFor(width);
    if (apply) {
      try_prompt_->SetBounds(0, y, width, height);
    }
    y += height + kCardGap;
  }
  y += kStartGap - kCardGap;
  const int start_width = std::max(
      kStartWidth, views::AsViewClass<SheetButton>(start_.get())->FitWidth());
  if (apply) {
    start_->SetBounds((width - start_width) / 2, y, start_width, kStartHeight);
  }
  return y + kStartHeight;
}

gfx::Transform WelcomeView::MarkDocked() const {
  // Only a whole-DIP move up from the centre, so the logo stays crisp.
  const int display_size = mark_->width() * kMarkSize / mark_view_size_;
  const int box = mark_->y() + (mark_->height() - display_size) / 2;
  return gfx::Transform::MakeTranslation(0, mark_top_ - box);
}

void WelcomeView::FocusDefault() {
  if (views::View* view = GetDefaultFocusableChild()) {
    view->RequestFocus();
  }
}

void WelcomeView::TakeFocus() {
  SetPaneFocusAndFocusDefault();
  GetViewAccessibility().AnnounceText(std::u16string(kHeadline));
}

uint32_t WelcomeView::BaseColor() const {
  return IsDark(*this) ? kMidnightDark : welcome::kMidnight;
}

bool WelcomeView::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator.key_code() == ui::VKEY_ESCAPE && PickerOpen()) {
    picker_->HandleEscape();
    return true;
  }
  if (accelerator.key_code() == ui::VKEY_ESCAPE && EscSkipsTour(*this)) {
    Press(Action::kSkipTour);
    return true;
  }
  return views::AccessiblePaneView::AcceleratorPressed(accelerator);
}

views::View* WelcomeView::GetDefaultFocusableChild() {
  if (PickerOpen()) {
    return picker_;
  }
  for (views::LabelButton* button : {import_.get(), cli_.get()}) {
    if (!imported_ && button->parent()->GetVisible() && button->GetEnabled()) {
      return button;
    }
  }
  return start_;
}

bool WelcomeView::OnKeyPressed(const ui::KeyEvent& event) {
  const auto* focus = GetFocusManager();
  if (exiting_ || PickerOpen() || !focus ||
      !Contains(focus->GetFocusedView()) || event.IsCommandDown() ||
      event.IsControlDown() || event.IsAltDown()) {
    return false;
  }
  views::LabelButton* button = nullptr;
  switch (event.key_code()) {
    case ui::VKEY_I:
      button = import_;
      break;
    case ui::VKEY_C:
      button = cli_;
      break;
    case ui::VKEY_RETURN:
      button = start_;
      break;
    default:
      return false;
  }
  if (!button->parent()->GetVisible() || !button->GetVisible() ||
      !button->GetEnabled()) {
    return false;
  }
  if (event.is_repeat()) {
    return true;
  }
  if (button == import_) {
    OpenPicker();
  } else {
    Press(button == cli_ ? Action::kInstallCli : Action::kStartBrowsing);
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
