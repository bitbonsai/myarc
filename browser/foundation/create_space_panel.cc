#include "myarc/create_space_panel.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/case_conversion.h"
#include "base/location.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "myarc/control_views.h"
#include "myarc/glass_mac.h"
#include "myarc/icons.h"
#include "myarc/space_icon_picker.h"
#include "myarc/space_theme_picker.h"
#include "myarc/test_buildflags.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

namespace myarc {
namespace {

using Orientation = views::BoxLayout::Orientation;
using CrossAxis = views::BoxLayout::CrossAxisAlignment;

// Measured from Arc's panel in a 230 DIP sidebar: 200 DIP wide controls, 36
// DIP rows 8 apart, and the buttons pinned to the bottom, 22 DIP above the
// Space footer.
constexpr int kSideInset = 7;
constexpr int kRowHeight = 36;
constexpr int kRowRadius = 7;
constexpr int kRowGap = 8;
constexpr int kRowIconSize = 16;
constexpr int kArtSize = 48;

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

// The switch that opens the panel for captures; "emoji" or "icon" also opens
// the icon picker on that tab and holds it open, "profile" opens the Profile
// menu, "profile-new" the Profile name field, and "theme" the theme popover
// with pink picked at 60%.
constexpr char kCaptureCreateSpace[] = "myarc-capture-create-space";

// Profile menu commands: New Profile…, then one per Profile from
// kFirstProfileCommand.
constexpr int kNewProfileCommand = 1;
constexpr int kFirstProfileCommand = 100;

// Arc's popover: 14 DIP corners on its dark sidebar navy, frosted when
// transparency is enabled.
constexpr int kPickerRadius = 14;
constexpr SkColor kPickerDark = SkColorSetRGB(0x25, 0x24, 0x2E);
constexpr SkColor kPickerDarkGlass = SkColorSetARGB(0x80, 0x1E, 0x1D, 0x28);
constexpr SkColor kPickerLightGlass = SkColorSetARGB(0xCE, 0xFA, 0xFA, 0xFD);

struct Colors {
  SkColor ink;
  SkColor subtitle;
  SkColor muted;
  SkColor row;
  SkColor pill;
  SkColor error;
  bool dark;
};

// Dark values are sampled from Arc's dark sidebar: rows lift it with white at
// about 9%, the Profile pill adds 18% on its row.
Colors GetColors(const ui::ColorProvider* provider) {
  const bool dark = !provider || color_utils::IsDark(
                                     provider->GetColor(ui::kColorSysSurface));
  const SkColor ink = dark ? SK_ColorWHITE : SK_ColorBLACK;
  return {.ink = ink,
          .subtitle = SkColorSetA(ink, 0xD9),
          .muted = SkColorSetA(ink, 0x99),
          .row = SkColorSetA(SK_ColorWHITE, dark ? 0x16 : 0x80),
          .pill = SkColorSetA(dark ? SK_ColorWHITE : SK_ColorBLACK,
                              dark ? 0x2E : 0x14),
          .error = dark ? SkColorSetRGB(0xFF, 0x8A, 0x8A)
                        : SkColorSetRGB(0xB3, 0x26, 0x1E),
          .dark = dark};
}

std::unique_ptr<views::View> Row(const gfx::Insets& insets, int spacing) {
  auto row = std::make_unique<views::View>();
  auto* layout = row->SetLayoutManager(std::make_unique<views::BoxLayout>(
      Orientation::kHorizontal, insets, spacing));
  layout->set_cross_axis_alignment(CrossAxis::kCenter);
  return row;
}

std::unique_ptr<views::Label> MakeLabel(const std::u16string& text,
                                        const gfx::FontList& font) {
  auto label = std::make_unique<views::Label>(text);
  label->SetFontList(font);
  label->SetAutoColorReadabilityEnabled(false);
  label->SetBackgroundColor(SK_ColorTRANSPARENT);
  return label;
}

gfx::FontList Font(int delta, gfx::Font::Weight weight) {
  return gfx::FontList().Derive(delta, gfx::Font::NORMAL, weight);
}

// views::Button's constructor is protected. Opens the Profile menu or the theme
// popover.
class PopupButton : public views::Button {
  METADATA_HEADER(PopupButton, views::Button)

 public:
  explicit PopupButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    // macOS buttons take focus only with Full Keyboard Access, which would
    // leave the pill unreachable after the Profile name field closes.
    SetFocusBehavior(FocusBehavior::ALWAYS);
  }

  // Space and Return open the popup on press, like a native pop-up button.
  // macOS views buttons ignore Return.
  bool OnKeyPressed(const ui::KeyEvent& event) override {
    if (IsMenuKey(event)) {
      if (GetEnabled()) {
        NotifyClick(event);
      }
      return true;
    }
    return views::Button::OnKeyPressed(event);
  }
  bool OnKeyReleased(const ui::KeyEvent& event) override {
    return IsMenuKey(event) || views::Button::OnKeyReleased(event);
  }
  // Keeps Return from reaching the window's accelerators first.
  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override {
    return IsMenuKey(event) ||
           views::Button::SkipDefaultKeyEventProcessing(event);
  }

