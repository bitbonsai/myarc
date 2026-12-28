#include "myarc/sidebar_view.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/hash/hash.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/chrome_command_ids.h"
#include "components/vector_icons/vector_icons.h"
#include "myarc/app_activation.h"
#include "myarc/bridge.rs.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/command_ids.h"
#include "myarc/control_views.h"
#include "myarc/controls.h"
#include "myarc/create_menu.h"
#include "myarc/create_space_panel.h"
#include "myarc/downloads_stack.h"
#include "myarc/footer_button.h"
#include "myarc/glass_mac.h"
#include "myarc/gmail_preview_popover.h"
#include "myarc/icons.h"
#include "myarc/library_view.h"
#include "myarc/local_page_marker.h"
#include "myarc/shortcut_labels.h"
#include "myarc/shortcut_prefs.h"
#include "myarc/mini_player_view.h"
#include "myarc/sidebar_tint.h"
#include "myarc/space_icon_catalog.h"
#include "myarc/space_icon_picker.h"
#include "myarc/space_theme_picker.h"
#include "myarc/test_buildflags.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/display/screen.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer_tree_owner.h"
#include "url/url_constants.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/paint_recorder.h"
#include "ui/events/event.h"
#include "ui/events/event_handler.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/paint_vector_icon.h"
#include "url/gurl.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/controls/scrollbar/scroll_bar.h"
#include "ui/views/controls/separator.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/paint_info.h"
#include "ui/views/style/typography.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

namespace myarc {
namespace {

using Orientation = views::BoxLayout::Orientation;

// Arc's tiles are 47 DIP tall; three of them and two 8 DIP gaps fill
// the 212 DIP row.
constexpr int kTileHeight = 47;
// Arc's row highlight is 36 DIP tall, the URL pill's height.
constexpr int kRowHeight = 36;
// The rows' size and edges; the Library replaces both while it is open.
constexpr gfx::Size kSidebarSize(230, 400);
constexpr gfx::Insets kSidebarInsets = gfx::Insets::TLBR(8, 8, 7, 8);
// Measured from Arc: the edge narrows over ~270 ms while the Library leaves
// 2.2x as fast. The rows replace it ~60% of the way and fade in over ~65 ms.
constexpr base::TimeDelta kLibraryExit = base::Milliseconds(270);
constexpr base::TimeDelta kRowsSwap = base::Milliseconds(55);
constexpr base::TimeDelta kRowsFadeIn = base::Milliseconds(65);
constexpr double kLibraryExitSpeed = 2.2;
// Arc's Space switch slides the rows for ~6 frames at 30 fps, easing out.
constexpr base::TimeDelta kSpaceSlide = base::Milliseconds(200);

struct Fills {
  SkColor tile;
  // White on a dark sidebar, black on a light one: the selected and hovered
  // tiles' wash and the selected tile's inner edge.
  SkColor tile_ink;
  SkColor new_tab;
  SkColor current_space;
  SkColor space_dot;
  SkColor title;
};

// Arc lifts sidebar controls with white over the window material, so they read
// lighter than the sidebar. Dark values are sampled from Arc's dark sidebar;
// the current Space's glyph is 0.85 of the footer icons' muted #A9A2AF, other
// Spaces' glyphs the same white at 18%. The URL pill and header toggle chip
// pick light/dark from the same kColorSysSurface.
Fills GetFills(const ui::ColorProvider* provider) {
  const bool dark = !provider || color_utils::IsDark(
                                     provider->GetColor(ui::kColorSysSurface));
  return dark ? Fills{SkColorSetA(SK_ColorWHITE, 0x18), SK_ColorWHITE,
                      SkColorSetA(SK_ColorWHITE, 0x33),
                      GetCurrentSpaceColor(provider),
                      SkColorSetA(SK_ColorWHITE, 0x2D),
                      SkColorSetA(SK_ColorWHITE, 0x73)}
              : Fills{SkColorSetA(SK_ColorWHITE, 0x80), SK_ColorBLACK,
                      SkColorSetA(SK_ColorWHITE, 0xB3),
                      GetCurrentSpaceColor(provider),
                      SkColorSetA(SK_ColorBLACK, 0x33),
                      SkColorSetA(SK_ColorBLACK, 0x99)};
}

// A Space record's theme: its own colour, or the neutral gray of an Agent
// Space with none.
std::optional<SpaceTheme> SpaceThemeOf(const foundation::SpaceRecord& space) {
  return SidebarThemeFor(
      space.agent, space.theme.set, space.theme.color, space.theme.opacity,
      space.theme.color_2_set
          ? std::optional<SkColor>(SkColorSetA(space.theme.color_2, 0xFF))
          : std::nullopt,
      space.theme.grain,
      space.theme.angle_set
          ? std::optional(static_cast<int>(space.theme.angle))
          : std::nullopt);
}

SpaceIconChoice SpaceIconOf(const foundation::SpaceRecord& space) {
  if (space.icon_kind == foundation::SpaceIconKind::Emoji) {
    return {SpaceIconChoice::Kind::kEmoji, std::string(space.icon)};
  }
  if (space.icon_kind == foundation::SpaceIconKind::Named) {
    return {SpaceIconChoice::Kind::kNamed, std::string(space.icon)};
  }
  return {};
}

// The Space title's icon: the Space's emoji or icon, else the footer's
// fallback, so both show the same glyph: the bot for the agent Space and the
// planet for the rest. 18 DIP, as Arc's title glyph is a size up from the
// rows' 16 DIP favicons.
constexpr int kSpaceIconSize = 18;
ui::ImageModel SpaceIcon(const SpaceIconChoice& icon,
                         SkColor color,
                         bool agent) {
  ui::ImageModel image = SpaceIconImage(icon, color, kSpaceIconSize);
  if (!image.IsEmpty()) {
    return image;
  }
  return ui::ImageModel::FromVectorIcon(agent ? kBotIcon : kSaturnIcon, color,
                                        kSpaceIconSize);
}

// Arc centres every row icon 18 DIP into the row, on New Tab's plus, and starts
// every title 36 DIP in.
constexpr int kRowIconCenter = 18;
constexpr int kRowTextStart = 36;

// Leads a row's icon of `icon_size` so it centres on kRowIconCenter and its
// title starts at kRowTextStart.
void AlignRowContents(views::MdTextButton& button, int icon_size) {
  const int icon_w = icon_size > 0 ? icon_size : 16;
  const int lead = kRowIconCenter - icon_w / 2;
  const gfx::Insets padding = gfx::Insets::TLBR(6, lead, 6, 8);
  button.SetCustomPadding(padding);
  // MdTextButton::UpdatePadding() drops custom_padding_ to NullBorder when
  // text is empty (e.g. a newly loading tab before its title arrives), which
  // would slam the globe icon against the left edge. Keep the leading inset.
  if (button.GetText().empty()) {
    button.SetBorder(views::CreateEmptyBorder(padding));
  }
  button.SetImageLabelSpacing(kRowTextStart - lead - icon_w);
}

void PaintSpeaker(gfx::Canvas* canvas, const views::View& view,
                  bool muted, int x) {
  constexpr int size = 14;
  canvas->DrawImageInt(
      gfx::CreateVectorIcon(
          muted ? vector_icons::kVolumeOffIcon : vector_icons::kVolumeUpIcon,
          size, view.GetColorProvider()->GetColor(ui::kColorSysOnSurfaceSubtle)),
      view.GetMirroredXWithWidthInView(x, size), (view.height() - size) / 2);
}

// Arc fills one tile row edge to edge: one tile spans it, two halve it,
// three or more share it in thirds.
constexpr size_t kTileColumns = 3;

using foundation::UnreadBadgeMode;

// A Favorite tile. Arc and Zen fill the selected tile with a bright
// grey that glares on a dark sidebar; this one takes a quiet wash of the
// sidebar's ink and a faint inner edge instead, and the hovered tile half that
// wash. The favicon paints above both, untouched.
// Compact icon-only bot button on a tab row that is explicitly shared with
// external agents for this session. Turns red on hover; clicking revokes the
// share immediately.
class SharedAgentBadge final : public views::LabelButton {
  METADATA_HEADER(SharedAgentBadge, views::LabelButton)

 public:
  explicit SharedAgentBadge(PressedCallback callback)
      : views::LabelButton(std::move(callback), std::u16string()) {
    SetImageCentered(true);
    SetHorizontalAlignment(gfx::ALIGN_CENTER);
    SetPreferredSize(gfx::Size(22, 22));
    SetTooltipText(u"Stop sharing with Agent");
    GetViewAccessibility().SetName(u"Stop sharing with Agent");
    views::InkDrop::Get(this)->SetMode(views::InkDropHost::InkDropMode::OFF);
  }

  ui::Cursor GetCursor(const ui::MouseEvent& event) override {
    return ui::mojom::CursorType::kHand;
  }

  void OnThemeChanged() override {
    views::LabelButton::OnThemeChanged();
    UpdateColors();
  }

  void StateChanged(ButtonState old_state) override {
    views::LabelButton::StateChanged(old_state);
    UpdateColors();
  }

 private:
  void UpdateColors() {
    const Fills fills = GetFills(GetColorProvider());
    const bool dark = fills.tile_ink == SK_ColorWHITE;
    const bool hovered =
        GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    const SkColor hover_red = SkColorSetRGB(0xFF, 0x5A, 0x5F);
    const SkColor idle_ink = dark ? SkColorSetRGB(0xA6, 0xB4, 0xFF)
                                  : SkColorSetRGB(0x43, 0x48, 0xD6);
    const SkColor ink = hovered ? hover_red : idle_ink;
    SetImageModel(views::Button::STATE_NORMAL,
                  ui::ImageModel::FromVectorIcon(kBotIcon, ink, 14));
    SetBackground(
        hovered ? views::CreateRoundedRectBackground(
                      SkColorSetARGB(0x22, 0xFF, 0x5A, 0x5F), 6)
                : nullptr);
  }
};

BEGIN_METADATA(SharedAgentBadge)
END_METADATA

// Compact clickable bot badge at the top-left corner of a shared Favorite tile.
class SharedAgentTileBadge final : public views::LabelButton {
  METADATA_HEADER(SharedAgentTileBadge, views::LabelButton)

 public:
  explicit SharedAgentTileBadge(PressedCallback callback)
      : views::LabelButton(std::move(callback), std::u16string()) {
    SetHorizontalAlignment(gfx::ALIGN_CENTER);
    SetImageCentered(true);
    SetMinSize(gfx::Size(16, 16));
    SetPreferredSize(gfx::Size(16, 16));
    SetTooltipText(u"Shared with Agent \u2014 click to stop sharing");
    GetViewAccessibility().SetName(u"Shared with Agent, click to stop sharing");
    views::InkDrop::Get(this)->SetMode(views::InkDropHost::InkDropMode::OFF);
  }

  ui::Cursor GetCursor(const ui::MouseEvent& event) override {
    return ui::mojom::CursorType::kHand;
  }

  void OnThemeChanged() override {
    views::LabelButton::OnThemeChanged();
    UpdateColors();
  }

  void StateChanged(ButtonState old_state) override {
    views::LabelButton::StateChanged(old_state);
    UpdateColors();
  }

 private:
  void UpdateColors() {
    const bool hovered =
        GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    const SkColor bg = hovered ? SkColorSetRGB(0x4F, 0x46, 0xE5)
                               : SkColorSetRGB(0x63, 0x66, 0xF1);
    SetImageModel(views::Button::STATE_NORMAL,
                  ui::ImageModel::FromVectorIcon(kBotIcon, SK_ColorWHITE, 10));
    SetBackground(views::CreateRoundedRectBackground(bg, 999));
    SetBorder(views::CreateEmptyBorder(gfx::Insets()));
  }
};

BEGIN_METADATA(SharedAgentTileBadge)
END_METADATA

class ItemTile final : public views::MdTextButton {
  METADATA_HEADER(ItemTile, views::MdTextButton)

 public:
  using views::MdTextButton::MdTextButton;

  void SetSpeaker(bool muted) { speaker_ = muted; }

  void SetSharedWithAgent(views::Button::PressedCallback revoke) {
    if (shared_badge_) {
      RemoveChildViewT(shared_badge_.ExtractAsDangling());
    }
    if (revoke) {
      shared_badge_ = AddChildView(
          std::make_unique<SharedAgentTileBadge>(std::move(revoke)));
    }
  }

  void Layout(PassKey) override {
    LayoutSuperclass<views::MdTextButton>(this);
    if (shared_badge_) {
      shared_badge_->SetBounds(4, 4, 16, 16);
    }
  }

  void SetPreview(SidebarPreviewPopover* preview, uint64_t id) {
    preview_ = preview->GetWeakPtr();
    id_ = id;
  }

  void SetTitleAndBadge(const SidebarView::ItemPresentation& item,
                        UnreadBadgeMode mode) {
    previewable_ = SidebarPreviewPopover::Supports(item.current_url);
    if (previewable_) {
      SetTooltipText(std::u16string());
    }
    const auto badge =
        foundation::parse_title_badge(base::UTF16ToUTF8(item.favorite_title));
    const uint32_t count = badge.count ? badge.count : item.dom_unread_count;
    dot_ = mode != UnreadBadgeMode::Off &&
           (badge.dot || item.has_notification ||
            (mode == UnreadBadgeMode::Dot && count));
    if (mode == UnreadBadgeMode::Count && count) {
      badge_label_ = badge.count
                         ? base::UTF8ToUTF16(std::string(badge.label))
                         : (count > 99 ? u"99+"
                                       : base::NumberToString16(count));
    } else {
      badge_label_.clear();
    }
    std::u16string name = item.title;
    if (count && mode != UnreadBadgeMode::Off) {
      name += u", " + base::NumberToString16(count) + u" unread";
    } else if (dot_) {
      name += u", unread";
    }
    GetViewAccessibility().SetName(name);
    SchedulePaint();
  }

  void SetLook(bool selected, SkColor ink) {
    if (selected_ != selected || ink_ != ink) {
      selected_ = selected;
      ink_ = ink;
      SchedulePaint();
    }
  }

  // A Favorite away from its saved page shows `back` in place of
  // `icon` under the pointer (BC-003).
  void SetBackImage(ui::ImageModel icon, ui::ImageModel back) {
    icon_ = std::move(icon);
    back_ = std::move(back);
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    views::MdTextButton::OnMouseEntered(event);
    ShowBack(true);
    if (previewable_ && preview_ && !event.IsAnyButton()) {
      preview_->Enter(*this, id_, ink_ == SK_ColorWHITE);
    }
  }

  void OnMouseExited(const ui::MouseEvent& event) override {
    views::MdTextButton::OnMouseExited(event);
    ShowBack(false);
    if (preview_)
      preview_->Exit(*this);
  }

 private:
  void ShowBack(bool show) {
    if (!back_.IsEmpty()) {
      SetImageModel(views::Button::STATE_NORMAL, show ? back_ : icon_);
    }
  }

  static constexpr float kCornerRadius = 10;
  // The selected tile's wash and edge, and the hovered tile's wash.
  static constexpr SkAlpha kSelectedWash = 0x1F;  // 12%
  static constexpr SkAlpha kSelectedEdge = 0x38;  // 22%
  static constexpr SkAlpha kHoverWash = 0x12;     // 7%

  void StrokeInside(gfx::Canvas* canvas, float width, SkColor color) {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(width);
    flags.setColor(color);
    gfx::RectF bounds(GetLocalBounds());
    bounds.Inset(width / 2);
    canvas->DrawRoundRect(bounds, kCornerRadius - width / 2, flags);
  }

  void PaintBadge(gfx::Canvas* canvas) {
    const bool dark = ink_ == SK_ColorWHITE;
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(dark ? SkColorSetRGB(0xE5, 0x48, 0x4D)
                        : SkColorSetRGB(0xDC, 0x3E, 0x42));
    if (dot_) {
      canvas->DrawCircle(gfx::Point(width() - 9, height() - 9), 3, flags);
      return;
    }
    const gfx::FontList base_font;
    const auto font = base_font.Derive(10 - base_font.GetFontSize(),
                                       gfx::Font::NORMAL,
                                       gfx::Font::Weight::SEMIBOLD);
    const int w = std::max(15, gfx::Canvas::GetStringWidth(badge_label_, font) + 8);
    const gfx::Rect pill(width() - w - 5, height() - 15 - 5, w, 15);
    canvas->DrawRoundRect(gfx::RectF(pill), 7.5f, flags);
    canvas->DrawStringRectWithFlags(badge_label_, font,
                                    SK_ColorWHITE, pill,
                                    gfx::Canvas::TEXT_ALIGN_CENTER);
  }

  // Paints over the resting fill and under the favicon, which is a child view.
  void PaintButtonContents(gfx::Canvas* canvas) override {
    const bool hovered = GetState() == STATE_HOVERED ||
                         GetState() == STATE_PRESSED;
    if (selected_ || hovered) {
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setColor(
          SkColorSetA(ink_, selected_ ? kSelectedWash : kHoverWash));
      canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), kCornerRadius,
                            flags);
    }
    if (selected_) {
      StrokeInside(canvas, 1, SkColorSetA(ink_, kSelectedEdge));
    }
    if (speaker_) {
      PaintSpeaker(canvas, *this, *speaker_, width() - 17);
    }
    if (dot_ || !badge_label_.empty()) {
      PaintBadge(canvas);
    }
  }

  base::WeakPtr<SidebarPreviewPopover> preview_;
  uint64_t id_ = 0;
  bool previewable_ = false;
  bool dot_ = false;
  std::u16string badge_label_;
  bool selected_ = false;
  SkColor ink_ = SK_ColorWHITE;
  std::optional<bool> speaker_;
  raw_ptr<views::View> shared_badge_ = nullptr;
  ui::ImageModel icon_;
  ui::ImageModel back_;
};

BEGIN_METADATA(ItemTile)
END_METADATA

// STYLE_EMPHASIZED is not allowed for CONTEXT_BUTTON_MD and LabelButton hides
// its label, so reweight the button's Label child directly.
void SetWeight(views::LabelButton& button, gfx::Font::Weight weight) {
  for (views::View* child : button.children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      label->SetFontList(label->font_list().DeriveWithWeight(weight));
    }
  }
}

// A Space's footer glyph, brighter for the current Space: its emoji or icon,
// else the bot for the agent Space and Arc's default planet for the rest.
// Arc gives only its first Space the planet and the rest a dot, but then a
// Space's glyph changes as Spaces move or as another Profile's window shows
// it. Other Spaces' emoji fade to half.
ui::ImageModel SpaceGlyph(const SpaceIconChoice& icon,
                          bool current,
                          const Fills& fills,
                          bool agent = false) {
  const SkColor color = current ? fills.current_space : fills.space_dot;
  ui::ImageModel image =
      SpaceIconImage(icon, color, 16, current ? SK_AlphaOPAQUE : 0x80);
  if (!image.IsEmpty()) {
    return image;
  }
  return ui::ImageModel::FromVectorIcon(agent ? kBotIcon : kSaturnIcon, color,
                                        16);
}

// Arc packs the Space glyphs left, 6 DIP after the Library button: the
// footer's 4 DIP spacing and 2 more.
constexpr int kSpacesLead = 2;
// Arc spaces its Space glyphs 34 DIP apart. A short strip closes them up to
// 20 DIP before they scroll.
constexpr int kSpacesPitch = 34;
constexpr int kSpacesMinPitch = 20;
// The other-Profiles group's gap after the glyph before it, and its inset on
// each side.
constexpr int kGroupGap = 4;
constexpr int kGroupInset = 2;

// One Profile's Space glyphs, set apart from the glyphs before them. The
// current Profile's group is `tinted`: a light capsule hugs its glyph row with
// 4 DIP to spare on each side, filled with the other Spaces' glyph color at
// half its alpha, so the Profile in use reads as the highlighted one. The
// group's padding shows its Profile's name as a footer tooltip.
class ProfileGroup final : public views::View {
  METADATA_HEADER(ProfileGroup, views::View)

 public:
  ProfileGroup(base::WeakPtr<FooterTooltip> tooltip,
               std::u16string name,
               std::u16string names,
               bool tinted)
      : tooltip_(std::move(tooltip)),
        names_(std::move(names)),
        tinted_(tinted) {
    GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
    GetViewAccessibility().SetName(std::move(name));
  }

  // The strip sizes the group; its glyph buttons split the inner width.
  void Layout(PassKey) override {
    if (children().empty()) {
      return;
    }
    const int pitch =
        (width() - 2 * kGroupInset) / static_cast<int>(children().size());
    for (size_t index = 0; index < children().size(); ++index) {
      children()[index]->SetBounds(
          kGroupInset + static_cast<int>(index) * pitch, 0, pitch, height());
    }
  }

  void OnPaint(gfx::Canvas* canvas) override {
    if (!tinted_) {
      return;
    }
    // Each glyph sits centered in its button; use a uniform 16x16 slot so
    // every glyph gets symmetric capsule end-caps matching the 24 DIP hover
    // circle.
    gfx::RectF glyphs;
    for (const views::View* child : children()) {
      const auto* button = views::AsViewClass<views::LabelButton>(child);
      if (!button) {
        continue;
      }
      gfx::Rect slot(gfx::Size(16, 16));
      slot.Offset(button->bounds().CenterPoint() - slot.CenterPoint());
      glyphs.Union(gfx::RectF(slot));
    }
    if (glyphs.IsEmpty()) {
      return;
    }
    glyphs.Outset(4);
    const SkColor dot = GetFills(GetColorProvider()).space_dot;
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SkColorSetA(dot, SkColorGetA(dot) / 2));
    canvas->DrawRoundRect(glyphs, glyphs.height() / 2, flags);
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    SchedulePaint();
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    if (tooltip_) {
      tooltip_->Hover(*this, {names_, {}});
    }
  }

  void OnMouseExited(const ui::MouseEvent& event) override {
    if (tooltip_) {
      tooltip_->Unhover(*this);
    }
  }

 private:
  base::WeakPtr<FooterTooltip> tooltip_;
  std::u16string names_;
  const bool tinted_;
};

BEGIN_METADATA(ProfileGroup)
END_METADATA

// The footer's Space glyphs, packed left after kSpacesLead, with each Profile
// group kGroupGap from what comes before it. When the strip is too short for
// them at Arc's pitch, the pitch closes up so the groups still show whole;
// only below kSpacesMinPitch do the glyphs overflow and scroll.
class SpaceStrip final : public views::View {
  METADATA_HEADER(SpaceStrip, views::View)

 public:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(WidthAt(PitchFor(available_size.width())), 32);
  }

  void Layout(PassKey) override {
    // The ScrollView stretches this view to at least its viewport, so the
    // pitch follows the viewport's width.
    const int pitch = PitchFor(parent() ? views::SizeBound(parent()->width())
                                        : views::SizeBound());
    int x = kSpacesLead;
    for (views::View* child : children()) {
      if (views::IsViewClass<ProfileGroup>(child)) {
        x += kGroupGap;
        const int glyphs = static_cast<int>(child->children().size());
        child->SetBounds(x, 0, 2 * kGroupInset + glyphs * pitch, height());
      } else {
        child->SetBounds(x, 0, pitch, height());
      }
      x = child->bounds().right();
    }
  }

 private:
  // The glyph count and the width the strip needs besides the glyphs.
  std::pair<int, int> Measure() const {
    int glyphs = 0;
    int fixed = kSpacesLead;
    for (const views::View* child : children()) {
      if (views::IsViewClass<ProfileGroup>(child)) {
        glyphs += static_cast<int>(child->children().size());
        fixed += kGroupGap + 2 * kGroupInset;
      } else {
        ++glyphs;
      }
    }
    return {glyphs, fixed};
  }

  int PitchFor(views::SizeBound width) const {
    const auto [glyphs, fixed] = Measure();
    if (!width.is_bounded() || glyphs == 0) {
      return kSpacesPitch;
    }
    return std::clamp((width.value() - fixed) / glyphs, kSpacesMinPitch,
                      kSpacesPitch);
  }

  int WidthAt(int pitch) const {
    const auto [glyphs, fixed] = Measure();
    return fixed + glyphs * pitch;
  }
};

BEGIN_METADATA(SpaceStrip)
END_METADATA

enum ItemCommand {
  kPin = 1,
  kFavorite,
  kUnsave,
  kUnsubscribeFeed,
  kMarkFeedRead,
  kMarkFolderRead,
  // A feed row's Live Folder and reader, and a post's own menu.
  kToggleFeedPosts,
  kOpenFeedReader,
  kFeedEntryOpen,
  kFeedEntryCopyLink,
  kFeedEntryToggleRead,
  kClose,
  kStopControl,
  kCopyLink,
  kUnreadDot,
  kUnreadCount,
  kNewFolder,
  kRenameFolder,
  kDeleteFolder,
  kMoveFolderToTop,
  kRemoveFromFolder,
  kMoveToFolder,
  kMoveTo,
  kRenameItem,
  kToggleMute,
  kBoostItem,
  kToggleShareWithAgent,
  kDuplicate,
  kArchiveBelow,
  kOpenInSplitView,
  kSeparateSplit,
  kRenameSpace,
  kDeleteSpace,
  kEditTheme,
  kChangeIcon,
  kExportSpace,
  kExportSpaceIntoFolder,
  kManageSpaces,
  kEditPinnedPage,
  kResetToSaved,
  kReplaceSavedUrl,
  // A selection's menu: every selected row's URL, filing them all in a new
  // folder, and closing them all.
  kCopyLinks,
  kNewFolderWithItems,
  kCloseSelected,
  // A Little Arc row's menu.
  kLittleArcOpenInSpace,
  kLittleArcCopyUrl,
  kLittleArcClose,
  // The Space menu's Today cleanup and Browser Layout entries, which run
  // browser commands.
  kCloseDuplicateTabs,
  kCloseAllTodayTabs,
  kBrowserLayout,
  kSidebarOnLeft,
  kSidebarOnRight,
  kAddressBarInSidebar,
  kAddressBarInToolbar,
  kHideSidebar,
  // Move to Folder's entries: this plus the folder's index in folders_.
  kMoveToFolderFirst = 1000,
  // Move to Space's entries: this plus the space's index in menu_space_ids_.
  kMoveToSpaceFirst = 2000,
  // Export "<Space>" into Folder's entries: this plus the target space's index
  // in menu_export_space_ids_.
  kExportSpaceIntoFolderFirst = 3000,
  // Move folder into another folder: this plus the index in menu_folder_ids_.
  kMoveFolderToFirst = 4000
};

// The browser command a Space menu entry runs, or 0.
int BrowserCommandFor(int command_id) {
  switch (command_id) {
    case kCloseDuplicateTabs:
      return IDC_MYARC_CLOSE_DUPLICATE_TABS;
    case kCloseAllTodayTabs:
      return IDC_MYARC_CLEAR_TODAY;
    case kSidebarOnLeft:
      return IDC_MYARC_SIDEBAR_LEFT;
    case kSidebarOnRight:
      return IDC_MYARC_SIDEBAR_RIGHT;
    case kAddressBarInSidebar:
      return IDC_MYARC_ADDRESS_BAR_IN_SIDEBAR;
    case kAddressBarInToolbar:
      return IDC_MYARC_TOGGLE_TOOLBAR;
    case kHideSidebar:
      return IDC_TOGGLE_VERTICAL_TABS_COLLAPSE;
    default:
      return 0;
  }
}

// Arc indents a folder's tabs under its name.
constexpr int kFolderIndent = 14;
// Maximum folder nesting depth (matches Rust MAX_FOLDER_DEPTH).
constexpr uint32_t kMaxFolderDepth = 9;
// Visual indentation caps at 5 levels so deeply nested rows keep readable width.
constexpr uint32_t kMaxVisualFolderDepth = 5;

std::u16string IndentedFolderLabel(uint32_t depth,
                                   const std::u16string& name) {
  if (depth == 0) {
    return name;
  }
  std::u16string prefix;
  prefix.reserve(depth * 2 + name.size());
  for (uint32_t i = 0; i < depth; ++i) {
    prefix.push_back(u'\u00A0');
    prefix.push_back(u'\u00A0');
  }
  prefix.append(name);
  return prefix;
}

// A Space in another Profile gets a copy of the row's page: only a web page can
// cross the Profile boundary.
bool IsTransferableProfileUrl(const std::u16string& url) {
  const GURL parsed(url);
  return parsed.is_valid() && parsed.SchemeIsHTTPOrHTTPS();
}

// Cmd+Option-click (Ctrl+Alt on Linux), which opens a row in a Little Arc.
bool IsLittleArcClick(const ui::Event& event) {
  constexpr int kModifiers = ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN |
                             ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN |
                             ui::EF_ALTGR_DOWN;
  return event.IsMouseEvent() &&
         event.AsMouseEvent()->IsOnlyLeftMouseButton() &&
         (event.flags() & kModifiers) ==
             (ui::EF_PLATFORM_ACCELERATOR | ui::EF_ALT_DOWN);
}

// A post's row in a Live Folder, a little shorter than a tab's.
constexpr int kFeedEntryHeight = 30;
// The disclosure arrow at a folder row's right end.
constexpr int kChevronSize = 12;
constexpr int kChevronInset = 10;

// Browser control's accent: a small dot on the agent Space's footer glyph
// while a client is active.
constexpr SkColor kControlAccent = SkColorSetRGB(0x0B, 0x86, 0xFE);

// `glyph` with the control dot at its top-right corner.
class ActiveGlyphSource : public gfx::CanvasImageSource {
 public:
  explicit ActiveGlyphSource(gfx::ImageSkia glyph)
      : gfx::CanvasImageSource(glyph.size()), glyph_(std::move(glyph)) {}

  void Draw(gfx::Canvas* canvas) override {
    canvas->DrawImageInt(glyph_, 0, 0);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(kControlAccent);
    canvas->DrawCircle(gfx::PointF(size().width() - 2.5f, 2.5f), 2.5f, flags);
  }

 private:
  const gfx::ImageSkia glyph_;
};

ui::ImageModel ActiveGlyph(const ui::ImageModel& glyph,
                           const ui::ColorProvider* provider) {
  gfx::ImageSkia image = glyph.Rasterize(provider);
  if (image.isNull()) {
    return glyph;
  }
  return ui::ImageModel::FromImageSkia(
      gfx::CanvasImageSource::MakeImageSkia<ActiveGlyphSource>(
          std::move(image)));
}

// Capture and test switches drive the browser without the user: they hold UI
// open, run commands and change the workspace. Only builds with test hooks
// read them.
bool HasMyarcTestSwitch(std::string_view name) {
#if BUILDFLAG(MYARC_TEST_HOOKS)
  return base::CommandLine::ForCurrentProcess()->HasSwitch(name);
#else
  return false;
#endif
}

// Opens the creation menu once, held open, for background captures.
constexpr char kCaptureCreateMenu[] = "myarc-capture-create-menu";
// Opens one seeded row once the workspace loads, for background captures.
constexpr char kCaptureActivate[] = "myarc-capture-activate";
// Opens the first tile's context menu once, for background captures.
constexpr char kCaptureItemMenu[] = "myarc-capture-item-menu";
// Drags a row onto a folder row once, for background captures:
// <item ID>:<folder ID>, and :hold to keep it over the folder. <item ID>:r<row
// ID> drops it before that row or tile, <item ID>:m<row ID> on its middle,
// which splits the two Today tabs, and <item ID>:edge holds it at the rows'
// bottom edge, which scrolls them. <item ID>:pageleft or :pageright drops a
// Today tab on that half of the page.
constexpr char kCaptureDrag[] = "myarc-capture-drag";
// <item ID>:hover holds a Pin's or Favorite's tile or row hovered, which shows
// the back arrow once its page left the saved URL; <item ID>:reset and
// <item ID>:replace run Edit Pinned Page's two commands. Once, for captures.
constexpr char kCapturePin[] = "myarc-capture-pin";
// Opens the hover panel of folder <folder ID> and keeps it open, once, for
// captures. The pointer never visits it, so nothing else closes it.
constexpr char kCaptureFolderPopover[] = "myarc-capture-folder-popover";
// Most links a folder's hover panel lists, since a folder's size is not bound
// by the workspace.
constexpr size_t kMaxFolderLinks = 500;
// Clicks seeded rows with Cmd (c<item ID>) or Shift (s<item ID>) held, comma
// separated, one every 500 ms from 3 s after the workspace loads. Once, for
// captures of multi-select.
constexpr char kCaptureSelect[] = "myarc-capture-select";

// The creation menu floats 17 DIP above the Create button, its notch tip 12
// DIP above it and 4 DIP left of its center, and its right edge 5 DIP inside
// the button's.
constexpr int kCreateMenuGap = 17;
constexpr int kCreateMenuRightInset = 5;
constexpr int kCreateMenuNotchShift = 4;

// The row owns its highlight. Its close target shows only with the pointer or
// focus on the row, so a resting title runs to the row's edge as in Arc. Native
// child enter/exit and focus notifications cover both buttons.
class ItemRow final : public views::View, public views::FocusChangeListener {
  METADATA_HEADER(ItemRow, views::View)

