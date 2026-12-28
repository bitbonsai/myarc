#include "myarc/tab_switcher.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "components/vector_icons/vector_icons.h"
#include "myarc/glass_mac.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator_manager.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/focus/focus_manager.h"

#if defined(USE_AURA)
#include "ui/events/event.h"
#endif

namespace myarc {
namespace {

constexpr float kContainerRadius = 18.0f;
constexpr float kTileRadius = 12.0f;
constexpr float kIconWellRadius = 8.0f;
constexpr int kContainerPad = 12;
constexpr int kTileGap = 8;
constexpr int kTileWidth = 136;
constexpr int kMinTileWidth = 92;
constexpr int kTileHeight = 86;
constexpr int kTilePadX = 10;
constexpr int kTilePadTop = 12;
constexpr int kTilePadBottom = 10;
constexpr int kIconWellSize = 36;
constexpr int kFaviconSize = 22;
constexpr int kWindowMargin = 24;

constexpr base::TimeDelta kFadeIn = base::Milliseconds(90);
constexpr base::TimeDelta kFadeOut = base::Milliseconds(100);

struct SwitcherColors {
  SkColor selected_fill;
  SkColor selected_rim;
  SkColor hover_fill;
  SkColor well_fill;
  SkColor well_rim;
  SkColor title_selected;
  SkColor title_normal;
  SkColor fallback_icon;
};

constexpr SwitcherColors kDarkColors = {
    .selected_fill = SkColorSetA(SK_ColorWHITE, 0x22),
    .selected_rim = SkColorSetA(SK_ColorWHITE, 0x3D),
    .hover_fill = SkColorSetA(SK_ColorWHITE, 0x10),
    .well_fill = SkColorSetA(SK_ColorWHITE, 0x12),
    .well_rim = SkColorSetA(SK_ColorWHITE, 0x1A),
    .title_selected = SkColorSetRGB(0xF5, 0xF5, 0xF7),
    .title_normal = SkColorSetRGB(0xBA, 0xBA, 0xC2),
    .fallback_icon = SkColorSetRGB(0xD8, 0xD8, 0xE0),
};

constexpr SwitcherColors kLightColors = {
    .selected_fill = SkColorSetARGB(0xD8, 0xFF, 0xFF, 0xFF),
    .selected_rim = SkColorSetA(SK_ColorBLACK, 0x1C),
    .hover_fill = SkColorSetA(SK_ColorBLACK, 0x0A),
    .well_fill = SkColorSetA(SK_ColorBLACK, 0x08),
    .well_rim = SkColorSetA(SK_ColorBLACK, 0x12),
    .title_selected = SkColorSetRGB(0x1D, 0x1D, 0x1F),
    .title_normal = SkColorSetRGB(0x55, 0x55, 0x5C),
    .fallback_icon = SkColorSetRGB(0x48, 0x48, 0x50),
};

bool IsDarkWidget(const views::Widget* widget) {
  const ui::ColorProvider* provider =
      widget ? widget->GetColorProvider() : nullptr;
  return !provider ||
         color_utils::IsDark(provider->GetColor(ui::kColorSysSurface));
}

gfx::FontList MakeFont(int size, gfx::Font::Weight weight) {
  const gfx::FontList base;
  return base.Derive(size - base.GetFontSize(), gfx::Font::NORMAL, weight);
}

ui::ImageModel MakeFaviconModel(const gfx::Image& icon, SkColor fallback) {
  if (!icon.IsEmpty()) {
    gfx::ImageSkia skia = icon.AsImageSkia();
    if (!skia.isNull()) {
      if (skia.width() != kFaviconSize || skia.height() != kFaviconSize) {
        skia = gfx::ImageSkiaOperations::CreateResizedImage(
            skia, skia::ImageOperations::RESIZE_BEST,
            gfx::Size(kFaviconSize, kFaviconSize));
      }
      return ui::ImageModel::FromImageSkia(skia);
    }
  }
  return ui::ImageModel::FromVectorIcon(vector_icons::kGlobeIcon, fallback,
                                        kFaviconSize);
}

class IconWellView : public views::ImageView {
  METADATA_HEADER(IconWellView, views::ImageView)