 private:
  static bool IsMenuKey(const ui::KeyEvent& event) {
    return event.key_code() == ui::VKEY_SPACE ||
           event.key_code() == ui::VKEY_RETURN;
  }
};

BEGIN_METADATA(PopupButton)
END_METADATA

}  // namespace

// Adds vertical breathing room below a TOP_LEFT-anchored pill without detaching
// the bubble from its anchor view.
class SpacePickerBubbleDelegate final : public views::BubbleDialogDelegate {
 public:
  SpacePickerBubbleDelegate(views::View* anchor,
                            views::BubbleBorder::Arrow arrow,
                            int bottom_gap)
      : views::BubbleDialogDelegate(anchor, arrow), bottom_gap_(bottom_gap) {
#if BUILDFLAG(IS_LINUX)
    // Its window clips it, so it has to fit there rather than on the display.
    set_available_screen_bounds_callback(base::BindRepeating(
        [](const views::BubbleDialogDelegate* self, const gfx::Rect&) {
          const views::Widget* window = self->anchor_widget();
          return window ? window->GetClientAreaBoundsInScreen() : gfx::Rect();
        },
        base::Unretained(this)));
#endif
  }

#if BUILDFLAG(IS_LINUX)
  // Drawn inside the browser window, so ApplyBubbleGlass can blur the page.
  void OnBeforeBubbleWidgetInit(views::Widget::InitParams* params,
                                views::Widget* widget) const override {
    params->use_accelerated_widget_override = false;
  }

  // BubbleFrameView doesn't clamp LEFT_CENTER popovers against the window top.
  gfx::Rect GetBubbleBounds() override {
    gfx::Rect bounds = views::BubbleDialogDelegate::GetBubbleBounds();
    if (const views::Widget* window = anchor_widget()) {
      gfx::Rect client = window->GetClientAreaBoundsInScreen();
      client.Inset(8);
      bounds.AdjustToFit(client);
    }
    return bounds;
  }
#endif

  gfx::Rect GetAnchorRect() const override {
    gfx::Rect rect = views::BubbleDialogDelegate::GetAnchorRect();
    if (bottom_gap_ > 0) {
      rect.Inset(gfx::Insets::TLBR(0, 0, -bottom_gap_, 0));
    }
    return rect;
  }

 private:
  const int bottom_gap_;
};

std::unique_ptr<views::BubbleDialogDelegate> MakeSpacePickerPopover(
    views::View* anchor,
    views::BubbleBorder::Arrow arrow,
    const std::u16string& title,
    bool dark,
    bool hold) {
  const int bottom_gap = arrow == views::BubbleBorder::TOP_LEFT ? 4 : 0;
  auto delegate = std::make_unique<SpacePickerBubbleDelegate>(anchor, arrow,
                                                              bottom_gap);
  delegate->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  delegate->SetShowCloseButton(false);
  delegate->SetShowTitle(false);
  delegate->SetTitle(title);
  delegate->set_margins(gfx::Insets());
  delegate->set_corner_radius(kPickerRadius);
  delegate->set_close_on_deactivate(!hold);
  delegate->SetBackgroundColor(dark ? kPickerDark : SK_ColorWHITE);
  return delegate;
}

void ReleaseSpacePickerPopover(
    std::unique_ptr<views::Widget>& widget,
    std::unique_ptr<views::BubbleDialogDelegate>& delegate) {
  if (delegate) {
    delegate->SetAnchorView(nullptr);
  }
  if (widget) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(widget));
  }
  if (delegate) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(delegate));
  }
}

void ShowSpacePickerPopover(views::Widget& widget, bool hold) {
  const ui::ColorProvider* provider = widget.GetColorProvider();
  const bool dark =
      !provider ||
      color_utils::IsDark(provider->GetColor(ui::kColorSysSurface));
  ApplyBubbleGlass(widget, GlassMaterial::kPopover, dark,
                   dark ? kPickerDarkGlass : kPickerLightGlass,
                   dark ? kPickerDark : SK_ColorWHITE);
  if (hold) {
    widget.ShowInactive();
  } else {
    widget.Show();
  }
}