 public:
  // `back`, when set, replaces the icon while the row is hovered or
  // focused: a Pin away from its saved page (BC-003).
  ItemRow(std::unique_ptr<views::MdTextButton> activate,
          std::unique_ptr<views::MdTextButton> close,
          bool selected,
          ui::ImageModel back = ui::ImageModel(),
          std::unique_ptr<myarc::LocalPageChip> port_chip = nullptr,
          std::unique_ptr<views::View> badge = nullptr,
          std::unique_ptr<views::View> shared_badge = nullptr)
      : selected_(selected), back_(std::move(back)) {
    if (!back_.IsEmpty()) {
      icon_ = activate->GetImageModel(views::Button::STATE_NORMAL)
                  .value_or(ui::ImageModel());
    }
    // The composite row owns hover paint, including the close target.
    views::InkDrop::Get(activate.get())
        ->SetMode(views::InkDropHost::InkDropMode::OFF);
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        Orientation::kHorizontal, gfx::Insets(), 0));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    activate_ = AddChildView(std::move(activate));
    layout->SetFlexForView(activate_, 1);
    if (shared_badge) {
      shared_badge_ = AddChildView(std::move(shared_badge));
      shared_badge_->SetProperty(
          views::kMarginsKey,
          gfx::Insets::TLBR(0, 4, 0, close ? 4 : 8));
    }
    if (port_chip) {
      port_chip_ = AddChildView(std::move(port_chip));
      port_chip_->SetProperty(views::kMarginsKey,
                              gfx::Insets::TLBR(0, 4, 0, 8));
    }
    if (badge) {
      badge_ = AddChildView(std::move(badge));
      badge_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 4, 0, 8));
    }
    // Dormant Pins have no live page to close.
    if (close) {
      close_ = AddChildView(std::move(close));
      close_->SetVisible(false);
    }
    SetNotifyEnterExitOnChild(true);
  }

  void AddedToWidget() override {
    views::View::AddedToWidget();
    focus_observation_.Observe(GetFocusManager());
    UpdateClose();
  }

  void RemovedFromWidget() override {
    focus_observation_.Reset();
    views::View::RemovedFromWidget();
  }

  void WillClearFocusManager() override {
    focus_observation_.Reset();
    views::View::WillClearFocusManager();
  }

  // Adds a feed's disclosure arrow, which stays at the row's right end.
  void SetDisclosure(std::unique_ptr<views::View> disclosure) {
    AddChildView(std::move(disclosure));
  }

  void SetPreview(SidebarPreviewPopover& preview, uint64_t id) {
    preview_ = preview.GetWeakPtr();
    preview_id_ = id;
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    hovered_ = true;
    UpdateClose();
    if (preview_ && !event.IsAnyButton()) {
      preview_->Enter(*this, preview_id_,
                      GetFills(GetColorProvider()).tile_ink == SK_ColorWHITE);
    }
  }

  void OnMouseExited(const ui::MouseEvent& event) override {
    hovered_ = false;
    UpdateClose();
    if (preview_) {
      preview_->Exit(*this);
    }
  }

  void OnDidChangeFocus(views::View*, views::View*) override { UpdateClose(); }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    UpdateClose();
  }

  void SetSelected(bool selected) {
    if (selected_ != selected) {
      selected_ = selected;
      if (activate_) {
        activate_->GetViewAccessibility().SetIsSelected(selected);
      }
      UpdateClose();
      SchedulePaint();
    }
  }

  void SetSpeaker(bool muted) {
    speaker_ = muted;
    activate_->SetImageLabelSpacing(activate_->GetImageLabelSpacing() + 20);
  }

  void UpdateContent(const std::u16string& title,
                     const ui::ImageModel& icon,
                     std::unique_ptr<views::View> new_badge,
                     bool replace_badge) {
    if (activate_) {
      if (activate_->GetText() != title) {
        activate_->SetText(title);
        if (title.empty()) {
          const int icon_w = icon.Size().width() > 0 ? icon.Size().width() : 16;
          const int lead = kRowIconCenter - icon_w / 2;
          activate_->SetBorder(
              views::CreateEmptyBorder(gfx::Insets::TLBR(6, lead, 6, 8)));
        }
        activate_->SetTooltipText(title);
        activate_->GetViewAccessibility().SetName(title);
      }
      icon_ = icon;
      auto* manager = GetFocusManager();
      const bool reveal =
          hovered_ || (manager && Contains(manager->GetFocusedView()));
      activate_->SetImageModel(views::Button::STATE_NORMAL,
                               (!back_.IsEmpty() && reveal) ? back_ : icon_);
    }
    if (replace_badge) {
      if (badge_) {
        RemoveChildViewT(badge_.ExtractAsDangling());
      }
      if (new_badge) {
        size_t insert_at = children().size();
        if (close_) {
          if (auto idx = GetIndexOf(close_.get())) {
            insert_at = *idx;
          }
        }
        badge_ = AddChildViewAt(std::move(new_badge), insert_at);
        badge_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 4, 0, 8));
        UpdateClose();
      }
      InvalidateLayout();
    }
  }

  // A row selected with Cmd-click or Shift-click keeps a fill and an outline
  // in the title's colour, so it reads apart from the row on screen.
  void SetMarked(bool marked) {
    if (marked_ != marked) {
      marked_ = marked;
      UpdateClose();
      SchedulePaint();
    }
  }

  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);
    if (speaker_) {
      PaintSpeaker(canvas, *this, *speaker_, kRowTextStart);
    }
    if (!marked_) {
      return;
    }
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(kMarkWidth);
    flags.setColor(GetFills(GetColorProvider()).title);
    gfx::RectF bounds(GetLocalBounds());
    bounds.Inset(kMarkWidth / 2);
    canvas->DrawRoundRect(bounds, 10 - kMarkWidth / 2, flags);
  }

 private:
  static constexpr float kMarkWidth = 1.5f;

  void UpdateClose() {
    auto* manager = GetFocusManager();
    const bool reveal =
        hovered_ || (manager && Contains(manager->GetFocusedView()));
    // Same translucent white as the tiles: Arc's row highlight
    // (#505060 on the New Tab row) for the selected row, the resting tile
    // fill for hover.
    const Fills fills = GetFills(GetColorProvider());
    SetBackground(selected_ || reveal || marked_
                      ? views::CreateRoundedRectBackground(
                            selected_ ? fills.new_tab : fills.tile, 10)
                      : nullptr);
    if (port_chip_) {
      port_chip_->SetVisible(!(reveal && close_));
    }
    if (badge_) {
      badge_->SetVisible(!(reveal && close_));
    }
    if (close_) {
      close_->SetVisible(reveal);
    }
    if (!back_.IsEmpty()) {
      activate_->SetImageModel(views::Button::STATE_NORMAL,
                               reveal ? back_ : icon_);
    }
  }

  base::WeakPtr<SidebarPreviewPopover> preview_;
  uint64_t preview_id_ = 0;
  raw_ptr<views::MdTextButton> activate_ = nullptr;
  raw_ptr<views::View> shared_badge_ = nullptr;
  raw_ptr<myarc::LocalPageChip> port_chip_ = nullptr;
  raw_ptr<views::View> badge_ = nullptr;
  raw_ptr<views::MdTextButton> close_ = nullptr;
  bool selected_;
  ui::ImageModel icon_;
  const ui::ImageModel back_;
  bool hovered_ = false;
  bool marked_ = false;
  std::optional<bool> speaker_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_observation_{this};
};

BEGIN_METADATA(ItemRow)
END_METADATA

// A feed row's unread count, a capsule at the row's right end; one digit
// makes it a circle. The row's accessible name carries the count.
class UnreadBadge final : public views::Label {
  METADATA_HEADER(UnreadBadge, views::Label)

 public:
  explicit UnreadBadge(uint32_t count)
      : views::Label(count > 99 ? u"99+" : base::NumberToString16(count)) {
    SetFontList(font_list().DeriveWithSizeDelta(-2).DeriveWithWeight(
        gfx::Font::Weight::SEMIBOLD));
    SetAutoColorReadabilityEnabled(false);
    SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(1, 7)));
    SetHorizontalAlignment(gfx::ALIGN_CENTER);
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetIsIgnored(true);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    gfx::Size size = views::Label::CalculatePreferredSize(available_size);
    size.set_width(std::max(size.width(), size.height()));
    return size;
  }

  void OnThemeChanged() override {
    views::Label::OnThemeChanged();
    const Fills fills = GetFills(GetColorProvider());
    SetEnabledColor(fills.tile_ink);
    // Skia shrinks the radius to half the height: a full capsule.
    SetBackground(views::CreateRoundedRectBackground(fills.new_tab, 999));
  }
};

BEGIN_METADATA(UnreadBadge)
END_METADATA

// The thin line between a split's panes: 1 DIP wide and 16 DIP tall,
// centred, in the Space dots' colour.
class SplitDivider final : public views::View {
  METADATA_HEADER(SplitDivider, views::View)

 public:
  SplitDivider() { SetPreferredSize(gfx::Size(1, 16)); }

  void OnPaint(gfx::Canvas* canvas) override {
    canvas->FillRect(gfx::Rect(0, (height() - 16) / 2, 1, 16),
                     GetFills(GetColorProvider()).space_dot);
  }
};

BEGIN_METADATA(SplitDivider)
END_METADATA

// A split's row holds its two panes' rows side by side with the divider
// between them, as Arc draws a split in the sidebar. While either pane shows,
// the row takes the resting tile fill and the focused pane its own highlight.
class SplitRow final : public views::View {
  METADATA_HEADER(SplitRow, views::View)

 public:
  SplitRow(std::unique_ptr<views::View> left,
           std::unique_ptr<views::View> right,
           bool selected)
      : selected_(selected) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        Orientation::kHorizontal, gfx::Insets(), 0));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kStretch);
    layout->SetFlexForView(AddChildView(std::move(left)), 1);
    AddChildView(std::make_unique<SplitDivider>());
    layout->SetFlexForView(AddChildView(std::move(right)), 1);
    GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
    GetViewAccessibility().SetName(u"Split View");
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    SetBackground(selected_ ? views::CreateRoundedRectBackground(
                                  GetFills(GetColorProvider()).tile, 10)
                            : nullptr);
  }

 private:
  const bool selected_;
};

BEGIN_METADATA(SplitRow)
END_METADATA

// A folder's row: its button fills the row and opens or closes it, and the
// row paints the hover fill and the disclosure arrow at its right end.
class FolderRow final : public views::View {
  METADATA_HEADER(FolderRow, views::View)

 public:
  FolderRow(std::unique_ptr<views::MdTextButton> toggle,
            bool open,
            bool unread = false)
      : open_(open), unread_(unread) {
    views::InkDrop::Get(toggle.get())
        ->SetMode(views::InkDropHost::InkDropMode::OFF);
    SetLayoutManager(std::make_unique<views::BoxLayout>(
        Orientation::kHorizontal, gfx::Insets(), 0));
    static_cast<views::BoxLayout*>(GetLayoutManager())
        ->SetFlexForView(AddChildView(std::move(toggle)), 1);
    SetNotifyEnterExitOnChild(true);
  }

  // A closed folder's row also opens its hover panel: the pointer entering or
  // leaving it, and Right Arrow on its focused button.
  void SetPopoverHooks(
      base::RepeatingCallback<void(views::View*, bool)> hover,
      base::RepeatingCallback<void(views::View*)> open_with_keyboard) {
    hover_ = std::move(hover);
    open_with_keyboard_ = std::move(open_with_keyboard);
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    hovered_ = true;
    UpdateFill();
    if (hover_) {
      hover_.Run(this, true);
    }
  }

  void OnMouseExited(const ui::MouseEvent& event) override {
    hovered_ = false;
    UpdateFill();
    if (hover_) {
      hover_.Run(this, false);
    }
  }

  bool OnKeyPressed(const ui::KeyEvent& event) override {
    if (open_with_keyboard_ && event.key_code() == ui::VKEY_RIGHT) {
      open_with_keyboard_.Run(this);
      return true;
    }
    return false;
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    UpdateFill();
  }

  // The button above is transparent, so the arrow shows through it.
  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);
    const gfx::ImageSkia chevron =
        gfx::CreateVectorIcon(open_ ? kChevronDownIcon : kChevronRightIcon,
                              kChevronSize, GetFills(GetColorProvider()).title);
    const int chevron_x = width() - kChevronInset - kChevronSize;
    canvas->DrawImageInt(chevron, chevron_x, (height() - kChevronSize) / 2);
  }

  // A blue dot on the folder icon's top right corner while a subscription
  // has unread items, painted over the button's icon.
  void PaintChildren(const views::PaintInfo& paint_info) override {
    views::View::PaintChildren(paint_info);
    if (!unread_) {
      return;
    }
    ui::PaintRecorder recorder(paint_info.context(), size());
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(kControlAccent);
    recorder.canvas()->DrawCircle(gfx::PointF(kRowIconCenter + kUnreadDotDx,
                                              height() / 2.0f - kUnreadDotDy),
                                  kUnreadDotRadius, flags);
  }

  static constexpr float kUnreadDotRadius = 3;
  static constexpr float kUnreadDotDx = 7;
  static constexpr float kUnreadDotDy = 6;

 private:
  void UpdateFill() {
    SetBackground(hovered_ ? views::CreateRoundedRectBackground(
                                 GetFills(GetColorProvider()).tile, 10)
                           : nullptr);
  }

  const bool open_;
  const bool unread_;
  bool hovered_ = false;
  base::RepeatingCallback<void(views::View*, bool)> hover_;
  base::RepeatingCallback<void(views::View*)> open_with_keyboard_;
};

BEGIN_METADATA(FolderRow)
END_METADATA

// A post's row in a Live Folder: its button fills the row, which paints the
// hover fill and, while the post is unread, a dot where other rows have their
// icon.
class FeedEntryRow final : public views::View {
  METADATA_HEADER(FeedEntryRow, views::View)

 public:
  FeedEntryRow(std::unique_ptr<views::MdTextButton> open, bool unread)
      : unread_(unread) {
    views::InkDrop::Get(open.get())
        ->SetMode(views::InkDropHost::InkDropMode::OFF);
    SetLayoutManager(std::make_unique<views::FillLayout>());
    AddChildView(std::move(open));
    SetNotifyEnterExitOnChild(true);
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    hovered_ = true;
    UpdateFill();
  }

  void OnMouseExited(const ui::MouseEvent& event) override {
    hovered_ = false;
    UpdateFill();
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    UpdateFill();
  }

  // The button above is transparent, so the dot shows through it.
  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);
    if (!unread_) {
      return;
    }
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(kControlAccent);
    canvas->DrawCircle(gfx::PointF(kRowIconCenter, height() / 2.0f),
                       FolderRow::kUnreadDotRadius, flags);
  }

 private:
  void UpdateFill() {
    SetBackground(hovered_ ? views::CreateRoundedRectBackground(
                                 GetFills(GetColorProvider()).tile, 10)
                           : nullptr);
  }

  const bool unread_;
  bool hovered_ = false;
};

BEGIN_METADATA(FeedEntryRow)
END_METADATA

// Hands every event under the sidebar to its row drag before the target sees
// it, so a press on a row's button can turn into a drag.
class RowDragHandler final : public ui::EventHandler {
 public:
  explicit RowDragHandler(base::RepeatingCallback<void(ui::Event&)> on_event)
      : on_event_(std::move(on_event)) {}

  void OnEvent(ui::Event* event) override { on_event_.Run(*event); }

 private:
  base::RepeatingCallback<void(ui::Event&)> on_event_;
};

// Where a dragged row will land: a 2 DIP line between rows or tiles, or an
// outline around the folder row it will go into, in the title's colour.
class DropIndicator final : public views::View {
  METADATA_HEADER(DropIndicator, views::View)

 public:
  DropIndicator() {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
  }

  void Show(const gfx::Rect& mark, bool outline) {
    outline_ = outline;
    SetBoundsRect(mark);
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(GetFills(GetColorProvider()).title);
    gfx::RectF bounds(GetLocalBounds());
    if (outline_) {
      flags.setStyle(cc::PaintFlags::kStroke_Style);
      flags.setStrokeWidth(kStroke);
      bounds.Inset(kStroke / 2);
      canvas->DrawRoundRect(bounds, 10 - kStroke / 2, flags);
      return;
    }
    canvas->DrawRoundRect(bounds, 1, flags);
  }

 private:
  static constexpr float kStroke = 1.5f;
  bool outline_ = false;
};

BEGIN_METADATA(DropIndicator)
END_METADATA

// A row's drop line is this thick and centred on the edge it marks.
constexpr int kDropLine = 2;
// A dragged row fades to this while it is lifted.
constexpr float kLiftedOpacity = 0.4f;

std::unique_ptr<views::View> Box(Orientation orientation, int spacing) {
  auto view = std::make_unique<views::View>();
  view->SetLayoutManager(
      std::make_unique<views::BoxLayout>(orientation, gfx::Insets(), spacing));
  return view;
}

template <typename T = views::MdTextButton>
std::unique_ptr<T> Button(views::Button::PressedCallback callback,
                          const std::u16string& text) {
  // Icons keep their explicit colors. Retinting them with the text color bakes
  // in the disabled color whenever colors update in an inactive Mac window.
  auto button = std::make_unique<T>(
      std::move(callback), text, views::style::CONTEXT_BUTTON_MD,
      /*use_text_color_for_icon=*/false);
  button->SetStyle(ui::ButtonStyle::kText);
  button->SetTextSubpixelRenderingEnabled(false);
  // Preserve the parent's material; this API is the available transparent fill.
  button->SetBgColorOverride(SK_ColorTRANSPARENT);
  button->SetEnabledTextColors(ui::kColorSysOnSurface);
  button->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  button->SetCornerRadius(10);
  button->SetCustomPadding(gfx::Insets::VH(6, 8));
  button->SetMinSize(gfx::Size(0, 32));
  button->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  button->SetElideBehavior(gfx::ELIDE_TAIL);
  return button;
}

// A 32 DIP square footer button. Without `icon` the button draws its own art.
template <typename T = views::MdTextButton>
std::unique_ptr<T> IconButton(views::Button::PressedCallback callback,
                              const gfx::VectorIcon* icon,
                              int icon_size = 20,
                              ui::ColorVariant color = ui::kColorSysOnSurface) {
  auto button = Button<T>(std::move(callback), u"");
  button->SetMinSize(gfx::Size(32, 32));
  button->SetMaxSize(gfx::Size(32, 32));
  button->SetPreferredSize(gfx::Size(32, 32));
  button->SetCustomPadding(gfx::Insets());
  button->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  button->SetImageCentered(true);
  button->SetCornerRadius(8);
  if (icon) {
    button->SetImageModel(
        views::Button::STATE_NORMAL,
        ui::ImageModel::FromVectorIcon(*icon, color, icon_size));
  }
  return button;
}

void AddStatus(views::View& parent, const std::u16string& text) {
  auto* label = parent.AddChildView(std::make_unique<views::Label>(text));
  label->SetSubpixelRenderingEnabled(false);
  label->SetMultiLine(true);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetEnabledColor(ui::kColorSysOnSurface);
}

// A storage failure in the URL pill's width and 10 DIP corners, on the
// toast's glass: a
// muted icon, a semibold title, an optional muted subtitle (as ToastSpec's)
// and an optional Retry in the toast's secondary glass button. Muted gray, as
// amber means a local page.
class StatusCard final : public views::View {
  METADATA_HEADER(StatusCard, views::View)

 public:
  StatusCard(const std::u16string& title,
             const std::u16string& subtitle,
             views::Button::PressedCallback retry,
             const std::u16string& retry_name) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        Orientation::kVertical, gfx::Insets::VH(10, 12), 8));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kStretch);
    auto* top = AddChildView(Box(Orientation::kHorizontal, 8));
    auto* top_layout = static_cast<views::BoxLayout*>(top->GetLayoutManager());
    top_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kStart);
    auto* icon = top->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kInfoIcon, ui::kColorSysOnSurfaceSubtle,
                                       16)));
    icon->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(1, 0, 0, 0));
    auto* text = top->AddChildView(Box(Orientation::kVertical, 2));
    top_layout->SetFlexForView(text, 1);
    auto* title_label =
        text->AddChildView(std::make_unique<views::Label>(title));
    title_label->SetFontList(title_label->font_list().DeriveWithWeight(
        gfx::Font::Weight::SEMIBOLD));
    title_label->SetEnabledColor(ui::kColorSysOnSurface);
    title_label->SetSubpixelRenderingEnabled(false);
    title_label->SetMultiLine(true);
    title_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    if (!subtitle.empty()) {
      auto* sub = text->AddChildView(std::make_unique<views::Label>(subtitle));
      sub->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
      sub->SetSubpixelRenderingEnabled(false);
      sub->SetMultiLine(true);
      sub->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    }
    if (retry) {
      retry_ = AddChildView(controls::MakeButton(
          std::move(retry), u"Retry", controls::Kind::kSecondary,
          controls::kRegular, /*dark=*/true));
      retry_->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
      retry_->GetViewAccessibility().SetName(retry_name);
    }
    GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
    GetViewAccessibility().SetName(subtitle.empty() ? title
                                                    : title + u" " + subtitle);
  }

  views::LabelButton* retry() { return retry_; }

  // The toast's glass, without its ambient glow, which is too loud here.
  void OnPaint(gfx::Canvas* canvas) override {
    PaintGlassSurface(
        canvas, gfx::RectF(GetLocalBounds()), 10,
        {.dark = IsDark(), .ambient_glow = false, .rim = true});
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    if (retry_) {
      controls::StyleButton(*retry_, controls::Kind::kSecondary,
                            controls::kRegular, IsDark());
    }
  }

 private:
  bool IsDark() const {
    return GetFills(GetColorProvider()).tile_ink == SK_ColorWHITE;
  }

  raw_ptr<views::LabelButton> retry_ = nullptr;
};

BEGIN_METADATA(StatusCard)
END_METADATA

// Faint placeholder rows with a highlight sweeping across them, drawn while
// the workspace loads. Reduced motion keeps them still.
class ShimmerRows final : public views::View,
                          public views::AnimationDelegateViews {
  METADATA_HEADER(ShimmerRows, views::View)

 public:
  ShimmerRows() : views::AnimationDelegateViews(this), sweep_(this) {
    sweep_.SetDuration(kSweep);
    GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
    GetViewAccessibility().SetName(u"Loading workspace");
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(0, kRowHeight);
  }

  void AddedToWidget() override {
    views::View::AddedToWidget();
    if (!gfx::Animation::PrefersReducedMotion()) {
      sweep_.Start();
    }
  }

  void RemovedFromWidget() override {
    sweep_.Stop();
    views::View::RemovedFromWidget();
  }

  void AnimationProgressed(const gfx::Animation* animation) override {
    SchedulePaint();
  }

  void AnimationEnded(const gfx::Animation* animation) override {
    if (GetWidget() && !gfx::Animation::PrefersReducedMotion()) {
      sweep_.Start();
    }
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const Fills fills = GetFills(GetColorProvider());
    cc::PaintFlags base;
    base.setAntiAlias(true);
    base.setColor(fills.tile);
    cc::PaintFlags shine;
    const bool sweeping = sweep_.is_animating();
    if (sweeping) {
      // A soft band, a third of the width, runs from off the left edge to
      // off the right one.
      const float w = width();
      const float x = -w / 3 + sweep_.GetCurrentValue() * (w + w / 3);
      const SkColor ink = SkColorSetA(
          fills.tile_ink, fills.tile_ink == SK_ColorWHITE ? 0x26 : 0x0C);
      const SkColor clear = SkColorSetA(fills.tile_ink, 0);
      const SkPoint points[2] = {{x, 0}, {x + w / 3, 0}};
      const SkColor4f colors[3] = {SkColor4f::FromColor(clear),
                                   SkColor4f::FromColor(ink),
                                   SkColor4f::FromColor(clear)};
      const SkScalar positions[3] = {0, 0.5f, 1};
      shine.setAntiAlias(true);
      shine.setShader(cc::PaintShader::MakeLinearGradient(
          points, colors, positions, 3, SkTileMode::kClamp));
    }
    // The sidebar shares the window with native tabs while loading, so only
    // the rows that fit are drawn.
    const int rows =
        std::clamp((height() + kGap) / (kRowHeight + kGap), 1, kRows);
    for (int i = 0; i < rows; ++i) {
      const gfx::RectF row(0, i * (kRowHeight + kGap), width(), kRowHeight);
      canvas->DrawRoundRect(row, 10, base);
      if (sweeping) {
        canvas->DrawRoundRect(row, 10, shine);
      }
    }
  }

 private:
  static constexpr int kRows = 5;
  static constexpr int kGap = 4;
  static constexpr base::TimeDelta kSweep = base::Milliseconds(1400);
  gfx::LinearAnimation sweep_;
};

BEGIN_METADATA(ShimmerRows)
END_METADATA

}  // namespace

// The current Space's title and rows. During a Space switch the old Space's
// rows ride one width beside them, outside their bounds, on their own layer.
class SpaceRows final : public views::View {
  METADATA_HEADER(SpaceRows, views::View)

 public:
  SpaceRows() {
    SetLayoutManager(std::make_unique<views::BoxLayout>(Orientation::kVertical,
                                                        gfx::Insets(), 4));
  }

  // `shift` is +1 to place `rows` on the right, -1 on the left.
  void SetOutgoing(std::unique_ptr<SpaceRows> rows, int shift) {
    TakeOutgoing();
    rows->SetProperty(views::kViewIgnoredByLayoutKey, true);
    rows->SetCanProcessEventsWithinSubtree(false);
    rows->GetViewAccessibility().SetIsIgnored(true);
    if (!rows->layer()) {
      rows->SetPaintToLayer();
      rows->layer()->SetFillsBoundsOpaquely(false);
    }
    rows->layer()->SetTransform(gfx::Transform());
    outgoing_shift_ = shift;
    outgoing_ = AddChildView(std::move(rows));
    InvalidateLayout();
  }

  std::unique_ptr<SpaceRows> TakeOutgoing() {
    if (!outgoing_) {
      return nullptr;
    }
    return RemoveChildViewT(std::exchange(outgoing_, nullptr).get());
  }

  void Layout(PassKey) override {
    LayoutSuperclass<views::View>(this);
    if (outgoing_) {
      outgoing_->SetBounds(outgoing_shift_ * width(), 0, width(),
                           outgoing_->GetHeightForWidth(width()));
    }
  }

 private:
  raw_ptr<SpaceRows> outgoing_ = nullptr;
  int outgoing_shift_ = 0;
};

BEGIN_METADATA(SpaceRows)
END_METADATA

// Arc's divider above Today is one device pixel thick, so it paints only
// the bottom pixel of its 1 DIP height.
class Hairline final : public views::Separator {
  METADATA_HEADER(Hairline, views::Separator)

 public:
  Hairline() { SetOrientation(Orientation::kHorizontal); }

  void OnPaint(gfx::Canvas* canvas) override {
    gfx::ScopedCanvas scoped_canvas(canvas);
    const float dsf = canvas->UndoDeviceScaleFactor();
    const gfx::Rect bounds = GetContentsBounds();
    const int x = std::ceil(bounds.x() * dsf);
    const int r = std::floor(bounds.right() * dsf);
    const int b = std::ceil(bounds.bottom() * dsf);
    canvas->FillRect(gfx::Rect(x, b - 1, std::max(1, r - x), 1),
                     GetFills(GetColorProvider()).space_dot);
  }
};

BEGIN_METADATA(Hairline)
END_METADATA

// Arc's divider between the Space title and Today, ending short of Clear at its
// right. It keeps the hairline's place: 6 DIP down a 14 DIP band.
class TodayDivider final : public views::View {
  METADATA_HEADER(TodayDivider, views::View)

 public:
  TodayDivider(std::unique_ptr<views::View> tidy,
               std::unique_ptr<views::View> clear) {
    line_ = AddChildView(std::make_unique<Hairline>());
    if (tidy) {
      tidy_ = AddChildView(std::move(tidy));
    }
    clear_ = AddChildView(std::move(clear));
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(0, kHeight);
  }

  void Layout(PassKey) override {
    const gfx::Size clear = clear_->GetPreferredSize();
    const int clear_height = std::min(clear.height(), height());
    clear_->SetBounds(width() - clear.width(), (height() - clear_height) / 2,
                      clear.width(), clear_height);
    int left_edge = clear_->x();
    if (tidy_) {
      const gfx::Size tidy = tidy_->GetPreferredSize();
      const int tidy_height = std::min(tidy.height(), height());
      const int tidy_x = std::max(0, clear_->x() - kGap - tidy.width());
      tidy_->SetBounds(tidy_x, (height() - tidy_height) / 2, tidy.width(),
                       tidy_height);
      left_edge = tidy_->x();
    }
    line_->SetBounds(0, kLineY, std::max(0, left_edge - kGap), 1);
  }

 private:
  static constexpr int kHeight = 14;
  static constexpr int kLineY = 6;
  static constexpr int kGap = 6;

  raw_ptr<Hairline> line_ = nullptr;
  raw_ptr<views::View> tidy_ = nullptr;
  raw_ptr<views::View> clear_ = nullptr;
};

BEGIN_METADATA(TodayDivider)
END_METADATA

struct SidebarView::RowsInputs {
  foundation::SidebarResult model;
  std::u16string status;
  StorageRetry retry = StorageRetry::kNone;
  std::vector<OtherSpaceEntry> other_spaces;
  std::vector<LittleArcEntry> little_arcs;
  size_t own_shortcut_offset = 0;
  size_t total_keyboard_spaces = 0;
  std::u16string control_client;
  // Live titles and favicons of `model`'s Favorites, Pins and Today tabs.
  std::vector<ItemPresentation> presentations;
};

SidebarView::SidebarView(Delegate& delegate)
    : views::AnimationDelegateViews(this),
      delegate_(delegate),
      footer_tooltip_(std::make_unique<FooterTooltip>()) {
  library_exit_.SetDuration(kLibraryExit);
  space_slide_.SetDuration(kSpaceSlide);
  SetPreferredSize(kSidebarSize);
  SetLayoutManager(std::make_unique<views::BoxLayout>(Orientation::kVertical,
                                                      kSidebarInsets, 8));
  GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  GetViewAccessibility().SetName(u"Workspace sidebar");
  set_context_menu_controller(this);
  row_drag_handler_ = std::make_unique<RowDragHandler>(base::BindRepeating(
      &SidebarView::OnRowDragEvent, base::Unretained(this)));
  AddPreTargetHandler(row_drag_handler_.get());
  FolderPopover::Delegate* popover_delegate = this;
  folder_popover_ = std::make_unique<FolderPopover>(this, popover_delegate);
  hover_preview_ = std::make_unique<SidebarPreviewPopover>();
  SetUnavailable(Unavailable::kLoading);
}

SidebarView::~SidebarView() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_factory_.InvalidateWeakPtrs();
  menu_runner_.reset();
  space_picker_widget_.reset();
  RemovePreTargetHandler(row_drag_handler_.get());
}