 public:
  IconWellView(const gfx::Image& icon, const SwitcherColors& colors)
      : views::ImageView(MakeFaviconModel(icon, colors.fallback_icon)),
        colors_(colors) {
    SetPreferredSize(gfx::Size(kIconWellSize, kIconWellSize));
    SetHorizontalAlignment(views::ImageView::Alignment::kCenter);
    SetVerticalAlignment(views::ImageView::Alignment::kCenter);
    SetCanProcessEventsWithinSubtree(false);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(colors_.well_fill);
    canvas->DrawRoundRect(bounds, kIconWellRadius, fill);

    gfx::RectF rim = bounds;
    rim.Inset(0.5f);
    cc::PaintFlags stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(cc::PaintFlags::kStroke_Style);
    stroke.setStrokeWidth(1.0f);
    stroke.setColor(colors_.well_rim);
    canvas->DrawRoundRect(rim, kIconWellRadius - 0.5f, stroke);
  }

 private:
  SwitcherColors colors_;
};

BEGIN_METADATA(IconWellView)
END_METADATA

class SwitcherTile : public views::Button {
  METADATA_HEADER(SwitcherTile, views::Button)

 public:
  SwitcherTile(const TabSwitcherItem& item,
               int tile_width,
               const SwitcherColors& colors,
               PressedCallback on_pressed)
      : views::Button(std::move(on_pressed)),
        item_id_(item.id),
        title_text_(item.title.empty() ? u"Untitled" : item.title),
        tile_width_(tile_width),
        colors_(colors) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical,
        gfx::Insets::TLBR(kTilePadTop, kTilePadX, kTilePadBottom, kTilePadX),
        8));
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);

    AddChildView(std::make_unique<IconWellView>(item.icon, colors_));

    title_ = AddChildView(std::make_unique<views::Label>(title_text_));
    title_->SetFontList(MakeFont(12, gfx::Font::Weight::NORMAL));
    title_->SetEnabledColor(colors_.title_normal);
    title_->SetAutoColorReadabilityEnabled(false);
    title_->SetSubpixelRenderingEnabled(false);
    title_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    title_->SetElideBehavior(gfx::ELIDE_TAIL);
    title_->SetMaximumWidthSingleLine(tile_width_ - 2 * kTilePadX);
    title_->SetCanProcessEventsWithinSubtree(false);

    SetTooltipText(title_text_);
    GetViewAccessibility().SetRole(ax::mojom::Role::kListBoxOption);
    GetViewAccessibility().SetName(title_text_);
    GetViewAccessibility().SetIsSelected(false);
  }

  uint64_t item_id() const { return item_id_; }
  const std::u16string& title_text() const { return title_text_; }

  void SetSelected(bool selected) {
    if (selected_ == selected) {
      return;
    }
    selected_ = selected;
    title_->SetFontList(MakeFont(
        12, selected_ ? gfx::Font::Weight::SEMIBOLD : gfx::Font::Weight::NORMAL));
    title_->SetEnabledColor(selected_ ? colors_.title_selected
                                      : colors_.title_normal);
    GetViewAccessibility().SetIsSelected(selected_);
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& /*available_size*/) const override {
    return gfx::Size(tile_width_, kTileHeight);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    if (selected_) {
      cc::PaintFlags fill;
      fill.setAntiAlias(true);
      fill.setColor(colors_.selected_fill);
      canvas->DrawRoundRect(bounds, kTileRadius, fill);

      gfx::RectF rim = bounds;
      rim.Inset(0.5f);
      cc::PaintFlags stroke;
      stroke.setAntiAlias(true);
      stroke.setStyle(cc::PaintFlags::kStroke_Style);
      stroke.setStrokeWidth(1.0f);
      stroke.setColor(colors_.selected_rim);
      canvas->DrawRoundRect(rim, kTileRadius - 0.5f, stroke);
    } else if (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED) {
      cc::PaintFlags fill;
      fill.setAntiAlias(true);
      fill.setColor(colors_.hover_fill);
      canvas->DrawRoundRect(bounds, kTileRadius, fill);
    }
  }

  void StateChanged(ButtonState old_state) override {
    views::Button::StateChanged(old_state);
    SchedulePaint();
  }

 private:
  uint64_t item_id_;
  std::u16string title_text_;
  int tile_width_;
  SwitcherColors colors_;
  bool selected_ = false;
  raw_ptr<views::Label> title_ = nullptr;
};