CreateSpacePanel::CreateSpacePanel(std::vector<ProfileChoice> profiles,
                                   ProfileChoice own_profile,
                                   CreateCallback create,
                                   CreateProfileCallback create_profile,
                                   base::RepeatingClosure cancel)
    : create_(std::move(create)),
      create_profile_(std::move(create_profile)),
      cancel_(std::move(cancel)),
      own_profile_(std::move(own_profile)) {
  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      Orientation::kVertical, gfx::Insets::TLBR(23, kSideInset, 14, kSideInset),
      0));
  layout->set_cross_axis_alignment(CrossAxis::kStretch);
  GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  GetViewAccessibility().SetName(u"Create a Space");

  // A placeholder for Arc's illustration: the Library's Spaces glyph, large.
  art_ = AddChildView(std::make_unique<views::ImageView>());
  art_->SetPreferredSize(gfx::Size(kArtSize, kArtSize));

  title_ = AddChildView(
      MakeLabel(u"Create a Space", Font(4, gfx::Font::Weight::BOLD)));
  title_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  title_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(14, 0, 0, 0));

  subtitle_ = AddChildView(
      MakeLabel(u"Separate your tabs for life, work, projects, and more.",
                Font(0, gfx::Font::Weight::NORMAL)));
  subtitle_->SetMultiLine(true);
  subtitle_->SetLineHeight(18);
  subtitle_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  subtitle_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(8, 4, 0, 4));

  // Name field: the icon button 8 DIP in, the text 10 DIP after it.
  auto* name_row = AddChildView(Row(gfx::Insets::TLBR(0, 8, 0, 10), 8));
  name_row_ = name_row;
  name_row->SetPreferredSize(gfx::Size(0, kRowHeight));
  name_row->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(30, 0, 0, 0));
  auto icon_button = std::make_unique<views::ImageButton>(base::BindRepeating(
      [](CreateSpacePanel* panel) { panel->OpenIconPicker(panel->icon_.kind); },
      base::Unretained(this)));
  icon_button->SetPreferredSize(gfx::Size(20, 20));
  icon_button->SetImageHorizontalAlignment(views::ImageButton::ALIGN_CENTER);
  icon_button->SetImageVerticalAlignment(views::ImageButton::ALIGN_MIDDLE);
  icon_button->SetTooltipText(u"Choose an icon");
  views::InstallRoundRectHighlightPathGenerator(icon_button.get(),
                                                gfx::Insets(-2), 5);
  icon_button_ = name_row->AddChildView(std::move(icon_button));
  auto name = std::make_unique<views::Textfield>();
  name->SetBackgroundEnabled(false);
  name->SetBorder(views::CreateEmptyBorder(gfx::Insets()));
  name->SetFontList(Font(1, gfx::Font::Weight::NORMAL));
  name->SetPlaceholderText(u"Space name…");
  name->GetViewAccessibility().SetName(u"Space name");
  name->set_controller(this);
  name_ = name_row->AddChildView(std::move(name));
  static_cast<views::BoxLayout*>(name_row->GetLayoutManager())
      ->SetFlexForView(name_, 1);

  error_ = AddChildView(MakeLabel({}, Font(-1, gfx::Font::Weight::NORMAL)));
  error_->SetMultiLine(true);
  error_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  error_->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(6, 4, 0, 4));
  error_->SetVisible(false);

  // Profile row: which Profile the new Space uses. The pill opens a menu of
  // Profiles with New Profile….
  auto* profile_row = AddChildView(Row(gfx::Insets::VH(0, 10), 0));
  profile_row_ = profile_row;
  profile_row->SetPreferredSize(gfx::Size(0, kRowHeight));
  profile_row->SetProperty(views::kMarginsKey,
                           gfx::Insets::TLBR(kRowGap, 0, 0, 0));
  profile_icon_ =
      profile_row->AddChildView(std::make_unique<views::ImageView>());
  profile_label_ = profile_row->AddChildView(
      MakeLabel(u"Profile", Font(0, gfx::Font::Weight::SEMIBOLD)));
  profile_label_->SetProperty(views::kMarginsKey,
                              gfx::Insets::TLBR(0, 10, 0, 8));
  auto* pill = profile_row->AddChildView(
      std::make_unique<PopupButton>(base::BindRepeating(
          &CreateSpacePanel::OpenProfileMenu, base::Unretained(this))));
  pill
      ->SetLayoutManager(std::make_unique<views::BoxLayout>(
          Orientation::kHorizontal, gfx::Insets::TLBR(2, 8, 2, 6), 3))
      ->set_cross_axis_alignment(CrossAxis::kCenter);
  views::InstallRoundRectHighlightPathGenerator(pill, gfx::Insets(), 10);
  profile_pill_ = pill;
  profile_name_ =
      pill->AddChildView(MakeLabel({}, Font(-1, gfx::Font::Weight::SEMIBOLD)));
  profile_name_->SetElideBehavior(gfx::ELIDE_TAIL);
  // Long names elide so the chevron and the info icon stay in the row.
  profile_name_->SetMaximumWidthSingleLine(44);
  profile_name_->SetCanProcessEventsWithinSubtree(false);
  profile_chevron_ = pill->AddChildView(std::make_unique<views::ImageView>());
  profile_chevron_->SetCanProcessEventsWithinSubtree(false);
  // Without `create_profile` (Incognito, Guest) the pill only names the
  // window's Profile.
  if (create_profile_) {
    pill->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
  } else {
    pill->SetEnabled(false);
    profile_chevron_->SetVisible(false);
  }
  auto* spacer = profile_row->AddChildView(std::make_unique<views::View>());
  static_cast<views::BoxLayout*>(profile_row->GetLayoutManager())
      ->SetFlexForView(spacer, 1);
  profile_info_ =
      profile_row->AddChildView(std::make_unique<views::ImageView>());
  profile_info_->SetTooltipText(
      u"Spaces that share a Profile share its logins, history and Favorites.");

  // New Profile… swaps the Profile row for this name field.
  auto* new_profile_row =
      AddChildView(Row(gfx::Insets::TLBR(0, 10, 0, 10), 10));
  new_profile_row_ = new_profile_row;
  new_profile_row->SetPreferredSize(gfx::Size(0, kRowHeight));
  new_profile_row->SetProperty(views::kMarginsKey,
                               gfx::Insets::TLBR(kRowGap, 0, 0, 0));
  new_profile_row->SetVisible(false);
  new_profile_icon_ =
      new_profile_row->AddChildView(std::make_unique<views::ImageView>());
  auto new_profile_name = std::make_unique<views::Textfield>();
  new_profile_name->SetBackgroundEnabled(false);
  new_profile_name->SetBorder(views::CreateEmptyBorder(gfx::Insets()));
  new_profile_name->SetFontList(Font(0, gfx::Font::Weight::NORMAL));
  new_profile_name->SetPlaceholderText(u"Profile name…");
  new_profile_name->GetViewAccessibility().SetName(u"New Profile name");
  new_profile_name->set_controller(this);
  new_profile_name_ =
      new_profile_row->AddChildView(std::move(new_profile_name));
  static_cast<views::BoxLayout*>(new_profile_row->GetLayoutManager())
      ->SetFlexForView(new_profile_name_, 1);

  profile_error_ =
      AddChildView(MakeLabel({}, Font(-1, gfx::Font::Weight::NORMAL)));
  profile_error_->SetMultiLine(true);
  profile_error_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  profile_error_->SetProperty(views::kMarginsKey,
                              gfx::Insets::TLBR(6, 4, 0, 4));
  profile_error_->SetVisible(false);

  // Choose a Theme opens the theme popover.
  auto* theme_row = AddChildView(std::make_unique<PopupButton>(
      base::BindRepeating(&CreateSpacePanel::OpenThemePicker,
                          base::Unretained(this), /*hold=*/false)));
  theme_row
      ->SetLayoutManager(std::make_unique<views::BoxLayout>(
          Orientation::kHorizontal, gfx::Insets::VH(0, 10), 10))
      ->set_cross_axis_alignment(CrossAxis::kCenter);
  views::InstallRoundRectHighlightPathGenerator(theme_row, gfx::Insets(),
                                                kRowRadius);
  theme_row->GetViewAccessibility().SetName(u"Choose a Theme");
  theme_row->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kDialog);
  theme_row_ = theme_row;
  theme_row->SetPreferredSize(gfx::Size(0, kRowHeight));
  theme_row->SetProperty(views::kMarginsKey,
                         gfx::Insets::TLBR(kRowGap, 0, 0, 0));
  theme_icon_ = theme_row->AddChildView(std::make_unique<views::ImageView>());
  theme_icon_->SetCanProcessEventsWithinSubtree(false);
  theme_label_ = theme_row->AddChildView(
      MakeLabel(u"Choose a Theme", Font(0, gfx::Font::Weight::SEMIBOLD)));
  theme_label_->SetCanProcessEventsWithinSubtree(false);

  auto* fill = AddChildView(std::make_unique<views::View>());
  layout->SetFlexForView(fill, 1);

  auto create_button = std::make_unique<views::LabelButton>(
      base::BindRepeating(&CreateSpacePanel::Create, base::Unretained(this)),
      u"Create Space");
  create_button->SetPreferredSize(gfx::Size(0, kRowHeight));
  create_button_ = AddChildView(std::move(create_button));

  auto cancel_button = std::make_unique<views::LabelButton>(
      base::BindRepeating(&CreateSpacePanel::Cancel, base::Unretained(this)),
      u"Cancel");
  // Centred on its own, so only the text takes clicks.
  auto* cancel_row = AddChildView(Row(gfx::Insets(), 0));
  cancel_row->SetProperty(views::kMarginsKey, gfx::Insets::TLBR(10, 0, 0, 0));
  static_cast<views::BoxLayout*>(cancel_row->GetLayoutManager())
      ->set_main_axis_alignment(views::BoxLayout::MainAxisAlignment::kCenter);
  cancel_button_ = cancel_row->AddChildView(std::move(cancel_button));

  AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  UpdateCreateButton();
  SetProfiles(std::move(profiles), own_profile_.id);
}