void SidebarView::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!GetWidget() || (menu_runner_ && menu_runner_->IsRunning())) {
    return;
  }
  hover_preview_->Close();
  CloseFolderPopover();
  menu_other_space_.reset();
  menu_little_arc_ = 0;
  if (source == this) {
    // Right-clicking empty space in the sidebar opens the current Space's
    // menu (including New Folder) instead of falling through to Chromium's
    // tab-strip menu.
    if (!current_space_id_ || library_ || private_window_) {
      return;
    }
    menu_item_id_ = 0;
    menu_folder_id_ = 0;
    menu_space_id_ = current_space_id_;
    menu_runner_.reset();
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    folder_menu_model_.reset();
    AddSpaceCommands(/*folder=*/true);
    RunMenu(point, source_type);
    return;
  }
  const auto target =
      std::ranges::find(focus_targets_, source, &FocusTarget::view);
  const auto agent = std::ranges::find(spaces_, true, &SpaceEntry::agent);
  if (target != focus_targets_.end() &&
      target->action == FocusAction::kSpaces) {
    // A footer Space icon offers the Space's own commands, after Stop while
    // a control client drives the agent Space.
    menu_item_id_ = 0;
    menu_folder_id_ = 0;
    menu_space_id_ = target->id;
    menu_runner_.reset();
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    folder_menu_model_.reset();
    if (agent != spaces_.end() && target->id == agent->id &&
        !control_client_.empty()) {
      menu_model_->AddItem(kStopControl, u"Stop " + control_client_);
      menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    }
    AddSpaceCommands(/*folder=*/false);
    RunMenu(point, source_type);
    return;
  }
  if (target != focus_targets_.end() &&
      target->action == FocusAction::kOtherSpace &&
      target->id < footer_other_spaces_.size()) {
    // Another Profile's Space offers the same commands, which switch to it
    // first. Exporting into a folder would cross Profiles, so it's left out.
    menu_item_id_ = 0;
    menu_folder_id_ = 0;
    menu_space_id_ = 0;
    const auto& entry = footer_other_spaces_[target->id];
    menu_other_space_ = std::make_pair(entry.profile_dir, entry.space_id);
    menu_runner_.reset();
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    folder_menu_model_.reset();
    export_space_menu_model_.reset();
    menu_model_->AddItem(kChangeIcon, u"Change Space Icon\u2026");
    menu_model_->AddItem(kRenameSpace, u"Rename Space\u2026");
    menu_model_->AddItem(kEditTheme, u"Edit Theme Color\u2026");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItem(kExportSpace, u"Export Space\u2026");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItem(kManageSpaces, u"Manage Spaces\u2026");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItemWithIcon(
        kDeleteSpace, u"Delete Space",
        ui::ImageModel::FromImageSkia(gfx::CreateVectorIcon(
            kTrashIcon, 16, SkColorSetRGB(0xFF, 0x5A, 0x5F))));
    RunMenu(point, source_type);
    return;
  }
  if (target != focus_targets_.end() &&
      target->action == FocusAction::kLittleArc) {
    // A Little Arc row offers moving its page into a Space, its URL and
    // closing it.
    const auto arc =
        std::ranges::find(little_arcs_, target->id, &LittleArcEntry::id);
    if (arc == little_arcs_.end()) {
      return;
    }
    menu_item_id_ = 0;
    menu_folder_id_ = 0;
    menu_space_id_ = 0;
    menu_little_arc_ = arc->id;
    menu_runner_.reset();
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    folder_menu_model_.reset();
    menu_model_->AddItem(kLittleArcOpenInSpace, u"Open in Current Space");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItem(kLittleArcCopyUrl, u"Copy URL");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItem(kLittleArcClose, u"Close Little Arc");
    RunMenu(point, source_type);
    return;
  }
  if (target != focus_targets_.end() &&
      (target->action == FocusAction::kRename ||
       target->action == FocusAction::kFolder)) {
    // The Space title and folder rows offer Arc's folder commands.
    menu_item_id_ = 0;
    menu_folder_id_ = target->action == FocusAction::kFolder ? target->id : 0;
    menu_space_id_ = current_space_id_;
    menu_runner_.reset();
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    folder_menu_model_.reset();
    if (menu_folder_id_) {
      menu_folder_ids_.clear();
      const auto self_it =
          std::ranges::find(folders_, menu_folder_id_, &FolderEntry::id);
      const uint32_t self_depth =
          self_it != folders_.end() ? self_it->depth : 0;
      const uint64_t self_parent =
          self_it != folders_.end() ? self_it->parent_id : 0;
      if (IsRssFolderId(menu_folder_id_)) {
        const SkColor icon_color =
            GetColorProvider()
                ? GetColorProvider()->GetColor(ui::kColorMenuItemForeground)
                : gfx::kPlaceholderColor;
        menu_model_->AddItemWithIcon(
            kMarkFolderRead, u"Mark All as Read",
            ui::ImageModel::FromImageSkia(
                gfx::CreateVectorIcon(kCheckCheckIcon, 16, icon_color)));
        menu_model_->SetEnabledAt(
            menu_model_->GetItemCount() - 1,
            unread_feed_folders_.contains(menu_folder_id_));
        menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
      }
      menu_model_->AddItem(kRenameFolder, u"Rename Folder\u2026");
      menu_model_->AddItem(kNewFolder, u"New Folder");
      menu_model_->SetEnabledAt(menu_model_->GetItemCount() - 1,
                                self_depth + 1 < kMaxFolderDepth);
      folder_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
      if (self_parent != 0) {
        folder_menu_model_->AddItem(kMoveFolderToTop, u"Top Level");
      }
      bool added_move_sep = false;
      for (const FolderEntry& candidate : folders_) {
        if (candidate.id == menu_folder_id_ || candidate.id == self_parent ||
            IsFolderDescendant(menu_folder_id_, candidate.id)) {
          continue;
        }
        if (self_parent != 0 && !added_move_sep) {
          folder_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
          added_move_sep = true;
        }
        folder_menu_model_->AddItem(
            kMoveFolderToFirst + static_cast<int>(menu_folder_ids_.size()),
            IndentedFolderLabel(candidate.depth, candidate.name));
        menu_folder_ids_.push_back(candidate.id);
      }
      if (folder_menu_model_->GetItemCount() > 0) {
        menu_model_->AddSubMenu(kMoveToFolder, u"Move to Folder",
                                folder_menu_model_.get());
      } else {
        folder_menu_model_.reset();
      }
      menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
      menu_model_->AddItemWithIcon(
          kDeleteFolder, u"Delete Folder\u2026",
          ui::ImageModel::FromImageSkia(gfx::CreateVectorIcon(
              kTrashIcon, 16, SkColorSetRGB(0xFF, 0x5A, 0x5F))));
    } else {
      AddSpaceCommands(/*folder=*/true);
    }
    RunMenu(point, source_type);
    return;
  }
  if (target != focus_targets_.end() &&
      target->action == FocusAction::kFeedEntry) {
    const auto entry = feed_entries_.find(target->id);
    if (entry == feed_entries_.end()) {
      return;
    }
    menu_item_id_ = 0;
    menu_folder_id_ = 0;
    menu_space_id_ = 0;
    menu_feed_entry_ = entry->second;
    menu_runner_.reset();
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    folder_menu_model_.reset();
    menu_model_->AddItem(kFeedEntryOpen, u"Open in New Tab");
    menu_model_->AddItem(kFeedEntryCopyLink, u"Copy Link");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItem(kFeedEntryToggleRead, menu_feed_entry_->entry.unread
                                                   ? u"Mark as Read"
                                                   : u"Mark as Unread");
    RunMenu(point, source_type);
    return;
  }
  if (target == focus_targets_.end() || !target->item_menu) {
    return;
  }
  menu_item_id_ = target->id;
  menu_folder_id_ = 0;
  menu_space_id_ = current_space_id_;
  menu_state_ = *target->item_menu;
  menu_runner_.reset();
  menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  folder_menu_model_.reset();
  edit_pin_menu_model_.reset();
  space_menu_model_.reset();
  menu_folder_ids_.clear();
  menu_space_ids_.clear();
  menu_space_profiles_.clear();
  menu_archive_below_ids_.clear();
  menu_targets_.clear();
  // A selected row's menu acts on the whole selection, as Arc's does.
  if (const rust::Vec<uint64_t> targets = foundation::row_selection_menu_targets(
          rust::Slice<const uint64_t>(selected_rows_.data(),
                                      selected_rows_.size()),
          target->id);
      targets.size() > 1) {
    menu_targets_.assign(targets.begin(), targets.end());
    BuildSelectionMenu();
    RunMenu(point, source_type);
    return;
  }
  // Arc's order: Copy Link first, page actions (Rename / Edit / Mute) next,
  // Split / Duplicate / Move to in the middle, and Archive / Close last.
  const bool is_today = !menu_state_.is_pin && !menu_state_.is_favorite;
  const bool is_bookmarklet =
      menu_state_.is_pin && menu_state_.url.starts_with(u"javascript:");
  // A feed row leads with its feed actions, the ones used most on it.
  const bool is_feed = !is_today && IsRssFolderId(menu_state_.folder);
  if (is_feed) {
    const SkColor icon_color =
        GetColorProvider()
            ? GetColorProvider()->GetColor(ui::kColorMenuItemForeground)
            : gfx::kPlaceholderColor;
    if (menu_state_.feed_open) {
      menu_model_->AddItem(kToggleFeedPosts, *menu_state_.feed_open
                                                 ? u"Hide Posts"
                                                 : u"Show Posts");
      menu_model_->AddItem(kOpenFeedReader, u"Open Reader");
      menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    }
    menu_model_->AddItemWithIcon(
        kMarkFeedRead, u"Mark as Read",
        ui::ImageModel::FromImageSkia(
            gfx::CreateVectorIcon(kCheckCheckIcon, 16, icon_color)));
    menu_model_->SetEnabledAt(menu_model_->GetItemCount() - 1,
                              unread_feed_items_.contains(menu_item_id_));
    menu_model_->AddItemWithIcon(
        kUnsubscribeFeed, u"Unsubscribe",
        ui::ImageModel::FromImageSkia(gfx::CreateVectorIcon(
            kTrashIcon, 16, SkColorSetRGB(0xFF, 0x5A, 0x5F))));
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  }
  if (!menu_state_.url.empty()) {
    menu_model_->AddItem(kCopyLink, u"Copy Link");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  }
  if (menu_state_.badge_mode) {
    menu_model_->AddCheckItem(kUnreadDot, u"Show Unread Dot");
    menu_model_->AddCheckItem(kUnreadCount, u"Show Unread Count");
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  }
  bool added_page_group = false;
  if (menu_state_.is_pin) {
    menu_model_->AddItem(kRenameItem, u"Rename\u2026");
    added_page_group = true;
  }
  // Arc's Edit Pinned Page goes back to the saved URL or saves the page
  // shown now in its place (BC-003). Both wait for the page to leave it.
  if ((menu_state_.is_pin || menu_state_.is_favorite) && !is_bookmarklet) {
    edit_pin_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    edit_pin_menu_model_->AddItem(kResetToSaved, u"Back to Pinned URL");
    edit_pin_menu_model_->AddItem(kReplaceSavedUrl,
                                  u"Replace Pinned URL with Current");
    for (size_t i = 0; i < edit_pin_menu_model_->GetItemCount(); ++i) {
      edit_pin_menu_model_->SetEnabledAt(i, menu_state_.navigated_away);
    }
    menu_model_->AddSubMenu(kEditPinnedPage, u"Edit Pinned Page",
                            edit_pin_menu_model_.get());
    added_page_group = true;
  }
  if (is_today || menu_state_.is_live) {
    menu_model_->AddItem(kToggleMute,
                         menu_state_.muted ? u"Unmute" : u"Mute");
    menu_model_->SetEnabledAt(
        menu_model_->GetItemCount() - 1,
        menu_state_.is_live && (menu_state_.audible || menu_state_.muted));
    added_page_group = true;
  }
  if (!is_bookmarklet) {
    menu_model_->AddItem(kBoostItem, u"Boost (Customize)");
    added_page_group = true;
  }
  if (!private_window_ && !current_space_agent_ && !is_bookmarklet &&
      GetWidget()) {
    if (auto* adapter = BrowserWorkspaceAdapter::ForWindow(
            GetWidget()->GetNativeWindow());
        adapter && adapter->CanShareTabsWithAgent()) {
      const bool shared = adapter->IsTabSharedWithAgent(menu_item_id_);
      const SkColor icon_color =
          shared ? SkColorSetRGB(0x63, 0x66, 0xF1)
                 : (GetColorProvider()
                        ? GetColorProvider()->GetColor(
                              ui::kColorMenuItemForeground)
                        : gfx::kPlaceholderColor);
      menu_model_->AddItemWithIcon(
          kToggleShareWithAgent,
          shared ? u"Stop Sharing with Agent" : u"Share with Agent",
          ui::ImageModel::FromImageSkia(
              gfx::CreateVectorIcon(kBotIcon, 16, icon_color)));
      added_page_group = true;
    }
  }
  if (added_page_group) {
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  }

  // Split, Duplicate, and Move to submenu (Pin / Favorites / Folders / Spaces).
  if (menu_state_.can_split && !is_bookmarklet) {
    menu_model_->AddItem(kOpenInSplitView, u"Open in Split View");
  }
  if (menu_state_.in_split) {
    menu_model_->AddItem(kSeparateSplit, u"Separate All Tabs");
  }
  if (!menu_state_.url.empty() && !is_bookmarklet) {
    menu_model_->AddItem(kDuplicate, u"Duplicate");
  }
  if (private_window_) {
    // Private tabs stay in Today: nothing to pin, favorite or file.
  } else if (menu_state_.is_favorite) {
    menu_model_->AddItem(kPin, u"Move to Space Pins");
  } else {
    const bool can_file = menu_state_.is_pin || !menu_state_.in_split;
    folder_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    if (!menu_state_.is_pin && can_file) {
      folder_menu_model_->AddItem(kPin, u"Pin to Space");
    }
    if (!is_bookmarklet) {
      folder_menu_model_->AddItem(kFavorite, menu_state_.is_pin
                                                 ? u"Move to Profile Favorites"
                                                 : u"Add to Profile Favorites");
    }
    if (can_file) {
      bool added_folder_sep = false;
      for (const FolderEntry& folder : folders_) {
        if (folder.id != menu_state_.folder) {
          if (!added_folder_sep) {
            folder_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
            added_folder_sep = true;
          }
          folder_menu_model_->AddItem(
              kMoveToFolderFirst + static_cast<int>(menu_folder_ids_.size()),
              IndentedFolderLabel(folder.depth, folder.name));
          menu_folder_ids_.push_back(folder.id);
        }
      }
      if (!added_folder_sep) {
        folder_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
        added_folder_sep = true;
      }
      folder_menu_model_->AddItem(kNewFolderWithItems, u"New Folder\u2026");
      if (menu_state_.folder) {
        folder_menu_model_->AddItem(kRemoveFromFolder, u"Remove from Folder");
      }
    }
    if (!menu_state_.in_split) {
      bool added_space_sep = false;
      for (const SpaceEntry& space : spaces_) {
        if (space.id == current_space_id_ || space.agent) {
          continue;
        }
        if (!added_space_sep) {
          folder_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
          added_space_sep = true;
        }
        folder_menu_model_->AddItem(
            kMoveToSpaceFirst + static_cast<int>(menu_space_ids_.size()),
            space.name);
        menu_space_ids_.push_back(space.id);
        menu_space_profiles_.emplace_back();
      }
      // Another Profile gets a copy of the page, so only a web page can go.
      const bool can_cross_profiles =
          IsTransferableProfileUrl(menu_state_.url);
      if (can_cross_profiles) {
        for (const OtherSpaceEntry& space : other_spaces_) {
          if (space.agent) {
            continue;
          }
          if (!added_space_sep) {
            folder_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
            added_space_sep = true;
          }
          folder_menu_model_->AddItem(
              kMoveToSpaceFirst + static_cast<int>(menu_space_ids_.size()),
              space.name + u" \u00B7 " + space.profile_name);
          menu_space_ids_.push_back(space.space_id);
          menu_space_profiles_.push_back(space.profile_dir);
        }
      }
    }
    menu_model_->AddSubMenu(kMoveTo, u"Move to", folder_menu_model_.get());
  }

  // A feed row that isn't live has nothing left for the last group.
  if (!is_feed || menu_state_.is_live) {
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  }
  if (is_today) {
    menu_model_->AddItem(kClose,
                         private_window_ ? u"Close Tab" : u"Archive Tab");
    const auto it = std::ranges::find(today_item_ids_, menu_item_id_);
    if (it != today_item_ids_.end() && std::next(it) != today_item_ids_.end()) {
      menu_archive_below_ids_.assign(std::next(it), today_item_ids_.end());
    }
    menu_model_->AddItem(kArchiveBelow, private_window_
                                            ? u"Close Tabs Below"
                                            : u"Archive Tabs Below");
    menu_model_->SetEnabledAt(menu_model_->GetItemCount() - 1,
                              !menu_archive_below_ids_.empty());
  } else {
    if (menu_state_.is_live) {
      menu_model_->AddItem(kClose, u"Close Live Page");
    }
    if (!is_feed) {
      menu_model_->AddItem(kUnsave, menu_state_.is_pin ? u"Unpin from Space"
                                                       : u"Remove Favorite");
    }
  }
  RunMenu(point, source_type);
}

void SidebarView::BuildSelectionMenu() {
  // Arc's order: Copy Links, Mute, then Split / Duplicate / Move to / folders,
  // and Archive last.
  const std::u16string count = base::NumberToString16(menu_targets_.size());
  menu_model_->AddItem(kCopyLinks, u"Copy Links");
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  const std::optional<bool> mutes = SelectionMutes(menu_targets_);
  menu_model_->AddItem(kToggleMute, mutes.value_or(true) ? u"Mute" : u"Unmute");
  menu_model_->SetEnabledAt(menu_model_->GetItemCount() - 1,
                            mutes.has_value());
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  // Two Today tabs outside any split can open side by side.
  const bool can_split =
      menu_targets_.size() == 2 &&
      std::ranges::all_of(menu_targets_, [this](uint64_t id) {
        const ItemMenuState* state = RowMenuState(id);
        return state && !state->is_pin && !state->is_favorite &&
               !state->in_split;
      });
  if (can_split) {
    menu_model_->AddItem(kOpenInSplitView, u"Open in Split View");
  }
  menu_model_->AddItem(kDuplicate, u"Duplicate");
  // Private tabs stay in Today: nothing to file or move.
  if (!private_window_) {
    space_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    for (const SpaceEntry& space : spaces_) {
      if (space.agent) {
        continue;
      }
      space_menu_model_->AddCheckItem(
          kMoveToSpaceFirst + static_cast<int>(menu_space_ids_.size()),
          space.name);
      menu_space_ids_.push_back(space.id);
      menu_space_profiles_.emplace_back();
    }
    // Another Profile gets copies of the pages, so every row must be one.
    const bool can_cross_profiles = std::ranges::all_of(
        menu_targets_, [this](uint64_t id) {
          const ItemMenuState* state = RowMenuState(id);
          return state && !state->is_favorite && !state->in_split &&
                 IsTransferableProfileUrl(state->url);
        });
    if (can_cross_profiles) {
      for (const OtherSpaceEntry& space : other_spaces_) {
        if (space.agent) {
          continue;
        }
        space_menu_model_->AddCheckItem(
            kMoveToSpaceFirst + static_cast<int>(menu_space_ids_.size()),
            space.name + u" \u00B7 " + space.profile_name);
        menu_space_ids_.push_back(space.space_id);
        menu_space_profiles_.push_back(space.profile_dir);
      }
    }
    menu_model_->AddSubMenu(kMoveTo, u"Move to", space_menu_model_.get());
    const bool can_file = std::ranges::all_of(menu_targets_, [this](uint64_t id) {
      const ItemMenuState* state = RowMenuState(id);
      return state &&
             (state->is_pin || (!state->is_favorite && !state->in_split));
    });
    if (can_file) {
      folder_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
      for (const FolderEntry& folder : folders_) {
        folder_menu_model_->AddItem(
            kMoveToFolderFirst + static_cast<int>(menu_folder_ids_.size()),
            IndentedFolderLabel(folder.depth, folder.name));
        menu_folder_ids_.push_back(folder.id);
      }
      if (!menu_folder_ids_.empty()) {
        menu_model_->AddSubMenu(kMoveToFolder, u"Move to Folder",
                                folder_menu_model_.get());
      }
      menu_model_->AddItem(kNewFolderWithItems,
                           u"New Folder with " + count + u" Items");
    }
    const bool can_remove_from_folder =
        std::ranges::all_of(menu_targets_,
                            [this](uint64_t id) {
                              const ItemMenuState* state = RowMenuState(id);
                              return state && state->is_pin;
                            }) &&
        std::ranges::any_of(menu_targets_, [this](uint64_t id) {
          const ItemMenuState* state = RowMenuState(id);
          return state && state->folder != 0;
        });
    if (can_remove_from_folder) {
      menu_model_->AddItem(kRemoveFromFolder, u"Remove from Folder");
    }
  }
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItem(kCloseSelected,
                       private_window_ ? u"Close Tabs" : u"Archive Tabs");
}

std::optional<bool> SidebarView::SelectionMutes(
    const std::vector<uint64_t>& ids) const {
  bool any = false;
  for (const uint64_t id : ids) {
    const ItemMenuState* state = RowMenuState(id);
    if (state && state->is_live && (state->audible || state->muted)) {
      any = true;
      if (!state->muted) {
        return true;
      }
    }
  }
  return any ? std::optional(false) : std::nullopt;
}

bool SidebarView::IsCommandIdChecked(int command_id) const {
  if (const int browser_command = BrowserCommandFor(command_id)) {
    return delegate_->IsBrowserCommandChecked(browser_command);
  }
  if (command_id == kUnreadDot)
    return menu_state_.badge_mode == UnreadBadgeMode::Dot;
  if (command_id == kUnreadCount)
    return menu_state_.badge_mode == UnreadBadgeMode::Count;
  // A selection's Move to checks the current Space.
  const size_t space = static_cast<size_t>(command_id - kMoveToSpaceFirst);
  return command_id >= kMoveToSpaceFirst &&
         command_id < kExportSpaceIntoFolderFirst &&
         space < menu_space_ids_.size() &&
         menu_space_profiles_.size() == menu_space_ids_.size() &&
         menu_space_profiles_[space].empty() &&
         menu_space_ids_[space] == current_space_id_;
}

bool SidebarView::Delegate::IsBrowserCommandChecked(int command_id) const {
  return false;
}

bool SidebarView::Delegate::IsBrowserCommandEnabled(int command_id) const {
  return false;
}

bool SidebarView::GetAcceleratorForCommandId(
    int command_id,
    ui::Accelerator* accelerator) const {
  const int browser_command = BrowserCommandFor(command_id);
  if (!browser_command) {
    return false;
  }
  const std::optional<ui::Accelerator> shortcut =
      GetEffectiveShortcutForCommand(browser_command);
  if (!shortcut) {
    return false;
  }
  *accelerator = *shortcut;
  return true;
}

void SidebarView::AddLayoutCommands() {
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItem(kCloseDuplicateTabs, u"Close Duplicate Tabs");
  menu_model_->SetEnabledAt(
      menu_model_->GetItemCount() - 1,
      delegate_->IsBrowserCommandEnabled(IDC_MYARC_CLOSE_DUPLICATE_TABS));
  menu_model_->AddItem(kCloseAllTodayTabs, u"Close All Today Tabs");
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  browser_layout_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  ui::SimpleMenuModel& layout = *browser_layout_menu_model_;
  layout.AddRadioItem(kSidebarOnLeft, u"Sidebar on Left", /*group_id=*/1);
  layout.AddRadioItem(kSidebarOnRight, u"Sidebar on Right", /*group_id=*/1);
  layout.AddSeparator(ui::NORMAL_SEPARATOR);
  layout.AddRadioItem(kAddressBarInSidebar, u"Address Bar in Sidebar",
                      /*group_id=*/2);
  layout.AddRadioItem(kAddressBarInToolbar, u"Address Bar in Toolbar",
                      /*group_id=*/2);
  layout.AddSeparator(ui::NORMAL_SEPARATOR);
  layout.AddItem(kHideSidebar, u"Hide Sidebar");
  menu_model_->AddSubMenu(kBrowserLayout, u"Browser Layout", &layout);
}

void SidebarView::AddSpaceCommands(bool folder) {
  // Arc's Space menu, in its order and words: the Space's look and name
  // first, export actions, Manage Spaces…, then removal behind a separator.
  // The Profile's last Space can go only when another Profile has a Space
  // for the window to show.
  export_space_menu_model_.reset();
  menu_export_space_ids_.clear();
  menu_model_->AddItem(kChangeIcon, u"Change Space Icon\u2026");
  menu_model_->AddItem(kRenameSpace, u"Rename Space\u2026");
  menu_model_->AddItem(kEditTheme, u"Edit Theme Color\u2026");
  if (folder) {
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItem(kNewFolder, u"New Folder");
    AddLayoutCommands();
  }
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItem(kExportSpace, u"Export Space\u2026");
  std::u16string source_name;
  for (const SpaceEntry& space : spaces_) {
    if (space.id == menu_space_id_) {
      source_name = space.name;
      break;
    }
  }
  export_space_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  for (const SpaceEntry& space : spaces_) {
    if (space.id == menu_space_id_) {
      continue;
    }
    export_space_menu_model_->AddItem(
        kExportSpaceIntoFolderFirst +
            static_cast<int>(menu_export_space_ids_.size()),
        space.name);
    menu_export_space_ids_.push_back(space.id);
  }
  if (!menu_export_space_ids_.empty()) {
    menu_model_->AddSubMenu(
        kExportSpaceIntoFolder,
        u"Export \u201C" + source_name + u"\u201D into Folder",
        export_space_menu_model_.get());
  }
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItem(kManageSpaces, u"Manage Spaces\u2026");
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItemWithIcon(
        kDeleteSpace, u"Delete Space",
        ui::ImageModel::FromImageSkia(gfx::CreateVectorIcon(
            kTrashIcon, 16, SkColorSetRGB(0xFF, 0x5A, 0x5F))));
  menu_model_->SetEnabledAt(
      menu_model_->GetItemCount() - 1,
      spaces_.size() > 1 || OtherProfilesHaveSpaces());
}

void SidebarView::RunMenu(const gfx::Point& point,
                          ui::mojom::MenuSourceType source_type) {
  menu_runner_ = std::make_unique<views::MenuRunner>(
      menu_model_.get(), views::MenuRunner::CONTEXT_MENU);
  // Use the stable widget, never the replaceable row or its button controller.
  // RunMenuAt can enter a native nested loop and even destroy this sidebar.
  menu_runner_->RunMenuAt(GetWidget(), nullptr, gfx::Rect(point, gfx::Size()),
                          views::MenuAnchorPosition::kTopLeft, source_type);
}

void SidebarView::OpenLibrary(LibrarySection section) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (library_exit_.is_animating()) {
    // Reopening while the Library leaves turns it back, keeping its section
    // state and scroll.
    library_exit_.Stop();
    if (library_) {
      delegate_->SetLibraryOpen(true);
      library_->SelectSection(section);
      InvalidateLayout();
      return;
    }
  }
  if (library_) {
    library_->SelectSection(section);
    return;
  }
  if (!current_space_id_) {
    return;
  }
  // Keyboard users keep focus; a click leaves no focus ring, as in Arc.
  const bool had_focus = std::ranges::any_of(
      focus_targets_,
      [](const FocusTarget& target) { return target.view->HasFocus(); });
  menu_item_id_ = 0;
  if (menu_runner_) {
    menu_runner_->Cancel();
  }
  if (library_spaces_dirty_ && rows_inputs_) {
    RebuildLibrarySpaces(rows_inputs_->model);
  }
  space_slide_.Stop();
  DropRows();
  // The Library sets its own width and edges, as Arc swaps out its sidebar.
  auto* layout = static_cast<views::BoxLayout*>(GetLayoutManager());
  layout->set_inside_border_insets(gfx::Insets());
  SetPreferredSize(std::nullopt);
  // The Library posts every close, so its handlers have unwound.
  library_ = AddChildView(std::make_unique<LibraryView>(
      *delegate_,
      base::BindRepeating(&SidebarView::CloseLibrary,
                          weak_factory_.GetWeakPtr()),
      section, footer_tooltip_->GetWeakPtr()));
  layout->SetFlexForView(library_, 1);
  library_->SetSpaces(library_spaces_, current_space_id_,
                      OtherProfilesHaveSpaces());
  delegate_->SetLibraryOpen(true);
  library_keyboard_ = had_focus;
  if (had_focus) {
    library_return_focus_.SetView(nullptr);
    library_->FocusSection();
    return;
  }
  // Esc reaches the Library only while focus is in the sidebar.
  library_return_focus_.SetView(
      GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr);
  library_->HoldFocus();
}

void SidebarView::DropRows() {
  row_drag_.reset();
  footer_profile_drag_.reset();
  footer_profile_groups_.clear();
  footer_drop_indicator_ = nullptr;
  autoscroll_timer_.Stop();
  rows_scroll_ = nullptr;
  deferred_model_.reset();
  drop_indicator_ = nullptr;
  drop_zones_.clear();
  focus_targets_.clear();
  unread_feed_items_.clear();
  unread_feed_folders_.clear();
  feed_entries_.clear();
  footer_targets_.clear();
  player_ = nullptr;
  footer_region_ = nullptr;
  footer_ = nullptr;
  downloads_stack_ = nullptr;
  create_menu_ = nullptr;
  create_button_ = nullptr;
  create_menu_open_ = false;
  spaces_scroll_ = nullptr;
  new_tab_ = nullptr;
  space_rows_ = nullptr;
  tiles_.clear();
  live_rows_.clear();
  selectable_rows_.clear();
  today_item_ids_.clear();
  create_panel_ = nullptr;
  RemoveAllChildViews();
}

void SidebarView::OpenCreateSpace(std::vector<ProfileChoice> profiles,
                                  ProfileChoice own_profile,
                                  bool profile_menu) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (create_panel_) {
    create_panel_->FocusName();
    return;
  }
  if (spaces_.empty()) {
    return;
  }
  const bool from_library = library_ || library_exit_.is_animating();
  const uint64_t space_id = current_space_id_;
  library_exit_.Stop();
  ResetLibrary();
  menu_item_id_ = 0;
  if (menu_runner_) {
    menu_runner_->Cancel();
  }
  space_slide_.Stop();
  // Arc keeps the Space footer under the panel.
  if (footer_ && !from_library) {
    focus_targets_ = footer_targets_;
    new_tab_ = nullptr;
    space_rows_ = nullptr;
    tiles_.clear();
    selectable_rows_.clear();
    // The rows go, so nothing may point at them: a click in the panel walks
    // the drop zones.
    row_drag_.reset();
    autoscroll_timer_.Stop();
    rows_scroll_ = nullptr;
    drop_indicator_ = nullptr;
    drop_zones_.clear();
    while (children().front() != footer_region_) {
      RemoveChildViewT(children().front());
    }
  } else {
    DropRows();
    current_space_id_ = space_id;
    BuildFooter(gfx::PointF(), /*space_changed=*/false);
    footer_targets_ = focus_targets_;
    UpdateFills();
  }
  player_->SetVisible(false);
  // SetModel rebuilds the rows from scratch once the panel closes.
  current_space_id_ = 0;
  // The panel posts its callbacks and this view owns it, so none outlives
  // this view, and the delegate outlives both.
  create_panel_ =
      AddChildViewAt(std::make_unique<CreateSpacePanel>(
                         std::move(profiles), std::move(own_profile),
                         base::BindRepeating(&SidebarView::SubmitCreateSpace,
                                             base::Unretained(this)),
                         profile_menu
                             ? base::BindRepeating(
                                   &Delegate::CreateProfile,
                                   base::Unretained(&*delegate_))
                             : CreateSpacePanel::CreateProfileCallback(),
                         base::BindRepeating(&SidebarView::CloseCreateSpace,
                                             base::Unretained(this))),
                     0);
  static_cast<views::BoxLayout*>(GetLayoutManager())
      ->SetFlexForView(create_panel_, 1);
  if (from_library) {
    // The parent narrows back to the rows' width; its model waits for the
    // panel to close.
    auto weak = weak_factory_.GetWeakPtr();
    delegate_->SetLibraryOpen(false);
    if (!weak || !create_panel_) {
      return;
    }
  }
  create_panel_->FocusName();
}

void SidebarView::SetOtherSpaces(std::vector<OtherSpaceEntry> spaces,
                                 size_t own_shortcut_offset,
                                 size_t total_keyboard_spaces) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  other_spaces_ = std::move(spaces);
  own_shortcut_offset_ = own_shortcut_offset;
  total_keyboard_spaces_ = total_keyboard_spaces;
}

void SidebarView::SetProfileDir(std::string profile_dir) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  own_profile_dir_ = std::move(profile_dir);
}

void SidebarView::SetLittleArcs(std::vector<LittleArcEntry> arcs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  little_arcs_ = std::move(arcs);
}

void SidebarView::SetCreateSpaceProfiles(std::vector<ProfileChoice> profiles,
                                         const std::string& selected_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (create_panel_) {
    create_panel_->SetProfiles(std::move(profiles), selected_id);
  }
}

std::u16string SidebarView::SubmitCreateSpace(
    const std::u16string& name,
    const SpaceIconChoice& icon,
    const std::optional<SpaceTheme>& theme,
    const std::string& profile_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto weak = weak_factory_.GetWeakPtr();
  std::u16string error =
      delegate_->CreateNamedSpace(name, icon, theme, profile_id);
  if (weak && error.empty()) {
    CloseCreateSpace();
  }
  return error;
}

void SidebarView::CloseCreateSpace() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!create_panel_) {
    return;
  }
  RemoveChildViewT(std::exchange(create_panel_, nullptr));
  if (player_) {
    player_->Update(player_state_);
  }
  current_space_id_ = 0;
  // Drops the panel's preview; Create's new Space arrives with SetModel.
  if (GetWidget()) {
    SetSidebarTheme(*GetWidget(), space_theme_, /*fade=*/true);
  }
  delegate_->CreateSpacePanelClosed();
}

void SidebarView::ResetLibrary() {
  if (!library_) {
    return;
  }
  views::View* library = std::exchange(library_, nullptr);
  RemoveChildViewT(library);
  static_cast<views::BoxLayout*>(GetLayoutManager())
      ->set_inside_border_insets(kSidebarInsets);
  SetPreferredSize(kSidebarSize);
  // SetModel rebuilds the rows from scratch.
  current_space_id_ = 0;
}

void SidebarView::CloseLibrary() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!library_ || library_exit_.is_animating()) {
    return;
  }
  // A hidden or zero-width sidebar has nothing to animate.
  if (gfx::Animation::PrefersReducedMotion() || !parent() || !IsDrawn() ||
      parent()->width() <= 0) {
    FinishCloseLibrary(LibraryHasFocus());
    return;
  }
  // The parent eases back to the rows' width while Layout slides the Library
  // out. SetModel keeps it until AnimationProgressed swaps in the rows.
  library_exit_.Start();
  delegate_->SetLibraryOpen(false);
}

bool SidebarView::LibraryHasFocus() {
  // Keyboard users land on the Library button; a click leaves no focus ring,
  // even after clicking into the Library's search field.
  const views::FocusManager* focus_manager = GetFocusManager();
  const views::View* focused =
      focus_manager ? focus_manager->GetFocusedView() : nullptr;
  return library_ && focused != library_ && library_->Contains(focused) &&
         (library_keyboard_ ||
          focus_manager->focus_change_reason() ==
              views::FocusManager::FocusChangeReason::kFocusTraversal);
}

void SidebarView::FinishCloseLibrary(bool had_focus) {
  // A click-opened Library holds focus only for Esc; hand it back.
  const bool return_focus =
      !had_focus && library_ && GetFocusManager() &&
      library_->Contains(GetFocusManager()->GetFocusedView());
  ResetLibrary();
  library_closed_ = true;
  auto weak = weak_factory_.GetWeakPtr();
  // After an animated close this repeats only to supply the rows' model.
  delegate_->SetLibraryOpen(false);
  if (!weak) {
    return;
  }
  if (return_focus && library_return_focus_.view()) {
    library_return_focus_.view()->RequestFocus();
  }
  library_return_focus_.SetView(nullptr);
  if (!had_focus) {
    return;
  }
  const auto button = std::ranges::find(focus_targets_, FocusAction::kLibrary,
                                        &FocusTarget::action);
  if (button != focus_targets_.end()) {
    button->view->RequestFocus();
  }
}

void SidebarView::RefreshLibraryDownloads() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (library_) {
    library_->RefreshDownloads();
  }
}

void SidebarView::RefreshLibraryBoosts() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (library_) {
    library_->RefreshBoosts();
  }
}

void SidebarView::RefreshLibraryMedia() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (library_) {
    library_->RefreshMedia();
  }
}

void SidebarView::SetCreateMenuOpen(bool open) {
  create_menu_open_ = open;
  if (!create_button_) {
    return;
  }
  create_button_->SetFooterTooltip(footer_tooltip_->GetWeakPtr(),
                                   {open              ? u"Close creation menu"
                                    : private_window_ ? u"New Private Tab"
                                                      : u"Create Space",
                                    {}});
  create_button_->SetOpen(open);
  if (open) {
    create_button_->GetViewAccessibility().SetIsExpanded();
  } else {
    create_button_->GetViewAccessibility().SetIsCollapsed();
  }
}

void SidebarView::ShowCreateMenu(const ui::Event& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!create_menu_ || !create_button_) {
    return;
  }
  if (create_menu_->is_open()) {
    create_menu_->Close();
    return;
  }
  menu_item_id_ = 0;
  if (menu_runner_) {
    menu_runner_->Cancel();
  }
  create_menu_->Open(*create_button_);
}

void SidebarView::ChooseCreateItem(int item) {
  // A choice can open a dialog or the palette and rebuild the footer, so it
  // runs after the menu's handlers return.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<SidebarView> sidebar, int item) {
                       if (!sidebar) {
                         return;
                       }
                       switch (static_cast<CreateMenu::Item>(item)) {
                         case CreateMenu::Item::kNewSpace:
                           sidebar->delegate_->CreateSpace();
                           return;
                         case CreateMenu::Item::kNewFolder:
                           sidebar->delegate_->CreateFolder();
                           return;
                         case CreateMenu::Item::kNewBoost:
                           sidebar->delegate_->NewBoost();
                           return;
                         case CreateMenu::Item::kNewTab:
                           sidebar->delegate_->NewTab();
                           return;
                         case CreateMenu::Item::kNewSplit:
                           sidebar->delegate_->NewSplit();
                           return;
                       }
                     },
                     weak_factory_.GetWeakPtr(), item));
}

void SidebarView::OpenCaptureItemMenu(int tries) {
  if (tiles_.empty() || tries <= 0) {
    return;
  }
  // A background app's native menu closes on the user's input elsewhere, so
  // reopen it until the capture has had its chance.
  if (!menu_runner_ || !menu_runner_->IsRunning()) {
    views::View* tile = tiles_.front().first;
    tile->ShowContextMenu(tile->GetBoundsInScreen().CenterPoint(),
                          ui::mojom::MenuSourceType::kMouse);
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&SidebarView::OpenCaptureItemMenu,
                     weak_factory_.GetWeakPtr(), tries - 1),
      base::Milliseconds(300));
}