BEGIN_METADATA(SwitcherTile)
END_METADATA

}  // namespace

class TabSwitcherOverlay::SwitcherView : public views::BoxLayoutView {
  METADATA_HEADER(SwitcherView, views::BoxLayoutView)

 public:
  SwitcherView(const std::vector<TabSwitcherItem>& items,
               uint64_t highlighted_id,
               int tile_width,
               bool dark,
               base::RepeatingCallback<void(uint64_t)> on_click)
      : dark_(dark) {
    SetOrientation(views::BoxLayout::Orientation::kHorizontal);
    SetInsideBorderInsets(gfx::Insets(kContainerPad));
    SetBetweenChildSpacing(kTileGap);
    SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);

    GetViewAccessibility().SetRole(ax::mojom::Role::kListBox);
    GetViewAccessibility().SetName(u"Recent tabs");

    const SwitcherColors& colors = dark_ ? kDarkColors : kLightColors;
    tiles_.reserve(items.size());
    for (const auto& item : items) {
      auto* tile = AddChildView(std::make_unique<SwitcherTile>(
          item, tile_width, colors,
          base::BindRepeating(
              [](base::RepeatingCallback<void(uint64_t)> cb, uint64_t id,
                 const ui::Event&) { cb.Run(id); },
              on_click, item.id)));
      tile->SetSelected(item.id == highlighted_id);
      tiles_.push_back(tile);
    }

    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }

  std::u16string SetHighlighted(uint64_t item_id) {
    std::u16string announced;
    for (SwitcherTile* tile : tiles_) {
      const bool selected = tile->item_id() == item_id;
      tile->SetSelected(selected);
      if (selected) {
        announced = tile->title_text();
      }
    }
    return announced;
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintGlassSurface(canvas, gfx::RectF(GetLocalBounds()), kContainerRadius,
                      {.dark = dark_, .ambient_glow = dark_, .rim = true});
  }

 private:
  bool dark_ = true;
  std::vector<raw_ptr<SwitcherTile>> tiles_;
};

BEGIN_METADATA(TabSwitcherOverlay, SwitcherView)
END_METADATA

TabSwitcherOverlay::Callbacks::Callbacks() = default;
TabSwitcherOverlay::Callbacks::Callbacks(Callbacks&&) = default;
TabSwitcherOverlay::Callbacks& TabSwitcherOverlay::Callbacks::operator=(
    Callbacks&&) = default;
TabSwitcherOverlay::Callbacks::~Callbacks() = default;

TabSwitcherOverlay::TabSwitcherOverlay() = default;

TabSwitcherOverlay::~TabSwitcherOverlay() {
  DestroyWidgetNow();
}

void TabSwitcherOverlay::Show(views::Widget* parent,
                              std::vector<TabSwitcherItem> items,
                              uint64_t highlighted_id,
                              bool watch_release,
                              Callbacks callbacks) {
  if (!parent || parent->IsClosed() || items.size() < 2) {
    return;
  }

  // Always start from a fresh widget so we never call SetContentsView twice on
  // a widget that previously announced accessibility text.
  DestroyWidgetNow();

  parent_ = parent;
  callbacks_ = std::move(callbacks);
  highlighted_id_ = highlighted_id;
  watch_release_ = watch_release;
  closing_ = false;

  parent_observation_.Observe(parent_);

  if (views::FocusManager* fm = parent_->GetFocusManager()) {
    focus_manager_ = fm;
    focus_manager_->RegisterAccelerator(
        ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE),
        ui::AcceleratorManager::kHighPriority, this);
    focus_manager_->RegisterAccelerator(
        ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_CONTROL_DOWN),
        ui::AcceleratorManager::kHighPriority, this);
    focus_manager_->RegisterAccelerator(
        ui::Accelerator(ui::VKEY_RETURN, ui::EF_NONE),
        ui::AcceleratorManager::kHighPriority, this);
    focus_manager_->RegisterAccelerator(
        ui::Accelerator(ui::VKEY_RETURN, ui::EF_CONTROL_DOWN),
        ui::AcceleratorManager::kHighPriority, this);
  }