CreateSpacePanel::~CreateSpacePanel() = default;

void CreateSpacePanel::FocusName() {
  name_->RequestFocus();
}

void CreateSpacePanel::OpenIconPicker(SpaceIconChoice::Kind tab, bool hold) {
  if (picker_widget_ && !picker_widget_->IsClosed()) {
    picker_widget_->Activate();
    return;
  }
  if (picker_widget_) {
    OnIconPickerClosed();
  }
  if (!GetWidget()) {
    return;
  }
  // Arc hangs the popover under the whole name field, its left edge on the
  // field's.
  picker_delegate_ = MakeSpacePickerPopover(
      name_row_.get(), views::BubbleBorder::TOP_LEFT, u"Space icon",
      GetColors(GetColorProvider()).dark, hold);
  auto* delegate = picker_delegate_.get();
  SpaceIconChoice current = icon_;
  current.kind = tab;
  picker_ = delegate->SetContentsView(std::make_unique<SpaceIconPickerView>(
      current,
      base::BindOnce(&CreateSpacePanel::PickIcon, weak_factory_.GetWeakPtr())));
  delegate->SetInitiallyFocusedView(picker_->search());
  picker_widget_ = views::BubbleDialogDelegate::CreateBubble(
      delegate,
      base::IgnoreArgs<views::Widget::ClosedReason>(base::BindOnce(
          &CreateSpacePanel::OnIconPickerClosed, weak_factory_.GetWeakPtr())));
  // Arc points a caret at the icon button. macOS bubbles use the OS shadow,
  // which can't be combined with views' visible arrow, so the popover has
  // none.
  ShowSpacePickerPopover(*picker_widget_, hold);
}