void SidebarView::RunCaptureFolderPopover(uint64_t folder, int tries) {
  const auto zone =
      std::ranges::find_if(drop_zones_, [folder](const DropZone& zone) {
        return zone.is_folder_row && zone.folder == folder;
      });
  if (zone == drop_zones_.end()) {
    // The folder's row isn't there yet; look again.
    if (tries > 0) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&SidebarView::RunCaptureFolderPopover,
                         weak_factory_.GetWeakPtr(), folder, tries - 1),
          base::Milliseconds(200));
    }
    return;
  }
  LOG(WARNING) << "myarc-capture-folder-popover " << folder;
  capture_folder_popover_ = folder;
  folder_popover_->Open(folder, zone->view, /*focus_search=*/false);
}

void SidebarView::RunCapturePin(uint64_t item, std::string step, int tries) {
  if (tries <= 0) {
    return;
  }
  if (step == "reset" || step == "replace") {
    LOG(WARNING) << "myarc-capture-pin " << step << " " << item;
    if (step == "reset") {
      delegate_->ResetItem(item);
    } else {
      delegate_->ReplaceItemUrl(item);
    }
    return;
  }
  // Rows rebuild on title and load ticks, so keep the hover on.
  const auto target =
      std::ranges::find_if(focus_targets_, [item](const FocusTarget& target) {
        return target.action == FocusAction::kActivate && target.id == item;
      });
  if (target != focus_targets_.end()) {
    // As the pointer would: the tile itself, or the row around its button.
    const ui::MouseEvent enter(ui::EventType::kMouseEntered, gfx::Point(),
                               gfx::Point(), ui::EventTimeForNow(), 0, 0);
    target->view->OnMouseEntered(enter);
    if (auto* row = views::AsViewClass<ItemRow>(target->view->parent())) {
      row->OnMouseEntered(enter);
    }
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&SidebarView::RunCapturePin, weak_factory_.GetWeakPtr(),
                     item, std::move(step), tries - 1),
      base::Milliseconds(200));
}

void SidebarView::SetControlClient(std::u16string client,
                                   base::RepeatingClosure stop) {
  control_client_ = std::move(client);
  stop_control_ = std::move(stop);
}

void SidebarView::StopControl() {
  // Stopping redraws this view; run it once the press or menu unwinds.
  if (stop_control_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                             stop_control_);
  }
}

void SidebarView::RevokeSharedTab(uint64_t item_id) {
  // Revoking rebuilds the rows; run it after the badge press unwinds.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<SidebarView> sidebar, uint64_t id) {
            if (!sidebar || !sidebar->GetWidget()) {
              return;
            }
            if (auto* adapter = BrowserWorkspaceAdapter::ForWindow(
                    sidebar->GetWidget()->GetNativeWindow())) {
              adapter->SetTabSharedWithAgent(id, false);
            }
          },
          weak_factory_.GetWeakPtr(), item_id));
}

void SidebarView::ExecuteCommand(int command_id, int event_flags) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (command_id == kStopControl) {
    StopControl();
    return;
  }
  if (const int browser_command = BrowserCommandFor(command_id)) {
    menu_item_id_ = 0;
    menu_folder_id_ = 0;
    menu_space_id_ = 0;
    delegate_->RunBrowserCommand(browser_command);
    return;
  }
  if (command_id == kLittleArcOpenInSpace || command_id == kLittleArcCopyUrl ||
      command_id == kLittleArcClose) {
    const uint64_t id = std::exchange(menu_little_arc_, 0);
    const auto arc = std::ranges::find(little_arcs_, id, &LittleArcEntry::id);
    if (arc == little_arcs_.end()) {
      return;
    }
    if (command_id == kLittleArcOpenInSpace) {
      delegate_->PromoteLittleArc(id, arc->target_profile_dir);
    } else if (command_id == kLittleArcCopyUrl) {
      ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
          .WriteText(base::UTF8ToUTF16(
              std::string(foundation::clean_url_for_copy(arc->url.spec()))));
    } else {
      delegate_->CloseLittleArc(id);
    }
    return;
  }
  if (const auto other = std::exchange(menu_other_space_, std::nullopt)) {
    std::optional<SpaceCommand> command;
    switch (command_id) {
      case kChangeIcon:
        command = SpaceCommand::kChangeIcon;
        break;
      case kRenameSpace:
        command = SpaceCommand::kRename;
        break;
      case kEditTheme:
        command = SpaceCommand::kEditTheme;
        break;
      case kExportSpace:
        command = SpaceCommand::kExport;
        break;
      case kManageSpaces:
        command = SpaceCommand::kManageSpaces;
        break;
      case kDeleteSpace:
        command = SpaceCommand::kDelete;
        break;
    }
    if (command && std::ranges::any_of(footer_other_spaces_,
                                       [&other](const OtherSpaceEntry& entry) {
                                         return entry.profile_dir ==
                                                    other->first &&
                                                entry.space_id == other->second;
                                       })) {
      delegate_->RunSpaceCommandInProfile(other->first, other->second,
                                          *command);
    }
    return;
  }
  if (command_id >= kMoveFolderToFirst) {
    const uint64_t folder = std::exchange(menu_folder_id_, 0);
    menu_item_id_ = 0;
    const size_t idx = static_cast<size_t>(command_id - kMoveFolderToFirst);
    if (folder && idx < menu_folder_ids_.size()) {
      delegate_->MoveFolder(folder, menu_folder_ids_[idx], 0);
    }
    return;
  }
  if (command_id >= kExportSpaceIntoFolderFirst) {
    const uint64_t source = std::exchange(menu_space_id_, 0);
    const size_t space_index =
        static_cast<size_t>(command_id - kExportSpaceIntoFolderFirst);
    if (source && space_index < menu_export_space_ids_.size()) {
      delegate_->ExportSpaceIntoFolder(source,
                                       menu_export_space_ids_[space_index]);
    }
    return;
  }
  if (command_id == kRenameSpace || command_id == kDeleteSpace ||
      command_id == kEditTheme || command_id == kChangeIcon ||
      command_id == kExportSpace) {
    const uint64_t space = std::exchange(menu_space_id_, 0);
    if (!space) {
      return;
    }
    switch (command_id) {
      case kRenameSpace:
        delegate_->RenameSpace(space);
        return;
      case kDeleteSpace:
        delegate_->DeleteSpace(space);
        return;
      case kEditTheme:
        delegate_->EditSpaceTheme(space);
        return;
      case kChangeIcon:
        delegate_->ChangeSpaceIcon(space);
        return;
      case kExportSpace:
        delegate_->ExportSpace(space);
        return;
    }
    return;
  }
  if (command_id == kManageSpaces) {
    menu_space_id_ = 0;
    // Opening rebuilds the sidebar, so it runs after the menu's handlers.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<SidebarView> sidebar) {
                         if (sidebar && !sidebar->library_) {
                           sidebar->OpenLibrary();
                         }
                       },
                       weak_factory_.GetWeakPtr()));
    return;
  }
  if (command_id == kNewFolder) {
    const uint64_t parent = std::exchange(menu_folder_id_, 0);
    menu_item_id_ = 0;
    delegate_->CreateFolder(parent);
    return;
  }
  if (command_id == kMoveFolderToTop) {
    const uint64_t folder = std::exchange(menu_folder_id_, 0);
    menu_item_id_ = 0;
    if (folder) {
      delegate_->MoveFolder(folder, 0, 0);
    }
    return;
  }
  if (command_id == kMarkFolderRead) {
    const uint64_t folder = std::exchange(menu_folder_id_, 0);
    menu_item_id_ = 0;
    if (folder) {
      delegate_->MarkFeedFolderRead(folder);
    }
    return;
  }
  if (command_id == kRenameFolder || command_id == kDeleteFolder) {
    const uint64_t folder = std::exchange(menu_folder_id_, 0);
    if (!folder) {
      return;
    }
    if (command_id == kRenameFolder) {
      delegate_->RenameFolder(folder);
    } else {
      delegate_->DeleteFolder(folder);
    }
    return;
  }
  if (command_id == kCopyLink) {
    menu_item_id_ = 0;
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
        .WriteText(menu_state_.url);
    return;
  }
  if (command_id == kFeedEntryOpen || command_id == kFeedEntryCopyLink ||
      command_id == kFeedEntryToggleRead) {
    const std::optional<FeedEntryRef> post =
        std::exchange(menu_feed_entry_, std::nullopt);
    if (!post) {
      return;
    }
    if (command_id == kFeedEntryOpen) {
      delegate_->OpenFeedEntry(post->item_id, post->entry.id, post->entry.url);
    } else if (command_id == kFeedEntryCopyLink) {
      ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
          .WriteText(base::UTF8ToUTF16(post->entry.url.spec()));
    } else {
      delegate_->SetFeedEntryRead(post->item_id, post->entry.id,
                                  post->entry.unread);
    }
    return;
  }
  const uint64_t id = std::exchange(menu_item_id_, 0);
  if (!id) {
    return;
  }
  if (std::vector<uint64_t> targets = std::exchange(menu_targets_, {});
      !targets.empty()) {
    ExecuteSelectionCommand(command_id, std::move(targets));
    return;
  }
  // Each call can synchronously rebuild or destroy the view. Touch no members
  // after dispatch. Only the parent/Rust can validate and acknowledge success.
  switch (command_id) {
    case kUnreadDot:
    case kUnreadCount: {
      if (!GetWidget())
        return;
      if (auto* adapter = BrowserWorkspaceAdapter::ForWindow(
              GetWidget()->GetNativeWindow())) {
        const auto mode = command_id == kUnreadDot ? UnreadBadgeMode::Dot
                                                   : UnreadBadgeMode::Count;
        adapter->SetItemUnreadBadgeMode(
            id, menu_state_.badge_mode == mode ? UnreadBadgeMode::Off : mode);
      }
      return;
    }
    case kPin:
      delegate_->PinItem(id);
      return;
    case kFavorite:
      delegate_->FavoriteItem(id);
      return;
    case kUnsave:
      delegate_->UnsaveItem(id);
      return;
    case kUnsubscribeFeed:
      delegate_->UnsubscribeFeedItem(id);
      return;
    case kMarkFeedRead:
      delegate_->MarkFeedItemRead(id);
      return;
    case kToggleFeedPosts:
      delegate_->SetFeedOpen(id, !menu_state_.feed_open.value_or(false));
      return;
    case kOpenFeedReader:
      delegate_->ActivateItem(id);
      return;
    case kClose:
      delegate_->CloseLiveItem(id);
      return;
    case kRemoveFromFolder:
      delegate_->MovePinToFolder(id, 0);
      return;
    case kNewFolderWithItems:
      ClearRowSelection();
      delegate_->NewFolderWithItems({id});
      return;
    case kRenameItem:
      delegate_->RenameItem(id);
      return;
    case kToggleMute:
      delegate_->ToggleMuteItem(id);
      return;
    case kBoostItem:
      delegate_->BoostItem(id);
      return;
    case kToggleShareWithAgent: {
      if (!GetWidget()) {
        return;
      }
      if (auto* adapter = BrowserWorkspaceAdapter::ForWindow(
              GetWidget()->GetNativeWindow())) {
        adapter->ToggleTabSharedWithAgent(id);
      }
      return;
    }
    case kDuplicate:
      delegate_->DuplicateItem(id);
      return;
    case kArchiveBelow:
      if (std::vector<uint64_t> below =
              std::exchange(menu_archive_below_ids_, {});
          !below.empty()) {
        CloseRowsLater(std::move(below));
      }
      return;
    case kResetToSaved:
      delegate_->ResetItem(id);
      return;
    case kReplaceSavedUrl:
      delegate_->ReplaceItemUrl(id);
      return;
    case kOpenInSplitView:
      delegate_->OpenInSplitView(id);
      return;
    case kSeparateSplit:
      delegate_->SeparateSplit(id);
      return;
  }
  if (command_id >= kMoveToSpaceFirst) {
    const size_t space_index =
        static_cast<size_t>(command_id - kMoveToSpaceFirst);
    if (space_index < menu_space_ids_.size() &&
        menu_space_profiles_.size() == menu_space_ids_.size()) {
      delegate_->MoveItemToSpace(id, menu_space_profiles_[space_index],
                                 menu_space_ids_[space_index]);
    }
    return;
  }
  const size_t index = static_cast<size_t>(command_id - kMoveToFolderFirst);
  if (command_id >= kMoveToFolderFirst && index < menu_folder_ids_.size()) {
    delegate_->MovePinToFolder(id, menu_folder_ids_[index]);
  }
}

void SidebarView::ExecuteSelectionCommand(int command_id,
                                          std::vector<uint64_t> targets) {
  // Each call can rebuild the rows, so read every member first.
  const size_t folder = static_cast<size_t>(command_id - kMoveToFolderFirst);
  const size_t space = static_cast<size_t>(command_id - kMoveToSpaceFirst);
  if (command_id == kCopyLinks) {
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
        .WriteText(RowUrls(targets));
  } else if (command_id == kCloseSelected) {
    CloseRowsLater(std::move(targets));
  } else if (command_id == kNewFolderWithItems) {
    ClearRowSelection();
    delegate_->NewFolderWithItems(targets);
  } else if (command_id == kRemoveFromFolder) {
    std::vector<uint64_t> in_folder;
    for (const uint64_t id : targets) {
      if (const ItemMenuState* state = RowMenuState(id);
          state && state->folder != 0) {
        in_folder.push_back(id);
      }
    }
    if (!in_folder.empty()) {
      ClearRowSelection();
      delegate_->MoveItemsToFolder(in_folder, 0);
    }
  } else if (command_id == kOpenInSplitView && targets.size() == 2) {
    delegate_->CreateSplit(targets[0], targets[1]);
  } else if (command_id == kToggleMute || command_id == kDuplicate) {
    std::vector<uint64_t> ids;
    if (command_id == kDuplicate) {
      // Rows without a page have nothing to copy.
      for (const uint64_t id : targets) {
        if (const ItemMenuState* state = RowMenuState(id);
            state && !state->url.empty()) {
          ids.push_back(id);
        }
      }
    } else if (const std::optional<bool> mutes = SelectionMutes(targets)) {
      // Mute the playing rows, or unmute the muted ones.
      for (const uint64_t id : targets) {
        const ItemMenuState* state = RowMenuState(id);
        if (state && state->is_live && state->muted != *mutes &&
            (state->audible || state->muted)) {
          ids.push_back(id);
        }
      }
    }
    const base::WeakPtr<SidebarView> weak = weak_factory_.GetWeakPtr();
    for (const uint64_t id : ids) {
      if (!weak) {
        return;
      }
      if (command_id == kDuplicate) {
        delegate_->DuplicateItem(id);
      } else {
        delegate_->ToggleMuteItem(id);
      }
    }
  } else if (command_id >= kMoveToFolderFirst &&
             command_id < kMoveToSpaceFirst &&
             folder < menu_folder_ids_.size()) {
    const uint64_t folder_id = menu_folder_ids_[folder];
    ClearRowSelection();
    delegate_->MoveItemsToFolder(targets, folder_id);
  } else if (command_id >= kMoveToSpaceFirst &&
             command_id < kExportSpaceIntoFolderFirst &&
             space < menu_space_ids_.size() &&
             menu_space_profiles_.size() == menu_space_ids_.size() &&
             (!menu_space_profiles_[space].empty() ||
              menu_space_ids_[space] != current_space_id_)) {
    const uint64_t space_id = menu_space_ids_[space];
    const std::string profile_dir = menu_space_profiles_[space];
    ClearRowSelection();
    delegate_->MoveItemsToSpace(targets, profile_dir, space_id);
  }
}

bool SidebarView::OtherProfilesHaveSpaces() const {
  return std::ranges::any_of(other_spaces_, [](const OtherSpaceEntry& other) {
    return !other.agent;
  });
}

bool SidebarView::IsRssFolderId(uint64_t folder_id) const {
  if (!folder_id) {
    return false;
  }
  for (const FolderEntry& entry : folders_) {
    if (entry.id == folder_id) {
      return base::EqualsCaseInsensitiveASCII(entry.name, u"RSS") ||
             base::EqualsCaseInsensitiveASCII(entry.name, u"Feeds");
    }
  }
  return false;
}

bool SidebarView::IsFolderDescendant(uint64_t ancestor,
                                     uint64_t candidate) const {
  uint64_t cur = candidate;
  size_t guard = 0;
  while (cur && guard++ <= folders_.size()) {
    const auto it = std::ranges::find(folders_, cur, &FolderEntry::id);
    if (it == folders_.end()) {
      return false;
    }
    if (it->parent_id == ancestor) {
      return true;
    }
    cur = it->parent_id;
  }
  return false;
}

void SidebarView::OnSidebarSwipeEvent(ui::Event& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (private_window_ || library_ || create_panel_ ||
      (row_drag_ && row_drag_->lifted) ||
      (menu_runner_ && menu_runner_->IsRunning()) || space_picker_widget_) {
    swipe_state_.Reset();
    return;
  }
  // If the footer Space strip itself overflows horizontally and the pointer is
  // over it, let the strip scroll rather than hijacking the gesture.
  auto* target = static_cast<views::View*>(event.target());
  if (spaces_scroll_ && target && spaces_scroll_->Contains(target) &&
      spaces_scroll_->contents() &&
      spaces_scroll_->contents()->width() >
          spaces_scroll_->GetVisibleRect().width()) {
    return;
  }
  if (event.IsScrollEvent()) {
    const auto* scroll = event.AsScrollEvent();
    if (scroll->type() == ui::EventType::kScrollFlingStart ||
        scroll->type() == ui::EventType::kScrollFlingCancel) {
      swipe_state_.Reset();
      return;
    }
    if (scroll->type() != ui::EventType::kScroll) {
      return;
    }
    // Ignore momentum/inertial scroll so one flick never switches multiple
    // Spaces, while still consuming horizontal momentum to prevent jitter.
    if (scroll->momentum_phase() != ui::EventMomentumPhase::NONE) {
      if (swipe_state_.axis == SwipeAxis::kHorizontal) {
        event.SetHandled();
        event.StopPropagation();
      }
      if (scroll->momentum_phase() == ui::EventMomentumPhase::END) {
        swipe_state_.Reset();
      }
      return;
    }
    const auto phase = scroll->scroll_event_phase();
    if (phase == ui::ScrollEventPhase::kBegan) {
      swipe_state_.Reset();
    }
    const bool ended = phase == ui::ScrollEventPhase::kEnd;
    // A trackpad gesture comes in phases; a mouse wheel's scroll events don't,
    // and get the wheel's handling.
    ProcessHorizontalSwipe(
        event, scroll->x_offset(), scroll->y_offset(), scroll->time_stamp(),
        /*is_wheel=*/phase == ui::ScrollEventPhase::kNone);
    if (ended) {
      swipe_state_.Reset();
    }
    return;
  }
  if (event.IsMouseWheelEvent()) {
    const auto* wheel = event.AsMouseWheelEvent();
    ProcessHorizontalSwipe(event, static_cast<float>(wheel->x_offset()),
                           static_cast<float>(wheel->y_offset()),
                           wheel->time_stamp(), /*is_wheel=*/true);
  }
}

void SidebarView::ProcessHorizontalSwipe(ui::Event& event,
                                         float dx,
                                         float dy,
                                         base::TimeTicks timestamp,
                                         bool is_wheel) {
  constexpr base::TimeDelta kSwipeResetGap = base::Milliseconds(180);
  constexpr base::TimeDelta kWheelSwitchCooldown = base::Milliseconds(250);
  constexpr float kAxisLockDistance = 10.0f;
  constexpr float kHorizontalDominance = 1.5f;
  constexpr float kSwipeTriggerDistance = 48.0f;

  if (!swipe_state_.last_time.is_null() &&
      timestamp - swipe_state_.last_time > kSwipeResetGap) {
    swipe_state_.Reset();
  }
  swipe_state_.last_time = timestamp;

  // Chromium's deltas already follow the user's scrolling direction, so a
  // mouse-style one is flipped back: fingers right goes to the previous Space
  // whatever System Settings says, as swiping between desktops does. Read per
  // gesture, so changing the setting applies at once.
#if BUILDFLAG(IS_MAC)
  if (!is_wheel && !myarc::IsNaturalScrollEnabled()) {
    dx = -dx;
  }
#endif

  if (dx == 0.0f && dy == 0.0f) {
    return;
  }
  swipe_state_.dx += dx;
  swipe_state_.dy += dy;

  if (swipe_state_.axis == SwipeAxis::kNone) {
    const float ax = std::abs(swipe_state_.dx);
    const float ay = std::abs(swipe_state_.dy);
    if (ax + ay < kAxisLockDistance) {
      return;
    }
    swipe_state_.axis = ax >= ay * kHorizontalDominance ? SwipeAxis::kHorizontal
                                                        : SwipeAxis::kVertical;
  }
  if (swipe_state_.axis != SwipeAxis::kHorizontal) {
    return;
  }

  event.SetHandled();
  event.StopPropagation();
  if (swipe_state_.triggered ||
      std::abs(swipe_state_.dx) < kSwipeTriggerDistance) {
    return;
  }
  if (is_wheel && !last_swipe_switch_time_.is_null() &&
      timestamp - last_swipe_switch_time_ < kWheelSwitchCooldown) {
    return;
  }
  swipe_state_.triggered = true;
  last_swipe_switch_time_ = timestamp;
  // Swiping fingers left produces negative x_offset and advances to the next
  // Space (+1); swiping right goes back (-1).
  StepVisibleSpace(swipe_state_.dx < 0.0f ? 1 : -1);
}

void SidebarView::StepVisibleSpace(int delta) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (delta == 0 || private_window_) {
    return;
  }
  struct SpaceTarget {
    std::string profile_dir;
    uint64_t space_id = 0;
  };
  std::set<std::string_view> before;
  size_t counted = 0;
  for (const OtherSpaceEntry& other : other_spaces_) {
    if (!other.agent && counted++ < own_shortcut_offset_) {
      before.insert(other.profile_dir);
    }
  }
  std::vector<SpaceTarget> targets;
  int current_index = -1;
  for (const OtherSpaceEntry& other : other_spaces_) {
    if (!other.agent && before.contains(other.profile_dir)) {
      targets.push_back({other.profile_dir, other.space_id});
    }
  }
  for (const SpaceEntry& space : spaces_) {
    if (!space.agent) {
      if (space.id == current_space_id_) {
        current_index = static_cast<int>(targets.size());
      }
      targets.push_back({{}, space.id});
    }
  }
  for (const OtherSpaceEntry& other : other_spaces_) {
    if (!other.agent && !before.contains(other.profile_dir)) {
      targets.push_back({other.profile_dir, other.space_id});
    }
  }
  if (targets.size() <= 1) {
    return;
  }
  const int next_index =
      current_index < 0 ? (delta > 0 ? 0 : static_cast<int>(targets.size()) - 1)
                        : current_index + delta;
  if (next_index < 0 || next_index >= static_cast<int>(targets.size())) {
    return;
  }
  const SpaceTarget& target = targets[next_index];
  if (target.profile_dir.empty()) {
    delegate_->SelectSpace(target.space_id);
  } else {
    delegate_->SwitchToSpaceInProfile(
        target.profile_dir, target.space_id,
        next_index > current_index ? 1 : -1);
  }
}

void SidebarView::OnRowDragEvent(ui::Event& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (event.IsKeyEvent()) {
    // Esc drops a lifted row or footer Profile back where it was, or else
    // ends a selection.
    if (event.type() == ui::EventType::kKeyPressed &&
        event.AsKeyEvent()->key_code() == ui::VKEY_ESCAPE) {
      if (footer_profile_drag_) {
        if (footer_profile_drag_->lifted) {
          event.StopPropagation();
        }
        EndFooterProfileDrag(/*commit=*/false, gfx::Point());
      } else if (row_drag_ && row_drag_->lifted) {
        event.StopPropagation();
        EndRowDrag(/*commit=*/false);
      } else if (ClearRowSelection()) {
        event.StopPropagation();
      }
    }
    return;
  }
  if (event.IsScrollEvent() || event.IsMouseWheelEvent()) {
    OnSidebarSwipeEvent(event);
    return;
  }
  if (!event.IsMouseEvent()) {
    return;
  }
  auto* target = static_cast<views::View*>(event.target());
  const ui::MouseEvent& mouse = *event.AsMouseEvent();
  gfx::Point point = mouse.location();
  views::View::ConvertPointToTarget(target, this, &point);
  switch (mouse.type()) {
    case ui::EventType::kMousePressed:
      if (footer_profile_drag_ && footer_profile_drag_->lifted) {
        EndFooterProfileDrag(/*commit=*/false, point);
        return;
      }
      footer_profile_drag_.reset();
      ShowFooterProfileDrop(std::nullopt);
      if (row_drag_ && row_drag_->lifted) {
        EndRowDrag(/*commit=*/false);
        return;
      }
      row_drag_.reset();
      if (!mouse.IsOnlyLeftMouseButton()) {
        return;
      }
      // Drag a Favorite, Pin, Today tab or folder.
      for (const DropZone& zone : drop_zones_) {
        const views::View* handle = zone.handle ? zone.handle : zone.view;
        if ((zone.item || zone.is_folder_row) && handle->Contains(target)) {
          row_drag_ = RowDrag{
              .item = zone.item ? zone.item : zone.folder,
              .split = zone.split_right != 0,
              .favorite = zone.favorite,
              .is_folder = zone.is_folder_row && !zone.item,
              .today = zone.kind == foundation::DropTargetKind::Today &&
                       zone.item && !zone.split_right,
              .source = zone.view,
              .press = point};
          break;
        }
      }
      if (!row_drag_) {
        StartFooterProfileDrag(point, target);
      }
      return;
    case ui::EventType::kMouseDragged:
      if (footer_profile_drag_) {
        FooterProfileDrag& drag = *footer_profile_drag_;
        if (!drag.lifted) {
          if (!views::View::ExceededDragThreshold(point - drag.press)) {
            return;
          }
          drag.lifted = true;
          if (auto* button = views::AsViewClass<FooterButton>(drag.button.get())) {
            button->SetState(views::Button::STATE_NORMAL);
          }
          if (footer_tooltip_) {
            footer_tooltip_->Hide();
          }
          views::View& source = *drag.group;
          source.SetPaintToLayer();
          source.layer()->SetFillsBoundsOpaquely(false);
          source.layer()->SetOpacity(kLiftedOpacity);
        }
        event.StopPropagation();
        UpdateFooterProfileDrop(point);
        return;
      }
      if (!row_drag_) {
        return;
      }
      if (!row_drag_->lifted) {
        if (!views::View::ExceededDragThreshold(point - row_drag_->press)) {
          return;
        }
        row_drag_->lifted = true;
        if (!row_drag_->is_folder && selected_rows_.size() > 1) {
          // Both panes are selectable, but a Today split moves as one row.
          std::map<uint64_t, uint64_t> split_rows;
          for (const auto& zone : drop_zones_) {
            if (zone.split_right) {
              split_rows[zone.item] = zone.item;
              split_rows[zone.split_right] = zone.item;
            }
          }
          std::vector<uint64_t> group;
          bool has_split = false;
          for (uint64_t id : selected_rows_) {
            if (auto it = split_rows.find(id); it != split_rows.end()) {
              id = it->second;
              has_split = true;
            }
            if (group.empty() || group.back() != id) {
              group.push_back(id);
            }
          }
          if (std::ranges::contains(group, row_drag_->item)) {
            row_drag_->group = std::move(group);
            row_drag_->split = has_split;
            row_drag_->today = false;
          }
        }
        ShowEmptyFavoriteTarget(!row_drag_->is_folder && !row_drag_->split);
        CloseFolderPopover();
        // The press won't end in a click, so the button lets go of it.
        if (auto* button = views::Button::AsButton(target)) {
          button->SetState(views::Button::STATE_NORMAL);
        }
        views::View& source = *row_drag_->source;
        source.SetPaintToLayer();
        source.layer()->SetFillsBoundsOpaquely(false);
        source.layer()->SetOpacity(kLiftedOpacity);
      }
      event.StopPropagation();
      row_drag_->point = point;
      ShowDrop(DropAt(point));
      if (row_drag_->today) {
        // Past the sidebar's edge the page shows where the tab would split.
        std::optional<gfx::Point> screen;
        if (point.x() >= width()) {
          screen = point;
          views::View::ConvertPointToScreen(this, &*screen);
        }
        if (screen || row_drag_->page_side >= 0) {
          row_drag_->page_side =
              delegate_->ShowPageSplitDrop(row_drag_->item, screen);
        }
      }
      if (!autoscroll_timer_.IsRunning()) {
        autoscroll_timer_.Start(FROM_HERE, base::Milliseconds(30), this,
                                &SidebarView::AutoscrollRowDrag);
      }
      return;
    case ui::EventType::kMouseReleased:
      if (footer_profile_drag_) {
        if (!footer_profile_drag_->lifted) {
          footer_profile_drag_.reset();
          return;
        }
        event.StopPropagation();
        EndFooterProfileDrag(/*commit=*/true, point);
        return;
      }
      if (!row_drag_) {
        return;
      }
      if (!row_drag_->lifted) {
        row_drag_.reset();
        return;
      }
      event.StopPropagation();
      ShowDrop(DropAt(point));
      EndRowDrag(/*commit=*/true);
      return;
    default:
      return;
  }
}

std::optional<SidebarView::Drop> SidebarView::DropAt(
    const gfx::Point& point) const {
  if (point.x() < 0 || point.x() >= width()) {
    return std::nullopt;
  }
  for (const DropZone& zone : drop_zones_) {
    const gfx::Rect bounds = views::View::ConvertRectToTarget(
        zone.view, this, zone.view->GetLocalBounds());
    if (!bounds.Contains(point)) {
      continue;
    }
    // Folder drags reorder among siblings, nest inside another folder, or
    // promote to top-level when dropped on the Space title.
    if (row_drag_ && row_drag_->is_folder) {
      const uint64_t dragged = row_drag_->item;
      if (zone.kind == foundation::DropTargetKind::Pins && !zone.item &&
          !zone.tile) {
        return Drop{.kind = foundation::DropTargetKind::Folder,
                    .folder = 0,
                    .before = 0,
                    .mark = gfx::Rect(bounds.x(), bounds.bottom() - kDropLine / 2,
                                      bounds.width(), kDropLine),
                    .outline = false};
      }
      if (!zone.is_folder_row || zone.folder == dragged ||
          IsFolderDescendant(dragged, zone.folder)) {
        return std::nullopt;
      }
      const int rel_y = point.y() - bounds.y();
      const int quarter = std::max(4, bounds.height() / 4);
      if (rel_y < quarter) {
        return Drop{.kind = foundation::DropTargetKind::Folder,
                    .folder = zone.parent_folder,
                    .before = zone.folder,
                    .mark = gfx::Rect(bounds.x(), bounds.y() - kDropLine / 2,
                                      bounds.width(), kDropLine),
                    .outline = false};
      }
      if (rel_y >= bounds.height() - quarter) {
        return Drop{.kind = foundation::DropTargetKind::Folder,
                    .folder = zone.parent_folder,
                    .before = zone.next_folder,
                    .mark = gfx::Rect(bounds.x(), bounds.bottom() - kDropLine / 2,
                                      bounds.width(), kDropLine),
                    .outline = false};
      }
      return Drop{.kind = foundation::DropTargetKind::Folder,
                  .folder = zone.folder,
                  .before = 0,
                  .mark = bounds,
                  .outline = true};
    }
    // A split's row moves within Today only, until a split can be pinned.
    if (row_drag_ && row_drag_->split &&
        (zone.kind != foundation::DropTargetKind::Today || zone.favorite)) {
      return std::nullopt;
    }
    // A Favorite moves among the Favorites only; Move to Space Pins in its
    // menu takes it out.
    if (row_drag_ && row_drag_->favorite && !zone.favorite) {
      return std::nullopt;
    }
    Drop drop = {
        .kind = zone.kind, .folder = zone.folder, .favorite = zone.favorite};
    drop.index = zone.index;
    if (!zone.item) {
      drop.before = zone.next;
      if (zone.favorite || zone.kind == foundation::DropTargetKind::Folder) {
        drop.mark = bounds;
        drop.outline = true;
      } else {
        const int y = bounds.bottom();
        drop.mark =
            gfx::Rect(bounds.x(), y - kDropLine / 2, bounds.width(), kDropLine);
      }
      return drop;
    }
    // An unsplit Today tab over the middle half of another splits with it;
    // the top and bottom quarters still reorder.
    if (row_drag_ && row_drag_->today &&
        zone.kind == foundation::DropTargetKind::Today && !zone.split_right &&
        zone.item != row_drag_->item) {
      const int rel_y = point.y() - bounds.y();
      const int quarter = std::max(4, bounds.height() / 4);
      if (rel_y >= quarter && rel_y < bounds.height() - quarter) {
        drop.split_with = zone.item;
        drop.mark = bounds;
        drop.outline = true;
        return drop;
      }
    }
    const bool before_row = zone.tile ? point.x() < bounds.CenterPoint().x()
                                      : point.y() < bounds.CenterPoint().y();
    drop.before = before_row ? zone.item : zone.next;
    if (!before_row) {
      ++drop.index;
    }
    if (zone.tile) {
      // In the middle of the 8 DIP gap beside the tile.
      const int x = before_row ? bounds.x() - 4 : bounds.right() + 4;
      drop.mark =
          gfx::Rect(x - kDropLine / 2, bounds.y(), kDropLine, bounds.height());
    } else {
      const int y = before_row ? bounds.y() : bounds.bottom();
      drop.mark =
          gfx::Rect(bounds.x(), y - kDropLine / 2, bounds.width(), kDropLine);
    }
    return drop;
  }
  // Gaps between rows keep the last drop, so the line doesn't flicker.
  return row_drag_ ? row_drag_->drop : std::nullopt;
}

bool SidebarView::GetDropFormats(
    int* formats,
    std::set<ui::ClipboardFormatType>* format_types) {
  *formats = ui::OSExchangeData::URL;
  return true;
}

bool SidebarView::CanDrop(const ui::OSExchangeData& data) {
  if (private_window_ || current_space_agent_ || library_ || create_panel_) {
    return false;
  }
  const std::vector<ui::ClipboardUrlInfo> urls =
      data.GetURLs(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES);
  if (urls.empty()) {
    return false;
  }
  const GURL& url = urls.front().url;
  return url.is_valid() &&
         (url.SchemeIsHTTPOrHTTPS() || url.SchemeIs(url::kJavaScriptScheme));
}

