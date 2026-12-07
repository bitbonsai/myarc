#include "myarc/local_page_marker.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/browser_process.h"
#include "components/prefs/pref_service.h"
#include "myarc/bridge.rs.h"
#include "myarc/little_arc_prefs.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

namespace myarc {
namespace {

constexpr int kBorderWidth = 1;
constexpr SkColor kRingColor = SkColorSetA(kLocalAccent, 0x80);
// White on the amber accent is under 2:1, so the filled chip uses dark text.
constexpr SkColor kChipTextOnAccent = SkColorSetRGB(0x24, 0x16, 0x00);

PrefService* LocalState() {
  return g_browser_process ? g_browser_process->local_state() : nullptr;
}

bool RingEnabled() {
  const PrefService* local_state = LocalState();
  return !local_state || !local_state->FindPreference(kLocalPageRingPref) ||
         local_state->GetBoolean(kLocalPageRingPref);
}

// Rings and location-pill chips in every window follow the pref through this
// list; only ToggleRing() changes it.
base::RepeatingClosureList& RingObservers() {
  static base::NoDestructor<base::RepeatingClosureList> observers;
  return *observers;
}

void ToggleRing() {
  PrefService* local_state = LocalState();
  if (!local_state || !local_state->FindPreference(kLocalPageRingPref)) {
    return;
  }
  local_state->SetBoolean(kLocalPageRingPref, !RingEnabled());
  RingObservers().Notify();
}
constexpr SkColor kTabTagTextDark = SkColorSetA(SK_ColorWHITE, 0xA6);
constexpr SkColor kTabTagTextLight = SkColorSetA(SK_ColorBLACK, 0x99);
constexpr SkColor kTabTagBgDark = SkColorSetA(SK_ColorWHITE, 0x1A);
constexpr SkColor kTabTagBgLight = SkColorSetA(SK_ColorBLACK, 0x14);

// The border is a child view so it follows the card's layer and bounds; the
// card's rounded mask clips nothing because the stroke stays inside it.
class LocalPageBorder : public views::View, public views::ViewObserver {
  METADATA_HEADER(LocalPageBorder, views::View)

 public:
  explicit LocalPageBorder(views::View& card) : card_(card) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetIsIgnored(true);
    observation_.Observe(&card);
    SetVisible(RingEnabled());
    ring_subscription_ = RingObservers().Add(base::BindRepeating(
        [](LocalPageBorder* border) { border->SetVisible(RingEnabled()); },
        base::Unretained(this)));
  }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override {
    gfx::RectF rect(GetLocalBounds());
    rect.Inset(kBorderWidth / 2.f);
    gfx::RoundedCornersF radii = card_->layer()->rounded_corner_radii();
    radii.Set(std::max(radii.upper_left() - kBorderWidth / 2.f, 0.f),
              std::max(radii.upper_right() - kBorderWidth / 2.f, 0.f),
              std::max(radii.lower_right() - kBorderWidth / 2.f, 0.f),
              std::max(radii.lower_left() - kBorderWidth / 2.f, 0.f));
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(kBorderWidth);
    flags.setColor(kRingColor);
    canvas->sk_canvas()->drawRRect(SkRRect(gfx::RRectF(rect, radii)), flags);
  }

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* card) override {
    SetBoundsRect(card->GetLocalBounds());
    SchedulePaint();
  }

 private:
  const raw_ref<views::View> card_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
  base::CallbackListSubscription ring_subscription_;
};

BEGIN_METADATA(LocalPageBorder)
END_METADATA

}  // namespace

bool IsLocalPage(const GURL& url) {
  // Canonical hosts are ASCII, so the Rust string is always valid UTF-8.
  return url.SchemeIsHTTPOrHTTPS() &&
         foundation::is_local_dev_host(std::string(url.host()));
}

SkColor LocalPagePillBackground(bool dark, bool hovered) {
  if (dark) {
    return SkColorSetA(kLocalAccent, hovered ? 0x4C : 0x36);
  }
  return SkColorSetA(kLocalAccent, hovered ? 0x36 : 0x24);
}

std::u16string FormatLocalPageDisplayURL(const GURL& url) {
  std::string_view host = url.host();
  if (!host.empty() && host.back() == '.') {
    host.remove_suffix(1);
  }
  std::string display =
      (base::EqualsCaseInsensitiveASCII(host, "localhost") ||
       host == "127.0.0.1")
          ? "localhost"
          : std::string(host);

  const bool has_non_root_path = url.has_path() && url.path() != "/";
  if (has_non_root_path || url.has_query()) {
    display += url.PathForRequest();
  }
  if (url.has_ref()) {
    display += '#';
    display += url.ref();
  }
  return base::UTF8ToUTF16(display);
}

