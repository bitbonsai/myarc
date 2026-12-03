#include "myarc/toast.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/timer.h"
#include "cc/paint/paint_flags.h"
#include "components/vector_icons/vector_icons.h"
#include "myarc/glass_mac.h"
#include "myarc/icons.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace myarc {
namespace {

constexpr int kHeight = 46;
constexpr float kRadius = 12.0f;
constexpr int kLeftInset = 14;
constexpr int kRightInset = 10;
constexpr int kGap = 10;
constexpr int kTopMargin = 19;
constexpr int kRightMargin = 17;
constexpr int kStackGap = 8;
constexpr size_t kMaxToasts = 3;

constexpr gfx::Size kWellSize(30, 28);
constexpr int kWellRadius = 7;
constexpr int kIconSize = 15;
constexpr int kButtonHeight = 28;
constexpr int kButtonRadius = static_cast<int>(dialog::kButtonCornerRadius);
constexpr int kButtonPad = 12;
constexpr int kCloseSize = 24;

constexpr SkColor kTitleColor = SkColorSetRGB(0xF5, 0xF5, 0xF7);
constexpr SkColor kSubtitleColor = SkColorSetRGB(0xBA, 0xBA, 0xC2);
constexpr SkColor kWellFill = SkColorSetA(SK_ColorWHITE, 0x1C);
constexpr SkColor kWellStroke = SkColorSetA(SK_ColorWHITE, 0x1F);
constexpr SkColor kPrimaryFill = SkColorSetRGB(0x0A, 0x84, 0xFF);
constexpr SkColor kPrimaryHover = SkColorSetRGB(0x2E, 0x96, 0xFF);
constexpr SkColor kPrimaryPressed = SkColorSetRGB(0x00, 0x68, 0xD6);
constexpr SkColor kSecondaryGlassFill = SkColorSetA(SK_ColorWHITE, 0x17);
constexpr SkColor kSecondaryGlassHover = SkColorSetA(SK_ColorWHITE, 0x26);
constexpr SkColor kSecondaryGlassPressed = SkColorSetA(SK_ColorWHITE, 0x30);
constexpr SkColor kSecondaryOpaqueFill = SkColorSetRGB(0x3A, 0x3A, 0x3D);
constexpr SkColor kSecondaryOpaqueHover = SkColorSetRGB(0x48, 0x48, 0x4C);
constexpr SkColor kSecondaryStroke = SkColorSetA(SK_ColorWHITE, 0x24);
constexpr SkColor kSecondaryText = SkColorSetRGB(0xEC, 0xEC, 0xEF);
constexpr SkColor kCloseIconColor = SkColorSetARGB(0xA6, 0xEB, 0xEB, 0xF5);

constexpr base::TimeDelta kFadeIn = base::Milliseconds(150);
constexpr base::TimeDelta kFadeOut = base::Milliseconds(200);

gfx::FontList Font(int size, gfx::Font::Weight weight) {
  const gfx::FontList base;
  return base.Derive(size - base.GetFontSize(), gfx::Font::NORMAL, weight);
}

class ToastActionButton : public views::LabelButton {
  METADATA_HEADER(ToastActionButton, views::LabelButton)