std::optional<SidebarView::Drop> SidebarView::UrlDropAt(
    const gfx::Point& point) const {
  if (point.x() < 0 || point.x() >= width()) {
    return std::nullopt;
  }
  for (const DropZone& zone : drop_zones_) {
    const gfx::Rect bounds = views::View::ConvertRectToTarget(
        zone.view, this, zone.view->GetLocalBounds());
    if (!bounds.Contains(point)) {
      continue;
    }
    if (zone.favorite || zone.kind == foundation::DropTargetKind::Today) {
      return std::nullopt;
    }
    if (zone.kind == foundation::DropTargetKind::Folder &&
        IsRssFolderId(zone.folder)) {
      return std::nullopt;
    }
    Drop drop = {.kind = zone.kind, .folder = zone.folder};
    if (!zone.item) {
      drop.before = zone.next;
      if (zone.kind == foundation::DropTargetKind::Folder) {
        drop.mark = bounds;
        drop.outline = true;
      } else {
        const int y = bounds.bottom();
        drop.mark =
            gfx::Rect(bounds.x(), y - kDropLine / 2, bounds.width(), kDropLine);
      }
      return drop;
    }
    const bool before_row = zone.tile ? point.x() < bounds.CenterPoint().x()
                                      : point.y() < bounds.CenterPoint().y();
    drop.before = before_row ? zone.item : zone.next;
    if (zone.tile) {
      const int x = before_row ? bounds.x() - 4 : bounds.right() + 4;
      drop.mark =
          gfx::Rect(x - kDropLine / 2, bounds.y(), kDropLine, bounds.height());
    } else {
      const int y = before_row ? bounds.y() : bounds.bottom();
      drop.mark =
          gfx::Rect(bounds.x(), y - kDropLine / 2, bounds.width(), kDropLine);
    }
    return drop;
  }
  return url_drop_;
}

int SidebarView::OnDragUpdated(const ui::DropTargetEvent& event) {
  if (private_window_ || current_space_agent_ || library_ || create_panel_) {
    url_drop_.reset();
    ShowDrop(std::nullopt);
    return ui::DragDropTypes::DRAG_NONE;
  }
  url_drop_ = UrlDropAt(event.location());
  ShowDrop(url_drop_);
  return url_drop_ ? ui::DragDropTypes::DRAG_COPY
                   : ui::DragDropTypes::DRAG_NONE;
}

void SidebarView::OnDragExited() {
  url_drop_.reset();
  ShowDrop(std::nullopt);
}

views::View::DropCallback SidebarView::GetDropCallback(
    const ui::DropTargetEvent& event) {
  std::optional<Drop> drop = url_drop_;
  url_drop_.reset();
  ShowDrop(std::nullopt);
  if (!drop) {
    return base::NullCallback();
  }
  return base::BindOnce(&SidebarView::PerformUrlDrop,
                        weak_factory_.GetWeakPtr(), *drop);
}

void SidebarView::PerformUrlDrop(
    Drop drop,
    const ui::DropTargetEvent& event,
    ui::mojom::DragOperation& output_drag_op,
    std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner) {
  const std::vector<ui::ClipboardUrlInfo> urls =
      event.data().GetURLs(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES);
  if (urls.empty()) {
    output_drag_op = ui::mojom::DragOperation::kNone;
    return;
  }
  const auto& first = urls.front();
  const bool ok = delegate_->DropUrl(first.url, first.title, drop.kind,
                                     drop.folder, drop.before);
  output_drag_op = ok ? ui::mojom::DragOperation::kCopy
                      : ui::mojom::DragOperation::kNone;
}

void SidebarView::ShowDrop(const std::optional<Drop>& drop) {
  if (row_drag_) {
    row_drag_->drop = drop;
  }
  if (!drop) {
    if (drop_indicator_) {
      RemoveChildViewT(drop_indicator_.ExtractAsDangling());
    }
    return;
  }
  if (!drop_indicator_) {
    drop_indicator_ = AddChildView(std::make_unique<DropIndicator>());
  }
  static_cast<DropIndicator*>(drop_indicator_.get())
      ->Show(drop->mark, drop->outline);
}

void SidebarView::ShowEmptyFavoriteTarget(bool visible) {
  if (!drop_zones_.empty() && drop_zones_.front().favorite &&
      !drop_zones_.front().item) {
    drop_zones_.front().view->SetVisible(visible);
  }
}

void SidebarView::StartFooterProfileDrag(const gfx::Point& point,
                                         views::View* target) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  footer_profile_drag_.reset();
  if (!target || own_profile_dir_.empty()) {
    return;
  }
  std::string profile_dir;
  raw_ptr<views::View> button;
  for (const FocusTarget& focus : footer_targets_) {
    if (!focus.view || !focus.view->Contains(target)) {
      continue;
    }
    if (focus.action == FocusAction::kSpaces) {
      const auto space =
          std::ranges::find(footer_spaces_, focus.id, &SpaceEntry::id);
      if (space != footer_spaces_.end() && !space->agent) {
        profile_dir = own_profile_dir_;
        button = focus.view;
      }
    } else if (focus.action == FocusAction::kOtherSpace &&
               focus.id < footer_other_spaces_.size()) {
      const OtherSpaceEntry& other = footer_other_spaces_[focus.id];
      if (!other.agent) {
        profile_dir = other.profile_dir;
        button = focus.view;
      }
    }
    if (!profile_dir.empty()) {
      break;
    }
  }
  if (profile_dir.empty()) {
    return;
  }
  for (const FooterProfileGroup& group : footer_profile_groups_) {
    if (group.profile_dir == profile_dir && group.view) {
      footer_profile_drag_ = FooterProfileDrag{.profile_dir = profile_dir,
                                               .group = group.view,
                                               .button = button,
                                               .press = point};
      return;
    }
  }
}

std::string SidebarView::FooterProfileDropAt(
    const gfx::Point& point,
    const std::string& dragged) const {
  for (const FooterProfileGroup& group : footer_profile_groups_) {
    if (!group.view || group.profile_dir == dragged) {
      continue;
    }
    const gfx::Rect bounds = views::View::ConvertRectToTarget(
        group.view, this, group.view->GetLocalBounds());
    if (point.x() < bounds.CenterPoint().x()) {
      return group.profile_dir;
    }
  }
  return {};
}

void SidebarView::ShowFooterProfileDrop(const std::optional<gfx::Rect>& mark) {
  if (!mark) {
    if (footer_drop_indicator_) {
      RemoveChildViewT(footer_drop_indicator_.ExtractAsDangling());
    }
    return;
  }
  if (!footer_drop_indicator_) {
    footer_drop_indicator_ = AddChildView(std::make_unique<DropIndicator>());
  }
  static_cast<DropIndicator*>(footer_drop_indicator_.get())
      ->Show(*mark, /*outline=*/false);
}

void SidebarView::UpdateFooterProfileDrop(const gfx::Point& point) {
  if (!footer_profile_drag_ || !footer_profile_drag_->lifted) {
    ShowFooterProfileDrop(std::nullopt);
    return;
  }
  const std::string& dragged = footer_profile_drag_->profile_dir;
  const std::string before = FooterProfileDropAt(point, dragged);
  const FooterProfileGroup* target = nullptr;
  if (!before.empty()) {
    for (const FooterProfileGroup& group : footer_profile_groups_) {
      if (group.profile_dir == before) {
        target = &group;
        break;
      }
    }
  } else {
    for (auto it = footer_profile_groups_.rbegin();
         it != footer_profile_groups_.rend(); ++it) {
      if (it->view && it->profile_dir != dragged) {
        target = &*it;
        break;
      }
    }
  }
  if (!target || !target->view) {
    ShowFooterProfileDrop(std::nullopt);
    return;
  }
  const gfx::Rect bounds = views::View::ConvertRectToTarget(
      target->view, this, target->view->GetLocalBounds());
  const int x = before.empty() ? bounds.right() + kGroupGap / 2
                               : bounds.x() - kGroupGap / 2;
  ShowFooterProfileDrop(gfx::Rect(x - 1, bounds.y(), 2, bounds.height()));
}

void SidebarView::EndFooterProfileDrag(bool commit, const gfx::Point& point) {
  if (!footer_profile_drag_) {
    return;
  }
  const FooterProfileDrag drag =
      std::exchange(footer_profile_drag_, std::nullopt).value();
  ShowFooterProfileDrop(std::nullopt);
  if (drag.lifted) {
    if (drag.group && drag.group->layer()) {
      drag.group->DestroyLayer();
    }
    if (footer_tooltip_) {
      footer_tooltip_->Hide();
    }
  }
  std::unique_ptr<foundation::SidebarResult> deferred =
      std::move(deferred_model_);
  if (commit && drag.lifted) {
    const std::string before = FooterProfileDropAt(point, drag.profile_dir);
    auto weak = weak_factory_.GetWeakPtr();
    delegate_->ReorderProfile(drag.profile_dir, before);
    if (!weak) {
      return;
    }
  }
  if (deferred) {
    SetModel(*deferred, deferred_status_, deferred_retry_);
  }
}

void SidebarView::EndRowDrag(bool commit) {
  if (!row_drag_) {
    return;
  }
  const RowDrag drag = std::exchange(row_drag_, std::nullopt).value();
  ShowEmptyFavoriteTarget(false);
  autoscroll_timer_.Stop();
  ShowDrop(std::nullopt);
  if (drag.page_side >= 0) {
    delegate_->ShowPageSplitDrop(drag.item, std::nullopt);
  }
  if (drag.lifted && drag.source->layer()) {
    drag.source->DestroyLayer();
  }
  std::unique_ptr<foundation::SidebarResult> deferred =
      std::move(deferred_model_);
  if (commit && drag.lifted && (drag.drop || drag.page_side >= 0)) {
    // The drop's own model replaces any that arrived mid-drag. Dropping can
    // rebuild or delete this view.
    auto weak = weak_factory_.GetWeakPtr();
    bool dropped = false;
    if (drag.page_side >= 0) {
      dropped = delegate_->DropOnPageSplit(drag.item, drag.page_side);
    } else if (drag.drop->split_with) {
      dropped = delegate_->CreateSplit(drag.drop->split_with, drag.item);
    } else if (drag.is_folder) {
      dropped = delegate_->MoveFolder(drag.item, drag.drop->folder,
                                      drag.drop->before);
    } else if (!drag.group.empty()) {
      auto placement = foundation::PlacementKind::Pin;
      if (drag.drop->favorite) {
        placement = foundation::PlacementKind::Favorite;
      } else if (drag.drop->kind == foundation::DropTargetKind::Today) {
        placement = foundation::PlacementKind::Temporary;
      }
      dropped = delegate_->DropItems(drag.group, placement, drag.drop->folder,
                                     drag.drop->index);
      if (weak && dropped) {
        ClearRowSelection();
      }
    } else if (drag.drop->favorite) {
      dropped = delegate_->DropFavorite(drag.item, drag.drop->before);
    } else {
      dropped = delegate_->DropItem(drag.item, drag.drop->kind,
                                    drag.drop->folder, drag.drop->before);
    }
    if (!weak || dropped) {
      return;
    }
  }
  if (deferred) {
    SetModel(*deferred, deferred_status_, deferred_retry_);
  }
}

void SidebarView::AutoscrollRowDrag() {
  if (!row_drag_ || !row_drag_->lifted || !rows_scroll_) {
    autoscroll_timer_.Stop();
    return;
  }
  const gfx::Rect rows = views::View::ConvertRectToTarget(
      rows_scroll_, this, rows_scroll_->GetLocalBounds());
  const int step = foundation::drag_autoscroll_step(
      row_drag_->point.y() - rows.y(), rows.height());
  if (!step) {
    return;
  }
  const float before = rows_scroll_->CurrentOffset().y();
  rows_scroll_->ScrollByOffset(gfx::PointF(0, step));
  if (rows_scroll_->CurrentOffset().y() != before) {
    // The rows moved under a still pointer, so the drop moves too.
    ShowDrop(DropAt(row_drag_->point));
  }
}

void SidebarView::RunCaptureDrag(uint64_t item,
                                 uint64_t folder,
                                 uint64_t row,
                                 bool hold,
                                 bool edge,
                                 bool middle,
                                 int page_side) {
  const bool page = page_side >= 0;
  const auto source = std::ranges::find(drop_zones_, item, &DropZone::item);
  // The edge drag aims at the source itself, then moves to the rows' edge.
  const auto target = std::ranges::find_if(
      drop_zones_, [folder, row, edge, page, item](const DropZone& zone) {
        return edge || page ? zone.item == item
               : row ? zone.item == row
                     : zone.kind == foundation::DropTargetKind::Folder &&
                           zone.folder == folder && !zone.item;
      });
  if (!GetWidget() || source == drop_zones_.end() ||
      target == drop_zones_.end() || (edge && !rows_scroll_)) {
    LOG(ERROR) << "Capture drag found no row " << item << ", folder "
               << folder << " or target row " << row;
    return;
  }
  gfx::Point from = source->view->GetLocalBounds().CenterPoint();
  views::View::ConvertPointToWidget(source->view, &from);
  // A row target takes the drop above it, a folder in its middle.
  const gfx::Rect target_bounds = target->view->GetLocalBounds();
  gfx::Point to = target_bounds.CenterPoint();
  if (row && !middle) {
    // Before a row lands in its top half, before a tile in its left half.
    if (target->tile) {
      to.set_x(target_bounds.x() + target_bounds.width() / 4);
    } else {
      to.set_y(target_bounds.y() + target_bounds.height() / 4);
    }
  }
  views::View::ConvertPointToWidget(target->view, &to);
  if (edge) {
    gfx::Point bottom(rows_scroll_->width() / 2, rows_scroll_->height() - 4);
    views::View::ConvertPointToWidget(rows_scroll_, &bottom);
    to = bottom;
  }
  if (page) {
    // A quarter of the page in from its left or right edge.
    gfx::Point edge_point(width(), height() / 2);
    views::View::ConvertPointToWidget(this, &edge_point);
    const int page_width = GetWidget()->GetRootView()->width() - edge_point.x();
    to = gfx::Point(edge_point.x() + page_width * (page_side ? 3 : 1) / 4,
                    edge_point.y());
  }
  // Through the root view, as the window would send them, but without the
  // pointer, so the capture never takes focus or moves the mouse.
  views::View* root = GetWidget()->GetRootView();
  auto weak = weak_factory_.GetWeakPtr();
  const auto event = [](ui::EventType type, const gfx::Point& at) {
    return ui::MouseEvent(type, at, at, ui::EventTimeForNow(),
                          ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  };
  root->OnMousePressed(event(ui::EventType::kMousePressed, from));
  constexpr int kSteps = 8;
  for (int step = 1; step <= kSteps && weak; ++step) {
    const gfx::Point at(from.x() + (to.x() - from.x()) * step / kSteps,
                        from.y() + (to.y() - from.y()) * step / kSteps);
    root->OnMouseDragged(event(ui::EventType::kMouseDragged, at));
  }
  if (weak && !hold) {
    root->OnMouseReleased(event(ui::EventType::kMouseReleased, to));
  }
}

void SidebarView::TrackFocus(views::View* view,
                             FocusAction action,
                             uint64_t id,
                             std::optional<ItemMenuState> item_menu) {
  focus_targets_.push_back({action, id, view, item_menu});
  // Rows and tiles fill the rows' scroll view edge to edge, and its viewport
  // clips a ring drawn outside them, as the default ring is. Drawn just
  // inside instead, the whole ring shows.
  if (views::FocusRing* ring = views::FocusRing::Get(view)) {
    ring->SetHaloInset(0);
  }
  if (item_menu) {
    view->set_context_menu_controller(this);
    view->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
  }
}

SidebarView::ItemPresentation SidebarView::Present(
    const foundation::ItemRecord& item) const {
  if (active_presentations_) {
    if (const auto it = active_presentations_->find(item.id);
        it != active_presentations_->end()) {
      return *it->second;
    }
  }
  ItemPresentation presentation = delegate_->GetItemPresentation(item);
  if ((item.placement == foundation::PlacementKind::Favorite ||
       item.placement == foundation::PlacementKind::Pin) &&
      !presentation.current_url.is_empty()) {
    const auto live =
        foundation::parse_title_badge(base::UTF16ToUTF8(presentation.title));
    if (live.count || live.dot) {
      cached_badge_titles_[item.id] = presentation.title;
      presentation.favorite_title = presentation.title;
    } else if (presentation.navigated_away) {
      if (const auto it = cached_badge_titles_.find(item.id);
          it != cached_badge_titles_.end()) {
        presentation.favorite_title = it->second;
      }
    } else {
      cached_badge_titles_.erase(item.id);
      presentation.favorite_title = presentation.title;
    }
  }
  if (item.placement == foundation::PlacementKind::Favorite && GetWidget()) {
    if (auto* adapter = BrowserWorkspaceAdapter::ForWindow(
            GetWidget()->GetNativeWindow())) {
      const GURL saved_url(std::string(item.canonical_url));
      const bool viewing =
          adapter->WindowActive() &&
          (adapter->IsViewingUrlOrigin(presentation.current_url) ||
           adapter->IsViewingUrlOrigin(saved_url));
      presentation.has_notification =
          !viewing &&
          (adapter->HasUnreadNotification(presentation.current_url) ||
           adapter->HasUnreadNotification(saved_url));
      presentation.dom_unread_count = adapter->DomUnreadCount(item.id);
    }
  }
  if (!private_window_ && GetWidget()) {
    if (auto* adapter = BrowserWorkspaceAdapter::ForWindow(
            GetWidget()->GetNativeWindow())) {
      presentation.shared_with_agent = adapter->IsTabSharedWithAgent(item.id);
    }
  }
  // A Pin that left its saved page reads "saved / current", as Arc's slash
  // shows (BC-003): its name or stored title, then the live page's title.
  if (presentation.navigated_away) {
    std::u16string saved =
        base::UTF8ToUTF16(std::string(item.name.empty() ? item.title
                                                         : item.name));
    if (saved.empty()) {
      saved =
          base::UTF8ToUTF16(std::string(foundation::url_label(item.canonical_url)));
    }
    presentation.title = saved + u" / " + presentation.title;
    return presentation;
  }
  // The user's name for a Pin wins over its page's title, live or stored, as
  // in Arc, until it is cleared.
  if (!item.name.empty()) {
    presentation.title = base::UTF8ToUTF16(std::string(item.name));
  }
  // Dormant saved rows show the last title their page had, as Arc does, and
  // fall back to a short label of the saved URL until a page has loaded once.
  if (presentation.title.empty() && !item.title.empty()) {
    presentation.title = base::UTF8ToUTF16(std::string(item.title));
  }
  if (presentation.title.empty()) {
    presentation.title =
        item.has_url ? base::UTF8ToUTF16(std::string(
                           foundation::url_label(item.canonical_url)))
                     : u"Untitled tab";
  }
  return presentation;
}

std::unique_ptr<views::View> SidebarView::MakeItem(
    const foundation::ItemRecord& item,
    bool tile,
    bool selected,
    uint64_t folder,
    bool in_split) {
  ItemPresentation presentation = Present(item);
  constexpr std::u16string_view kLoadingSuffix = u" (loading)";
  const bool is_loading = presentation.title.ends_with(kLoadingSuffix);
  if (is_loading) {
    presentation.title.resize(presentation.title.size() -
                              kLoadingSuffix.size());
  }
  const auto foreground = ui::kColorSysOnSurface;
  // Arc's back control (BC-003): on a Pin or Favorite that left its saved
  // page, the icon turns into a back arrow on hover, and a click on it goes
  // back. A tile shows it while selected; a row's icon always offers it.
  const bool saved = item.placement != foundation::PlacementKind::Temporary;
  const bool back = saved && presentation.navigated_away && (!tile || selected);
  auto activate_callback = base::BindRepeating(
      [](base::WeakPtr<SidebarView> sidebar, uint64_t id, bool back, bool tile,
         const ui::Event& event) {
        if (sidebar) {
          sidebar->ClickItem(id, back, tile, event);
        }
      },
      weak_factory_.GetWeakPtr(), item.id, back, tile);
  std::unique_ptr<views::MdTextButton> activate =
      tile ? Button<ItemTile>(std::move(activate_callback), {})
           : Button(std::move(activate_callback), presentation.title);
  const bool is_bookmarklet =
      item.placement == foundation::PlacementKind::Pin && item.has_url &&
      std::string_view(item.canonical_url.data(), item.canonical_url.size())
          .starts_with("javascript:");
  if (presentation.icon.IsEmpty()) {
    presentation.icon = ui::ImageModel::FromVectorIcon(
        is_bookmarklet ? vector_icons::kCodeIcon : vector_icons::kGlobeIcon,
        foreground, tile ? 20 : 16);
  } else {
    presentation.icon = EnsureFaviconContrast(presentation.icon, space_theme_);
  }
  activate->SetImageModel(views::Button::STATE_NORMAL, presentation.icon);
  const ui::ImageModel back_icon =
      back ? ui::ImageModel::FromVectorIcon(kArrowLeftIcon, foreground,
                                            presentation.icon.Size().width())
           : ui::ImageModel();
  if (tile && back) {
    static_cast<ItemTile*>(activate.get())
        ->SetBackImage(presentation.icon, back_icon);
  }
  activate->SetImageLabelSpacing(8);
  activate->SetTooltipText(
      back ? presentation.title + (tile ? u"\nClick to go back to the pinned page"
                                        : u"\nClick the icon to go back to "
                                          u"the pinned page")
           : presentation.title);
  const bool show_shared_badge =
      presentation.shared_with_agent && !current_space_agent_;
  auto revoke_shared_callback = base::BindRepeating(
      [](base::WeakPtr<SidebarView> sidebar, uint64_t id) {
        if (sidebar) {
          sidebar->RevokeSharedTab(id);
        }
      },
      weak_factory_.GetWeakPtr(), item.id);
  if (tile) {
    auto* button = static_cast<ItemTile*>(activate.get());
    button->SetPreview(hover_preview_.get(), item.id);
    button->SetTitleAndBadge(presentation, item.unread_badge_mode);
    if (show_shared_badge) {
      button->SetSharedWithAgent(std::move(revoke_shared_callback));
    }
  } else {
    activate->GetViewAccessibility().SetName(presentation.title);
  }
  activate->GetViewAccessibility().SetDescription(
      is_bookmarklet ? u"Bookmarklet"
      : saved && presentation.navigated_away
          ? u"Away from its pinned page. Edit Pinned Page in its menu goes "
            u"back."
      : presentation.is_live ? u"Open tab"
                             : u"Saved site");
  const bool speaker = presentation.is_live &&
                       (presentation.audible || presentation.muted);
  if (speaker) {
    activate->GetViewAccessibility().SetDescription(
        presentation.muted ? u"Muted tab" : u"Playing audio");
    if (tile) {
      static_cast<ItemTile*>(activate.get())->SetSpeaker(presentation.muted);
    }
  }
  activate->GetViewAccessibility().SetIsSelected(selected);
  activate->SetEnabledTextColors(foreground);
  if (tile) {
    // The tile paints its own hover wash.
    views::InkDrop::Get(activate.get())
        ->SetMode(views::InkDropHost::InkDropMode::OFF);
    tiles_.emplace_back(activate.get(), selected);
    if (!in_split) {
      live_rows_[item.id] = {.tile = activate.get()};
    }
  }
  const bool selectable = item.placement != foundation::PlacementKind::Favorite;
  const std::u16string menu_url =
      !presentation.current_url.is_empty()
          ? base::UTF8ToUTF16(presentation.current_url.spec())
          : (item.has_url ? base::UTF8ToUTF16(std::string(item.canonical_url))
                          : std::u16string());
  const ItemMenuState menu_state = {
      item.placement == foundation::PlacementKind::Pin,
      item.placement == foundation::PlacementKind::Favorite,
      presentation.is_live,
      menu_url,
      folder,
      item.placement == foundation::PlacementKind::Temporary &&
          presentation.is_live && !in_split,
      in_split,
      saved && presentation.navigated_away,
      presentation.audible,
      presentation.muted,
      tile ? std::optional(item.unread_badge_mode) : std::nullopt,
      presentation.feed_open};
  TrackFocus(activate.get(), FocusAction::kActivate, item.id, menu_state);
  if (tile) {
    activate->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    activate->SetImageCentered(true);
    activate->SetMinSize(gfx::Size(0, kTileHeight));
    activate->SetPreferredSize(gfx::Size(0, kTileHeight));
    return activate;
  }
  activate->SetMinSize(gfx::Size(0, kRowHeight));
  AlignRowContents(*activate, presentation.icon.Size().width());

  // Today tabs close even while dormant. Pins only close their live page.
  const auto add_row = [this, &item, &presentation, selectable, in_split,
                        folder, speaker](std::unique_ptr<ItemRow> row) {
    if (item.placement == foundation::PlacementKind::Pin &&
        SidebarPreviewPopover::Supports(presentation.current_url)) {
      row->SetPreview(*hover_preview_, item.id);
    }
    if (speaker) {
      row->SetSpeaker(presentation.muted);
    }
    if (!in_split) {
      live_rows_[item.id] = {.row = row.get(),
                             .is_rss_folder = IsRssFolderId(folder)};
    }
    if (selectable) {
      row->SetMarked(std::ranges::contains(selected_rows_, item.id));
      selectable_rows_.emplace_back(item.id, row.get());
    }
    return row;
  };
  std::unique_ptr<myarc::LocalPageChip> port_chip;
  if (!in_split) {
    const GURL row_url =
        !presentation.current_url.is_empty()
            ? presentation.current_url
            : (item.has_url ? GURL(std::string(item.canonical_url)) : GURL());
    if (!row_url.is_empty()) {
      auto chip = std::make_unique<myarc::LocalPageChip>(
          myarc::LocalPageChip::Style::kSidebarTab);
      if (chip->Update(row_url)) {
        port_chip = std::move(chip);
      }
    }
  }
  const auto make_loading_throbber = []() {
    auto throbber = std::make_unique<views::Throbber>(14);
    throbber->Start();
    return throbber;
  };
  std::unique_ptr<views::View> shared_badge =
      show_shared_badge
          ? std::make_unique<SharedAgentBadge>(std::move(revoke_shared_callback))
          : nullptr;
  if (IsRssFolderId(folder)) {
    std::unique_ptr<views::View> badge;
    if (is_loading) {
      badge = make_loading_throbber();
    } else if (presentation.unread_count > 0) {
      unread_feed_items_.insert(item.id);
      badge = std::make_unique<UnreadBadge>(presentation.unread_count);
      activate->GetViewAccessibility().SetName(
          presentation.title + u", " +
          base::NumberToString16(presentation.unread_count) + u" unread");
    }
    auto unsub = IconButton(
        base::BindRepeating(&Delegate::UnsubscribeFeedItem,
                            base::Unretained(&delegate_.get()), item.id),
        &kTrashIcon, 14, SkColorSetRGB(0xFF, 0x5A, 0x5F));
    views::InstallRoundRectHighlightPathGenerator(unsub.get(), gfx::Insets(4),
                                                  6);
    const std::u16string unsub_name = u"Unsubscribe: " + presentation.title;
    unsub->SetTooltipText(unsub_name);
    unsub->GetViewAccessibility().SetName(unsub_name);
    TrackFocus(unsub.get(), FocusAction::kClose, item.id, menu_state);
    auto row = std::make_unique<ItemRow>(
        std::move(activate), std::move(unsub), selected, back_icon,
        std::move(port_chip), std::move(badge), std::move(shared_badge));
    // A split's two panes leave no room for the arrow; its menu has Show
    // Posts.
    if (presentation.feed_open && !in_split) {
      const bool open = *presentation.feed_open;
      // Posted, since the change rebuilds the rows under the pressed button.
      auto toggle = IconButton(
          base::BindRepeating(
              [](base::WeakPtr<SidebarView> sidebar, uint64_t id, bool open) {
                base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                    FROM_HERE,
                    base::BindOnce(
                        [](base::WeakPtr<SidebarView> sidebar, uint64_t id,
                           bool open) {
                          if (sidebar) {
                            sidebar->delegate_->SetFeedOpen(id, open);
                          }
                        },
                        sidebar, id, open));
              },
              weak_factory_.GetWeakPtr(), item.id, !open),
          open ? &kChevronDownIcon : &kChevronRightIcon, kChevronSize);
      views::InstallRoundRectHighlightPathGenerator(toggle.get(),
                                                    gfx::Insets(4), 6);
      const std::u16string toggle_name =
          (open ? u"Hide posts: " : u"Show posts: ") + presentation.title;
      toggle->SetTooltipText(toggle_name);
      toggle->GetViewAccessibility().SetName(toggle_name);
      if (open) {
        toggle->GetViewAccessibility().SetIsExpanded();
      } else {
        toggle->GetViewAccessibility().SetIsCollapsed();
      }
      TrackFocus(toggle.get(), FocusAction::kFeedToggle, item.id, menu_state);
      row->SetDisclosure(std::move(toggle));
    }
    return add_row(std::move(row));
  }
  if (item.placement != foundation::PlacementKind::Temporary &&
      !presentation.is_live) {
    return add_row(std::make_unique<ItemRow>(
        std::move(activate), nullptr, selected, back_icon, std::move(port_chip),
        nullptr, std::move(shared_badge)));
  }
  auto close = IconButton(
      base::BindRepeating(&Delegate::CloseLiveItem,
                          base::Unretained(&delegate_.get()), item.id),
      &vector_icons::kCloseIcon);
  views::InstallRoundRectHighlightPathGenerator(close.get(), gfx::Insets(4), 6);
  const std::u16string close_name =
      (presentation.is_live ? u"Close live page: " : u"Close tab: ") +
      presentation.title;
  close->SetTooltipText(close_name);
  close->GetViewAccessibility().SetName(close_name);
  TrackFocus(close.get(), FocusAction::kClose, item.id, menu_state);
  return add_row(std::make_unique<ItemRow>(
      std::move(activate), std::move(close), selected, back_icon,
      std::move(port_chip), is_loading ? make_loading_throbber() : nullptr,
      std::move(shared_badge)));
}

std::unique_ptr<views::View> SidebarView::MakeSplit(
    const foundation::ItemRecord& left,
    const foundation::ItemRecord& right,
    uint64_t selected,
    uint64_t folder) {
  // Only a feed's Pin has a folder; the article beside it is a Today tab.
  const auto folder_of = [folder](const foundation::ItemRecord& item) {
    return item.placement == foundation::PlacementKind::Pin ? folder : 0;
  };
  return std::make_unique<SplitRow>(
      MakeItem(left, false, left.id == selected, folder_of(left),
               /*in_split=*/true),
      MakeItem(right, false, right.id == selected, folder_of(right),
               /*in_split=*/true),
      left.id == selected || right.id == selected);
}

std::unique_ptr<views::View> SidebarView::MakeLiveFolder(
    std::unique_ptr<views::View> row,
    uint64_t item_id,
    const std::vector<FeedEntryPresentation>& entries) {
  auto folder = Box(Orientation::kVertical, 0);
  folder->AddChildView(std::move(row));
  if (entries.empty()) {
    auto* label =
        folder->AddChildView(std::make_unique<views::Label>(u"No posts yet"));
    label->SetSubpixelRenderingEnabled(false);
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    label->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    label->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(6, kFolderIndent + kRowTextStart, 6, 8)));
    return folder;
  }
  for (const FeedEntryPresentation& entry : entries) {
    const uint64_t key = base::FastHash(
        base::StrCat({base::NumberToString(item_id), ":", entry.id}));
    feed_entries_[key] = {.item_id = item_id, .entry = entry};
    auto open = Button(
        base::BindRepeating(
            [](base::WeakPtr<SidebarView> sidebar, uint64_t key,
               const ui::Event& event) {
              if (sidebar) {
                sidebar->ClickFeedEntry(key, event);
              }
            },
            weak_factory_.GetWeakPtr(), key),
        entry.title);
    open->SetMinSize(gfx::Size(0, kFeedEntryHeight));
    open->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    open->SetCustomPadding(gfx::Insets::TLBR(4, kRowTextStart, 4, 8));
    open->SetEnabledTextColors(entry.unread ? ui::kColorSysOnSurface
                                            : ui::kColorSysOnSurfaceSubtle);
    open->SetTooltipText(entry.title);
    open->GetViewAccessibility().SetName(
        entry.unread ? entry.title + u", unread" : entry.title);
    TrackFocus(open.get(), FocusAction::kFeedEntry, key);
    open->set_context_menu_controller(this);
    open->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
    auto* post = folder->AddChildView(
        std::make_unique<FeedEntryRow>(std::move(open), entry.unread));
    post->SetProperty(views::kMarginsKey,
                      gfx::Insets::TLBR(0, kFolderIndent, 0, 0));
  }
  return folder;
}

void SidebarView::ClickFeedEntry(uint64_t key, const ui::Event& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto it = feed_entries_.find(key);
  if (it == feed_entries_.end()) {
    return;
  }
  const FeedEntryRef post = it->second;
  if (IsLittleArcClick(event) &&
      delegate_->OpenItemInLittleArc(post.entry.url)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<SidebarView> sidebar, uint64_t item,
                          const std::string& entry) {
                         if (sidebar) {
                           sidebar->delegate_->SetFeedEntryRead(item, entry,
                                                                true);
                         }
                       },
                       weak_factory_.GetWeakPtr(), post.item_id,
                       post.entry.id));
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<SidebarView> sidebar, uint64_t item,
             const std::string& entry, const GURL& url) {
            if (sidebar) {
              sidebar->delegate_->OpenFeedEntry(item, entry, url);
            }
          },
          weak_factory_.GetWeakPtr(), post.item_id, post.entry.id,
          post.entry.url));
}

std::unique_ptr<views::View> SidebarView::MakeFolder(
    const foundation::FolderRecord& folder,
    bool unread) {
  const std::u16string name = base::UTF8ToUTF16(std::string(folder.name));
  auto toggle = Button(base::BindRepeating(&SidebarView::ToggleFolder,
                                           base::Unretained(this), folder.id,
                                           !folder.open),
                       name);
  const bool is_feeds_folder =
      base::EqualsCaseInsensitiveASCII(std::string(folder.name), "RSS") ||
      base::EqualsCaseInsensitiveASCII(std::string(folder.name), "Feeds");
  toggle->SetImageModel(
      views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(
          is_feeds_folder ? kRssIcon
                          : (folder.open ? kFolderOpenIcon : kFolderClosedIcon),
          ui::kColorSysOnSurface, 16));
  toggle->SetMinSize(gfx::Size(0, kRowHeight));
  AlignRowContents(*toggle, 16);
  // The title stops short of the disclosure arrow, and of the unread dot
  // before it.
  toggle->SetCustomPadding(
      gfx::Insets::TLBR(6, kRowIconCenter - 8, 6,
                        kChevronInset + kChevronSize + 6 + (unread ? 10 : 0)));
  toggle->SetTooltipText(name);
  toggle->GetViewAccessibility().SetName(u"Folder: " + name +
                                         (unread ? u", unread items" : u""));
  if (unread) {
    unread_feed_folders_.insert(folder.id);
  }
  if (folder.open) {
    toggle->GetViewAccessibility().SetIsExpanded();
  } else {
    toggle->GetViewAccessibility().SetIsCollapsed();
  }
  TrackFocus(toggle.get(), FocusAction::kFolder, folder.id);
  toggle->set_context_menu_controller(this);
  toggle->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
  auto row = std::make_unique<FolderRow>(std::move(toggle), folder.open, unread);
  // A closed folder lists its links in a panel on hover. RSS folders are
  // skipped.
  if (!folder.open && !is_feeds_folder) {
    row->SetPopoverHooks(
        base::BindRepeating(&SidebarView::FolderHovered, base::Unretained(this),
                            folder.id),
        base::BindRepeating(&SidebarView::OpenFolderPopoverFromKeyboard,
                            base::Unretained(this), folder.id));
  }
  return row;
}