void CreateSpacePanel::OpenThemePicker(bool hold) {
  if (theme_picker_widget_ && !theme_picker_widget_->IsClosed()) {
    theme_picker_widget_->Activate();
    return;
  }
  if (theme_picker_widget_) {
    OnThemePickerClosed();
  }
  if (!GetWidget()) {
    return;
  }
  // Arc opens the popover to the right of the row. As with the icon picker,
  // macOS leaves out the caret.
  theme_picker_delegate_ = MakeSpacePickerPopover(
      theme_row_.get(), views::BubbleBorder::LEFT_CENTER, u"Space theme",
      GetColors(GetColorProvider()).dark, hold);
  auto* picker = theme_picker_delegate_->SetContentsView(
      std::make_unique<SpaceThemePickerView>(
          theme_, base::BindRepeating(&CreateSpacePanel::PickTheme,
                                      weak_factory_.GetWeakPtr())));
  theme_picker_widget_ = views::BubbleDialogDelegate::CreateBubble(
      theme_picker_delegate_.get(),
      base::IgnoreArgs<views::Widget::ClosedReason>(base::BindOnce(
          &CreateSpacePanel::OnThemePickerClosed, weak_factory_.GetWeakPtr())));
  ShowSpacePickerPopover(*theme_picker_widget_, hold);
  if (hold) {
    picker->Select(1, 60);
  }
}

void CreateSpacePanel::PickTheme(std::optional<SpaceTheme> theme) {
  theme_ = theme;
  UpdateThemeIcon();
  // Previews the theme on the sidebar; the owner restores the current
  // Space's once the panel closes.
  if (GetWidget()) {
    SetSidebarTheme(*GetWidget(), theme_, /*fade=*/false);
  }
}

void CreateSpacePanel::OnThemePickerClosed() {
  ReleaseSpacePickerPopover(theme_picker_widget_, theme_picker_delegate_);
}

void CreateSpacePanel::UpdateThemeIcon() {
  if (!GetColorProvider()) {
    return;
  }
  const Colors colors = GetColors(GetColorProvider());
  theme_icon_->SetImage(ui::ImageModel::FromVectorIcon(
      kBrushIcon, theme_ ? theme_->color : colors.muted, kRowIconSize));
}

void CreateSpacePanel::PickIcon(SpaceIconChoice icon) {
  if (!IsBundledSpaceIcon(icon)) {
    return;
  }
  icon_ = std::move(icon);
  UpdateIconButton();
  if (picker_widget_) {
    picker_widget_->Close();
  }
  name_->RequestFocus();
}

void CreateSpacePanel::OnIconPickerClosed() {
  picker_ = nullptr;
  ReleaseSpacePickerPopover(picker_widget_, picker_delegate_);
}

void CreateSpacePanel::UpdateIconButton() {
  if (!GetColorProvider()) {
    return;
  }
  const Colors colors = GetColors(GetColorProvider());
  ui::ImageModel image = SpaceIconImage(icon_, colors.ink, 18);
  std::u16string name = u"Space icon";
  if (image.IsEmpty()) {
    image =
        ui::ImageModel::FromVectorIcon(kSquareDashedPlusIcon, colors.muted, 18);
  } else if (icon_.kind == SpaceIconChoice::Kind::kEmoji) {
    const std::string_view keywords = FindBundledEmoji(icon_.value)->keywords;
    name += u": " + base::UTF8ToUTF16(keywords.substr(0, keywords.find('|')));
  } else {
    name += u": " + base::UTF8ToUTF16(icon_.value);
  }
  icon_button_->SetImageModel(views::Button::STATE_NORMAL, image);
  icon_button_->GetViewAccessibility().SetName(name);
}