 public:
  ToastActionButton(PressedCallback callback,
                    const std::u16string& text,
                    bool primary)
      : views::LabelButton(std::move(callback), text), primary_(primary) {
    SetTextSubpixelRenderingEnabled(false);
    for (views::View* child : children()) {
      if (auto* label = views::AsViewClass<views::Label>(child)) {
        label->SetFontList(Font(
            13,
            primary ? gfx::Font::Weight::SEMIBOLD : gfx::Font::Weight::MEDIUM));
        label->SetSubpixelRenderingEnabled(false);
      }
    }
    const SkColor ink = primary ? SK_ColorWHITE : kSecondaryText;
    SetEnabledTextColors(ink);
    SetTextColor(STATE_HOVERED, ink);
    SetTextColor(STATE_PRESSED, ink);
    SetHorizontalAlignment(gfx::ALIGN_CENTER);
    SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, kButtonPad)));
    const int width = GetPreferredSize().width();
    SetPreferredSize(gfx::Size(width, kButtonHeight));
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  kButtonRadius);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const bool glass = !ShouldReduceTransparency();
    const ButtonState state = GetState();
    SkColor fill = kPrimaryFill;
    if (primary_) {
      if (state == STATE_PRESSED) {
        fill = kPrimaryPressed;
      } else if (state == STATE_HOVERED) {
        fill = kPrimaryHover;
      }
    } else if (glass) {
      if (state == STATE_PRESSED) {
        fill = kSecondaryGlassPressed;
      } else if (state == STATE_HOVERED) {
        fill = kSecondaryGlassHover;
      } else {
        fill = kSecondaryGlassFill;
      }
    } else {
      fill = (state == STATE_HOVERED || state == STATE_PRESSED)
                 ? kSecondaryOpaqueHover
                 : kSecondaryOpaqueFill;
    }

    const gfx::RectF bounds(GetLocalBounds());
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(fill);
    canvas->DrawRoundRect(bounds, kButtonRadius, flags);

    if (!primary_) {
      gfx::RectF rim = bounds;
      rim.Inset(0.5f);
      cc::PaintFlags stroke;
      stroke.setAntiAlias(true);
      stroke.setStyle(cc::PaintFlags::kStroke_Style);
      stroke.setStrokeWidth(1.0f);
      stroke.setColor(kSecondaryStroke);
      canvas->DrawRoundRect(rim, kButtonRadius - 0.5f, stroke);
    }
  }

 private:
  bool primary_;
};

BEGIN_METADATA(ToastActionButton)
END_METADATA

class IconWell : public views::ImageView {
  METADATA_HEADER(IconWell, views::ImageView)

 public:
  explicit IconWell(const gfx::VectorIcon& icon)
      : views::ImageView(
            ui::ImageModel::FromVectorIcon(icon, kTitleColor, kIconSize)) {
    SetPreferredSize(kWellSize);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(kWellFill);
    canvas->DrawRoundRect(bounds, kWellRadius, fill);

    gfx::RectF rim = bounds;
    rim.Inset(0.5f);
    cc::PaintFlags stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(cc::PaintFlags::kStroke_Style);
    stroke.setStrokeWidth(1.0f);
    stroke.setColor(kWellStroke);
    canvas->DrawRoundRect(rim, kWellRadius - 0.5f, stroke);
  }
};

BEGIN_METADATA(IconWell)
END_METADATA

class ToastView : public views::BoxLayoutView {
  METADATA_HEADER(ToastView, views::BoxLayoutView)

 public:
  ToastView(const ToastSpec& spec,
            views::Button::PressedCallback on_primary,
            views::Button::PressedCallback on_secondary,
            views::Button::PressedCallback on_close) {
    SetInsideBorderInsets(gfx::Insets::TLBR(0, kLeftInset, 0, kRightInset));
    SetBetweenChildSpacing(kGap);
    SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
    GetViewAccessibility().SetRole(ax::mojom::Role::kAlert);

    std::u16string announced = spec.title;
    if (!spec.subtitle.empty()) {
      announced += u" " + spec.subtitle;
    }
    GetViewAccessibility().SetName(announced);

    auto* title = AddChildView(std::make_unique<views::Label>(spec.title));
    title->SetFontList(Font(14, gfx::Font::Weight::SEMIBOLD));
    title->SetEnabledColor(kTitleColor);
    title->SetAutoColorReadabilityEnabled(false);
    title->SetSubpixelRenderingEnabled(false);

    if (!spec.subtitle.empty()) {
      auto* sub = AddChildView(std::make_unique<views::Label>(spec.subtitle));
      sub->SetFontList(Font(12, gfx::Font::Weight::NORMAL));
      sub->SetEnabledColor(kSubtitleColor);
      sub->SetAutoColorReadabilityEnabled(false);
      sub->SetSubpixelRenderingEnabled(false);
    }

    if (spec.trailing_icon) {
      AddChildView(std::make_unique<IconWell>(*spec.trailing_icon));
    }

    if (!spec.secondary_label.empty()) {
      AddChildView(std::make_unique<ToastActionButton>(
          std::move(on_secondary), spec.secondary_label, /*primary=*/false));
    }

    if (!spec.primary_label.empty()) {
      AddChildView(std::make_unique<ToastActionButton>(
          std::move(on_primary), spec.primary_label, /*primary=*/true));
    }

    if (spec.show_close) {
      auto* close_button = AddChildView(
          std::make_unique<views::ImageButton>(std::move(on_close)));
      close_button->SetImageModel(
          views::Button::STATE_NORMAL,
          ui::ImageModel::FromVectorIcon(vector_icons::kCloseIcon,
                                         kCloseIconColor, 14));
      close_button->SetImageHorizontalAlignment(
          views::ImageButton::ALIGN_CENTER);
      close_button->SetImageVerticalAlignment(views::ImageButton::ALIGN_MIDDLE);
      close_button->SetPreferredSize(gfx::Size(kCloseSize, kCloseSize));
      close_button->GetViewAccessibility().SetName(u"Dismiss");
      close_button->SetTooltipText(u"Dismiss");
      views::InstallRoundRectHighlightPathGenerator(
          close_button, gfx::Insets(), kButtonRadius);
    }

    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(
        views::BoxLayoutView::CalculatePreferredSize(available_size).width(),
        kHeight);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintDarkGlassSurface(canvas, gfx::RectF(GetLocalBounds()), kRadius);
  }
};

