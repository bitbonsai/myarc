#include "myarc/mini_player_view.h"

#include <algorithm>
#include <memory>

#include "base/functional/bind.h"
#include "cc/paint/paint_flags.h"
#include "components/vector_icons/vector_icons.h"
#include "myarc/glass_mac.h"
#include "myarc/sidebar_tint.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/style/typography.h"

namespace myarc {
namespace {
constexpr int kHeight = 33;
constexpr int kWidth = 235;

void Icon(views::MdTextButton& button,
          const gfx::VectorIcon& icon,
          const std::u16string& label,
          bool enabled = true) {
  button.SetEnabled(enabled);
  button.SetTooltipText(label);
  button.GetViewAccessibility().SetName(label);
  button.SetImageModel(
      views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(icon, ui::kColorSysOnSurface, 16));
}
}  // namespace

MiniPlayerView::MiniPlayerView() {
  SetNotifyEnterExitOnChild(true);
  GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  GetViewAccessibility().SetName(u"Mini player");
  favicon_ = AddButton(PlayerAction::kReveal);
  favicon_->SetCallback(base::BindRepeating(
      [](MiniPlayerView* view) {
        view->Expand(true);
        view->title_->RequestFocus();
      },
      base::Unretained(this)));
  previous_ = AddButton(PlayerAction::kPrevious);
  toggle_ = AddButton(PlayerAction::kToggle);
  next_ = AddButton(PlayerAction::kNext);
  mute_ = AddButton(PlayerAction::kMute);
  title_ = AddButton(PlayerAction::kReveal);
  title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  title_->SetCustomPadding(gfx::Insets::TLBR(0, 13, 0, 3));
  title_->SetElideBehavior(gfx::ELIDE_TAIL);
  pip_ = AddButton(PlayerAction::kPip);
  close_ = AddButton(PlayerAction::kClose);
  Icon(*close_, vector_icons::kCloseIcon, u"Pause and dismiss");
  Expand(false);
  SetVisible(false);
}

MiniPlayerView::~MiniPlayerView() = default;

views::MdTextButton* MiniPlayerView::AddButton(PlayerAction action) {
  auto button = std::make_unique<views::MdTextButton>(
      base::BindRepeating(&MiniPlayerView::Perform, base::Unretained(this),
                          action),
      u"", views::style::CONTEXT_BUTTON_MD, false);
  button->SetStyle(ui::ButtonStyle::kText);
  button->SetFocusBehavior(FocusBehavior::ALWAYS);
  button->SetBgColorOverride(SK_ColorTRANSPARENT);
  button->SetEnabledTextColors(ui::kColorSysOnSurface);
  button->SetCustomPadding(gfx::Insets());
  button->SetCornerRadius(8);
  button->SetMinSize(gfx::Size());
  button->SetImageCentered(true);
  return AddChildView(std::move(button));
}

void MiniPlayerView::Update(const MiniPlayerState& state) {
  perform_ = state.perform;
  if (!perform_) {
    if (auto* focus = GetFocusManager();
        focus && Contains(focus->GetFocusedView())) {
      focus->SetFocusedView(focus->GetNextFocusableView(
          close_, GetWidget(), /*reverse=*/false, /*dont_loop=*/true));
    }
    SetVisible(false);
    Expand(false);
    return;
  }
  title_->SetText(state.title);
  title_->SetTooltipText(state.title);
  title_->GetViewAccessibility().SetName(u"Go to tab: " + state.title);
  favicon_->SetTooltipText(state.title);
  favicon_->GetViewAccessibility().SetName(u"Show controls for " + state.title);
  favicon_->SetImageModel(
      views::Button::STATE_NORMAL,
      state.icon.IsEmpty()
          ? ui::ImageModel::FromVectorIcon(vector_icons::kGlobeIcon,
                                           ui::kColorSysOnSurface, 16)
          : EnsureFaviconContrast(ui::ImageModel::FromImage(state.icon),
                                  GetSidebarTheme(GetWidget())));
  Icon(*previous_, vector_icons::kSkipPreviousFilledIcon, u"Previous track",
       state.previous);
  Icon(*next_, vector_icons::kSkipNextFilledIcon, u"Next track", state.next);
  Icon(*toggle_,
       state.playing ? vector_icons::kPauseFilledIcon
                     : vector_icons::kPlayArrowFilledFlippableIcon,
       state.playing ? u"Pause" : u"Play", state.can_toggle);
  Icon(*mute_,
       state.muted ? vector_icons::kVolumeOffIcon : vector_icons::kVolumeUpIcon,
       state.muted ? u"Unmute tab" : u"Mute tab");
  Icon(*pip_,
       state.in_pip ? vector_icons::kPipExitIcon
                    : vector_icons::kPictureInPictureIcon,
       state.in_pip ? u"Exit Picture in Picture" : u"Picture in Picture",
       state.can_pip);
  SetVisible(true);
  SchedulePaint();
}

void MiniPlayerView::Perform(PlayerAction action) {
  if (perform_) {
    auto perform = perform_;
    perform.Run(action);
  }
}

void MiniPlayerView::Expand(bool expanded) {
  if (title_->GetVisible() == expanded) {
    return;
  }
  title_->SetVisible(expanded);
  pip_->SetVisible(expanded);
  close_->SetVisible(expanded);
  SetPreferredSize(gfx::Size(kWidth, expanded ? 2 * kHeight : kHeight));
}

void MiniPlayerView::Layout(PassKey) {
  const int w = std::min(width(), kWidth);
  const int x = (width() - w) / 2;
  int i = 0;
  for (auto* button : {favicon_.get(), previous_.get(), toggle_.get(),
                       next_.get(), mute_.get()}) {
    button->SetBounds(x + w * i / 5, height() - kHeight,
                      w * (i + 1) / 5 - w * i / 5, kHeight);
    ++i;
  }
  title_->SetBounds(x, 0, std::max(0, w - 66), kHeight);
  pip_->SetBounds(x + w - 66, 0, 30, kHeight);
  close_->SetBounds(x + w - 36, 0, 30, kHeight);
}

void MiniPlayerView::OnPaint(gfx::Canvas* canvas) {
  const auto* colors = GetColorProvider();
  const auto surface = colors->GetColor(ui::kColorSysSurface);
  const auto ink = colors->GetColor(ui::kColorSysOnSurface);
  const auto tint = GetSidebarPeekColor(*colors, GetSidebarTheme(GetWidget()));
  const auto fill = color_utils::AlphaBlend(tint, surface, 0.38f);
  const float pixel = 1.f / canvas->image_scale();
  const int w = std::min(width(), kWidth);
  gfx::RectF bounds((width() - w) / 2, 0, w, height());
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(ShouldReduceTransparency() ? fill : SkColorSetA(fill, 0xC8));
  canvas->DrawRoundRect(bounds, 8, flags);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(pixel);
  flags.setColor(SkColorSetA(ink, 0x28));
  bounds.Inset(pixel / 2);
  canvas->DrawRoundRect(bounds, 8 - pixel / 2, flags);
}

void MiniPlayerView::OnMouseEntered(const ui::MouseEvent&) {
  Expand(true);
}

void MiniPlayerView::OnMouseExited(const ui::MouseEvent&) {
  Expand(GetFocusManager() && Contains(GetFocusManager()->GetFocusedView()));
}

void MiniPlayerView::OnDidChangeFocus(views::View*, views::View* focused) {
  Expand(GetVisible() && (Contains(focused) || IsMouseHovered()));
}

void MiniPlayerView::AddedToWidget() {
  views::View::AddedToWidget();
  focus_observation_.Observe(GetFocusManager());
}

void MiniPlayerView::RemovedFromWidget() {
  focus_observation_.Reset();
  views::View::RemovedFromWidget();
}

void MiniPlayerView::WillClearFocusManager() {
  focus_observation_.Reset();
  views::View::WillClearFocusManager();
}

BEGIN_METADATA(MiniPlayerView)
END_METADATA
}  // namespace myarc