void CreateSpacePanel::AddedToWidget() {
  views::View::AddedToWidget();
  const std::string capture =
      HasMyarcTestSwitch(kCaptureCreateSpace)
          ? base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                kCaptureCreateSpace)
          : std::string();
  if (capture_scheduled_ ||
      (capture != "emoji" && capture != "icon" && capture != "profile" &&
       capture != "profile-new" && capture != "theme")) {
    return;
  }
  capture_scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<CreateSpacePanel> panel, std::string capture) {
            if (!panel) {
              return;
            }
            if (capture == "profile") {
              panel->OpenProfileMenu();
            } else if (capture == "theme") {
              panel->OpenThemePicker(/*hold=*/true);
            } else if (capture == "profile-new") {
              panel->ShowNewProfile();
            } else {
              panel->OpenIconPicker(capture == "icon"
                                        ? SpaceIconChoice::Kind::kNamed
                                        : SpaceIconChoice::Kind::kEmoji,
                                    /*hold=*/true);
            }
          },
          weak_factory_.GetWeakPtr(), capture),
      base::Milliseconds(800));
}

void CreateSpacePanel::OnThemeChanged() {
  views::View::OnThemeChanged();
  const Colors colors = GetColors(GetColorProvider());
  art_->SetImage(
      ui::ImageModel::FromVectorIcon(kSpacesIcon, colors.subtitle, kArtSize));
  title_->SetEnabledColor(colors.ink);
  subtitle_->SetEnabledColor(colors.subtitle);
  const SkColor row_rim =
      colors.dark ? SkColorSetA(SK_ColorWHITE, 0x1E)
                  : SkColorSetA(SK_ColorBLACK, 0x14);
  name_row_->SetBackground(
      views::CreateRoundedRectBackground(colors.row, kRowRadius));
  name_row_->SetBorder(
      views::CreateRoundedRectBorder(1, kRowRadius, row_rim));
  UpdateIconButton();
  name_->SetColor(colors.ink);
  error_->SetEnabledColor(colors.error);
  profile_row_->SetBackground(
      views::CreateRoundedRectBackground(colors.row, kRowRadius));
  profile_row_->SetBorder(
      views::CreateRoundedRectBorder(1, kRowRadius, row_rim));
  profile_icon_->SetImage(
      ui::ImageModel::FromVectorIcon(kSmileIcon, colors.muted, kRowIconSize));
  profile_label_->SetEnabledColor(colors.ink);
  profile_pill_->SetBackground(
      views::CreateRoundedRectBackground(colors.pill, 10));
  profile_name_->SetEnabledColor(colors.ink);
  profile_chevron_->SetImage(
      ui::ImageModel::FromVectorIcon(kChevronDownIcon, colors.ink, 12));
  profile_info_->SetImage(
      ui::ImageModel::FromVectorIcon(kInfoIcon, colors.muted, 15));
  new_profile_row_->SetBackground(
      views::CreateRoundedRectBackground(colors.row, kRowRadius));
  new_profile_row_->SetBorder(
      views::CreateRoundedRectBorder(1, kRowRadius, row_rim));
  new_profile_icon_->SetImage(
      ui::ImageModel::FromVectorIcon(kSmileIcon, colors.muted, kRowIconSize));
  new_profile_name_->SetColor(colors.ink);
  profile_error_->SetEnabledColor(colors.error);
  theme_row_->SetBackground(
      views::CreateRoundedRectBackground(colors.row, kRowRadius));
  theme_row_->SetBorder(
      views::CreateRoundedRectBorder(1, kRowRadius, row_rim));
  UpdateThemeIcon();
  theme_label_->SetEnabledColor(colors.ink);
  controls::StyleButton(*cancel_button_, controls::Kind::kQuiet,
                        controls::kRegular, colors.dark);
  UpdateCreateButton();
}

bool CreateSpacePanel::AcceleratorPressed(const ui::Accelerator& accelerator) {
  // The window offers accelerators before the focused view sees the key, so
  // leave Esc to the omnibox and pages unless focus is in the sidebar.
  const views::FocusManager* manager = GetFocusManager();
  const views::View* focused = manager ? manager->GetFocusedView() : nullptr;
  if (focused && parent() && !parent()->Contains(focused)) {
    return false;
  }
  // Esc leaves the Profile name field before it leaves the panel.
  if (new_profile_row_->GetVisible()) {
    create_after_profile_ = false;
    CloseNewProfile();
    UpdateCreateButton();
  } else {
    Cancel();
  }
  return true;
}