BEGIN_METADATA(ToastView)
END_METADATA

class ToastHost;

std::map<views::Widget*, std::unique_ptr<ToastHost>>& Hosts() {
  static base::NoDestructor<
      std::map<views::Widget*, std::unique_ptr<ToastHost>>>
      hosts;
  return *hosts;
}

class ToastHost : public views::WidgetObserver {
 public:
  explicit ToastHost(views::Widget* parent) : parent_(parent) {
    observation_.Observe(parent_);
  }

  ~ToastHost() override {
    observation_.Reset();
    std::vector<base::OnceClosure> pending;
    for (auto& entry : entries_) {
      if (entry->on_dismiss) {
        pending.push_back(std::move(entry->on_dismiss));
      }
      entry->timer.Stop();
      entry->contents = nullptr;
      entry->widget.reset();
    }
    entries_.clear();
    for (auto& cb : pending) {
      std::move(cb).Run();
    }
  }

  void Show(ToastSpec spec) {
    const bool interactive = !spec.primary_label.empty() ||
                             !spec.secondary_label.empty() || spec.show_close;

    Entry* existing = nullptr;
    if (!spec.id.empty()) {
      for (auto& entry : entries_) {
        if (entry->id == spec.id) {
          existing = entry.get();
          break;
        }
      }
    }

    base::OnceClosure replaced_dismiss;
    Entry* target = existing;
    if (target) {
      target->timer.Stop();
      target->closing = false;
      replaced_dismiss = std::move(target->on_dismiss);
      target->on_primary.Reset();
      target->on_secondary.Reset();
      if (target->interactive != interactive) {
        target->contents = nullptr;
        target->widget.reset();
      }
    } else {
      while (entries_.size() >= kMaxToasts) {
        RemoveAt(0, /*run_dismiss=*/true);
      }
      auto created = std::make_unique<Entry>();
      created->id = spec.id;
      target = created.get();
      entries_.push_back(std::move(created));
    }

    target->interactive = interactive;
    target->on_primary = std::move(spec.on_primary);
    target->on_secondary = std::move(spec.on_secondary);
    target->on_dismiss = std::move(spec.on_dismiss);

    if (!target->widget) {
      views::Widget::InitParams params(
          views::Widget::InitParams::CLIENT_OWNS_WIDGET,
          views::Widget::InitParams::TYPE_POPUP);
      params.SetParent(parent_);
      params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
      params.activatable = views::Widget::InitParams::Activatable::kNo;
      params.accept_events = interactive;
      params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
      params.name =
          spec.id.empty() ? "MyarcToast" : "MyarcToast_" + spec.id;
      target->widget = std::make_unique<views::Widget>(std::move(params));
    }

    const uint64_t token = ++next_token_;
    target->token = token;
    auto view = std::make_unique<ToastView>(
        spec,
        base::BindRepeating(&ToastHost::OnAction, weak_factory_.GetWeakPtr(),
                            token, Action::kPrimary),
        base::BindRepeating(&ToastHost::OnAction, weak_factory_.GetWeakPtr(),
                            token, Action::kSecondary),
        base::BindRepeating(&ToastHost::OnAction, weak_factory_.GetWeakPtr(),
                            token, Action::kDismiss));
    target->contents = nullptr;
    target->contents = target->widget->SetContentsView(std::move(view));

    LayoutEntries();
    ApplyWidgetGlass(*target->widget, GlassMaterial::kHud, kRadius,
                     /*dark=*/true);

    ui::Layer* layer = target->contents->layer();
    const bool was_visible = target->widget->IsVisible();
    if (!was_visible) {
      layer->SetOpacity(0);
    }
    target->widget->ShowInactive();
    {
      ui::ScopedLayerAnimationSettings fade(layer->GetAnimator());
      fade.SetTransitionDuration(gfx::Animation::PrefersReducedMotion()
                                     ? base::TimeDelta()
                                     : kFadeIn);
      layer->SetOpacity(1);
    }

    std::u16string announced = spec.title;
    if (!spec.subtitle.empty()) {
      announced += u" " + spec.subtitle;
    }
    target->contents->GetViewAccessibility().AnnounceText(announced);

    if (spec.duration > base::TimeDelta() &&
        spec.duration != base::TimeDelta::Max()) {
      target->timer.Start(
          FROM_HERE, spec.duration,
          base::BindOnce(&ToastHost::BeginFadeOut, weak_factory_.GetWeakPtr(),
                         token, /*run_dismiss=*/true));
    }

    if (replaced_dismiss) {
      std::move(replaced_dismiss).Run();
    }
  }