std::unique_ptr<views::View> SidebarView::MakeLittleArc(
    const LittleArcEntry& arc) {
  const ui::ColorVariant foreground = ui::kColorSysOnSurface;
  auto activate = Button(
      base::BindRepeating(&Delegate::ActivateLittleArc,
                          base::Unretained(&delegate_.get()), arc.id),
      arc.title);
  activate->SetImageModel(
      views::Button::STATE_NORMAL,
      arc.icon.IsEmpty() ? ui::ImageModel::FromVectorIcon(
                               vector_icons::kGlobeIcon, foreground, 16)
                         : arc.icon);
  activate->SetImageLabelSpacing(8);
  activate->SetMinSize(gfx::Size(0, kRowHeight));
  AlignRowContents(*activate, 16);
  activate->SetTooltipText(arc.title);
  activate->GetViewAccessibility().SetName(arc.title);
  activate->GetViewAccessibility().SetDescription(
      arc.profile_name.empty()
          ? u"Open Little Arc window"
          : u"Open Little Arc window in " + arc.profile_name);
  TrackFocus(activate.get(), FocusAction::kLittleArc, arc.id);
  activate->set_context_menu_controller(this);
  activate->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);

  // A window glyph marks the row as its own window, and another Profile's name
  // follows it. Both step aside for the close target on hover.
  auto hint = Box(Orientation::kHorizontal, 4);
  hint->SetCanProcessEventsWithinSubtree(false);
  hint->AddChildView(std::make_unique<views::ImageView>(
      ui::ImageModel::FromVectorIcon(vector_icons::kDesktopWindowsIcon,
                                     ui::kColorSysOnSurfaceSubtle, 12)));
  if (!arc.profile_name.empty()) {
    auto* name =
        hint->AddChildView(std::make_unique<views::Label>(arc.profile_name));
    name->SetSubpixelRenderingEnabled(false);
    name->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
    name->SetFontList(name->font_list().DeriveWithSizeDelta(-2));
    name->SetElideBehavior(gfx::ELIDE_TAIL);
    name->SetMaximumWidthSingleLine(72);
  }

  auto close = IconButton(
      base::BindRepeating(&Delegate::CloseLittleArc,
                          base::Unretained(&delegate_.get()), arc.id),
      &vector_icons::kCloseIcon);
  views::InstallRoundRectHighlightPathGenerator(close.get(), gfx::Insets(4), 6);
  const std::u16string close_name = u"Close Little Arc: " + arc.title;
  close->SetTooltipText(close_name);
  close->GetViewAccessibility().SetName(close_name);
  TrackFocus(close.get(), FocusAction::kClose, arc.id);
  return std::make_unique<ItemRow>(std::move(activate), std::move(close),
                                   /*selected=*/false, ui::ImageModel(),
                                   /*port_chip=*/nullptr, std::move(hint));
}

void SidebarView::Delegate::LookUpLastVisits(
    const std::vector<GURL>& urls,
    base::OnceCallback<void(std::vector<std::optional<base::Time>>)> done) {
  std::move(done).Run(std::vector<std::optional<base::Time>>(urls.size()));
}

void SidebarView::ToggleFolder(uint64_t folder_id, bool open) {
  CloseFolderPopover();
  delegate_->SetFolderOpen(folder_id, open);
}

void SidebarView::FolderHovered(uint64_t folder_id,
                                views::View* row,
                                bool inside) {
  // A drag, a menu or another panel over the rows takes the pointer's meaning.
  if (inside && (row_drag_ || library_ || create_panel_ ||
                 (menu_runner_ && menu_runner_->IsRunning()))) {
    return;
  }
  folder_popover_->RowHovered(folder_id, row, inside);
}

void SidebarView::OpenFolderPopoverFromKeyboard(uint64_t folder_id,
                                                views::View* row) {
  folder_popover_->Open(folder_id, row, /*focus_search=*/true);
}

void SidebarView::CloseFolderPopover() {
  if (folder_popover_) {
    folder_popover_->Close();
  }
}

void SidebarView::WatchRowsScroll(views::ScrollView* scroll) {
  // Scrolling the rows closes a folder's panel.
  rows_scrolled_ = scroll->AddContentsScrolledCallback(base::BindRepeating(
      &SidebarView::CloseFolderPopover, base::Unretained(this)));
}

bool SidebarView::HasPeekInteraction() const {
  if (hover_preview_->IsOpen() || row_drag_ || create_panel_ || create_menu_open_ || space_picker_widget_ ||
      pending_space_picker_ || (menu_runner_ && menu_runner_->IsRunning()) ||
      (folder_popover_ && folder_popover_->IsOpen())) {
    return true;
  }
  // BrowserView owns the window-modal rename and edit dialogs.
  return std::ranges::any_of(
      views::Widget::GetAllOwnedWidgets(GetWidget()->GetNativeView()),
      [](const views::Widget* widget) {
        return widget->IsVisible() && widget->IsModal();
      });
}

void SidebarView::RefreshFolderPopoverVisits() {
  if (folder_popover_) {
    folder_popover_->RefreshLastVisits();
  }
}

void SidebarView::RefreshFolderPopover() {
  if (!folder_popover_->IsOpen()) {
    return;
  }
  // Rows rebuild on title and load ticks, so the panel is keyed by folder, and
  // follows the new row under the pointer.
  const uint64_t id = folder_popover_->folder_id();
  const auto zone =
      std::ranges::find_if(drop_zones_, [id](const DropZone& zone) {
        return zone.is_folder_row && zone.folder == id;
      });
  if (zone == drop_zones_.end() || !PanelContent(id)) {
    folder_popover_->Close();
    return;
  }
  const bool inside =
      id == capture_folder_popover_ ||
      zone->view->GetBoundsInScreen().Contains(
          display::Screen::Get()->GetCursorScreenPoint());
  folder_popover_->RowHovered(id, zone->view, inside);
}

std::optional<FolderPopoverContent> SidebarView::PanelContent(
    uint64_t folder_id) {
  if (!rows_scroll_ || !rows_inputs_ || IsRssFolderId(folder_id)) {
    return std::nullopt;
  }
  const foundation::SidebarResult& model = rows_inputs_->model;
  const auto folder = std::ranges::find(model.folders, folder_id,
                                        &foundation::FolderRecord::id);
  if (folder == model.folders.end() || folder->open) {
    return std::nullopt;
  }
  FolderPopoverContent content;
  content.folder_title = base::UTF8ToUTF16(std::string(folder->name));
  // The folder's own links, then each subfolder's, as the sidebar lists them
  // when the folder is open.
  std::set<uint64_t> visited;
  const auto collect = [&](const auto& self, const foundation::FolderRecord& f) {
    if (!visited.insert(f.id).second) {
      return;
    }
    for (const uint64_t id : f.items) {
      const auto pin =
          std::ranges::find(model.pins, id, &foundation::ItemRecord::id);
      if (pin == model.pins.end() || content.links.size() >= kMaxFolderLinks) {
        continue;
      }
      ItemPresentation presentation = Present(*pin);
      FolderPopoverLink link;
      link.item_id = pin->id;
      link.name = base::UTF8ToUTF16(std::string(pin->name));
      link.title = presentation.title;
      link.url = GURL(std::string(pin->canonical_url));
      link.live = presentation.is_live;
      link.icon =
          presentation.icon.IsEmpty()
              ? ui::ImageModel::FromVectorIcon(vector_icons::kGlobeIcon,
                                               ui::kColorSysOnSurface, 16)
              : EnsureFaviconContrast(presentation.icon, space_theme_);
      content.links.push_back(std::move(link));
    }
    for (const auto& child : model.folders) {
      if (child.parent_id == f.id) {
        self(self, child);
      }
    }
  };
  collect(collect, *folder);
  return content;
}

FolderPopoverStyle SidebarView::PanelStyle() {
  const Fills fills = GetFills(GetColorProvider());
  const bool dark = fills.tile_ink == SK_ColorWHITE;
  // A hovered folder row's fill is white over the window on a dark sidebar;
  // on the light glass it needs a dark wash instead.
  return {.dark = dark,
          .title = SkColorSetA(fills.tile_ink, 0xEB),
          .muted = fills.title,
          .row_fill = dark ? fills.tile : SkColorSetA(SK_ColorBLACK, 0x12)};
}

void SidebarView::LookUpLastVisits(
    const std::vector<GURL>& urls,
    base::OnceCallback<void(FolderPopover::LastVisits)> done) {
  delegate_->LookUpLastVisits(urls, std::move(done));
}

void SidebarView::OpenLink(uint64_t item_id) {
  delegate_->ActivateItem(item_id);
}

void SidebarView::RestoreFocus(uint64_t folder_id) {
  for (const FocusTarget& target : focus_targets_) {
    if (target.action == FocusAction::kFolder && target.id == folder_id) {
      target.view->RequestFocus();
      return;
    }
  }
}

std::unique_ptr<views::View> SidebarView::MakeTodayDivider(
    std::vector<uint64_t> today) {
  const bool can_tidy = today.size() >= 2;
  std::unique_ptr<views::MdTextButton> tidy;
  if (can_tidy) {
    tidy = Button(base::BindRepeating(
                      [](base::WeakPtr<SidebarView> sidebar) {
                        base::SequencedTaskRunner::GetCurrentDefault()
                            ->PostTask(
                                FROM_HERE,
                                base::BindOnce(
                                    [](base::WeakPtr<SidebarView> sidebar) {
                                      if (sidebar) {
                                        sidebar->delegate_->TidyTodayTabs();
                                      }
                                    },
                                    sidebar));
                      },
                      weak_factory_.GetWeakPtr()),
                  u"Tidy");
    for (views::View* child : tidy->children()) {
      if (auto* label = views::AsViewClass<views::Label>(child)) {
        label->SetFontList(
            label->font_list().DeriveWithSizeDelta(-2).DeriveWithWeight(
                gfx::Font::Weight::SEMIBOLD));
      }
    }
    tidy->SetMinSize(gfx::Size());
    tidy->SetCustomPadding(gfx::Insets::VH(0, 2));
    tidy->SetCornerRadius(4);
    tidy->SetTooltipText(u"Tidy Today tabs into folders");
    tidy->GetViewAccessibility().SetName(u"Tidy Today tabs");
    TrackFocus(tidy.get(), FocusAction::kTidyToday);
  }
  auto clear =
      Button(base::BindRepeating(
                 [](base::WeakPtr<SidebarView> sidebar,
                    const std::vector<uint64_t>& today) {
                   // Every close rebuilds the rows, this button included, and
                   // the last one can close the window. Close after the press
                   // unwinds and stop once the sidebar is gone.
                   base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                       FROM_HERE, base::BindOnce(
                                      [](base::WeakPtr<SidebarView> sidebar,
                                         std::vector<uint64_t> today) {
                                        for (const uint64_t id : today) {
                                          if (!sidebar) {
                                            return;
                                          }
                                          sidebar->delegate_->CloseLiveItem(id);
                                        }
                                      },
                                      sidebar, today));
                 },
                 weak_factory_.GetWeakPtr(), std::move(today)),
             u"Clear");
  // Arc's Clear is 11pt semibold with a thin down arrow, dimmer than the
  // Space title. UpdateFills sets its colours.
  for (views::View* child : clear->children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      label->SetFontList(
          label->font_list().DeriveWithSizeDelta(-2).DeriveWithWeight(
              gfx::Font::Weight::SEMIBOLD));
    }
  }
  clear->SetMinSize(gfx::Size());
  clear->SetCustomPadding(gfx::Insets::VH(0, 2));
  clear->SetCornerRadius(4);
  clear->SetImageLabelSpacing(0);
  clear->SetTooltipText(u"Clear Today tabs");
  clear->GetViewAccessibility().SetName(u"Clear Today tabs");
  TrackFocus(clear.get(), FocusAction::kClearToday);
  auto divider =
      std::make_unique<TodayDivider>(std::move(tidy), std::move(clear));
  // The hairline starts 10 DIP inside the rows and Clear's text ends 8 DIP
  // inside them.
  divider->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 10, 0, 6));
  return divider;
}

views::View* SidebarView::AddStorageCard(StorageRetry retry, size_t index) {
  const bool save = retry == StorageRetry::kSave;
  views::Button::PressedCallback on_retry;
  if (retry != StorageRetry::kNone) {
    on_retry = base::BindRepeating(&Delegate::RetryWorkspaceStorage,
                                   base::Unretained(&delegate_.get()), retry);
  }
  auto* card = AddChildViewAt(
      std::make_unique<StatusCard>(
          save ? u"Your changes couldn't save." : u"Your Spaces couldn't load.",
          std::u16string(), std::move(on_retry),
          save ? u"Retry saving" : u"Retry loading"),
      index);
  if (!card->retry()) {
    return card;
  }
  TrackFocus(card->retry(),
             save ? FocusAction::kRetrySave : FocusAction::kRetryLoad);
  return card->retry();
}

void SidebarView::SetUnavailable(Unavailable state, StorageRetry retry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CloseFolderPopover();
  const bool restore_focus = std::ranges::any_of(
      focus_targets_,
      [](const FocusTarget& target) { return target.view->HasFocus(); });
  menu_item_id_ = 0;
  if (menu_runner_) {
    menu_runner_->Cancel();
  }
  library_exit_.Stop();
  space_slide_.Stop();
  ResetLibrary();
  library_closed_ = false;
  DropRows();
  current_space_id_ = 0;
  spaces_.clear();
  library_spaces_.clear();
  switch (state) {
    case Unavailable::kLoading:
      static_cast<views::BoxLayout*>(GetLayoutManager())
          ->SetFlexForView(AddChildView(std::make_unique<ShimmerRows>()), 1);
      break;
    case Unavailable::kLoadFailed: {
      auto* focus = AddStorageCard(retry, 0);
      if (restore_focus) {
        focus->RequestFocus();
      }
      break;
    }
    case Unavailable::kClosing:
      break;
  }
}

namespace {

// Whether both lists draw the same rows. Saved titles change at load
// completion and `last_viewed_secs` on every tab view. The rows don't draw the
// clock, and presentations carry the titles, including when a custom name
// hides the page title.
template <typename Items>
bool SameRows(const Items& a, const Items& b) {
  return std::ranges::equal(a, b, [](const auto& x, const auto& y) {
    return x.id == y.id && x.placement == y.placement &&
           x.owner_id == y.owner_id && x.has_url == y.has_url &&
           x.canonical_url == y.canonical_url && x.name == y.name &&
           x.unread_badge_mode == y.unread_badge_mode;
  });
}

// Whether `item_id` is in a closed folder, or in one with a closed ancestor.
// Such a row shows only while selected.
bool InClosedFolder(const foundation::SidebarResult& model, uint64_t item_id) {
  auto folder = std::ranges::find_if(
      model.folders, [item_id](const foundation::FolderRecord& folder) {
        return std::ranges::contains(folder.items, item_id);
      });
  // Bounded, in case the parents form a cycle.
  for (size_t guard = 0;
       folder != model.folders.end() && guard <= model.folders.size();
       ++guard) {
    if (!folder->open) {
      return true;
    }
    folder = std::ranges::find(model.folders, folder->parent_id,
                               &foundation::FolderRecord::id);
  }
  return false;
}

}  // namespace

bool SidebarView::TryUpdateInPlace(const RowsInputs& prev,
                                   const RowsInputs& next) {
  if (!rows_scroll_ || pending_space_picker_ || space_slide_.is_animating() ||
      live_rows_.empty()) {
    return false;
  }
  if (prev.status != next.status || prev.retry != next.retry ||
      prev.other_spaces != next.other_spaces ||
      prev.little_arcs != next.little_arcs ||
      prev.own_shortcut_offset != next.own_shortcut_offset ||
      prev.total_keyboard_spaces != next.total_keyboard_spaces ||
      prev.control_client != next.control_client) {
    return false;
  }
  const auto& pm = prev.model;
  const auto& nm = next.model;
  if (!(pm.current_space == nm.current_space) ||
      !std::ranges::equal(pm.spaces, nm.spaces) ||
      pm.pins_collapsed != nm.pins_collapsed ||
      !std::ranges::equal(pm.splits, nm.splits) ||
      !std::ranges::equal(pm.folders, nm.folders) ||
      !SameRows(pm.favorites, nm.favorites) || !SameRows(pm.pins, nm.pins) ||
      !SameRows(pm.temporary, nm.temporary)) {
    return false;
  }
  if (prev.presentations.size() != next.presentations.size()) {
    return false;
  }
  // While pins are collapsed, or when either selected item is in a closed
  // folder, changing selection can hide or reveal rows, so let the full rebuild
  // handle it.
  if (pm.selected_item_id != nm.selected_item_id &&
      (nm.pins_collapsed || InClosedFolder(pm, pm.selected_item_id) ||
       InClosedFolder(nm, nm.selected_item_id))) {
    return false;
  }
  // Collect all items in the exact order of `presentations`.
  std::vector<const foundation::ItemRecord*> items;
  items.reserve(next.presentations.size());
  for (const auto* list : {&nm.favorites, &nm.pins, &nm.temporary}) {
    for (const auto& item : *list) {
      items.push_back(&item);
    }
  }
  if (items.size() != next.presentations.size()) {
    return false;
  }
  // Verify that every changed item is tracked in `live_rows_` and only safe
  // visual properties (title, icon, loading, unread_count, selection) changed.
  for (size_t i = 0; i < items.size(); ++i) {
    const uint64_t id = items[i]->id;
    const bool sel_changed =
        (id == pm.selected_item_id) != (id == nm.selected_item_id);
    const bool pres_changed = prev.presentations[i] != next.presentations[i];
    if (!sel_changed && !pres_changed) {
      continue;
    }
    const auto slot_it = live_rows_.find(id);
    if (slot_it == live_rows_.end()) {
      return false;  // Split row or unmapped item -> full rebuild.
    }
    const auto& pp = prev.presentations[i];
    const auto& np = next.presentations[i];
    if (pp.is_live != np.is_live || pp.navigated_away != np.navigated_away ||
        pp.current_url != np.current_url || pp.audible != np.audible ||
        pp.muted != np.muted ||
        pp.shared_with_agent != np.shared_with_agent ||
        pp.feed_open != np.feed_open || pp.feed_entries != np.feed_entries) {
      return false;
    }
    // Changing RSS unread zero/non-zero state may flip the parent folder dot.
    if (slot_it->second.is_rss_folder &&
        (pp.unread_count > 0) != (np.unread_count > 0)) {
      return false;
    }
    // Tiles with navigated_away change back-button behavior on selection.
    if (slot_it->second.tile && sel_changed && np.navigated_away) {
      return false;
    }
  }

  // Apply all updates in place with zero view teardown!
  constexpr std::u16string_view kLoadingSuffix = u" (loading)";
  bool tile_selection_changed = false;
  for (size_t i = 0; i < items.size(); ++i) {
    const auto& item = *items[i];
    const uint64_t id = item.id;
    const bool now_selected = (id == nm.selected_item_id);
    const bool sel_changed = (id == pm.selected_item_id) != now_selected;
    const bool pres_changed = prev.presentations[i] != next.presentations[i];
    if (!sel_changed && !pres_changed) {
      continue;
    }
    const LiveRow& slot = live_rows_.at(id);
    if (slot.tile) {
      if (sel_changed) {
        tile_selection_changed = true;
        slot.tile->GetViewAccessibility().SetIsSelected(now_selected);
        for (auto& [tile_view, tile_sel] : tiles_) {
          if (tile_view == slot.tile) {
            tile_sel = now_selected;
            break;
          }
        }
      }
      if (pres_changed) {
        ItemPresentation np = next.presentations[i];
        if (np.title.ends_with(kLoadingSuffix)) {
          np.title.resize(np.title.size() - kLoadingSuffix.size());
        }
        if (np.icon.IsEmpty()) {
          np.icon = ui::ImageModel::FromVectorIcon(
              vector_icons::kGlobeIcon, ui::kColorSysOnSurface, 20);
        } else {
          np.icon = EnsureFaviconContrast(np.icon, space_theme_);
        }
        slot.tile->SetImageModel(views::Button::STATE_NORMAL, np.icon);
        slot.tile->SetTooltipText(np.title);
        static_cast<ItemTile*>(slot.tile.get())->SetTitleAndBadge(np, item.unread_badge_mode);
      }
    } else if (slot.row) {
      auto* row = static_cast<ItemRow*>(slot.row.get());
      if (sel_changed) {
        row->SetSelected(now_selected);
      }
      if (pres_changed) {
        const auto& pp = prev.presentations[i];
        ItemPresentation np = next.presentations[i];
        const bool prev_loading = pp.title.ends_with(kLoadingSuffix);
        const bool now_loading = np.title.ends_with(kLoadingSuffix);
        if (now_loading) {
          np.title.resize(np.title.size() - kLoadingSuffix.size());
        }
        const bool is_bookmarklet =
            item.placement == foundation::PlacementKind::Pin && item.has_url &&
            std::string_view(item.canonical_url.data(),
                             item.canonical_url.size())
                .starts_with("javascript:");
        if (np.icon.IsEmpty()) {
          np.icon = ui::ImageModel::FromVectorIcon(
              is_bookmarklet ? vector_icons::kCodeIcon
                             : vector_icons::kGlobeIcon,
              ui::kColorSysOnSurface, 16);
        } else {
          np.icon = EnsureFaviconContrast(np.icon, space_theme_);
        }
        const bool replace_badge =
            (prev_loading != now_loading) ||
            (slot.is_rss_folder && pp.unread_count != np.unread_count);
        std::unique_ptr<views::View> new_badge;
        if (replace_badge) {
          if (now_loading) {
            auto throbber = std::make_unique<views::Throbber>(14);
            throbber->Start();
            new_badge = std::move(throbber);
          } else if (slot.is_rss_folder && np.unread_count > 0) {
            unread_feed_items_.insert(id);
            new_badge = std::make_unique<UnreadBadge>(np.unread_count);
          }
        }
        row->UpdateContent(np.title, np.icon, std::move(new_badge),
                           replace_badge);
      }
    }
  }
  const bool active_changed = active_item_id_ != nm.selected_item_id;
  active_item_id_ = nm.selected_item_id;
  if (tile_selection_changed) {
    UpdateFills();
  }
  if (active_changed) {
    RevealActiveRow();
  }
  return true;
}

void SidebarView::RebuildLibrarySpaces(
    const foundation::SidebarResult& model) {
  library_spaces_.clear();
  library_spaces_.reserve(model.spaces.size());
  std::unordered_map<uint64_t, size_t> space_index;
  space_index.reserve(model.spaces.size());
  for (const auto& space : model.spaces) {
    space_index.emplace(space.id, library_spaces_.size());
    library_spaces_.push_back({.id = space.id,
                               .name = base::UTF8ToUTF16(std::string(space.name)),
                               .icon = SpaceIconOf(space),
                               .agent = space.agent});
  }
  for (const auto& pin : model.space_pins) {
    if (const auto it = space_index.find(pin.owner_id);
        it != space_index.end()) {
      ItemPresentation presentation = Present(pin);
      library_spaces_[it->second].pins.push_back(
          {.id = pin.id,
           .title = std::move(presentation.title),
           .icon = std::move(presentation.icon)});
    }
  }
  library_spaces_dirty_ = false;
}