void CreateSpacePanel::ContentsChanged(views::Textfield* sender,
                                       const std::u16string& new_contents) {
  if (sender == new_profile_name_) {
    profile_error_->SetVisible(false);
    new_profile_name_->SetInvalid(false);
    return;
  }
  error_->SetVisible(false);
  name_->SetInvalid(false);
  UpdateCreateButton();
}

bool CreateSpacePanel::HandleKeyEvent(views::Textfield* sender,
                                      const ui::KeyEvent& key_event) {
  if (key_event.type() != ui::EventType::kKeyPressed) {
    return false;
  }
  const bool profile = sender == new_profile_name_;
  switch (key_event.key_code()) {
    case ui::VKEY_RETURN:
      if (profile) {
        SubmitProfile();
      } else {
        Create();
      }
      return true;
    case ui::VKEY_ESCAPE:
      if (profile) {
        create_after_profile_ = false;
        CloseNewProfile();
        UpdateCreateButton();
      } else {
        Cancel();
      }
      return true;
    default:
      return false;
  }
}

bool CreateSpacePanel::IsCommandIdChecked(int command_id) const {
  return command_id ==
         kFirstProfileCommand + static_cast<int>(selected_profile_);
}

bool CreateSpacePanel::IsCommandIdEnabled(int command_id) const {
  return command_id != kNewProfileCommand || !profile_pending_;
}

void CreateSpacePanel::ExecuteCommand(int command_id, int event_flags) {
  if (command_id == kNewProfileCommand) {
    if (!profile_pending_) {
      ShowNewProfile();
    }
    return;
  }
  const int index = command_id - kFirstProfileCommand;
  if (index >= 0 && static_cast<size_t>(index) < profiles_.size()) {
    selected_profile_ = static_cast<size_t>(index);
    UpdateProfilePill();
  }
}

void CreateSpacePanel::SetProfiles(std::vector<ProfileChoice> profiles,
                                   const std::string& selected_id) {
  if (profile_menu_runner_) {
    profile_menu_runner_->Cancel();
  }
  profiles_ = std::move(profiles);
  const auto find = [this](const std::string& id) {
    return static_cast<size_t>(
        std::ranges::find(profiles_, id, &ProfileChoice::id) -
        profiles_.begin());
  };
  if (find(own_profile_.id) == profiles_.size()) {
    profiles_.push_back(own_profile_);
  }
  selected_profile_ = find(selected_id);
  if (selected_profile_ == profiles_.size()) {
    selected_profile_ = find(own_profile_.id);
  }
  profile_pending_ = false;
  UpdateProfilePill();
  CloseNewProfile();
}

void CreateSpacePanel::UpdateProfilePill() {
  const std::u16string name = selected_profile_ < profiles_.size()
                                  ? profiles_[selected_profile_].name
                                  : std::u16string();
  profile_name_->SetText(name);
  profile_pill_->GetViewAccessibility().SetName(u"Profile: " + name);
  if (create_profile_) {
    profile_pill_->SetTooltipText(u"Choose a Profile");
  }
}