  void Dismiss(std::string_view id) {
    for (auto& entry : entries_) {
      if (entry->id == id && !entry->closing) {
        BeginFadeOut(entry->token, /*run_dismiss=*/true);
      }
    }
  }

  bool IsShowing(std::string_view id) const {
    for (const auto& entry : entries_) {
      if (!entry->widget || !entry->widget->IsVisible() || entry->closing) {
        continue;
      }
      if (id.empty() || entry->id == id) {
        return true;
      }
    }
    return false;
  }

  // views::WidgetObserver:
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override {
    if (widget == parent_) {
      LayoutEntries();
    }
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    if (widget == parent_) {
      Hosts().erase(parent_);
    }
  }

 private:
  enum class Action { kPrimary, kSecondary, kDismiss };

  struct Entry {
    uint64_t token = 0;
    std::string id;
    bool interactive = false;
    bool closing = false;
    std::unique_ptr<views::Widget> widget;
    raw_ptr<views::View> contents = nullptr;
    base::OneShotTimer timer;
    base::OnceClosure on_primary;
    base::OnceClosure on_secondary;
    base::OnceClosure on_dismiss;
  };

  Entry* FindByToken(uint64_t token, size_t* index_out = nullptr) {
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (entries_[i]->token == token) {
        if (index_out) {
          *index_out = i;
        }
        return entries_[i].get();
      }
    }
    return nullptr;
  }

  void OnAction(uint64_t token, Action action) {
    Entry* entry = FindByToken(token);
    if (!entry || entry->closing) {
      return;
    }
    base::OnceClosure callback;
    switch (action) {
      case Action::kPrimary:
        callback = std::move(entry->on_primary);
        break;
      case Action::kSecondary:
        callback = std::move(entry->on_secondary);
        break;
      case Action::kDismiss:
        callback = std::move(entry->on_dismiss);
        break;
    }
    entry->on_primary.Reset();
    entry->on_secondary.Reset();
    entry->on_dismiss.Reset();

    // Let the button press unwind before hiding/destroying the toast widget.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&ToastHost::BeginFadeOut, weak_factory_.GetWeakPtr(),
                       token, /*run_dismiss=*/false));
    if (callback) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(callback));
    }
  }

  void BeginFadeOut(uint64_t token, bool run_dismiss) {
    size_t index = 0;
    Entry* entry = FindByToken(token, &index);
    if (!entry || entry->closing) {
      return;
    }
    entry->closing = true;
    entry->timer.Stop();
    base::OnceClosure dismiss_cb =
        run_dismiss ? std::move(entry->on_dismiss) : base::OnceClosure();
    entry->on_primary.Reset();
    entry->on_secondary.Reset();
    entry->on_dismiss.Reset();

    if (gfx::Animation::PrefersReducedMotion() || !entry->contents) {
      RemoveAt(index, /*run_dismiss=*/false);
    } else {
      ui::Layer* layer = entry->contents->layer();
      {
        ui::ScopedLayerAnimationSettings fade(layer->GetAnimator());
        fade.SetTransitionDuration(kFadeOut);
        layer->SetOpacity(0);
      }
      entry->timer.Start(
          FROM_HERE, kFadeOut,
          base::BindOnce(&ToastHost::FinishFadeOut, weak_factory_.GetWeakPtr(),
                         token));
    }

    if (dismiss_cb) {
      std::move(dismiss_cb).Run();
    }
  }

  void FinishFadeOut(uint64_t token) {
    size_t index = 0;
    if (FindByToken(token, &index)) {
      RemoveAt(index, /*run_dismiss=*/false);
    }
  }

  void RemoveAt(size_t index, bool run_dismiss) {
    if (index >= entries_.size()) {
      return;
    }
    auto entry = std::move(entries_[index]);
    entries_.erase(entries_.begin() + static_cast<ptrdiff_t>(index));
    entry->timer.Stop();
    base::OnceClosure dismiss_cb =
        run_dismiss ? std::move(entry->on_dismiss) : base::OnceClosure();
    entry->contents = nullptr;
    entry->widget.reset();
    LayoutEntries();
    if (dismiss_cb) {
      std::move(dismiss_cb).Run();
    }
  }

  void LayoutEntries() {
    if (!parent_) {
      return;
    }
    const gfx::Rect window = parent_->GetClientAreaBoundsInScreen();
    int y = window.y() + kTopMargin;
    for (auto& entry : entries_) {
      if (!entry->widget || !entry->contents) {
        continue;
      }
      const gfx::Size size = entry->contents->GetPreferredSize();
      const int x =
          std::max(window.x() + kRightMargin,
                   window.right() - kRightMargin - size.width());
      entry->widget->SetBounds(gfx::Rect(x, y, size.width(), size.height()));
      y += size.height() + kStackGap;
    }
  }

  raw_ptr<views::Widget> parent_;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
  std::vector<std::unique_ptr<Entry>> entries_;
  uint64_t next_token_ = 0;
  base::WeakPtrFactory<ToastHost> weak_factory_{this};
};