void SidebarView::SetModel(const foundation::SidebarResult& model,
                           const std::u16string& status,
                           StorageRetry retry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Rebuilding would drop the row or footer glyph under the pointer; the
  // drag's end applies the latest model.
  if ((row_drag_ && row_drag_->lifted) ||
      (footer_profile_drag_ && footer_profile_drag_->lifted)) {
    deferred_model_ = std::make_unique<foundation::SidebarResult>(model);
    deferred_status_ = status;
    deferred_retry_ = retry;
    return;
  }
  row_drag_.reset();
  footer_profile_drag_.reset();
  ShowFooterProfileDrop(std::nullopt);
  if (drop_indicator_) {
    RemoveChildViewT(drop_indicator_.ExtractAsDangling());
  }
  if (!model.ok) {
    LOG(ERROR) << "Workspace sidebar model failed: "
               << std::string(model.error);
    SetUnavailable(Unavailable::kLoadFailed);
    return;
  }
  spaces_.clear();
  spaces_.reserve(model.spaces.size());
  for (const auto& space : model.spaces) {
    spaces_.push_back({.id = space.id,
                       .name = base::UTF8ToUTF16(std::string(space.name)),
                       .icon = SpaceIconOf(space),
                       .agent = space.agent});
  }
  library_spaces_dirty_ = true;
  // Each Space tints the sidebar with its theme, crossfading on a switch.
  // While the Create a Space panel or Space Theme Picker is open, its preview
  // owns the tint.
  space_theme_ = private_window_ ? std::optional(kPrivateSidebarTheme)
                                 : SpaceThemeOf(model.current_space);
  if (!create_panel_ && !space_picker_widget_ && GetWidget()) {
    SetSidebarTheme(*GetWidget(), space_theme_, /*fade=*/true);
  }
  if (create_panel_) {
    // The rows rebuild when the panel closes. A Space picked in the footer
    // leaves the panel; Create closes it itself.
    if (footer_space_id_ && model.current_space.id != footer_space_id_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&SidebarView::CloseCreateSpace,
                                    weak_factory_.GetWeakPtr()));
    }
    return;
  }
  if (library_) {
    // The Library shows Spaces and the archive; rows rebuild when it closes.
    RebuildLibrarySpaces(model);
    current_space_id_ = model.current_space.id;
    current_space_agent_ = model.current_space.agent;
    library_->SetSpaces(library_spaces_, current_space_id_,
                        OtherProfilesHaveSpaces());
    // Closing a tab or a favicon lookup changes the archive.
    library_->RefreshArchive();
    return;
  }

  // Tab updates that change nothing the rows draw skip the rebuild, which
  // also keeps hover and an open rename. The live titles and favicons count,
  // as do the inputs SetOtherSpaces and SetControlClient leave for here.
  auto inputs = std::make_unique<RowsInputs>(RowsInputs{
      .model = model,
      .status = status,
      .retry = retry,
      .other_spaces = other_spaces_,
      .little_arcs = little_arcs_,
      .own_shortcut_offset = own_shortcut_offset_,
      .total_keyboard_spaces = total_keyboard_spaces_,
      .control_client = control_client_});
  inputs->presentations.reserve(model.favorites.size() + model.pins.size() +
                                model.temporary.size());
  for (const auto* items : {&model.favorites, &model.pins, &model.temporary}) {
    for (const auto& item : *items) {
      inputs->presentations.push_back(Present(item));
    }
  }
  if (rows_scroll_ && rows_inputs_ && !pending_space_picker_ &&
      rows_inputs_->model == inputs->model &&
      rows_inputs_->status == inputs->status &&
      rows_inputs_->retry == inputs->retry &&
      rows_inputs_->other_spaces == inputs->other_spaces &&
      rows_inputs_->little_arcs == inputs->little_arcs &&
      rows_inputs_->own_shortcut_offset == inputs->own_shortcut_offset &&
      rows_inputs_->total_keyboard_spaces == inputs->total_keyboard_spaces &&
      rows_inputs_->control_client == inputs->control_client &&
      rows_inputs_->presentations == inputs->presentations) {
    return;
  }
  if (rows_inputs_ && TryUpdateInPlace(*rows_inputs_, *inputs)) {
    rows_inputs_ = std::move(inputs);
    return;
  }
  rows_inputs_ = std::move(inputs);
  std::unordered_map<uint64_t, const ItemPresentation*> presentation_cache;
  presentation_cache.reserve(rows_inputs_->presentations.size());
  {
    size_t idx = 0;
    for (const auto* items : {&rows_inputs_->model.favorites,
                              &rows_inputs_->model.pins,
                              &rows_inputs_->model.temporary}) {
      for (const auto& item : *items) {
        presentation_cache.emplace(item.id, &rows_inputs_->presentations[idx++]);
      }
    }
  }
  base::AutoReset<raw_ptr<const std::unordered_map<uint64_t, const ItemPresentation*>>>
      presentation_guard(&active_presentations_, &presentation_cache);

  std::optional<std::pair<FocusAction, uint64_t>> focus;
  for (const auto& target : focus_targets_) {
    if (target.view->HasFocus()) {
      focus = {target.action, target.id};
      break;
    }
  }
  gfx::PointF offset;
  if (!children().empty()) {
    // A usable model always has its ScrollView first.
    if (current_space_id_) {
      offset =
          static_cast<views::ScrollView*>(children().front())->CurrentOffset();
    }
  }
  const gfx::PointF spaces_offset =
      spaces_scroll_ ? spaces_scroll_->CurrentOffset() : gfx::PointF();
  const bool space_changed = current_space_id_ != model.current_space.id;
  // A Space switch slides the old title and rows out as the new ones come
  // in. Row rebuilds mid-slide carry the old rows over.
  std::unique_ptr<SpaceRows> outgoing;
  bool slide = false;
  if (space_rows_ && space_changed) {
    const auto index_of = [this](uint64_t id) {
      return std::ranges::find(spaces_, id, &SpaceEntry::id) - spaces_.begin();
    };
    const auto from = index_of(current_space_id_);
    const auto to = index_of(model.current_space.id);
    space_slide_.Stop();
    if (!gfx::Animation::PrefersReducedMotion() && IsDrawn() &&
        from < std::ssize(spaces_) && to < std::ssize(spaces_)) {
      // A Space to the left enters from the left, pushing the old one right.
      space_slide_shift_ = to < from ? 1 : -1;
      outgoing = space_rows_->parent()->RemoveChildViewT(space_rows_.get());
      slide = true;
    }
  } else if (space_rows_ && space_slide_.is_animating()) {
    outgoing = space_rows_->TakeOutgoing();
  }
  space_rows_ = nullptr;
  current_space_id_ = model.current_space.id;
  current_space_agent_ = model.current_space.agent;
  focus_targets_.clear();
  unread_feed_items_.clear();
  unread_feed_folders_.clear();
  feed_entries_.clear();
  drop_zones_.clear();
  selectable_rows_.clear();
  // A selection belongs to one Space's rows.
  if (space_changed) {
    selected_rows_.clear();
    selection_anchor_ = 0;
    CloseFolderPopover();
  }
  hover_preview_->Close();
  // The first new row can come with its selection or one update ahead of it.
  reveal_active_row_ |= active_item_id_ != model.selected_item_id;
  active_item_id_ = model.selected_item_id;
  rows_scroll_ = nullptr;
  new_tab_ = nullptr;
  tiles_.clear();
  live_rows_.clear();
  // Loading and title ticks rebuild only the rows. The footer stays, with its
  // hover, tooltip and Spaces scroll, until the Spaces or the current one
  // change.
  const bool keep_footer = footer_ && footer_spaces_ == spaces_ &&
                           footer_other_spaces_ == other_spaces_ &&
                           footer_own_shortcut_offset_ ==
                               own_shortcut_offset_ &&
                           footer_total_keyboard_spaces_ ==
                               total_keyboard_spaces_ &&
                           footer_space_id_ == current_space_id_ &&
                           footer_control_client_ == control_client_;
  if (keep_footer) {
    while (children().front() != footer_region_) {
      RemoveChildViewT(children().front());
    }
  } else {
    footer_targets_.clear();
    player_ = nullptr;
    footer_region_ = nullptr;
    footer_ = nullptr;
    downloads_stack_ = nullptr;
    create_menu_ = nullptr;
    create_button_ = nullptr;
    create_menu_open_ = false;
    spaces_scroll_ = nullptr;
    RemoveAllChildViews();
  }

  auto* scroll = AddChildViewAt(std::make_unique<views::ScrollView>(), 0);
  rows_scroll_ = scroll;
  // Bounded mode sizes contents to viewport width and full preferred height.
  scroll->ClipHeightTo(0, std::numeric_limits<int>::max());
  scroll->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  scroll->SetBackgroundColor(
      std::nullopt);  // Preserve parent's native material.
  scroll->SetDrawOverflowIndicator(false);
  static_cast<views::BoxLayout*>(GetLayoutManager())->SetFlexForView(scroll, 1);
  auto* body = scroll->SetContents(Box(Orientation::kVertical, 4));
  if (retry == StorageRetry::kSave) {
    // Pinned under the rows, which stay usable.
    AddStorageCard(retry, 1);
  }
  if (!status.empty()) {
    AddStatus(*body, status);
  }

  // Only Profile Favorites appear above the Space title.
  std::set<uint64_t> foldered;
  folders_.clear();
  for (const auto& folder : model.folders) {
    folders_.push_back({folder.id, folder.parent_id, folder.depth,
                        base::UTF8ToUTF16(std::string(folder.name))});
    foldered.insert(folder.items.begin(), folder.items.end());
  }
  std::vector<const foundation::ItemRecord*> tile_items;
  for (const auto& item : model.favorites) {
    if (!private_window_) {
      tile_items.push_back(&item);
    }
  }
  // Collapse Pinned Tabs leaves only the selected Pin, in its folder if it
  // has one, as Rust's row order does.
  const auto pin_shown = [&model](uint64_t id) {
    return !model.pins_collapsed || id == model.selected_item_id;
  };
  std::vector<const foundation::ItemRecord*> loose_pins;
  for (const auto& item : model.pins) {
    if (!private_window_ && !foldered.contains(item.id)) {
      loose_pins.push_back(&item);
    }
  }
  if (!private_window_ && tile_items.empty()) {
    auto* target = body->AddChildView(std::make_unique<views::Label>(
        u"Add to Favorites"));
    target->SetPreferredSize(gfx::Size(0, kTileHeight));
    target->SetVisible(false);
    drop_zones_.push_back({.view = target,
                           .kind = foundation::DropTargetKind::Pins,
                           .tile = true,
                           .favorite = true});
  }
  views::View* tiles_row = nullptr;
  const size_t columns = std::min(tile_items.size(), kTileColumns);
  for (size_t i = 0; i < tile_items.size(); ++i) {
    if (i % columns == 0) {
      tiles_row = body->AddChildView(Box(Orientation::kHorizontal, 8));
    }
    auto* tile = tiles_row->AddChildView(MakeItem(
        *tile_items[i], true, tile_items[i]->id == model.selected_item_id));
    static_cast<views::BoxLayout*>(tiles_row->GetLayoutManager())
        ->SetFlexForView(tile, 1);
    drop_zones_.push_back(
        {.view = tile,
         .kind = foundation::DropTargetKind::Pins,
         .item = tile_items[i]->id,
         .next = i + 1 < tile_items.size() ? tile_items[i + 1]->id : 0,
         .index = i,
         .tile = true,
         .favorite = true});
  }
  // Empty layout cells keep a short final row on the grid; never controls.
  for (size_t i = tile_items.size(); tiles_row && i % columns != 0; ++i) {
    auto* cell = tiles_row->AddChildView(std::make_unique<views::View>());
    cell->SetPreferredSize(gfx::Size(0, kTileHeight));
    static_cast<views::BoxLayout*>(tiles_row->GetLayoutManager())
        ->SetFlexForView(cell, 1);
    drop_zones_.push_back({.view = cell,
                           .kind = foundation::DropTargetKind::Pins,
                           .index = tile_items.size(),
                           .tile = true,
                           .favorite = true});
  }

  auto* rows = body->AddChildView(std::make_unique<SpaceRows>());
  space_rows_ = rows;
  const Fills fills = GetFills(GetColorProvider());
  if (private_window_) {
    // A plain label in place of the Space title: no icon, rename or menu.
    auto* label =
        rows->AddChildView(std::make_unique<views::Label>(u"Private Tabs"));
    label->SetSubpixelRenderingEnabled(false);
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    label->SetFontList(
        label->font_list().DeriveWithWeight(gfx::Font::Weight::SEMIBOLD));
    label->SetEnabledColor(fills.title);
    label->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(6, kRowIconCenter - kSpaceIconSize / 2, 6, 8)));
    label->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
  } else {
    const std::u16string name =
        base::UTF8ToUTF16(std::string(model.current_space.name));
    auto heading =
        Button(base::BindRepeating(&Delegate::RenameSpace,
                                   base::Unretained(&delegate_.get()),
                                   model.current_space.id),
               name);
    // Arc's Space title is 13pt semibold in white at 45% (#888892 over its dark
    // sidebar), its baseline 31pt below the Favorites tiles.
    SetWeight(*heading, gfx::Font::Weight::SEMIBOLD);
    // Arc leads the title with the Space's icon in the title's color, lined up
    // with the row icons so the name starts where the row titles do.
    const bool agent = model.current_space.agent;
    heading->SetImageModel(
        views::Button::STATE_NORMAL,
        SpaceIcon(SpaceIconOf(model.current_space), fills.title, agent));
    AlignRowContents(*heading, kSpaceIconSize);
    heading->SetEnabledTextColors(fills.title);
    if (!tile_items.empty()) {
      heading->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(6, 0, 0, 0));
    }
    // The bot, or the user's icon, and this tooltip mark the agent Space.
    heading->SetTooltipText((agent ? u"Agent Space: " : u"Rename Space: ") +
                            name);
    heading->GetViewAccessibility().SetName(
        (agent ? u"Rename Agent Space: " : u"Rename Space: ") + name);
    TrackFocus(heading.get(), FocusAction::kRename, model.current_space.id);
    // The title inserts before the first loose Pin, even when collapsed.
    drop_zones_.push_back(
        {.view = heading.get(),
         .kind = foundation::DropTargetKind::Pins,
         .next = loose_pins.empty() ? 0 : loose_pins.front()->id});
    // Its menu holds the Space's commands and makes a folder.
    heading->set_context_menu_controller(this);
    if (agent && !control_client_.empty()) {
      // While a control client is active, a Stop button follows the title.
      auto header = Box(Orientation::kHorizontal, 4);
      auto* layout = static_cast<views::BoxLayout*>(header->GetLayoutManager());
      layout->set_cross_axis_alignment(
          views::BoxLayout::CrossAxisAlignment::kCenter);
      // Stop's right edge lines up with Clear's below it.
      header->SetProperty(views::kMarginsKey,
                          (heading->GetProperty(views::kMarginsKey)
                               ? *heading->GetProperty(views::kMarginsKey)
                               : gfx::Insets()) +
                              gfx::Insets::TLBR(0, 0, 0, 6));
      heading->ClearProperty(views::kMarginsKey);
      layout->SetFlexForView(header->AddChildView(std::move(heading)), 1);
      auto stop = Button(base::BindRepeating(&SidebarView::StopControl,
                                             base::Unretained(this)),
                         u"Stop");
      // Clear's 11pt semibold on a 24 DIP pill, so the title row keeps its
      // height and the fill stays clear of the divider.
      for (views::View* child : stop->children()) {
        if (auto* label = views::AsViewClass<views::Label>(child)) {
          label->SetFontList(
              label->font_list().DeriveWithSizeDelta(-2).DeriveWithWeight(
                  gfx::Font::Weight::SEMIBOLD));
          label->SetAutoColorReadabilityEnabled(false);
        }
      }
      stop->SetStyle(ui::ButtonStyle::kProminent);
      stop->SetMinSize(gfx::Size());
      stop->SetCustomPadding(gfx::Insets::VH(4, 8));
      stop->SetEnabledTextColors(SK_ColorWHITE);
      stop->SetTextColor(views::Button::STATE_DISABLED, SK_ColorWHITE);
      stop->SetBgColorOverride(SkColorSetRGB(0xD9, 0x38, 0x31));
      stop->SetCornerRadius(6);
      stop->SetTooltipText(u"Stop " + control_client_);
      stop->GetViewAccessibility().SetName(u"Stop " + control_client_);
      header->AddChildView(std::move(stop));
      rows->AddChildView(std::move(header));
    } else {
      rows->AddChildView(std::move(heading));
    }
  }

  // The Space's folders follow its title in pre-order DFS, each with its Pins
  // beneath it while open. A closed ancestor hides its nested folders and
  // Pins, except along the path to `model.selected_item_id`.
  const auto folder_ancestors_open = [&model](uint64_t folder_id) {
    uint64_t cur = 0;
    const auto self =
        std::ranges::find(model.folders, folder_id,
                          &foundation::FolderRecord::id);
    if (self != model.folders.end()) {
      cur = self->parent_id;
    }
    size_t guard = 0;
    while (cur && guard++ <= model.folders.size()) {
      const auto it = std::ranges::find(model.folders, cur,
                                        &foundation::FolderRecord::id);
      if (it == model.folders.end()) {
        break;
      }
      if (!it->open) {
        return false;
      }
      cur = it->parent_id;
    }
    return true;
  };
  // A feed's split shows as one row in the feed's RSS folder, its article as
  // the second chip, and the article has no Today row. Each feed Pin maps to
  // its split; the Today rows skip the articles.
  std::map<uint64_t, foundation::SplitRecord> feed_splits;
  std::set<uint64_t> feed_articles;
  for (const auto& split : model.splits) {
    for (const uint64_t pin : {split.left, split.right}) {
      if (std::ranges::contains(model.pins, pin,
                                &foundation::ItemRecord::id)) {
        feed_splits[pin] = split;
        feed_articles.insert(pin == split.left ? split.right : split.left);
      }
    }
  }
  // The feed Pin standing for the selected item, which is the article's feed
  // while the article is selected, so its folder stays open.
  uint64_t selected_anchor = model.selected_item_id;
  for (const auto& [pin, split] : feed_splits) {
    if (feed_articles.contains(model.selected_item_id) &&
        (split.left == model.selected_item_id ||
         split.right == model.selected_item_id)) {
      selected_anchor = pin;
    }
  }
  // Folders on the ancestor path of `model.selected_item_id` stay visible even
  // when Pins are collapsed or a parent folder is closed, so the link being
  // viewed always has its row.
  const auto add_folder_ancestors = [&](uint64_t folder_id,
                                        std::set<uint64_t>& path) {
    uint64_t cur = folder_id;
    size_t guard = 0;
    while (cur && guard++ <= model.folders.size()) {
      path.insert(cur);
      const auto it = std::ranges::find(model.folders, cur,
                                        &foundation::FolderRecord::id);
      cur = it != model.folders.end() ? it->parent_id : 0;
    }
  };
  // Under a collapsed folder only the link being viewed stays visible. Links
  // that are merely open in the background collapse with the folder.
  const auto is_item_open = [&](uint64_t id) { return id == selected_anchor; };
  std::set<uint64_t> selected_folder_path;
  std::set<uint64_t> open_folder_path;
  for (const auto& folder : model.folders) {
    for (const uint64_t id : folder.items) {
      if (selected_anchor != 0 && id == selected_anchor) {
        add_folder_ancestors(folder.id, selected_folder_path);
      }
      if (is_item_open(id)) {
        add_folder_ancestors(folder.id, open_folder_path);
      }
    }
  }
  for (size_t fi = 0; !private_window_ && fi < model.folders.size(); ++fi) {
    const auto& folder = model.folders[fi];
    const bool has_selected = selected_folder_path.contains(folder.id);
    if (model.pins_collapsed && !has_selected) {
      continue;
    }
    const bool ancestors_open = folder_ancestors_open(folder.id);
    const bool has_open = open_folder_path.contains(folder.id);
    if (!ancestors_open && !has_open) {
      continue;
    }
    // Next sibling folder with the same parent_id, for folder drag reordering.
    uint64_t next_sibling = 0;
    for (size_t nj = fi + 1; nj < model.folders.size(); ++nj) {
      if (model.folders[nj].parent_id == folder.parent_id) {
        next_sibling = model.folders[nj].id;
        break;
      }
    }
    const int visual_depth =
        static_cast<int>(std::min<uint32_t>(folder.depth, kMaxVisualFolderDepth));
    const bool unread =
        IsRssFolderId(folder.id) &&
        std::ranges::any_of(folder.items, [&](uint64_t id) {
          const auto pin =
              std::ranges::find(model.pins, id, &foundation::ItemRecord::id);
          return pin != model.pins.end() && Present(*pin).unread_count > 0;
        });
    auto folder_view = MakeFolder(folder, unread);
    if (visual_depth > 0) {
      folder_view->SetProperty(
          views::kMarginsKey,
          gfx::Insets::TLBR(0, visual_depth * kFolderIndent, 0, 0));
    }
    // A row dropped on the folder's own row goes in at its end.
    drop_zones_.push_back({.view = rows->AddChildView(std::move(folder_view)),
                           .kind = foundation::DropTargetKind::Folder,
                           .folder = folder.id,
                           .index = folder.items.size(),
                           .is_folder_row = true,
                           .parent_folder = folder.parent_id,
                           .next_folder = next_sibling});
    const bool show_items = ancestors_open && folder.open;
    // Adds a feed's row, and beneath it the posts of its open Live Folder. A
    // row that shows only because it is selected leaves them out.
    const auto add_feed_row = [&](std::unique_ptr<views::View> row,
                                  const foundation::ItemRecord& item,
                                  DropZone zone) {
      if (show_items && !model.pins_collapsed && IsRssFolderId(folder.id)) {
        const ItemPresentation feed = Present(item);
        if (feed.feed_open.value_or(false)) {
          zone.handle = row.get();
          row = MakeLiveFolder(std::move(row), item.id, feed.feed_entries);
        }
      }
      row->SetProperty(
          views::kMarginsKey,
          gfx::Insets::TLBR(0, (visual_depth + 1) * kFolderIndent, 0, 0));
      zone.view = rows->AddChildView(std::move(row));
      drop_zones_.push_back(std::move(zone));
    };
    for (size_t i = 0; i < folder.items.size(); ++i) {
      const uint64_t id = folder.items[i];
      const auto item = std::ranges::find(model.pins, id,
                                          &foundation::ItemRecord::id);
      const bool selected = id == selected_anchor;
      const bool open = is_item_open(id);
      if (item == model.pins.end() || (!show_items && !open) ||
          !pin_shown(id)) {
        continue;
      }
      if (const auto feed_split = feed_splits.find(id);
          feed_split != feed_splits.end()) {
        const auto record =
            [&](uint64_t item_id) -> const foundation::ItemRecord* {
          for (const auto* rows_of : {&model.pins, &model.temporary}) {
            const auto found = std::ranges::find(
                *rows_of, item_id, &foundation::ItemRecord::id);
            if (found != rows_of->end()) {
              return &*found;
            }
          }
          return nullptr;
        };
        const auto* left = record(feed_split->second.left);
        const auto* right = record(feed_split->second.right);
        if (left && right) {
          auto split_row = MakeSplit(*left, *right, model.selected_item_id,
                                     folder.id);
          // The row moves within its folder like the feed's own row.
          add_feed_row(
              std::move(split_row), *item,
              {.kind = foundation::DropTargetKind::Folder,
               .folder = folder.id,
               .item = id,
               .next = i + 1 < folder.items.size() ? folder.items[i + 1] : 0,
               .index = i});
          continue;
        }
      }
      add_feed_row(
          MakeItem(*item, false, selected, folder.id), *item,
          {.kind = foundation::DropTargetKind::Folder,
           .folder = folder.id,
           .item = id,
           .next = i + 1 < folder.items.size() ? folder.items[i + 1] : 0,
           .index = i});
    }
  }

  // Keep hidden Pins in the drop order when Pinned Tabs are collapsed.
  for (size_t i = 0; i < loose_pins.size(); ++i) {
    const auto& item = *loose_pins[i];
    if (!pin_shown(item.id)) {
      continue;
    }
    drop_zones_.push_back(
        {.view = rows->AddChildView(
             MakeItem(item, false, item.id == model.selected_item_id)),
         .kind = foundation::DropTargetKind::Pins,
         .item = item.id,
         .next = i + 1 < loose_pins.size() ? loose_pins[i + 1]->id : 0,
         .index = i});
  }

  // Clear appears at the divider's right end only while Today has tabs.
  // A feed's article shows in its RSS folder, not in Today.
  std::vector<uint64_t> today;
  for (const auto& item : model.temporary) {
    if (!feed_articles.contains(item.id)) {
      today.push_back(item.id);
    }
  }
  const bool divider = !today.empty();
  const uint64_t today_first = divider ? today.front() : 0;
  if (divider) {
    // Today's divider and New Tab row take drops at Today's top.
    drop_zones_.push_back(
        {.view = rows->AddChildView(MakeTodayDivider(std::move(today))),
         .kind = foundation::DropTargetKind::Today,
         .next = today_first});
  }

  auto new_tab = Button(base::BindRepeating(&Delegate::NewTab,
                                            base::Unretained(&delegate_.get())),
                        kNewTabLabel);
  new_tab->SetImageModel(
      views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(vector_icons::kAdd2Icon,
                                     ui::kColorSysOnSurface, 16));
  new_tab->SetMinSize(gfx::Size(0, kRowHeight));
  AlignRowContents(*new_tab, 16);
  TrackFocus(new_tab.get(), FocusAction::kNewTab);
  // Arc keeps 41 DIP between New Tab's center and the Space title's or the
  // first Today tab's.
  new_tab->SetProperty(views::kMarginsKey,
                       gfx::Insets::TLBR(divider ? 0 : 3, 0, 1, 0));
  new_tab_ = rows->AddChildView(std::move(new_tab));
  drop_zones_.push_back(
      {.view = new_tab_.get(),
       .kind = foundation::DropTargetKind::Today,
       .next = today_first});
  // A split shows as one row where its left tab sits; its right tab has no
  // row of its own. The row drags as one item and stands for its left tab.
  std::map<uint64_t, uint64_t> split_right;
  std::set<uint64_t> split_rights;
  for (const auto& split : model.splits) {
    if (feed_splits.contains(split.left) || feed_splits.contains(split.right)) {
      continue;  // Drawn in the feed's folder.
    }
    split_right[split.left] = split.right;
    split_rights.insert(split.right);
  }
  size_t today_index = 0;
  for (size_t i = 0; i < model.temporary.size(); ++i) {
    const auto& item = model.temporary[i];
    if (split_rights.contains(item.id) || feed_articles.contains(item.id)) {
      continue;
    }
    if (const auto pair = split_right.find(item.id);
        pair != split_right.end()) {
      const auto right = std::ranges::find(model.temporary, pair->second,
                                           &foundation::ItemRecord::id);
      if (right != model.temporary.end()) {
        today_item_ids_.push_back(item.id);
        today_item_ids_.push_back(right->id);
        const auto after = std::max(model.temporary.begin() + i, right) + 1;
        drop_zones_.push_back(
            {.view = rows->AddChildView(
                 MakeSplit(item, *right, model.selected_item_id)),
             .kind = foundation::DropTargetKind::Today,
             .item = item.id,
             .next = after != model.temporary.end() ? after->id : 0,
             .index = today_index++,
             .split_right = right->id});
        continue;
      }
    }
    today_item_ids_.push_back(item.id);
    drop_zones_.push_back({.view = rows->AddChildView(MakeItem(
                               item, false, item.id == model.selected_item_id)),
                           .kind = foundation::DropTargetKind::Today,
                           .item = item.id,
                           .next = i + 1 < model.temporary.size()
                                       ? model.temporary[i + 1].id
                                       : 0,
                           .index = today_index++});
  }
  // Open Little Arcs follow Today, as Arc lists them. None open leaves no
  // heading, row or gap.
  if (!private_window_ && !little_arcs_.empty()) {
    auto* arcs = body->AddChildView(Box(Orientation::kVertical, 2));
    arcs->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(8, 0, 0, 0));
    auto* heading =
        arcs->AddChildView(std::make_unique<views::Label>(u"Little Arc"));
    heading->SetSubpixelRenderingEnabled(false);
    heading->SetFontList(
        heading->font_list().DeriveWithWeight(gfx::Font::Weight::SEMIBOLD));
    heading->SetEnabledColor(fills.title);
    heading->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    // Its text lines up with the rows' titles.
    heading->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(4, kRowTextStart, 2, 8)));
    heading->GetViewAccessibility().SetRole(ax::mojom::Role::kHeading);
    for (const LittleArcEntry& arc : little_arcs_) {
      arcs->AddChildView(MakeLittleArc(arc));
    }
  }
  // Rows that closed or left the view leave the selection.
  if (!selected_rows_.empty()) {
    std::vector<uint64_t> order;
    for (const auto& [id, view] : selectable_rows_) {
      order.push_back(id);
    }
    const foundation::RowSelection kept = foundation::retain_row_selection(
        rust::Slice<const uint64_t>(order.data(), order.size()),
        rust::Slice<const uint64_t>(selected_rows_.data(),
                                    selected_rows_.size()),
        selection_anchor_);
    const bool dropped = kept.items.size() != selected_rows_.size();
    selected_rows_.assign(kept.items.begin(), kept.items.end());
    selection_anchor_ = kept.anchor;
    if (dropped) {
      for (const auto& [id, view] : selectable_rows_) {
        if (auto* row = views::AsViewClass<ItemRow>(view.get())) {
          row->SetMarked(std::ranges::contains(selected_rows_, id));
        }
      }
    }
  }
  if (outgoing) {
    outgoing->TakeOutgoing();
    rows->SetOutgoing(std::move(outgoing), space_slide_shift_);
    if (slide) {
      space_slide_.Start();
    }
    UpdateSpaceSlide(false);
  }

  RefreshFolderPopover();

  // Loading/title ticks rebuild rows, but leave a semantically unchanged menu
  // running. Cancel only if its item/state or Space is no longer available.
  if (menu_item_id_ && menu_runner_ && menu_runner_->IsRunning() &&
      (menu_space_id_ != current_space_id_ ||
       !std::ranges::any_of(focus_targets_, [this](const FocusTarget& target) {
         return target.id == menu_item_id_ && target.item_menu == menu_state_;
       }))) {
    menu_item_id_ = 0;
    menu_runner_->Cancel();
  }
  if (menu_folder_id_ && menu_runner_ && menu_runner_->IsRunning() &&
      (menu_space_id_ != current_space_id_ ||
       !std::ranges::any_of(folders_, [this](const FolderEntry& folder) {
         return folder.id == menu_folder_id_;
       }))) {
    menu_folder_id_ = 0;
    menu_runner_->Cancel();
  }

  if (keep_footer) {
    focus_targets_.insert(focus_targets_.end(), footer_targets_.begin(),
                          footer_targets_.end());
  } else {
    const size_t first_footer_target = focus_targets_.size();
    BuildFooter(spaces_offset, space_changed);
    footer_targets_.assign(focus_targets_.begin() + first_footer_target,
                           focus_targets_.end());
  }
  UpdateFills();
  if (pending_space_picker_ && !library_ &&
      pending_space_picker_->space == current_space_id_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<SidebarView> sidebar, PendingSpacePicker pending) {
              if (sidebar && sidebar->pending_space_picker_) {
                sidebar->OpenSpacePicker(pending.space, pending.picker,
                                         pending.hold);
              }
            },
            weak_factory_.GetWeakPtr(), *pending_space_picker_));
  }
  if (!capture_item_menu_scheduled_ && !tiles_.empty() &&
      HasMyarcTestSwitch(kCaptureItemMenu)) {
    capture_item_menu_scheduled_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&SidebarView::OpenCaptureItemMenu,
                       weak_factory_.GetWeakPtr(), 30),
        base::Milliseconds(2000));
  }
  if (!capture_drag_scheduled_ && HasMyarcTestSwitch(kCaptureDrag)) {
    capture_drag_scheduled_ = true;
    const std::vector<std::string> parts = base::SplitString(
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            kCaptureDrag),
        ":", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    uint64_t item = 0;
    uint64_t folder = 0;
    uint64_t row = 0;
    // "r<item ID>" drops above that row instead of on a folder, and "edge"
    // holds the row at the bottom edge of the rows, which scrolls them.
    const bool middle = parts.size() >= 2 && parts[1].starts_with('m');
    const bool to_row = parts.size() >= 2 &&
                        (parts[1].starts_with('r') || middle) &&
                        base::StringToUint64(parts[1].substr(1), &row);
    const bool to_edge = parts.size() >= 2 && parts[1] == "edge";
    const int page_side = parts.size() < 2           ? -1
                          : parts[1] == "pageleft"  ? 0
                          : parts[1] == "pageright" ? 1
                                                    : -1;
    if (parts.size() >= 2 && base::StringToUint64(parts[0], &item) &&
        (to_row || to_edge || page_side >= 0 ||
         base::StringToUint64(parts[1], &folder))) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&SidebarView::RunCaptureDrag,
                         weak_factory_.GetWeakPtr(), item, folder, row,
                         to_edge || (parts.size() > 2 && parts[2] == "hold"),
                         to_edge, middle, page_side),
          base::Milliseconds(2000));
    }
  }
  if (!capture_folder_popover_scheduled_ &&
      HasMyarcTestSwitch(kCaptureFolderPopover)) {
    capture_folder_popover_scheduled_ = true;
    uint64_t folder = 0;
    if (base::StringToUint64(
            base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                kCaptureFolderPopover),
            &folder)) {
      // After the seeded pages have loaded and the rows have settled.
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&SidebarView::RunCaptureFolderPopover,
                         weak_factory_.GetWeakPtr(), folder, 150),
          base::Milliseconds(5000));
    }
  }
  if (!capture_pin_scheduled_ && HasMyarcTestSwitch(kCapturePin)) {
    capture_pin_scheduled_ = true;
    const std::vector<std::string> parts = base::SplitString(
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            kCapturePin),
        ":", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    uint64_t item = 0;
    if (parts.size() == 2 && base::StringToUint64(parts[0], &item)) {
      // After the seeded page has loaded and moved on.
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&SidebarView::RunCapturePin,
                         weak_factory_.GetWeakPtr(), item, parts[1], 150),
          base::Milliseconds(5000));
    }
  }
  if (!capture_activate_scheduled_ && HasMyarcTestSwitch(kCaptureActivate)) {
    capture_activate_scheduled_ = true;
    uint64_t id = 0;
    if (base::StringToUint64(
            base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                kCaptureActivate),
            &id)) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<SidebarView> sidebar, uint64_t id) {
                if (sidebar) {
                  sidebar->delegate_->ActivateItem(id);
                }
              },
              weak_factory_.GetWeakPtr(), id),
          base::Milliseconds(1500));
    }
  }

  if (!capture_select_scheduled_ && !selectable_rows_.empty() &&
      HasMyarcTestSwitch(kCaptureSelect)) {
    capture_select_scheduled_ = true;
    const std::vector<std::string> clicks = base::SplitString(
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            kCaptureSelect),
        ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    for (size_t i = 0; i < clicks.size(); ++i) {
      uint64_t id = 0;
      const std::string& click = clicks[i];
      if (click.size() < 2 || (click[0] != 'c' && click[0] != 's') ||
          !base::StringToUint64(click.substr(1), &id)) {
        continue;
      }
      const int flags =
          click[0] == 's' ? ui::EF_SHIFT_DOWN : ui::EF_COMMAND_DOWN;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<SidebarView> sidebar, uint64_t id, int flags) {
                if (!sidebar) {
                  return;
                }
                const ui::MouseEvent event(
                    ui::EventType::kMouseReleased, gfx::Point(kRowTextStart, 8),
                    gfx::Point(kRowTextStart, 8), base::TimeTicks::Now(),
                    flags | ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
                LOG(WARNING) << "myarc-capture-select " << id << " " << flags;
                sidebar->ClickItem(id, false, false, event);
              },
              weak_factory_.GetWeakPtr(), id, flags),
          base::Milliseconds(3000 + 500 * static_cast<int>(i)));
    }
  }

  scroll->RegisterPostLayoutCallback(base::BindRepeating(
      [](base::WeakPtr<SidebarView> sidebar, std::optional<gfx::PointF>& offset,
         views::ScrollView* scroll) {
        if (auto saved = std::exchange(offset, std::nullopt)) {
          scroll->ScrollToOffset(*saved);
          // A tab opened below the visible rows would otherwise show its page
          // with no row in sight.
          if (sidebar && std::exchange(sidebar->reveal_active_row_, false)) {
            sidebar->RevealActiveRow();
          }
          // The restoration notifies like a scroll does, and a rebuild is not
          // the user scrolling, so the folder panel's close-on-scroll starts
          // after it.
          if (sidebar) {
            sidebar->WatchRowsScroll(scroll);
          }
        }
      },
      weak_factory_.GetWeakPtr(), base::OwnedRef(std::optional(offset))));
  if (focus) {
    const auto target = std::ranges::find_if(
        focus_targets_, [&focus](const FocusTarget& target) {
          return target.action == focus->first && target.id == focus->second;
        });
    const auto current_space =
        std::ranges::find_if(focus_targets_, [this](const FocusTarget& target) {
          return target.action == FocusAction::kSpaces &&
                 target.id == current_space_id_;
        });
    views::View* restore = target != focus_targets_.end() ? target->view.get()
                           : current_space != focus_targets_.end()
                               ? current_space->view.get()
                               : spaces_scroll_->contents();
    restore->RequestFocus();
  }
}

PlayerUpdate SidebarView::PlayerCallback() {
  return base::BindRepeating(
      [](base::WeakPtr<SidebarView> sidebar, MiniPlayerState state) {
        if (!sidebar) {
          return;
        }
        sidebar->player_state_ = std::move(state);
        if (sidebar->player_ && !sidebar->create_panel_) {
          sidebar->player_->Update(sidebar->player_state_);
        }
      },
      weak_factory_.GetWeakPtr());
}