#if defined(USE_AURA)
  if (aura::Window* native = parent_->GetNativeWindow()) {
    if (aura::Window* root = native->GetRootWindow()) {
      aura_root_ = root;
      aura_root_->AddPreTargetHandler(this,
                                      ui::EventTarget::Priority::kSystem);
    }
  }
#endif

  const gfx::Rect parent_bounds = parent_->GetWindowBoundsInScreen();
  const int count = static_cast<int>(items.size());
  const int max_bar_width =
      std::max(kMinTileWidth * count + kTileGap * (count - 1) + 2 * kContainerPad,
               parent_bounds.width() - 2 * kWindowMargin);
  const int avail_for_tiles =
      max_bar_width - 2 * kContainerPad - kTileGap * (count - 1);
  const int tile_width =
      std::clamp(avail_for_tiles / count, kMinTileWidth, kTileWidth);

  const bool dark = IsDarkWidget(parent_);

  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.SetParent(parent_);
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.activatable = views::Widget::InitParams::Activatable::kNo;
  params.accept_events = true;
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
  params.name = "MyarcTabSwitcher";
#if BUILDFLAG(IS_LINUX)
  // Drawn inside the browser window, so its glass can blur the page.
  params.use_accelerated_widget_override = false;
#endif

  widget_ = std::make_unique<views::Widget>(std::move(params));
  view_ = widget_->SetContentsView(std::make_unique<SwitcherView>(
      items, highlighted_id_, tile_width, dark,
      base::BindRepeating(&TabSwitcherOverlay::HandleItemClicked,
                          weak_factory_.GetWeakPtr())));

  LayoutOverParent();
  ApplyWidgetGlass(*widget_, GlassMaterial::kHud, kContainerRadius, dark);

  ui::Layer* layer = view_->layer();
  const bool reduced = gfx::Animation::PrefersReducedMotion();
  if (!reduced) {
    layer->SetOpacity(0.0f);
  } else {
    layer->SetOpacity(1.0f);
  }
  widget_->ShowInactive();
  if (!reduced) {
    ui::ScopedLayerAnimationSettings fade(layer->GetAnimator());
    fade.SetTransitionDuration(kFadeIn);
    layer->SetOpacity(1.0f);
  }

  const std::u16string announced = view_->SetHighlighted(highlighted_id_);
  if (!announced.empty()) {
    view_->GetViewAccessibility().AnnounceText(announced);
  }
}

void TabSwitcherOverlay::SetHighlighted(uint64_t item_id) {
  highlighted_id_ = item_id;
  if (!view_ || closing_) {
    return;
  }
  const std::u16string announced = view_->SetHighlighted(item_id);
  if (!announced.empty()) {
    view_->GetViewAccessibility().AnnounceText(announced);
  }
}

void TabSwitcherOverlay::Dismiss(bool immediate) {
  if (!widget_) {
    UnregisterInputHooks();
    return;
  }
  UnregisterInputHooks();
  callbacks_ = Callbacks();
  if (immediate || closing_ || gfx::Animation::PrefersReducedMotion() ||
      !view_) {
    DestroyWidgetNow();
    return;
  }
  closing_ = true;
  ui::Layer* layer = view_->layer();
  {
    ui::ScopedLayerAnimationSettings fade(layer->GetAnimator());
    fade.SetTransitionDuration(kFadeOut);
    layer->SetOpacity(0.0f);
  }
  fade_timer_.Start(FROM_HERE, kFadeOut,
                    base::BindOnce(&TabSwitcherOverlay::DestroyWidgetNow,
                                   weak_factory_.GetWeakPtr()));
}

bool TabSwitcherOverlay::IsVisible() const {
  return widget_ && widget_->IsVisible() && !closing_;
}