ToastHost* GetOrCreateHost(views::Widget* parent) {
  if (!parent) {
    return nullptr;
  }
  auto& hosts = Hosts();
  auto it = hosts.find(parent);
  if (it != hosts.end()) {
    return it->second.get();
  }
  auto [inserted, _] =
      hosts.emplace(parent, std::make_unique<ToastHost>(parent));
  return inserted->second.get();
}

}  // namespace

ToastSpec::ToastSpec() = default;
ToastSpec::ToastSpec(ToastSpec&&) = default;
ToastSpec& ToastSpec::operator=(ToastSpec&&) = default;
ToastSpec::~ToastSpec() = default;

void ShowToast(views::Widget* parent, ToastSpec spec) {
  if (ToastHost* host = GetOrCreateHost(parent)) {
    host->Show(std::move(spec));
  }
}

void DismissToast(views::Widget* parent, std::string_view id) {
  auto& hosts = Hosts();
  auto it = hosts.find(parent);
  if (it != hosts.end()) {
    it->second->Dismiss(id);
  }
}

void DismissToastById(std::string_view id) {
  std::vector<views::Widget*> keys;
  keys.reserve(Hosts().size());
  for (const auto& [widget, _] : Hosts()) {
    keys.push_back(widget);
  }
  for (views::Widget* widget : keys) {
    DismissToast(widget, id);
  }
}

bool IsToastShowing(views::Widget* parent, std::string_view id) {
  auto& hosts = Hosts();
  auto it = hosts.find(parent);
  return it != hosts.end() && it->second->IsShowing(id);
}

void ShowCopiedUrlToast(views::Widget* parent, bool hold, int links) {
  ToastSpec spec;
  spec.id = "copied_url";
  spec.title = links > 1
                   ? u"Copied " + base::NumberToString16(links) + u" Links"
                   : u"Copied Current URL";
  spec.trailing_icon = &kShareIcon;
  spec.duration = hold ? base::TimeDelta::Max() : base::Milliseconds(2000);
  ShowToast(parent, std::move(spec));
}

}  // namespace myarc