void SidebarView::BuildFooter(const gfx::PointF& spaces_offset,
                              bool space_changed) {
  footer_profile_groups_.clear();
  footer_profile_drag_.reset();
  footer_drop_indicator_ = nullptr;
  footer_spaces_ = spaces_;
  footer_other_spaces_ = other_spaces_;
  footer_own_shortcut_offset_ = own_shortcut_offset_;
  footer_total_keyboard_spaces_ = total_keyboard_spaces_;
  footer_space_id_ = current_space_id_;
  footer_control_client_ = control_client_;
  footer_region_ = AddChildView(Box(Orientation::kVertical, 8));
  player_ = footer_region_->AddChildView(std::make_unique<MiniPlayerView>());
  player_->Update(player_state_);
  auto* footer = footer_region_->AddChildView(Box(Orientation::kHorizontal, 4));
  // Arc's footer controls sit 2 DIP higher than the sidebar's bottom inset.
  footer->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 2, 0));
  static_cast<views::BoxLayout*>(footer->GetLayoutManager())
      ->set_cross_axis_alignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  auto library = IconButton<LibraryButton>(
      base::BindRepeating(
          [](base::WeakPtr<SidebarView> sidebar) {
            // Arc drops the downloads stack with the view swap, unanimated.
            if (sidebar && sidebar->downloads_stack_) {
              sidebar->downloads_stack_->HideNow();
            }
            // Opening removes this button; let its press handler unwind. A
            // second click queued meanwhile must not reset the section.
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(
                               [](base::WeakPtr<SidebarView> sidebar) {
                                 if (sidebar && !sidebar->library_) {
                                   sidebar->OpenLibrary();
                                 }
                               },
                               sidebar));
          },
          weak_factory_.GetWeakPtr()),
      nullptr);
  // Private windows have no Library: its Spaces and archive aren't theirs.
  library->SetVisible(!private_window_);
  // Arc's Shift-Cmd-L would clash with Chromium's View > Collapse Tabs, so the
  // tooltip shows no shortcut.
  library->SetFooterTooltip(footer_tooltip_->GetWeakPtr(),
                            {u"View Library", {}, /*beside=*/true});
  library->SetHoverChangedCallback(base::BindRepeating(
      [](base::WeakPtr<SidebarView> sidebar, bool hovered) {
        if (sidebar && sidebar->downloads_stack_) {
          sidebar->downloads_stack_->SetAnchorHovered(hovered);
        }
      },
      weak_factory_.GetWeakPtr()));
  library->GetViewAccessibility().SetName(u"View Library");
  TrackFocus(library.get(), FocusAction::kLibrary);
  // Right after the Library closes, its glow settles back into the box.
  if (std::exchange(library_closed_, false)) {
    library->SettleFromGlow();
  }
  footer->AddChildView(std::move(library));
  spaces_scroll_ = footer->AddChildView(std::make_unique<views::ScrollView>());
  spaces_scroll_->SetBackgroundColor(std::nullopt);
  spaces_scroll_->SetVerticalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  spaces_scroll_->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kHiddenButEnabled);
  spaces_scroll_->SetTreatAllScrollEventsAsHorizontal(true);
  spaces_scroll_->SetUseContentsPreferredSize(true);
  // Arc draws no hairline where the Spaces overflow the strip.
  spaces_scroll_->SetDrawOverflowIndicator(false);
  // Keep all footer controls on one 32-DIP line while retaining wheel/focus
  // scrolling and the current-Space reveal callback.
  spaces_scroll_->SetPreferredSize(gfx::Size(0, 32));
  // Like Arc, Space glyphs follow the Library and Create sits at the right.
  auto* spaces = spaces_scroll_->SetContents(std::make_unique<SpaceStrip>());
  spaces->GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  spaces->GetViewAccessibility().SetName(u"Spaces");
  views::View* current_button = nullptr;
  // With one Space, Arc's footer shows no Space glyph. Other Profiles'
  // Spaces count too.
  // Private windows have one Space and switch to none.
  const bool show_spaces =
      !private_window_ && (spaces_.size() > 1 || !other_spaces_.empty());
  // This Profile's Spaces, agent Space last, wherever it sits in the Spaces'
  // order.
  std::vector<size_t> order;
  for (size_t index = 0; index < spaces_.size(); ++index) {
    if (!spaces_[index].agent) {
      order.push_back(index);
    }
  }
  for (size_t index = 0; index < spaces_.size(); ++index) {
    if (spaces_[index].agent) {
      order.push_back(index);
    }
  }
  const size_t keyboard_spaces =
      std::ranges::count(spaces_, false, &SpaceEntry::agent);
  const auto make_own = [&](size_t position) {
    const size_t index = order[position];
    const uint64_t space_id = spaces_[index].id;
    const std::u16string& space_name = spaces_[index].name;
    const bool agent = spaces_[index].agent;
    const bool current = space_id == current_space_id_;
    // Button presses request a switch; only a Rust snapshot changes selection.
    auto choice = IconButton<FooterButton>(
        base::BindRepeating(&Delegate::SelectSpace,
                            base::Unretained(&delegate_.get()), space_id),
        nullptr);
    const bool controlled = agent && !control_client_.empty();
    ui::ImageModel glyph = SpaceGlyph(spaces_[index].icon, current,
                                      GetFills(GetColorProvider()), agent);
    choice->SetImageModel(views::Button::STATE_NORMAL,
                          controlled ? ActiveGlyph(glyph, GetColorProvider())
                                     : glyph);
    // Arc spaces its Space dots 34 DIP apart.
    choice->SetMinSize(gfx::Size(34, 32));
    choice->SetMaxSize(gfx::Size(34, 32));
    choice->SetPreferredSize(gfx::Size(34, 32));
    if (current) {
      current_button = choice.get();
    }
    // Ctrl-1 to Ctrl-8 select those Spaces and Ctrl-9 the last one, in global
    // Profile + Space order. The agent Space takes no number.
    FooterTooltip::Content tooltip = {
        controlled ? control_client_ + u" is controlling the Agent Space"
        : agent    ? u"Agent Space"
                   : space_name,
        {}};
    const size_t global_position = own_shortcut_offset_ + position;
    const size_t total_spaces =
        std::max(total_keyboard_spaces_, own_shortcut_offset_ + keyboard_spaces);
    if (!agent && global_position < 8) {
      tooltip.keys = {kControlKey, base::NumberToString16(global_position + 1)};
    } else if (!agent && global_position + 1 == total_spaces) {
      tooltip.keys = {kControlKey, u"9"};
    }
    choice->SetFooterTooltip(footer_tooltip_->GetWeakPtr(), std::move(tooltip));
    choice->GetViewAccessibility().SetName(
        (agent ? u"Agent Space: " : u"Space: ") + space_name +
        (controlled ? u", " + control_client_ + u" is controlling it" : u""));
    // Right-click offers the Space menu, and Stop while it is controlled; a
    // click still selects the Space.
    choice->set_context_menu_controller(this);
    choice->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
    choice->GetViewAccessibility().SetRole(ax::mojom::Role::kToggleButton);
    choice->GetViewAccessibility().SetCheckedState(
        current ? ax::mojom::CheckedState::kTrue
                : ax::mojom::CheckedState::kFalse);
    TrackFocus(choice.get(), FocusAction::kSpaces, space_id);
    return choice;
  };
  // Other Profiles' Spaces show their Profile in the tooltip; only the
  // global order numbers them.
  const auto make_other = [&](size_t index) {
    const OtherSpaceEntry& other = other_spaces_[index];
    // Profiles before this one sit left of its Spaces in the footer and slide
    // in from the left; the rest, and agent Spaces, sit right of them.
    bool is_before = false;
    size_t seen = 0;
    for (const OtherSpaceEntry& entry : other_spaces_) {
      if (!entry.agent && seen++ < own_shortcut_offset_ &&
          entry.profile_dir == other.profile_dir) {
        is_before = true;
        break;
      }
    }
    const int direction = !other.agent && is_before ? -1 : 1;
    auto choice = IconButton<FooterButton>(
        base::BindRepeating(&Delegate::SwitchToSpaceInProfile,
                            base::Unretained(&delegate_.get()),
                            other.profile_dir, other.space_id, direction),
        nullptr);
    ui::ImageModel glyph = SpaceGlyph(other.icon, false,
                                      GetFills(GetColorProvider()), other.agent);
    if (other.agent && !control_client_.empty()) {
      glyph = ActiveGlyph(glyph, GetColorProvider());
    }
    choice->SetImageModel(views::Button::STATE_NORMAL, glyph);
    choice->SetMinSize(gfx::Size(34, 32));
    choice->SetMaxSize(gfx::Size(34, 32));
    choice->SetPreferredSize(gfx::Size(34, 32));
    const bool controlled = other.agent && !control_client_.empty();
    FooterTooltip::Content tooltip = {
        controlled  ? control_client_ + u" is controlling the Agent Space"
        : other.agent ? u"Agent Space"
                      : other.name + u" \u00B7 " + other.profile_name,
        {}};
    if (other.shortcut_number > 0) {
      tooltip.keys = {kControlKey,
                      base::NumberToString16(other.shortcut_number)};
    }
    choice->SetFooterTooltip(footer_tooltip_->GetWeakPtr(), std::move(tooltip));
    choice->GetViewAccessibility().SetName(
        other.agent ? u"Agent Space: " + other.name +
                          (controlled
                               ? u", " + control_client_ + u" is controlling it"
                               : u"")
                    : u"Space: " + other.name +
                          u", Profile: " + other.profile_name);
    // Right-click offers the Space menu; its commands switch to the Space.
    // The Agent Profile's agent Space has none.
    if (!other.agent) {
      choice->set_context_menu_controller(this);
      choice->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
    }
    TrackFocus(choice.get(), FocusAction::kOtherSpace, index);
    return choice;
  };
  // Every window lays the Spaces out in the same global Profile + Space order,
  // so a glyph keeps its place as the Space or Profile in use changes: a group
  // per Profile, this Profile's tinted, then the agent Spaces in the same
  // Profile order. Other Profiles come in that order too, and the first
  // own_shortcut_offset_ of their Spaces belong to Profiles before this one.
  std::set<std::string_view> before;
  size_t counted = 0;
  for (const OtherSpaceEntry& other : other_spaces_) {
    if (!other.agent && counted++ < own_shortcut_offset_) {
      before.insert(other.profile_dir);
    }
  }
  const bool grouped = std::ranges::any_of(
      other_spaces_, [](const OtherSpaceEntry& other) { return !other.agent; });
  ProfileGroup* group = nullptr;
  std::string_view group_dir;
  const auto add_others = [&](bool agents, bool before_own) {
    for (size_t index = 0; index < other_spaces_.size(); ++index) {
      const OtherSpaceEntry& other = other_spaces_[index];
      if (other.agent != agents ||
          before.contains(other.profile_dir) != before_own) {
        continue;
      }
      if (agents) {
        spaces->AddChildView(make_other(index));
        continue;
      }
      if (!group || other.profile_dir != group_dir) {
        group = spaces->AddChildView(std::make_unique<ProfileGroup>(
            footer_tooltip_->GetWeakPtr(), other.profile_name,
            other.profile_name, /*tinted=*/false));
        group_dir = other.profile_dir;
        footer_profile_groups_.push_back({other.profile_dir, group});
      }
      group->AddChildView(make_other(index));
    }
  };
  ProfileGroup* own_group = nullptr;
  const auto add_own = [&](bool agents) {
    for (size_t position = 0; position < order.size(); ++position) {
      if (spaces_[order[position]].agent != agents) {
        continue;
      }
      auto choice = make_own(position);
      if (agents || !grouped) {
        spaces->AddChildView(std::move(choice));
        continue;
      }
      if (!own_group) {
        own_group = spaces->AddChildView(std::make_unique<ProfileGroup>(
            footer_tooltip_->GetWeakPtr(), u"This Profile's Spaces",
            u"This Profile", /*tinted=*/true));
        if (!own_profile_dir_.empty()) {
          footer_profile_groups_.push_back({own_profile_dir_, own_group});
        }
      }
      // A smaller hover tile, inside the capsule.
      choice->SetTileStyle(24.0f, 12.0f);
      own_group->AddChildView(std::move(choice));
    }
  };
  if (show_spaces) {
    add_others(/*agents=*/false, /*before_own=*/true);
    add_own(/*agents=*/false);
    add_others(/*agents=*/false, /*before_own=*/false);
    add_others(/*agents=*/true, /*before_own=*/true);
    add_own(/*agents=*/true);
    add_others(/*agents=*/true, /*before_own=*/false);
  }
  // Non-layer ScrollViews need an explicit contents size too.
  spaces->SizeToPreferredSize();
  static_cast<views::BoxLayout*>(footer->GetLayoutManager())
      ->SetFlexForView(spaces_scroll_, 1);
  spaces_scroll_->RegisterPostLayoutCallback(base::BindRepeating(
      [](std::optional<gfx::PointF>& offset, bool reveal_current,
         views::View* current, views::ScrollView* scroll) {
        if (auto saved = std::exchange(offset, std::nullopt)) {
          scroll->ScrollToOffset(*saved);
          if (reveal_current && current) {
            current->ScrollViewToVisible();
          }
        }
      },
      base::OwnedRef(std::optional(spaces_offset)), space_changed,
      // The button is in the scroll view's contents, which go with it.
      base::Unretained(current_button)));

  // The button draws its plus and turns it into a cross with the menu. In a
  // private window it opens a new tab instead.
  auto create = IconButton<CreateButton>(
      private_window_
          ? base::BindRepeating(
                [](base::WeakPtr<SidebarView> sidebar, const ui::Event&) {
                  if (sidebar) {
                    sidebar->delegate_->NewTab();
                  }
                },
                weak_factory_.GetWeakPtr())
          : base::BindRepeating(&SidebarView::ShowCreateMenu,
                                weak_factory_.GetWeakPtr()),
      nullptr);
  // No shortcut opens the creation menu. SetCreateMenuOpen sets the tooltip.
  create->GetViewAccessibility().SetName(private_window_ ? u"New Private Tab"
                                                         : u"Create Space");
  if (!private_window_) {
    create->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
  }
  TrackFocus(create.get(), FocusAction::kCreate);
  create_button_ = footer->AddChildView(std::move(create));
  footer_ = footer;
  // Last, so they paint over the rows.
  downloads_stack_ = AddChildView(std::make_unique<DownloadsStack>(*delegate_));
  downloads_stack_->SetProperty(views::kViewIgnoredByLayoutKey, true);
  create_menu_ = AddChildView(std::make_unique<CreateMenu>(
      base::BindRepeating(
          [](base::WeakPtr<SidebarView> sidebar, CreateMenu::Item item) {
            if (sidebar) {
              sidebar->ChooseCreateItem(static_cast<int>(item));
            }
          },
          weak_factory_.GetWeakPtr()),
      base::BindRepeating(&SidebarView::SetCreateMenuOpen,
                          weak_factory_.GetWeakPtr())));
  create_menu_->SetProperty(views::kViewIgnoredByLayoutKey, true);
  create_menu_open_ = false;
  if (!capture_menu_scheduled_ && HasMyarcTestSwitch(kCaptureCreateMenu)) {
    capture_menu_scheduled_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<SidebarView> sidebar) {
              if (sidebar && sidebar->create_menu_ && sidebar->create_button_) {
                sidebar->create_menu_->Open(*sidebar->create_button_,
                                            /*hold=*/true);
              }
            },
            weak_factory_.GetWeakPtr()),
        base::Milliseconds(2000));
  }
}

std::u16string SidebarView::GetCreateTooltipForTesting() const {
  const auto target = std::ranges::find(focus_targets_, FocusAction::kCreate,
                                        &FocusTarget::action);
  return target == focus_targets_.end()
             ? std::u16string()
             : static_cast<FooterButton*>(target->view.get())
                   ->footer_tooltip()
                   .label;
}

void SidebarView::OpenSpacePicker(uint64_t space_id,
                                  SpacePicker picker,
                                  bool hold) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_space_picker_.reset();
  if (space_picker_widget_ && !space_picker_widget_->IsClosed()) {
    space_picker_widget_->Close();
  }
  if (space_picker_widget_) {
    OnSpacePickerClosed();
  }
  if (!GetWidget() || create_panel_) {
    return;
  }
  const auto heading =
      std::ranges::find_if(focus_targets_, [this](const FocusTarget& focus) {
        return focus.action == FocusAction::kRename &&
               focus.id == current_space_id_ && focus.view;
      });
  if (library_ || space_id != current_space_id_ ||
      heading == focus_targets_.end()) {
    // SetModel opens it once the rows show the Space.
    pending_space_picker_ = {.space = space_id, .picker = picker, .hold = hold};
    return;
  }
  const auto space =
      std::ranges::find(spaces_, current_space_id_, &SpaceEntry::id);
  if (space == spaces_.end()) {
    return;
  }
  space_picker_space_ = current_space_id_;
  space_picker_theme_ = space_theme_;
  space_picker_theme_changed_ = false;
  const bool dark =
      !GetColorProvider() ||
      color_utils::IsDark(GetColorProvider()->GetColor(ui::kColorSysSurface));
  // Arc opens both popovers beside the sidebar. The title is the anchor;
  // when a refresh rebuilds it, the popover stays where it is.
  const bool theme = picker == SpacePicker::kTheme;
  space_picker_delegate_ = MakeSpacePickerPopover(
      heading->view.get(),
      theme ? views::BubbleBorder::LEFT_CENTER : views::BubbleBorder::TOP_LEFT,
      theme ? u"Space theme" : u"Space icon", dark, hold);
  SpaceThemePickerView* theme_view = nullptr;
  if (theme) {
    theme_view = space_picker_delegate_->SetContentsView(
        std::make_unique<SpaceThemePickerView>(
            space_theme_, base::BindRepeating(&SidebarView::PickSpaceTheme,
                                              weak_factory_.GetWeakPtr())));
  } else {
    auto* view = space_picker_delegate_->SetContentsView(
        std::make_unique<SpaceIconPickerView>(
            space->icon, base::BindOnce(&SidebarView::PickSpaceIcon,
                                        weak_factory_.GetWeakPtr())));
    space_picker_delegate_->SetInitiallyFocusedView(view->search());
  }
  space_picker_widget_ = views::BubbleDialogDelegate::CreateBubble(
      space_picker_delegate_.get(),
      base::IgnoreArgs<views::Widget::ClosedReason>(base::BindOnce(
          &SidebarView::OnSpacePickerClosed, weak_factory_.GetWeakPtr())));
  ShowSpacePickerPopover(*space_picker_widget_, hold);
  if (hold && theme_view) {
    theme_view->Select(1, 60);
  }
}

void SidebarView::CloseSpacePicker() {
  if (space_picker_widget_ && !space_picker_widget_->IsClosed()) {
    space_picker_widget_->Close();
  }
}

void SidebarView::PickSpaceTheme(std::optional<SpaceTheme> theme) {
  space_picker_theme_ = theme;
  space_picker_theme_changed_ = true;
  if (GetWidget()) {
    SetSidebarTheme(*GetWidget(), space_picker_theme_, /*fade=*/false);
  }
}

void SidebarView::PickSpaceIcon(SpaceIconChoice icon) {
  // The popover closes synchronously and OnSpacePickerClosed clears
  // space_picker_space_, so read it first.
  const uint64_t space = space_picker_space_;
  if (space_picker_widget_) {
    space_picker_widget_->Close();
  }
  if (IsBundledSpaceIcon(icon) && space) {
    // Saving rebuilds the rows; the popover is already closing.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<SidebarView> sidebar, uint64_t space,
               SpaceIconChoice icon) {
              if (sidebar) {
                sidebar->delegate_->SetSpaceIcon(space, icon);
              }
            },
            weak_factory_.GetWeakPtr(), space, std::move(icon)));
  }
}

void SidebarView::OnSpacePickerClosed() {
  ReleaseSpacePickerPopover(space_picker_widget_, space_picker_delegate_);
  const uint64_t space = std::exchange(space_picker_space_, 0);
  if (!space_picker_theme_changed_ || !space) {
    return;
  }
  space_picker_theme_changed_ = false;
  // The last chip and opacity picked become the Space's theme; the refresh
  // that follows tints the sidebar with it.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<SidebarView> sidebar, uint64_t space,
                        std::optional<SpaceTheme> theme) {
                       if (sidebar) {
                         sidebar->delegate_->SetSpaceTheme(space, theme);
                       }
                     },
                     weak_factory_.GetWeakPtr(), space, space_picker_theme_));
}

void SidebarView::OpenSpaceMenuForCapture(bool footer, int tries) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tries <= 0) {
    return;
  }
  // As with the item menu, a background app's menu closes on input
  // elsewhere, so reopen it until the capture has had its chance.
  if (!menu_runner_ || !menu_runner_->IsRunning()) {
    const FocusAction action =
        footer ? FocusAction::kSpaces : FocusAction::kRename;
    for (const auto& focus : focus_targets_) {
      if (focus.action == action && focus.id == current_space_id_ &&
          focus.view) {
        focus.view->ShowContextMenu(
            focus.view->GetBoundsInScreen().CenterPoint(),
            ui::mojom::MenuSourceType::kMouse);
        break;
      }
    }
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&SidebarView::OpenSpaceMenuForCapture,
                     weak_factory_.GetWeakPtr(), footer, tries - 1),
      base::Milliseconds(300));
}

void SidebarView::ShowFooterTooltipForCapture(std::string_view target) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // An open Library replaces the footer; its Exit Library tile stands in once
  // the Library's opening motion has settled.
  if (library_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<SidebarView> sidebar) {
              if (sidebar && sidebar->library_) {
                sidebar->library_->ShowExitTooltipNow();
              }
            },
            weak_factory_.GetWeakPtr()),
        base::Milliseconds(500));
    return;
  }
  const FocusAction action = target == "space"    ? FocusAction::kSpaces
                             : target == "create" ? FocusAction::kCreate
                                                  : FocusAction::kLibrary;
  for (const auto& focus : focus_targets_) {
    if (focus.action == action &&
        (action != FocusAction::kSpaces || focus.id == current_space_id_)) {
      if (auto* button = views::AsViewClass<FooterButton>(focus.view.get())) {
        button->ShowFooterTooltipNow();
      }
      return;
    }
  }
}

void SidebarView::RefreshDownloadsStack() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (downloads_stack_) {
    downloads_stack_->Refresh();
  }
}

void SidebarView::ShowDownloadsStackForCapture() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (downloads_stack_) {
    downloads_stack_->ShowNow();
  }
}

void SidebarView::AddedToWidget() {
  views::View::AddedToWidget();
  if (!create_panel_) {
    SetSidebarTheme(*GetWidget(), space_theme_, /*fade=*/false);
  }
}

void SidebarView::Layout(PassKey) {
  LayoutSuperclass<views::View>(this);
  if (library_ && library_exit_.is_animating() && parent()) {
    // The Library keeps its width and leads the parent's narrowing edge.
    const int library_width = library_->GetPreferredSize().width();
    const int closed = std::max(0, library_width - parent()->width());
    library_->SetBounds(-base::ClampRound(kLibraryExitSpeed * closed), 0,
                        library_width, height());
  }
  if (downloads_stack_ && footer_) {
    // Keep downloads above both the player and the footer buttons. A short
    // window clips the oldest rows rather than placing the stack above it.
    const int height =
        std::clamp(downloads_stack_->GetPreferredSize().height(), 0,
                   std::max(footer_region_->y(), 0));
    downloads_stack_->SetBounds(kSidebarInsets.left(), footer_region_->y() - height,
                                width() - kSidebarInsets.width(), height);
  }
  if (create_menu_ && footer_) {
    // The Create button is the footer's last control, at its right end.
    const int button_right = width() - kSidebarInsets.right();
    const int button_center = button_right - 16;
    create_menu_->Place(button_right - kCreateMenuRightInset,
                        footer_region_->y() + footer_->y() - kCreateMenuGap,
                        button_center - kCreateMenuNotchShift);
  }
}

void SidebarView::AnimationProgressed(const gfx::Animation* animation) {
  if (animation == &space_slide_) {
    UpdateSpaceSlide(false);
    return;
  }
  const base::TimeDelta elapsed =
      kLibraryExit * library_exit_.GetCurrentValue();
  if (library_) {
    if (elapsed < kRowsSwap) {
      InvalidateLayout();
      return;
    }
    // The rows rebuild under a transparent layer and fade in; until the
    // layer goes they take no clicks.
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    layer()->SetOpacity(0);
    SetCanProcessEventsWithinSubtree(false);
    auto weak = weak_factory_.GetWeakPtr();
    FinishCloseLibrary(LibraryHasFocus());
    if (!weak) {
      return;
    }
  }
  if (layer()) {
    layer()->SetOpacity(
        std::clamp((elapsed - kRowsSwap) / kRowsFadeIn, 0.0, 1.0));
  }
}

void SidebarView::AnimationEnded(const gfx::Animation* animation) {
  if (animation == &space_slide_) {
    UpdateSpaceSlide(true);
    return;
  }
  if (library_) {
    auto weak = weak_factory_.GetWeakPtr();
    FinishCloseLibrary(LibraryHasFocus());
    if (!weak) {
      return;
    }
  }
  AnimationCanceled(animation);
}

void SidebarView::AnimationCanceled(const gfx::Animation* animation) {
  if (animation == &space_slide_) {
    UpdateSpaceSlide(true);
    return;
  }
  if (layer()) {
    DestroyLayer();
  }
  SetCanProcessEventsWithinSubtree(true);
}

void SidebarView::UpdateSpaceSlide(bool done) {
  if (!space_rows_) {
    return;
  }
  if (done) {
    space_rows_->TakeOutgoing();
    if (space_rows_->layer()) {
      space_rows_->DestroyLayer();
    }
    return;
  }
  if (!space_rows_->layer()) {
    space_rows_->SetPaintToLayer();
    space_rows_->layer()->SetFillsBoundsOpaquely(false);
  }
  // The rows may not be laid out yet; the sidebar's inner width is theirs.
  const double left = 1.0 - gfx::Tween::CalculateValue(
                                gfx::Tween::EASE_OUT,
                                space_slide_.GetCurrentValue());
  gfx::Transform transform;
  transform.Translate(
      -space_slide_shift_ * (width() - kSidebarInsets.width()) * left, 0);
  space_rows_->layer()->SetTransform(transform);
}

gfx::Rect SidebarView::GetSpaceRowsBoundsInWidget() const {
  if (!space_rows_ || !space_rows_->GetWidget() || library_ || create_panel_) {
    return gfx::Rect();
  }
  return space_rows_->ConvertRectToWidget(space_rows_->GetVisibleBounds());
}

bool SidebarView::IsPositionInWindowCaption(const gfx::Point& point) {
  // Anything that takes a click, paints a fill of its own like a selected
  // row, or holds the Favorites' tiles, gaps included, keeps the press. The
  // creation menu paints its panel and takes its rows' clicks itself.
  for (const views::View* view = GetEventHandlerForPoint(point);
       view && view != this; view = view->parent()) {
    if (view == create_menu_) {
      return false;
    }
    if (std::ranges::any_of(tiles_, [view](const auto& tile) {
          return tile.first && tile.first->parent() == view;
        })) {
      return false;
    }
    if (views::IsViewClass<views::Button>(view) ||
        views::IsViewClass<views::Textfield>(view) ||
        views::IsViewClass<views::ScrollBar>(view) || view->GetBackground()) {
      return false;
    }
  }
  return true;
}

void SidebarView::RevealActiveRow() {
  // Rows never move under a drag.
  if (!row_drag_) {
    RevealCurrentRow();
  }
}

void SidebarView::RevealCurrentRow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (library_ || create_panel_ || !active_item_id_) {
    return;
  }
  const auto current =
      std::ranges::find_if(focus_targets_, [this](const FocusTarget& target) {
        return target.action == FocusAction::kActivate &&
               target.id == active_item_id_;
      });
  if (current != focus_targets_.end() && current->view) {
    current->view->ScrollViewToVisible();
  }
}

void SidebarView::SlideInSpace(const gfx::ImageSkia& outgoing,
                               const gfx::Point& origin,
                               int shift) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!space_rows_ || outgoing.isNull() ||
      gfx::Animation::PrefersReducedMotion() || !IsDrawn()) {
    return;
  }
  // The picture starts where it showed in the other window, which has this
  // window's frame, however far each sidebar is scrolled. Whatever showed
  // above these rows' top is cut, as the rows' layer is.
  int top = origin.y() - space_rows_->ConvertRectToWidget(gfx::Rect()).y();
  gfx::ImageSkia picture = outgoing;
  if (top < 0) {
    if (-top >= outgoing.height()) {
      return;
    }
    picture = gfx::ImageSkiaOperations::ExtractSubset(
        outgoing,
        gfx::Rect(0, -top, outgoing.width(), outgoing.height() + top));
    top = 0;
  }
  // The picture takes the outgoing rows' place, so the slide is the same.
  auto rows = std::make_unique<SpaceRows>();
  auto* image = rows->AddChildView(std::make_unique<views::ImageView>(
      ui::ImageModel::FromImageSkia(picture)));
  image->SetHorizontalAlignment(views::ImageViewBase::Alignment::kLeading);
  image->SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(top, 0, 0, 0)));
  space_slide_.Stop();
  space_slide_shift_ = shift;
  space_rows_->SetOutgoing(std::move(rows), shift);
  space_slide_.Start();
  UpdateSpaceSlide(false);
}

base::TimeDelta SidebarView::SettleRows(base::TimeDelta delay) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  constexpr size_t kSettleRows = 8;
  constexpr float kSettleRise = 12;
  constexpr base::TimeDelta kSettleStagger = base::Milliseconds(35);
  constexpr base::TimeDelta kSettleDuration = base::Milliseconds(300);
  EndSettle();
  if (gfx::Animation::PrefersReducedMotion() || library_ || create_panel_ ||
      !IsDrawn()) {
    return base::TimeDelta();
  }
  // Only rows that show, so a long Space costs no more than a short one.
  std::vector<views::View*> rows;
  for (const auto& [id, row] : selectable_rows_) {
    if (rows.size() == kSettleRows) {
      break;
    }
    if (row->IsDrawn() && !row->GetVisibleBounds().IsEmpty()) {
      rows.push_back(row);
    }
  }
  if (rows.empty()) {
    return base::TimeDelta();
  }
  views::AnimationBuilder builder;
  builder
      .SetPreemptionStrategy(
          ui::LayerAnimator::IMMEDIATELY_ANIMATE_TO_NEW_TARGET)
      .OnEnded(
          base::BindOnce(&SidebarView::EndSettle, weak_factory_.GetWeakPtr()))
      .OnAborted(
          base::BindOnce(&SidebarView::EndSettle, weak_factory_.GetWeakPtr()));
  views::AnimationSequenceBlock* block = &builder.Once();
  for (size_t i = 0; i < rows.size(); ++i) {
    views::View* row = rows[i];
    if (!row->layer()) {
      row->SetPaintToLayer();
      row->layer()->SetFillsBoundsOpaquely(false);
      settling_rows_.push_back(std::make_unique<views::ViewTracker>(row));
    }
    row->layer()->SetOpacity(0);
    row->layer()->SetTransform(gfx::Transform::MakeTranslation(0, kSettleRise));
    block = &block->At(delay + kSettleStagger * static_cast<int>(i))
                 .SetDuration(kSettleDuration)
                 .SetOpacity(row->layer(), 1.f, gfx::Tween::EASE_OUT)
                 .SetTransform(row->layer(), gfx::Transform(),
                               gfx::Tween::EASE_OUT);
  }
  return delay + kSettleStagger * static_cast<int>(rows.size() - 1) +
         kSettleDuration;
}

void SidebarView::EndSettle() {
  for (const auto& tracker : std::exchange(settling_rows_, {})) {
    if (views::View* row = tracker->view(); row && row->layer()) {
      row->layer()->GetAnimator()->StopAnimating();
      row->DestroyLayer();
    }
  }
}

void SidebarView::SetNewTabIntent(bool intent) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  new_tab_intent_ = intent;
  UpdateFills();
}

void SidebarView::OnThemeChanged() {
  views::View::OnThemeChanged();
  // The rows' colors come from the theme, so the next SetModel rebuilds.
  rows_inputs_.reset();
  UpdateFills();
}

void SidebarView::ClickItem(uint64_t id,
                            bool back,
                            bool tile,
                            const ui::Event& event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsLittleArcClick(event)) {
    const auto* row = RowMenuState(id);
    if (row && delegate_->OpenItemInLittleArc(GURL(row->url))) {
      return;
    }
  }
  const bool range = event.IsShiftDown();
  if ((range || event.IsCommandDown()) &&
      std::ranges::contains(selectable_rows_, id,
                     &decltype(selectable_rows_)::value_type::first)) {
    std::vector<uint64_t> order;
    for (const auto& [row, view] : selectable_rows_) {
      order.push_back(row);
    }
    const foundation::RowSelection selection = foundation::click_row_selection(
        rust::Slice<const uint64_t>(order.data(), order.size()),
        rust::Slice<const uint64_t>(selected_rows_.data(),
                                    selected_rows_.size()),
        selection_anchor_, active_item_id_, id, range);
    selected_rows_.assign(selection.items.begin(), selection.items.end());
    selection_anchor_ = selection.anchor;
    UpdateRowSelection();
    return;
  }
  // A plain click ends the selection and acts as before.
  selection_anchor_ = 0;
  if (!selected_rows_.empty()) {
    selected_rows_.clear();
    UpdateRowSelection();
  }
  const bool on_icon = tile || !event.IsLocatedEvent() ||
                       event.AsLocatedEvent()->x() < kRowTextStart;
  // Either can rebuild the rows. Touch no members after.
  if (back && on_icon) {
    delegate_->ResetItem(id);
  } else {
    delegate_->ActivateItem(id);
  }
}

void SidebarView::UpdateRowSelection() {
  if (HasMyarcTestSwitch(kCaptureSelect)) {
    std::vector<std::string> ids;
    for (const uint64_t id : selected_rows_) {
      ids.push_back(base::NumberToString(id));
    }
    LOG(WARNING) << "myarc-row-selection " << base::JoinString(ids, ",");
  }
  for (const auto& [id, view] : selectable_rows_) {
    if (auto* row = views::AsViewClass<ItemRow>(view.get())) {
      row->SetMarked(std::ranges::contains(selected_rows_, id));
    }
  }
  UpdateFills();
}

const SidebarView::ItemMenuState* SidebarView::RowMenuState(
    uint64_t id) const {
  const auto target =
      std::ranges::find_if(focus_targets_, [id](const FocusTarget& target) {
        return target.action == FocusAction::kActivate && target.id == id &&
               target.item_menu;
      });
  return target != focus_targets_.end() ? &*target->item_menu : nullptr;
}

std::u16string SidebarView::RowUrls(const std::vector<uint64_t>& ids) const {
  std::vector<std::u16string> urls;
  for (const uint64_t id : ids) {
    if (const ItemMenuState* state = RowMenuState(id);
        state && !state->url.empty()) {
      urls.push_back(base::UTF8ToUTF16(std::string(
          foundation::clean_url_for_copy(base::UTF16ToUTF8(state->url)))));
    }
  }
  return base::JoinString(urls, u"\n");
}

std::u16string SidebarView::SelectedRowUrls() const {
  return RowUrls(selected_rows_);
}

bool SidebarView::CloseSelectedRows() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (selected_rows_.empty()) {
    return false;
  }
  std::vector<uint64_t> rows = std::exchange(selected_rows_, {});
  selection_anchor_ = 0;
  UpdateRowSelection();
  CloseRowsLater(std::move(rows));
  return true;
}

bool SidebarView::ClearRowSelection() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  selection_anchor_ = 0;
  if (selected_rows_.empty()) {
    return false;
  }
  selected_rows_.clear();
  UpdateRowSelection();
  return true;
}

void SidebarView::CloseRowsLater(std::vector<uint64_t> ids) {
  // Every change rebuilds the rows, and the last close can close the window.
  // Stop once the sidebar is gone.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<SidebarView> sidebar, std::vector<uint64_t> ids) {
            if (sidebar) {
              sidebar->delegate_->ShowRowAfterClosing(ids);
            }
            for (const uint64_t id : ids) {
              if (!sidebar) {
                return;
              }
              sidebar->delegate_->CloseLiveItem(id);
            }
          },
          weak_factory_.GetWeakPtr(), std::move(ids)));
}

void SidebarView::UpdateFills() {
  const Fills fills = GetFills(GetColorProvider());
  // With Increase Contrast on, the selected tile also gets a 1px outline.
  const bool more_contrast = GetNativeTheme()->preferred_contrast() ==
                             ui::NativeTheme::PreferredContrast::kMore;
  for (const auto& [tile, selected] : tiles_) {
    tile->SetBgColorOverride(fills.tile);
    if (auto* item_tile = views::AsViewClass<ItemTile>(tile.get())) {
      item_tile->SetLook(selected, fills.tile_ink);
    }
    tile->SetStrokeColorOverride(
        selected && more_contrast
            ? std::optional(ui::ColorVariant(ui::kColorSysOutline))
            : std::nullopt);
  }
  if (new_tab_) {
    new_tab_->SetBgColorOverride(
        new_tab_intent_ ? fills.new_tab : SK_ColorTRANSPARENT);
    // Arc dims the idle New Tab row like the Space title and brightens it
    // under the pointer or while a new tab is pending.
    const ui::ColorVariant idle =
        new_tab_intent_ ? ui::ColorVariant(ui::kColorSysOnSurface)
                        : ui::ColorVariant(fills.title);
    for (const auto state : {views::Button::STATE_NORMAL,
                             views::Button::STATE_HOVERED,
                             views::Button::STATE_PRESSED}) {
      const ui::ColorVariant color = state == views::Button::STATE_NORMAL
                                         ? idle
                                         : ui::kColorSysOnSurface;
      new_tab_->SetTextColor(state, color);
      new_tab_->SetImageModel(
          state, ui::ImageModel::FromVectorIcon(vector_icons::kAdd2Icon, color,
                                                16));
    }
  }
  const auto tidy = std::ranges::find(focus_targets_, FocusAction::kTidyToday,
                                      &FocusTarget::action);
  if (tidy != focus_targets_.end()) {
    auto* button = static_cast<views::MdTextButton*>(tidy->view.get());
    const SkColor dim =
        SkColorSetA(fills.title, SkColorGetA(fills.title) * 3 / 4);
    for (const auto state : {views::Button::STATE_NORMAL,
                             views::Button::STATE_HOVERED,
                             views::Button::STATE_PRESSED}) {
      const ui::ColorVariant color = state == views::Button::STATE_NORMAL
                                         ? ui::ColorVariant(dim)
                                         : ui::ColorVariant(fills.title);
      button->SetTextColor(state, color);
    }
  }
  const auto clear = std::ranges::find(focus_targets_, FocusAction::kClearToday,
                                       &FocusTarget::action);
  if (clear != focus_targets_.end()) {
    auto* button = static_cast<views::MdTextButton*>(clear->view.get());
    const SkColor dim =
        SkColorSetA(fills.title, SkColorGetA(fills.title) * 3 / 4);
    for (const auto state : {views::Button::STATE_NORMAL,
                             views::Button::STATE_HOVERED,
                             views::Button::STATE_PRESSED}) {
      const ui::ColorVariant color = state == views::Button::STATE_NORMAL
                                         ? ui::ColorVariant(dim)
                                         : ui::ColorVariant(fills.title);
      button->SetTextColor(state, color);
      button->SetImageModel(
          state, ui::ImageModel::FromVectorIcon(kArrowDownIcon, color, 12));
    }
  }
  const auto rename = std::ranges::find(focus_targets_, FocusAction::kRename,
                                        &FocusTarget::action);
  if (rename != focus_targets_.end()) {
    auto* heading = static_cast<views::MdTextButton*>(rename->view.get());
    heading->SetEnabledTextColors(fills.title);
    const auto space =
        std::ranges::find(spaces_, current_space_id_, &SpaceEntry::id);
    heading->SetImageModel(
        views::Button::STATE_NORMAL,
        SpaceIcon(space != spaces_.end() ? space->icon : SpaceIconChoice(),
                  fills.title, space != spaces_.end() && space->agent));
  }
  for (const auto& target : focus_targets_) {
    if (target.action == FocusAction::kOtherSpace &&
        target.id < footer_other_spaces_.size()) {
      const OtherSpaceEntry& other = footer_other_spaces_[target.id];
      ui::ImageModel glyph = SpaceGlyph(other.icon, false, fills, other.agent);
      if (other.agent && !footer_control_client_.empty()) {
        glyph = ActiveGlyph(glyph, GetColorProvider());
      }
      static_cast<views::MdTextButton*>(target.view.get())
          ->SetImageModel(views::Button::STATE_NORMAL, glyph);
    }
    if (target.action == FocusAction::kSpaces) {
      const auto space = std::ranges::find(spaces_, target.id, &SpaceEntry::id);
      if (space == spaces_.end()) {
        continue;
      }
      ui::ImageModel glyph = SpaceGlyph(
          space->icon, target.id == footer_space_id_, fills, space->agent);
      if (space->agent && !footer_control_client_.empty()) {
        glyph = ActiveGlyph(glyph, GetColorProvider());
      }
      static_cast<views::MdTextButton*>(target.view.get())
          ->SetImageModel(views::Button::STATE_NORMAL, glyph);
    }
  }
  SetCreateMenuOpen(create_menu_open_);
}

BEGIN_METADATA(SidebarView)
END_METADATA

}  // namespace myarc