void CreateSpacePanel::OpenProfileMenu() {
  if (!create_profile_ || !GetWidget() || new_profile_row_->GetVisible() ||
      (profile_menu_runner_ && profile_menu_runner_->IsRunning())) {
    return;
  }
  profile_menu_runner_.reset();
  profile_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  for (size_t i = 0; i < profiles_.size(); ++i) {
    profile_menu_model_->AddCheckItem(
        kFirstProfileCommand + static_cast<int>(i), profiles_[i].name);
  }
  profile_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  profile_menu_model_->AddItem(kNewProfileCommand, u"New Profile…");
  // CONTEXT_MENU gets the native menu on macOS, as in Arc.
  profile_menu_runner_ = std::make_unique<views::MenuRunner>(
      profile_menu_model_.get(), views::MenuRunner::CONTEXT_MENU);
  // Arc's menu covers the pill's end: its left edge just past the chevron, its
  // top just under the pill's top. macOS draws a context menu about 6 DIP
  // right of and 8 DIP above the point it gets.
  const gfx::Rect pill = profile_pill_->GetBoundsInScreen();
  const gfx::Rect chevron = profile_chevron_->GetBoundsInScreen();
  profile_menu_runner_->RunMenuAt(
      GetWidget(), nullptr,
      gfx::Rect(gfx::Point(chevron.right() - 4, pill.y() + 10), gfx::Size()),
      views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
}

void CreateSpacePanel::ShowNewProfile() {
  profile_error_->SetVisible(false);
  new_profile_name_->SetInvalid(false);
  new_profile_name_->SetText({});
  new_profile_name_->SetReadOnly(false);
  profile_row_->SetVisible(false);
  new_profile_row_->SetVisible(true);
  new_profile_name_->RequestFocus();
}

void CreateSpacePanel::CloseNewProfile() {
  if (!new_profile_row_->GetVisible()) {
    return;
  }
  const bool had_focus = new_profile_name_->HasFocus();
  new_profile_row_->SetVisible(false);
  profile_error_->SetVisible(false);
  profile_row_->SetVisible(true);
  if (had_focus) {
    profile_pill_->RequestFocus();
  }
}

bool CreateSpacePanel::SubmitProfile() {
  if (profile_pending_) {
    return true;
  }
  if (!create_profile_) {
    return false;
  }
  std::u16string name;
  base::TrimWhitespace(new_profile_name_->GetText(), base::TRIM_ALL, &name);
  if (name.empty()) {
    ShowProfileError(u"Enter a Profile name.");
    new_profile_name_->RequestFocus();
    return false;
  }
  // Counted in UTF-16 units, so emoji count double.
  if (name.size() > kMaxProfileName) {
    ShowProfileError(u"Profile names can be up to 64 characters.");
    new_profile_name_->RequestFocus();
    return false;
  }
  const std::u16string folded = base::i18n::FoldCase(name);
  if (std::ranges::any_of(profiles_, [&folded](const ProfileChoice& profile) {
        return base::i18n::FoldCase(profile.name) == folded;
      })) {
    ShowProfileError(u"Name already in use.");
    new_profile_name_->RequestFocus();
    return false;
  }
  profile_pending_ = true;
  new_profile_name_->SetReadOnly(true);
  // SetReadOnly leaves the caret blinking, and its next tick DCHECKs on a
  // read-only field. A selection hides the caret and stops the timer.
  new_profile_name_->SelectAll(false);
  // Posted like Create, so the key handler unwinds first.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<CreateSpacePanel> panel, std::u16string name) {
            if (!panel) {
              return;
            }
            auto create_profile = panel->create_profile_;
            create_profile.Run(
                name, base::BindOnce(&CreateSpacePanel::OnProfileDone, panel));
          },
          weak_factory_.GetWeakPtr(), std::move(name)));
  return true;
}

void CreateSpacePanel::OnProfileDone(const std::u16string& error) {
  profile_pending_ = false;
  const bool create_after = std::exchange(create_after_profile_, false);
  new_profile_name_->SetReadOnly(false);
  // Brings the caret back.
  new_profile_name_->ClearSelection();
  UpdateCreateButton();
  if (error.empty()) {
    CloseNewProfile();
    if (create_after) {
      RunCreate();
    }
    return;
  }
  ShowProfileError(error);
}

void CreateSpacePanel::ShowProfileError(const std::u16string& error) {
  if (!new_profile_row_->GetVisible()) {
    return;
  }
  new_profile_name_->SetInvalid(true);
  profile_error_->SetText(error);
  profile_error_->SetVisible(true);
  profile_error_->GetViewAccessibility().AnnounceText(error);
}

std::u16string CreateSpacePanel::TrimmedName() const {
  std::u16string name;
  base::TrimWhitespace(name_->GetText(), base::TRIM_ALL, &name);
  return name;
}

void CreateSpacePanel::UpdateCreateButton() {
  const bool enabled = !TrimmedName().empty() && !create_after_profile_;
  create_button_->SetEnabled(enabled);
  controls::StyleButton(*create_button_, controls::Kind::kPrimary,
                        controls::kLarge, GetColors(GetColorProvider()).dark);
}

void CreateSpacePanel::Create() {
  if (TrimmedName().empty() || create_after_profile_) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&CreateSpacePanel::RunCreate, weak_factory_.GetWeakPtr()));
}

void CreateSpacePanel::Cancel() {
  create_after_profile_ = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<CreateSpacePanel> panel) {
                       if (panel) {
                         // A copy, since closing deletes the panel.
                         auto cancel = panel->cancel_;
                         cancel.Run();
                       }
                     },
                     weak_factory_.GetWeakPtr()));
}

void CreateSpacePanel::RunCreate() {
  const std::u16string name = TrimmedName();
  if (name.empty()) {
    return;
  }
  // Create the Profile first when the user is still in New Profile…, or wait
  // for one already in flight, rather than landing the Space in the current
  // Profile.
  if (profile_pending_ || new_profile_row_->GetVisible()) {
    if (!SubmitProfile()) {
      return;
    }
    create_after_profile_ = true;
    UpdateCreateButton();
    return;
  }
  auto weak = weak_factory_.GetWeakPtr();
  // A copy, since success deletes the panel.
  auto create = create_;
  const std::string profile_id = selected_profile_ < profiles_.size()
                                     ? profiles_[selected_profile_].id
                                     : std::string();
  const std::u16string error = create.Run(name, icon_, theme_, profile_id);
  if (!weak || error.empty()) {
    return;
  }
  name_->SetInvalid(true);
  error_->SetText(error);
  error_->SetVisible(true);
  error_->GetViewAccessibility().AnnounceText(error);
}

BEGIN_METADATA(CreateSpacePanel)
END_METADATA

}  // namespace myarc