void TabSwitcherOverlay::OnWidgetActivationChanged(views::Widget* widget,
                                                   bool active) {
  if (widget == parent_ && !active && !closing_) {
    TriggerCancel();
  }
}

void TabSwitcherOverlay::OnWidgetBoundsChanged(views::Widget* widget,
                                               const gfx::Rect& /*new_bounds*/) {
  if (widget == parent_ && widget_ && !closing_) {
    LayoutOverParent();
  }
}

void TabSwitcherOverlay::OnWidgetDestroying(views::Widget* widget) {
  if (widget == parent_) {
    DestroyWidgetNow();
  }
}

bool TabSwitcherOverlay::AcceleratorPressed(
    const ui::Accelerator& accelerator) {
  if (!IsVisible()) {
    return false;
  }
  if (accelerator.key_code() == ui::VKEY_ESCAPE) {
    TriggerCancel();
    return true;
  }
  if (accelerator.key_code() == ui::VKEY_RETURN) {
    TriggerCommit(highlighted_id_);
    return true;
  }
  return false;
}

bool TabSwitcherOverlay::CanHandleAccelerators() const {
  return IsVisible();
}

#if defined(USE_AURA)
void TabSwitcherOverlay::OnKeyEvent(ui::KeyEvent* event) {
  if (!IsVisible() || !event) {
    return;
  }
  const ui::KeyboardCode code = event->key_code();
  if (event->type() == ui::EventType::kKeyPressed && code == ui::VKEY_ESCAPE) {
    event->StopPropagation();
    event->SetHandled();
    TriggerCancel();
    return;
  }
  if (watch_release_ && event->type() == ui::EventType::kKeyReleased &&
      (code == ui::VKEY_CONTROL || code == ui::VKEY_LCONTROL ||
       code == ui::VKEY_RCONTROL)) {
    TriggerCommit(highlighted_id_);
  }
}
#endif

void TabSwitcherOverlay::LayoutOverParent() {
  if (!parent_ || !widget_ || !view_) {
    return;
  }
  const gfx::Size size = view_->GetPreferredSize();
  const gfx::Rect parent_bounds = parent_->GetWindowBoundsInScreen();
  const int x = parent_bounds.x() + (parent_bounds.width() - size.width()) / 2;
  const int y =
      parent_bounds.y() + (parent_bounds.height() - size.height()) / 2;
  widget_->SetBounds(gfx::Rect(gfx::Point(x, y), size));
}

void TabSwitcherOverlay::UnregisterInputHooks() {
  if (focus_manager_) {
    focus_manager_->UnregisterAccelerators(this);
    focus_manager_ = nullptr;
  }
#if defined(USE_AURA)
  if (aura_root_) {
    aura_root_->RemovePreTargetHandler(this);
    aura_root_ = nullptr;
  }
#endif
  parent_observation_.Reset();
  parent_ = nullptr;
}

void TabSwitcherOverlay::DestroyWidgetNow() {
  fade_timer_.Stop();
  UnregisterInputHooks();
  callbacks_ = Callbacks();
  closing_ = false;
  highlighted_id_ = 0;
  watch_release_ = false;
  view_ = nullptr;
  widget_.reset();
}

void TabSwitcherOverlay::HandleItemClicked(uint64_t item_id) {
  if (closing_) {
    return;
  }
  // Let the button press unwind before hiding/destroying the overlay widget.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&TabSwitcherOverlay::TriggerCommit,
                                weak_factory_.GetWeakPtr(), item_id));
}

void TabSwitcherOverlay::TriggerCommit(uint64_t item_id) {
  if (closing_) {
    return;
  }
  auto on_commit = std::move(callbacks_.on_commit);
  callbacks_ = Callbacks();
  if (on_commit) {
    on_commit.Run(item_id);
  }
}

void TabSwitcherOverlay::TriggerCancel() {
  if (closing_) {
    return;
  }
  auto on_cancel = std::move(callbacks_.on_cancel);
  callbacks_ = Callbacks();
  if (on_cancel) {
    on_cancel.Run();
  }
}

}  // namespace myarc