void UpdateLocalPageBorder(views::View& card, const GURL& url) {
  LocalPageBorder* border = nullptr;
  for (views::View* child : card.children()) {
    if (auto* found = views::AsViewClass<LocalPageBorder>(child)) {
      border = found;
    }
  }
  if (!IsLocalPage(url)) {
    if (border) {
      card.RemoveChildViewT(border);
    }
    return;
  }
  if (!border) {
    border = card.AddChildView(std::make_unique<LocalPageBorder>(card));
  }
  // The layout may have changed the card's radii since the last paint.
  border->OnViewBoundsChanged(&card);
}

LocalPageChip::LocalPageChip(Style style) : style_(style) {
  SetOrientation(views::BoxLayout::Orientation::kHorizontal);
  SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kCenter);
  const bool is_tab = style_ == Style::kSidebarTab;
  SetInsideBorderInsets(gfx::Insets::VH(0, is_tab ? 5 : 6));
  SetMinimumCrossAxisSize(is_tab ? kTabHeight : kHeight);
  port_ = AddChildView(std::make_unique<views::Label>());
  port_->SetCanProcessEventsWithinSubtree(false);
  if (is_tab) {
    SetCanProcessEventsWithinSubtree(false);
  } else {
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    ring_subscription_ = RingObservers().Add(base::BindRepeating(
        [](LocalPageChip* chip) {
          chip->ApplyStyleColors();
          chip->UpdateAccessibleName();
        },
        base::Unretained(this)));
  }
  port_->SetFontList(gfx::FontList().DeriveWithSizeDelta(is_tab ? -3 : -2));
  port_->SetAutoColorReadabilityEnabled(false);
  ApplyStyleColors();
  GetViewAccessibility().SetRole(is_tab ? ax::mojom::Role::kStaticText
                                        : ax::mojom::Role::kButton);
  UpdateAccessibleName();
}

LocalPageChip::~LocalPageChip() = default;

bool LocalPageChip::Update(const GURL& url) {
  if (!IsLocalPage(url) || !url.has_port()) {
    has_port_ = false;
    port_->SetText(std::u16string());
    return false;
  }
  has_port_ = true;
  const std::u16string port = u":" + base::UTF8ToUTF16(url.port());
  port_->SetText(port);
  UpdateAccessibleName();
  return true;
}

void LocalPageChip::OnThemeChanged() {
  views::BoxLayoutView::OnThemeChanged();
  ApplyStyleColors();
}

void LocalPageChip::ApplyStyleColors() {
  if (style_ == Style::kLocationBar) {
    // Filled while the ring shows, outlined while it is hidden.
    if (RingEnabled()) {
      port_->SetEnabledColor(kChipTextOnAccent);
      SetBackground(
          views::CreateRoundedRectBackground(kLocalAccent, kHeight / 2));
      SetBorder(nullptr);
    } else {
      port_->SetEnabledColor(kLocalAccent);
      SetBackground(nullptr);
      SetBorder(views::CreateRoundedRectBorder(1, kHeight / 2, kLocalAccent));
    }
    SetTooltipText(RingEnabled() ? u"Hide the outline around local pages"
                                 : u"Show the outline around local pages");
    return;
  }
  const auto* color_provider = GetColorProvider();
  const bool dark =
      !color_provider ||
      color_utils::IsDark(color_provider->GetColor(ui::kColorSysSurface));
  port_->SetEnabledColor(dark ? kTabTagTextDark : kTabTagTextLight);
  SetBackground(views::CreateRoundedRectBackground(
      dark ? kTabTagBgDark : kTabTagBgLight, kTabHeight / 2));
}

void LocalPageChip::UpdateAccessibleName() {
  std::u16string name = u"Local port";
  if (has_port_) {
    name += u" " + std::u16string(port_->GetText());
  }
  if (style_ == Style::kLocationBar) {
    name += RingEnabled() ? u", local page outline shown"
                          : u", local page outline hidden";
  }
  GetViewAccessibility().SetName(name);
}

bool LocalPageChip::OnMousePressed(const ui::MouseEvent& event) {
  return style_ == Style::kLocationBar && event.IsOnlyLeftMouseButton();
}

void LocalPageChip::OnMouseReleased(const ui::MouseEvent& event) {
  if (style_ == Style::kLocationBar && event.IsOnlyLeftMouseButton() &&
      HitTestPoint(event.location())) {
    ToggleRing();
  }
}

ui::Cursor LocalPageChip::GetCursor(const ui::MouseEvent& event) {
  return style_ == Style::kLocationBar ? ui::mojom::CursorType::kHand
                                       : views::BoxLayoutView::GetCursor(event);
}

bool LocalPageChip::HandleAccessibleAction(
    const ui::AXActionData& action_data) {
  if (style_ == Style::kLocationBar &&
      action_data.action == ax::mojom::Action::kDoDefault) {
    ToggleRing();
    return true;
  }
  return views::BoxLayoutView::HandleAccessibleAction(action_data);
}

BEGIN_METADATA(LocalPageChip)
END_METADATA

}  // namespace myarc
