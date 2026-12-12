#include "myarc/little_arc.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/security_state/core/security_state.h"
#include "components/url_formatter/url_formatter.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "myarc/agent_profile.h"
#include "myarc/app_activation.h"
#include "myarc/bridge.rs.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/icons.h"
#include "myarc/little_arc_prefs.h"
#include "myarc/shortcut_labels.h"
#include "myarc/space_icon_catalog.h"
#include "myarc/spaces_index.h"
#include "myarc/test_buildflags.h"
#include "myarc/workspace_lifecycle.h"
#include "myarc/workspace_service.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/base/base_window.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/widget/widget.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

namespace myarc {

namespace {

// Arc's Little Arc is a small window. No capture of a real one exists yet;
// this size is 16:10, as Arc's Settings illustration of it shows, and wide
// enough for a page's desktop layout.
constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 600;
// Each further Little Arc opens this far down and right of the last.
constexpr int kCascade = 22;

constexpr int kControlHeight = 28;
constexpr int kChipHeight = 20;
// The Space chip's and the shortcut keycap's inset inside their control. Their
// corner radius is the control's less this, so the arcs share a center.
constexpr int kChipInset = 4;
constexpr int kKeyInset = 5;
constexpr int kGap = 8;

struct Palette {
  SkColor frame;
  SkColor pill;
  SkColor chip;
  SkColor button;
  SkColor stroke;
  SkColor hover;
  SkColor ink;
  SkColor muted;
  SkColor accent;
};

constexpr Palette kLight = {
    .frame = SkColorSetRGB(0xe4, 0xe4, 0xeb),
    .pill = SkColorSetRGB(0xd6, 0xd6, 0xdf),
    .chip = SkColorSetRGB(0xf6, 0xf6, 0xf8),
    .button = SkColorSetRGB(0xf6, 0xf6, 0xf8),
    .stroke = SkColorSetARGB(0x24, 0x00, 0x00, 0x00),
    .hover = SkColorSetARGB(0x10, 0x00, 0x00, 0x00),
    .ink = SkColorSetRGB(0x3a, 0x3a, 0x44),
    .muted = SkColorSetRGB(0x86, 0x86, 0x92),
    .accent = SkColorSetRGB(0x3b, 0x5f, 0xc8),
};

constexpr Palette kDark = {
    .frame = SkColorSetRGB(0x2a, 0x2a, 0x30),
    .pill = SkColorSetRGB(0x3a, 0x3a, 0x42),
    .chip = SkColorSetRGB(0x4a, 0x4a, 0x53),
    .button = SkColorSetRGB(0x3a, 0x3a, 0x42),
    .stroke = SkColorSetARGB(0x30, 0xff, 0xff, 0xff),
    .hover = SkColorSetARGB(0x14, 0xff, 0xff, 0xff),
    .ink = SkColorSetRGB(0xe8, 0xe8, 0xec),
    .muted = SkColorSetRGB(0x9a, 0x9a, 0xa4),
    .accent = SkColorSetRGB(0x93, 0xab, 0xff),
};

bool IsLittleArcMode() {
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  return command_line.HasSwitch("myarc-visual-parity") &&
         command_line.HasSwitch("myarc-workspace-sidebar");
}

gfx::FontList Font(int size, gfx::Font::Weight weight) {
  const gfx::FontList base;
  return base.Derive(size - base.GetFontSize(), gfx::Font::NORMAL, weight);
}

views::Label* AddLabel(views::View* parent,
                       int size,
                       gfx::Font::Weight weight) {
  auto* label = parent->AddChildView(std::make_unique<views::Label>());
  label->SetFontList(Font(size, weight));
  label->SetAutoColorReadabilityEnabled(false);
  label->SetSubpixelRenderingEnabled(false);
  label->SetCanProcessEventsWithinSubtree(false);
  return label;
}

void FillRoundRect(gfx::Canvas* canvas,
                   const gfx::Rect& bounds,
                   int radius,
                   SkColor fill,
                   std::optional<SkColor> stroke = std::nullopt) {
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(fill);
  canvas->DrawRoundRect(gfx::RectF(bounds), radius, flags);
  if (stroke) {
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(*stroke);
    gfx::RectF edge(bounds);
    edge.Inset(0.5f);
    canvas->DrawRoundRect(edge, radius - 0.5f, flags);
  }
}

// What the header shows about the Space "Open in" moves the page to.
struct TargetSpace {
  bool found = false;
  std::u16string name;
  SpaceIconChoice icon;
};

TargetSpace FindTargetSpace(BrowserWindowInterface& little_arc) {
  TargetSpace target;
  BrowserWindowInterface* window = LittleArcMoveTarget(little_arc);
  auto* adapter =
      window ? BrowserWorkspaceAdapter::ForBrowser(*window) : nullptr;
  if (!adapter) {
    return target;
  }
  const auto sidebar = adapter->Sidebar();
  if (!sidebar.ok) {
    return target;
  }
  target.found = true;
  target.name = base::UTF8ToUTF16(std::string(sidebar.current_space.name));
  switch (sidebar.current_space.icon_kind) {
    case foundation::SpaceIconKind::Emoji:
      target.icon.kind = SpaceIconChoice::Kind::kEmoji;
      break;
    case foundation::SpaceIconKind::Named:
      target.icon.kind = SpaceIconChoice::Kind::kNamed;
      break;
    default:
      break;
  }
  target.icon.value = std::string(sidebar.current_space.icon);
  return target;
}

SpaceIconChoice SpaceIconFromFoundation(foundation::SpaceIconKind kind,
                                        std::string_view value) {
  SpaceIconChoice choice;
  switch (kind) {
    case foundation::SpaceIconKind::Emoji:
      choice.kind = SpaceIconChoice::Kind::kEmoji;
      break;
    case foundation::SpaceIconKind::Named:
      choice.kind = SpaceIconChoice::Kind::kNamed;
      break;
    default:
      return choice;
  }
  choice.value = std::string(value);
  if (!IsBundledSpaceIcon(choice)) {
    return {};
  }
  return choice;
}

SpaceIconChoice SpaceIconFromIndexed(IndexedSpace::IconKind kind,
                                     std::string_view value) {
  SpaceIconChoice choice;
  switch (kind) {
    case IndexedSpace::IconKind::kEmoji:
      choice.kind = SpaceIconChoice::Kind::kEmoji;
      break;
    case IndexedSpace::IconKind::kNamed:
      choice.kind = SpaceIconChoice::Kind::kNamed;
      break;
    default:
      return choice;
  }
  choice.value = std::string(value);
  if (!IsBundledSpaceIcon(choice)) {
    return {};
  }
  return choice;
}

std::u16string ProfileDisplayName(const ProfileAttributesEntry& entry,
                                  const ProfileManager& manager) {
  if (entry.IsUsingDefaultName() &&
      entry.GetPath() ==
          profiles::GetDefaultProfileDir(manager.user_data_dir())) {
    return u"Default";
  }
  return entry.GetLocalProfileName();
}

base::FilePath ResolveProfilePath(const std::string& profile_dir) {
  ProfileManager* manager = g_browser_process->profile_manager();
  if (!manager || !IsIndexableProfileDir(profile_dir)) {
    return {};
  }
  for (const ProfileAttributesEntry* entry :
       manager->GetProfileAttributesStorage()
           .GetAllProfilesAttributesSortedForDisplay()) {
    if (entry->IsOmitted() || entry->IsEphemeral() ||
        IsAgentProfileDir(entry->GetPath().BaseName().AsUTF8Unsafe()) ||
        IsProfileDirectoryMarkedForDeletion(entry->GetPath())) {
      continue;
    }
    if (entry->GetPath().BaseName().AsUTF8Unsafe() == profile_dir) {
      return entry->GetPath();
    }
  }
  return {};
}

struct PickerSpaceEntry {
  uint64_t id = 0;
  std::u16string name;
  SpaceIconChoice icon;
};

struct PickerProfileGroup {
  std::string profile_dir;
  std::u16string profile_name;
  bool same_profile = false;
  std::vector<PickerSpaceEntry> spaces;
};

std::vector<PickerSpaceEntry> SpacesForProfile(
    const std::string& profile_dir,
    const std::vector<IndexedSpace>& indexed,
    Profile* loaded_profile) {
  std::vector<PickerSpaceEntry> spaces;
  for (const IndexedSpace& space : indexed) {
    if (space.profile_dir != profile_dir) {
      continue;
    }
    spaces.push_back({.id = space.space_id,
                      .name = base::UTF8ToUTF16(space.name),
                      .icon = SpaceIconFromIndexed(space.icon_kind,
                                                   space.icon)});
  }
  if (!spaces.empty() || !loaded_profile) {
    return spaces;
  }
  const auto snapshot =
      WorkspaceService::ForProfile(*loaded_profile).ExportSnapshot();
  if (!snapshot) {
    return spaces;
  }
  for (const auto& space : snapshot->spaces) {
    spaces.push_back(
        {.id = space.id,
         .name = base::UTF8ToUTF16(std::string(space.name)),
         .icon = SpaceIconFromFoundation(space.icon_kind,
                                         std::string_view(space.icon.data(),
                                                          space.icon.size()))});
  }
  return spaces;
}

std::vector<PickerProfileGroup> CollectPickerGroups(
    BrowserWindowInterface& little_arc,
    uint64_t* current_space_id) {
  if (current_space_id) {
    *current_space_id = 0;
  }
  Profile* own_profile = little_arc.GetProfile();
  const std::string own_dir = own_profile->GetBaseName().AsUTF8Unsafe();
  std::vector<PickerSpaceEntry> live_own_spaces;
  BrowserWindowInterface* window = LittleArcMoveTarget(little_arc);
  auto* adapter =
      window ? BrowserWorkspaceAdapter::ForBrowser(*window) : nullptr;
  if (adapter) {
    const auto sidebar = adapter->Sidebar();
    if (sidebar.ok) {
      if (current_space_id) {
        *current_space_id = sidebar.current_space.id;
      }
      for (const auto& space : sidebar.spaces) {
        live_own_spaces.push_back(
            {.id = space.id,
             .name = base::UTF8ToUTF16(std::string(space.name)),
             .icon = SpaceIconFromFoundation(
                 space.icon_kind,
                 std::string_view(space.icon.data(), space.icon.size()))});
      }
    }
  }

  ProfileManager* manager = g_browser_process->profile_manager();
  PrefService* local_state = g_browser_process->local_state();
  if (!manager) {
    std::vector<PickerProfileGroup> groups;
    if (!live_own_spaces.empty()) {
      groups.push_back({.profile_dir = own_dir,
                        .profile_name = u"Default",
                        .same_profile = true,
                        .spaces = std::move(live_own_spaces)});
    }
    return groups;
  }

  const std::vector<IndexedSpace> indexed =
      local_state ? ReadSpacesIndex(*local_state) : std::vector<IndexedSpace>{};
  const bool allow_other_profiles =
      !own_profile->IsOffTheRecord() && !own_profile->IsGuestSession();

  std::optional<PickerProfileGroup> own_group;
  std::vector<PickerProfileGroup> other_groups;
  for (const ProfileAttributesEntry* entry :
       manager->GetProfileAttributesStorage()
           .GetAllProfilesAttributesSortedForDisplay()) {
    if (entry->IsOmitted() || entry->IsEphemeral() ||
        IsAgentProfileDir(entry->GetPath().BaseName().AsUTF8Unsafe()) ||
        IsProfileDirectoryMarkedForDeletion(entry->GetPath())) {
      continue;
    }
    const std::string dir = entry->GetPath().BaseName().AsUTF8Unsafe();
    const bool is_own = (dir == own_dir);
    if (!is_own && !allow_other_profiles) {
      continue;
    }
    std::vector<PickerSpaceEntry> spaces =
        is_own && !live_own_spaces.empty()
            ? live_own_spaces
            : SpacesForProfile(dir, indexed,
                               manager->GetProfileByPath(entry->GetPath()));
    if (spaces.empty()) {
      continue;
    }
    PickerProfileGroup group{
        .profile_dir = dir,
        .profile_name = ProfileDisplayName(*entry, *manager),
        .same_profile = is_own,
        .spaces = std::move(spaces),
    };
    if (is_own) {
      own_group = std::move(group);
    } else {
      other_groups.push_back(std::move(group));
    }
  }

  std::vector<PickerProfileGroup> result;
  if (own_group) {
    result.push_back(std::move(*own_group));
  } else if (!live_own_spaces.empty()) {
    result.push_back({.profile_dir = own_dir,
                      .profile_name = u"Default",
                      .same_profile = true,
                      .spaces = std::move(live_own_spaces)});
  }
  for (auto& group : other_groups) {
    result.push_back(std::move(group));
  }
  return result;
}

bool HasPickerOptions(BrowserWindowInterface& little_arc,
                      bool current_space_found) {
  const auto groups = CollectPickerGroups(little_arc, nullptr);
  if (groups.size() > 1) {
    return true;
  }
  size_t total_spaces = 0;
  for (const auto& group : groups) {
    total_spaces += group.spaces.size();
  }
  return total_spaces > 1 || (!current_space_found && total_spaces > 0);
}

gfx::Rect InitialBounds(Profile& profile) {
  int open = 0;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        open += IsLittleArc(*browser) && browser->GetProfile() == &profile;
        return true;
      });
  const gfx::Rect area =
      display::Screen::Get()->GetDisplayForNewWindows().work_area();
  const gfx::Size size(std::min(kWindowWidth, area.width()),
                       std::min(kWindowHeight, area.height()));
  const int step = kCascade * (open % 8);
  gfx::Rect bounds(area.x() + (area.width() - size.width()) / 2 + step,
                   area.y() + (area.height() - size.height()) / 4 + step,
                   size.width(), size.height());
  bounds.AdjustToFit(area);
  return bounds;
}

}  // namespace

// The address pill: the target Space's chip at its left and the page's
// security sign and host centred. A press opens the command bar on the
// address.
class LittleArcAddressPill final : public views::Button {
  METADATA_HEADER(LittleArcAddressPill, views::Button)

 public:
  explicit LittleArcAddressPill(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetAccessibleName(u"Address");
    SetTooltipText(u"Edit the address (" +
                   ShortcutLabel(u"⌘L", u"Ctrl+L") + u")");
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    chip_icon_ = AddChildView(std::make_unique<views::ImageView>());
    chip_icon_->SetCanProcessEventsWithinSubtree(false);
    chip_name_ = AddLabel(this, 11, gfx::Font::Weight::MEDIUM);
    security_ = AddChildView(std::make_unique<views::ImageView>());
    security_->SetCanProcessEventsWithinSubtree(false);
    host_ = AddLabel(this, 13, gfx::Font::Weight::NORMAL);
    host_->SetElideBehavior(gfx::ELIDE_HEAD);
  }

  // A host-less address, such as a file: or data: URL, elides at its tail so
  // its scheme stays visible.
  void Set(const Palette& palette,
           const TargetSpace& space,
           const std::u16string& host,
           bool host_less,
           bool blank,
           const gfx::VectorIcon* security_icon,
           const std::u16string& security_name) {
    palette_ = palette;
    chip_shown_ = space.found;
    chip_icon_->SetVisible(space.found);
    chip_name_->SetVisible(space.found);
    if (space.found) {
      ui::ImageModel icon = SpaceIconImage(space.icon, palette.ink, 12);
      chip_icon_->SetImage(icon.IsEmpty() ? ui::ImageModel::FromVectorIcon(
                                                kSmileIcon, palette.ink, 12)
                                          : icon);
      chip_name_->SetText(space.name);
      chip_name_->SetEnabledColor(palette.ink);
    }
    host_->SetElideBehavior(host_less && !blank ? gfx::ELIDE_TAIL
                                                : gfx::ELIDE_HEAD);
    host_->SetText(blank ? u"Search or Enter URL…" : host);
    host_->SetEnabledColor(blank ? palette.muted : palette.ink);
    security_->SetVisible(security_icon != nullptr);
    if (security_icon) {
      security_->SetImage(
          ui::ImageModel::FromVectorIcon(*security_icon, palette.muted, 11));
      security_->SetTooltipText(security_name);
    }
    GetViewAccessibility().SetDescription(blank ? std::u16string() : host);
    InvalidateLayout();
    SchedulePaint();
  }

  void Layout(PassKey) override {
    const int chip_y = (height() - kChipHeight) / 2;
    chip_bounds_ = gfx::Rect();
    if (chip_shown_) {
      const int name_width = std::min(chip_name_->GetPreferredSize().width(),
                                      std::max(0, width() / 4));
      chip_bounds_ =
          gfx::Rect(kChipInset, chip_y, 6 + 12 + 4 + name_width + 7,
                    kChipHeight);
      chip_icon_->SetBounds(chip_bounds_.x() + 6,
                            chip_y + (kChipHeight - 12) / 2, 12, 12);
      chip_name_->SetBounds(chip_icon_->bounds().right() + 4, chip_y,
                            name_width, kChipHeight);
    }
    // The host centres on the whole pill, as in Arc, unless the chip is in
    // its way.
    const int security_width = security_->GetVisible() ? 11 + 5 : 0;
    const int left = chip_bounds_.IsEmpty() ? 10 : chip_bounds_.right() + 8;
    const int room = std::max(0, width() - left - 10);
    const int host_width =
        std::min(host_->GetPreferredSize().width(), room - security_width);
    const int content = security_width + std::max(0, host_width);
    const int x =
        std::clamp((width() - content) / 2, left, left + room - content);
    if (security_->GetVisible()) {
      security_->SetBounds(x, (height() - 11) / 2, 11, 11);
    }
    host_->SetBounds(x + security_width, 0, std::max(0, host_width), height());
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    FillRoundRect(canvas, GetLocalBounds(), LittleArcHeader::CardRadius(),
                  palette_.pill);
    if (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED) {
      FillRoundRect(canvas, GetLocalBounds(), LittleArcHeader::CardRadius(),
                    palette_.hover);
    }
    if (!chip_bounds_.IsEmpty()) {
      FillRoundRect(canvas, chip_bounds_,
                    LittleArcHeader::CardRadius() - kChipInset, palette_.chip);
    }
  }

 private:
  Palette palette_ = kLight;
  bool chip_shown_ = false;
  gfx::Rect chip_bounds_;
  raw_ptr<views::ImageView> chip_icon_ = nullptr;
  raw_ptr<views::Label> chip_name_ = nullptr;
  raw_ptr<views::ImageView> security_ = nullptr;
  raw_ptr<views::Label> host_ = nullptr;
};

BEGIN_METADATA(LittleArcAddressPill)
END_METADATA

namespace {

constexpr int kOpenInMenuWidth = 24;

class LittleArcOpenInPrimaryButton final : public views::Button {
  METADATA_HEADER(LittleArcOpenInPrimaryButton, views::Button)

 public:
  explicit LittleArcOpenInPrimaryButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    prefix_ = AddLabel(this, 12, gfx::Font::Weight::NORMAL);
    prefix_->SetText(u"Open in");
    name_ = AddLabel(this, 12, gfx::Font::Weight::MEDIUM);
    key_ = AddLabel(this, 10, gfx::Font::Weight::MEDIUM);
    key_->SetText(ShortcutLabel(u"⌘O", u"Ctrl+O"));
    key_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  }

  void Set(const Palette& palette,
           const TargetSpace& space,
           bool has_menu_segment) {
    palette_ = palette;
    has_menu_segment_ = has_menu_segment;
    SetEnabled(space.found);
    name_->SetText(space.found ? space.name : u"Space");
    const SkColor ink = space.found ? palette.ink : palette.muted;
    prefix_->SetEnabledColor(ink);
    name_->SetEnabledColor(space.found ? palette.accent : palette.muted);
    key_->SetEnabledColor(palette.muted);
    const std::u16string action =
        space.found ? u"Open in " + space.name
                    : u"Open a myArc window to move this page into a Space";
    SetAccessibleName(space.found ? action : u"Open in Space");
    const std::u16string open = ShortcutLabel(u"⌘O", u"Ctrl+O");
    SetTooltipText(space.found ? action + u" (" + open + u")" : action);
    PreferredSizeChanged();
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(10 + prefix_->GetPreferredSize().width() + 4 +
                         std::min(name_->GetPreferredSize().width(), 160) + 6 +
                         KeyWidth() + kKeyInset,
                     kControlHeight);
  }

  void Layout(PassKey) override {
    int x = 10;
    const int prefix_width = prefix_->GetPreferredSize().width();
    prefix_->SetBounds(x, 0, prefix_width, height());
    x += prefix_width + 4;
    const int name_width =
        std::max(0, std::min(name_->GetPreferredSize().width(),
                             width() - x - 6 - KeyWidth() - kKeyInset));
    name_->SetBounds(x, 0, name_width, height());
    key_bounds_ = gfx::Rect(width() - kKeyInset - KeyWidth(),
                            (height() - 18) / 2, KeyWidth(), 18);
    key_->SetBoundsRect(key_bounds_);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    if (GetEnabled() &&
        (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED)) {
      canvas->Save();
      const int right_inset = has_menu_segment_ ? 0 : 1;
      canvas->ClipRect(
          gfx::Rect(1, 1, std::max(0, width() - 1 - right_inset),
                    std::max(0, height() - 2)));
      const int pill_w =
          has_menu_segment_ ? width() + 1 + kOpenInMenuWidth : width();
      FillRoundRect(canvas, gfx::Rect(1, 1, pill_w - 2, height() - 2),
                    LittleArcHeader::CardRadius() - 1, palette_.hover);
      canvas->Restore();
    }
    FillRoundRect(canvas, key_bounds_,
                  LittleArcHeader::CardRadius() - kKeyInset, palette_.hover);
  }

 private:
  int KeyWidth() const { return key_->GetPreferredSize().width() + 8; }

  Palette palette_ = kLight;
  bool has_menu_segment_ = false;
  gfx::Rect key_bounds_;
  raw_ptr<views::Label> prefix_ = nullptr;
  raw_ptr<views::Label> name_ = nullptr;
  raw_ptr<views::Label> key_ = nullptr;
};

BEGIN_METADATA(LittleArcOpenInPrimaryButton)
END_METADATA

class LittleArcOpenInMenuButton final : public views::Button {
  METADATA_HEADER(LittleArcOpenInMenuButton, views::Button)

 public:
  explicit LittleArcOpenInMenuButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    SetAccessibleName(u"Choose Space or Profile");
    SetTooltipText(u"Choose Space or Profile (" +
                   ShortcutLabel(u"⌥⌘O", u"Ctrl+Alt+O") + u")");
    chevron_ = AddChildView(std::make_unique<views::ImageView>());
    chevron_->SetCanProcessEventsWithinSubtree(false);
  }

  void Set(const Palette& palette) {
    palette_ = palette;
    chevron_->SetImage(
        ui::ImageModel::FromVectorIcon(kChevronDownIcon, palette.muted, 10));
    SchedulePaint();
  }

  void Layout(PassKey) override {
    chevron_->SetBounds((width() - 10) / 2, (height() - 10) / 2, 10, 10);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    if (GetEnabled() &&
        (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED)) {
      canvas->Save();
      canvas->ClipRect(
          gfx::Rect(0, 1, std::max(0, width() - 1), std::max(0, height() - 2)));
      const int total_w = parent() ? parent()->width() : width();
      const int offset_x = parent() ? x() : 0;
      FillRoundRect(canvas,
                    gfx::Rect(1 - offset_x, 1, total_w - 2, height() - 2),
                    LittleArcHeader::CardRadius() - 1, palette_.hover);
      canvas->Restore();
    }
  }

 private:
  Palette palette_ = kLight;
  raw_ptr<views::ImageView> chevron_ = nullptr;
};

BEGIN_METADATA(LittleArcOpenInMenuButton)
END_METADATA

}  // namespace

// Split button: "Open in <Space>" and its key moves the page into that Space and closes
// the window; the trailing chevron opens a menu of Spaces grouped by Profile.
class LittleArcOpenInButton final : public views::View {
  METADATA_HEADER(LittleArcOpenInButton, views::View)

 public:
  LittleArcOpenInButton(views::Button::PressedCallback move_callback,
                        views::Button::PressedCallback pick_callback) {
    primary_ = AddChildView(
        std::make_unique<LittleArcOpenInPrimaryButton>(
            std::move(move_callback)));
    menu_ = AddChildView(
        std::make_unique<LittleArcOpenInMenuButton>(std::move(pick_callback)));
  }

  void Set(const Palette& palette,
           const TargetSpace& space,
           bool picker_available) {
    palette_ = palette;
    picker_available_ = picker_available;
    primary_->Set(palette, space, picker_available);
    menu_->SetVisible(picker_available);
    menu_->Set(palette);
    PreferredSizeChanged();
    InvalidateLayout();
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int primary_w = primary_->GetPreferredSize().width();
    const int menu_w = picker_available_ ? 1 + kOpenInMenuWidth : 0;
    return gfx::Size(primary_w + menu_w, kControlHeight);
  }

  void Layout(PassKey) override {
    if (picker_available_) {
      const int primary_w = std::max(0, width() - 1 - kOpenInMenuWidth);
      primary_->SetBounds(0, 0, primary_w, height());
      menu_->SetBounds(primary_w + 1, 0, kOpenInMenuWidth, height());
    } else {
      primary_->SetBounds(0, 0, width(), height());
    }
  }

  void OnPaint(gfx::Canvas* canvas) override {
    FillRoundRect(canvas, GetLocalBounds(), LittleArcHeader::CardRadius(),
                  palette_.button, palette_.stroke);
    if (picker_available_) {
      const int divider_x = primary_->bounds().right();
      cc::PaintFlags flags;
      flags.setColor(palette_.stroke);
      canvas->DrawRect(gfx::RectF(divider_x, 1, 1, height() - 2), flags);
    }
  }

 private:
  Palette palette_ = kLight;
  bool picker_available_ = false;
  raw_ptr<LittleArcOpenInPrimaryButton> primary_ = nullptr;
  raw_ptr<LittleArcOpenInMenuButton> menu_ = nullptr;
};

BEGIN_METADATA(LittleArcOpenInButton)
END_METADATA

bool IsLittleArc(const BrowserWindowInterface& browser) {
  const BrowserInitState* state = BrowserInitState::From(&browser);
  return state && state->create_params().myarc_little_arc;
}

namespace {

class LittleArcRegistry;

// Follows one Little Arc's page so every main window's sidebar redraws on its
// title, favicon or URL, and forgets the window once its page is gone.
class LittleArcWatcher final : public content::WebContentsObserver {
 public:
  LittleArcWatcher(BrowserWindowInterface& browser,
                   content::WebContents& page);

  // content::WebContentsObserver:
  void TitleWasSet(content::NavigationEntry* entry) override;
  void DidFinishNavigation(content::NavigationHandle* handle) override;
  void DidStopLoading() override;
  void WebContentsDestroyed() override;

 private:
  void Notify();

  const raw_ptr<BrowserWindowInterface> browser_;
  base::WeakPtrFactory<LittleArcWatcher> weak_factory_{this};
};

// Every open Little Arc window across Profiles, with its stable ID and the
// watcher that follows its page. UI thread only.
class LittleArcRegistry final {
 public:
  static LittleArcRegistry& Get() {
    static base::NoDestructor<LittleArcRegistry> registry;
    return *registry;
  }

  // Starts following `browser`, a new Little Arc, and returns its ID.
  uint64_t Track(BrowserWindowInterface& browser) {
    if (const auto entry = windows_.find(&browser); entry != windows_.end()) {
      return entry->second.id;
    }
    content::WebContents* page =
        browser.GetTabStripModel()->GetActiveWebContents();
    if (!page) {
      return 0;
    }
    Entry entry{.id = next_id_++};
    entry.watcher = std::make_unique<LittleArcWatcher>(browser, *page);
    const uint64_t id = entry.id;
    entry.closed = browser.RegisterBrowserDidClose(base::BindRepeating(
        &LittleArcRegistry::Forget, base::Unretained(this)));
    windows_.insert_or_assign(&browser, std::move(entry));
    Notify();
    return id;
  }

  uint64_t IdFor(const BrowserWindowInterface& browser) const {
    const auto entry =
        windows_.find(const_cast<BrowserWindowInterface*>(&browser));
    return entry == windows_.end() ? 0 : entry->second.id;
  }

  BrowserWindowInterface* Find(uint64_t id) const {
    for (const auto& [browser, entry] : windows_) {
      if (entry.id == id) {
        return browser;
      }
    }
    return nullptr;
  }

  void Forget(BrowserWindowInterface* browser) {
    if (windows_.erase(browser)) {
      Notify();
    }
  }

  base::CallbackListSubscription Subscribe(base::RepeatingClosure callback) {
    return changed_.Add(std::move(callback));
  }

  void Notify() { changed_.Notify(); }

 private:
  friend class base::NoDestructor<LittleArcRegistry>;

  struct Entry {
    uint64_t id = 0;
    std::unique_ptr<LittleArcWatcher> watcher;
    base::CallbackListSubscription closed;
  };

  LittleArcRegistry() = default;
  ~LittleArcRegistry() = default;

  // The ID `Track` handed out last; never reused, so a row can't name another
  // window's Little Arc.
  uint64_t next_id_ = 1;
  std::map<BrowserWindowInterface*, Entry> windows_;
  base::RepeatingClosureList changed_;
};

LittleArcWatcher::LittleArcWatcher(BrowserWindowInterface& browser,
                                   content::WebContents& page)
    : content::WebContentsObserver(&page), browser_(&browser) {}

void LittleArcWatcher::TitleWasSet(content::NavigationEntry* entry) {
  Notify();
}

void LittleArcWatcher::DidFinishNavigation(content::NavigationHandle* handle) {
  if (handle->IsInPrimaryMainFrame()) {
    Notify();
  }
}

void LittleArcWatcher::DidStopLoading() {
  Notify();
  // A page's favicon usually arrives just after its load ends.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&LittleArcWatcher::Notify, weak_factory_.GetWeakPtr()),
      base::Seconds(1));
}

void LittleArcWatcher::WebContentsDestroyed() {
  // Forget destroys this watcher. Do not access members afterwards.
  LittleArcRegistry::Get().Forget(browser_.get());
}

void LittleArcWatcher::Notify() {
  LittleArcRegistry::Get().Notify();
}

uint64_t NowEpochSecs() {
  const double secs = base::Time::Now().InSecondsFSinceUnixEpoch();
  return secs > 0 ? static_cast<uint64_t>(secs) : 0;
}

// Tracks idle Little Arc windows and archives + closes them once they pass
// Settings > Links > "Archive Little Arcs after".
class LittleArcArchiveManager final {
 public:
  static LittleArcArchiveManager& Get() {
    static base::NoDestructor<LittleArcArchiveManager> manager;
    return *manager;
  }

  void Touch(BrowserWindowInterface* browser) {
    if (!browser || !IsLittleArc(*browser)) {
      return;
    }
    last_active_secs_[browser] = NowEpochSecs();
    EnsureTimer();
  }

  void EnsureTimer() {
    if (!timer_.IsRunning()) {
      timer_.Start(FROM_HERE, base::Minutes(5), this,
                   &LittleArcArchiveManager::Sweep);
    }
  }

 private:
  friend class base::NoDestructor<LittleArcArchiveManager>;
  LittleArcArchiveManager() = default;
  ~LittleArcArchiveManager() = default;

  void Sweep() {
    PrefService* local_state = g_browser_process->local_state();
    const uint64_t threshold = LittleArcArchiveAfterSecs(local_state);
    const uint64_t now = NowEpochSecs();
    base::flat_set<BrowserWindowInterface*> alive;
    std::vector<BrowserWindowInterface*> due;
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&](BrowserWindowInterface* browser) {
          if (!IsLittleArc(*browser)) {
            return true;
          }
          alive.insert(browser);
          const bool focused =
              browser->GetWindow() && browser->GetWindow()->IsActive();
          content::WebContents* contents =
              browser->GetTabStripModel()->GetActiveWebContents();
          const bool audible = contents && contents->IsCurrentlyAudible();
          auto it = last_active_secs_.find(browser);
          if (it == last_active_secs_.end() || focused || audible) {
            last_active_secs_[browser] = now;
            return true;
          }
          if (foundation::should_archive_little_arc(
                  it->second, now, threshold, focused, audible)) {
            due.push_back(browser);
          }
          return true;
        });
    for (auto it = last_active_secs_.begin(); it != last_active_secs_.end();) {
      if (!alive.contains(it->first)) {
        it = last_active_secs_.erase(it);
      } else {
        ++it;
      }
    }
    for (BrowserWindowInterface* browser : due) {
      last_active_secs_.erase(browser);
      Profile* profile = browser->GetProfile();
      content::WebContents* contents =
          browser->GetTabStripModel()->GetActiveWebContents();
      bool can_close = true;
      if (profile && !profile->IsOffTheRecord() && contents) {
        const GURL url = contents->GetVisibleURL();
        if (url.SchemeIsHTTPOrHTTPS()) {
          const auto archived =
              WorkspaceService::ForProfile(*profile).ArchiveStandaloneUrl(
                  0, url.spec(), base::UTF16ToUTF8(contents->GetTitle()));
          if (!archived.ok) {
            LOG(WARNING) << "Little Arc auto-archive failed; keeping window "
                            "open: "
                         << std::string(archived.error);
            can_close = false;
          }
        }
      }
      if (can_close && browser->GetWindow()) {
        browser->GetWindow()->Close();
      }
    }
  }

  base::flat_map<BrowserWindowInterface*, uint64_t> last_active_secs_;
  base::RepeatingTimer timer_;
};

foundation::AtcMatchKind ToFfiMatchKind(AirTrafficMatchKind kind) {
  switch (kind) {
    case AirTrafficMatchKind::kStartsWith:
      return foundation::AtcMatchKind::StartsWith;
    case AirTrafficMatchKind::kEndsWith:
      return foundation::AtcMatchKind::EndsWith;
    case AirTrafficMatchKind::kEquals:
      return foundation::AtcMatchKind::Equals;
    case AirTrafficMatchKind::kContains:
      return foundation::AtcMatchKind::Contains;
  }
}

foundation::AtcTarget ToFfiTarget(const AirTrafficTarget& target) {
  foundation::AtcTarget out;
  switch (target.kind) {
    case AirTrafficTargetKind::kLittleArc:
      out.kind = foundation::AtcTargetKind::LittleArc;
      break;
    case AirTrafficTargetKind::kMostRecentSpace:
      out.kind = foundation::AtcTargetKind::MostRecentSpace;
      break;
    case AirTrafficTargetKind::kSpace:
      out.kind = foundation::AtcTargetKind::Space;
      out.profile_dir = rust::String(target.profile_dir);
      out.space_id = target.space_id;
      break;
  }
  return out;
}

void OpenLittleArcInLoadedProfile(
    base::WeakPtr<BrowserWindowInterface> little_arc,
    base::WeakPtr<Profile> target_profile,
    uint64_t space,
    GURL url,
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive);

bool OpenUrlInSpaceInProfile(const std::string& profile_dir,
                             uint64_t space,
                             const GURL& url) {
  ProfileManager* manager = g_browser_process->profile_manager();
  const base::FilePath path = ResolveProfilePath(profile_dir);
  if (!manager || path.empty() || space == 0 || !url.is_valid()) {
    return false;
  }
  auto on_loaded = base::BindOnce(
      [](uint64_t space, GURL url, Profile* profile) {
        if (!profile ||
            IsProfileDirectoryMarkedForDeletion(profile->GetPath()) ||
            IsAgentProfileDir(profile->GetBaseName().AsUTF8Unsafe())) {
          return;
        }
        auto keep_alive = ScopedProfileKeepAlive::TryAcquire(
            profile, ProfileKeepAliveOrigin::kSessionRestore);
        if (!keep_alive) {
          return;
        }
        WorkspaceService::ForProfile(*profile).WhenLoaded(base::BindOnce(
            &OpenLittleArcInLoadedProfile,
            base::WeakPtr<BrowserWindowInterface>(), profile->GetWeakPtr(),
            space, std::move(url), std::move(keep_alive)));
      },
      space, url);
  if (Profile* loaded = manager->GetProfileByPath(path)) {
    std::move(on_loaded).Run(loaded);
    return true;
  }
  return manager->LoadProfileByPath(path, /*incognito=*/false,
                                    std::move(on_loaded));
}

}  // namespace

BrowserWindowInterface* OpenLittleArc(Profile& profile, const GURL& url) {
  if (!IsLittleArcMode()) {
    return nullptr;
  }
  // Incognito windows open a Little Arc of their regular Profile; Guest keeps
  // its own.
  Profile& owner =
      profile.IsGuestSession() ? profile : *profile.GetOriginalProfile();
  if (GetBrowserWindowCreationStatusForProfile(owner) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    return nullptr;
  }
  BrowserWindowCreateParams params(BrowserWindowInterface::TYPE_POPUP, owner,
                                   /*from_user_gesture=*/true);
  params.myarc_little_arc = true;
  // Arc archives Little Arcs instead of restoring them; until myArc does, a
  // relaunch leaves them closed.
  params.omit_from_session_restore = true;
#if BUILDFLAG(IS_MAC)
  // No working fullscreen button, as in Arc. Tiling window managers such as
  // AeroSpace float a window without one, which suits a small window that comes
  // and goes. On macOS the button follows can_maximize, not can_fullscreen.
  params.can_fullscreen = false;
  params.can_maximize = false;
#endif
  params.initial_bounds = InitialBounds(owner);
  BrowserWindowInterface* browser = CreateBrowserWindow(std::move(params));
  if (!browser) {
    return nullptr;
  }
  const bool blank = !url.is_valid();
  NavigateParams navigate(
      browser, blank ? GURL(url::kAboutBlankURL) : url,
      blank ? ui::PAGE_TRANSITION_TYPED : ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  // An empty popup takes a new tab, so the page stays in this window.
  navigate.disposition = WindowOpenDisposition::kNewForegroundTab;
  navigate.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&navigate);
  // A link from another app, or the global hotkey, can show the window while
  // myArc is in the background. Its activation then raises the window that
  // was key before over the Little Arc.
  RaiseWhenAppActivates(browser->GetWindow()->GetNativeWindow());
  LittleArcArchiveManager::Get().Touch(browser);
  LittleArcRegistry::Get().Track(*browser);
  return browser;
}

bool OpenLittleArcOnModifierClick(Profile& profile, const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS() ||
      !IsLittleArcModifierClickEnabled(g_browser_process->local_state())) {
    return false;
  }
  return OpenLittleArc(profile, url) != nullptr;
}

bool OpenLinkFromOtherApp(Profile& profile, const GURL& url) {
  if (!IsLittleArcMode() || profile.IsOffTheRecord() || !url.is_valid()) {
    return false;
  }
  PrefService* local_state = g_browser_process->local_state();
  const AirTrafficConfig atc = ReadAirTrafficConfig(local_state);
  std::vector<foundation::AtcRule> rules;
  rules.reserve(atc.rules.size());
  for (const AirTrafficRule& rule : atc.rules) {
    foundation::AtcRule ffi_rule;
    ffi_rule.match_kind = ToFfiMatchKind(rule.match_kind);
    ffi_rule.pattern = rust::String(rule.pattern);
    ffi_rule.target = ToFfiTarget(rule.target);
    rules.push_back(std::move(ffi_rule));
  }
  const foundation::AtcTarget default_target = ToFfiTarget(atc.default_target);
  std::vector<foundation::AtcValidSpace> valid_spaces;
  if (local_state) {
    for (const IndexedSpace& space : ReadSpacesIndex(*local_state)) {
      if (space.agent) {
        continue;
      }
      foundation::AtcValidSpace valid;
      valid.profile_dir = rust::String(space.profile_dir);
      valid.space_id = space.space_id;
      valid_spaces.push_back(std::move(valid));
    }
  }
  const foundation::AtcTarget resolved =
      foundation::evaluate_air_traffic_control(
          std::string(url.scheme()), url.spec(),
          rust::Slice<const foundation::AtcRule>(rules.data(), rules.size()),
          default_target,
          rust::Slice<const foundation::AtcValidSpace>(valid_spaces.data(),
                                                       valid_spaces.size()));
  switch (resolved.kind) {
    case foundation::AtcTargetKind::None:
    case foundation::AtcTargetKind::MostRecentSpace:
      return false;
    case foundation::AtcTargetKind::Space:
      return OpenUrlInSpaceInProfile(std::string(resolved.profile_dir),
                                     resolved.space_id, url);
    case foundation::AtcTargetKind::LittleArc:
      break;
  }
  std::vector<BrowserWindowInterface*> little_arcs;
  rust::Vec<rust::String> shown;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!IsLittleArc(*browser) || browser->GetProfile() != &profile) {
          return true;
        }
        content::WebContents* contents =
            browser->GetTabStripModel()->GetActiveWebContents();
        little_arcs.push_back(browser);
        shown.push_back(rust::String(contents ? contents->GetVisibleURL().spec()
                                              : std::string()));
        return true;
      });
  const foundation::LittleArcRoute route =
      foundation::route_link_from_other_app(
          /*little_arc_enabled=*/true, std::string(url.scheme()), url.spec(),
          std::move(shown));
  switch (route.kind) {
    case foundation::LittleArcRouteKind::FocusLittleArc:
      if (route.index < little_arcs.size()) {
        ui::BaseWindow* window = little_arcs[route.index]->GetWindow();
        window->Show();
        RaiseWhenAppActivates(window->GetNativeWindow());
        LittleArcArchiveManager::Get().Touch(little_arcs[route.index]);
        return true;
      }
      return OpenLittleArc(profile, url) != nullptr;
    case foundation::LittleArcRouteKind::NewLittleArc:
      return OpenLittleArc(profile, url) != nullptr;
    default:
      return false;
  }
}

std::vector<OpenLittleArcEntry> OpenLittleArcs(Profile& viewer) {
  std::vector<OpenLittleArcEntry> arcs;
  const std::string viewer_dir = viewer.GetBaseName().AsUTF8Unsafe();
  ProfileManager* manager = g_browser_process->profile_manager();
  ProfileAttributesStorage* storage =
      manager ? &manager->GetProfileAttributesStorage() : nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!IsLittleArc(*browser)) {
          return true;
        }
        Profile* profile = browser->GetProfile();
        if (!profile) {
          return true;
        }
        const std::string dir = profile->GetBaseName().AsUTF8Unsafe();
        if (IsAgentProfileDir(dir)) {
          return true;
        }
        const uint64_t id = LittleArcRegistry::Get().IdFor(*browser);
        if (!id) {
          return true;
        }
        OpenLittleArcEntry arc;
        arc.id = id;
        arc.same_profile = dir == viewer_dir;
        arc.target_profile_dir = arc.same_profile ? dir : viewer_dir;
        if (!arc.same_profile) {
          const ProfileAttributesEntry* entry =
              storage ? storage->GetProfileAttributesWithPath(
                            profile->GetPath())
                      : nullptr;
          arc.profile_name = entry ? ProfileDisplayName(*entry, *manager)
                                   : base::UTF8ToUTF16(dir);
        }
        content::WebContents* page =
            browser->GetTabStripModel()->GetActiveWebContents();
        if (page) {
          arc.url = page->GetVisibleURL();
          arc.title = page->GetTitle();
          if (auto* entry = page->GetController().GetVisibleEntry();
              entry && entry->GetFavicon().valid) {
            arc.icon = entry->GetFavicon().image;
          }
        }
        if (arc.title.empty()) {
          arc.title =
              arc.url.is_valid() && arc.url.has_host()
                  ? base::UTF8ToUTF16(
                        url_formatter::StripWWW(std::string(arc.url.host())))
                  : u"New Tab";
        }
        arcs.push_back(std::move(arc));
        return true;
      });
  return arcs;
}

base::CallbackListSubscription SubscribeOpenLittleArcsChanged(
    base::RepeatingClosure callback) {
  return LittleArcRegistry::Get().Subscribe(std::move(callback));
}

void ActivateLittleArc(uint64_t id) {
  BrowserWindowInterface* browser = LittleArcRegistry::Get().Find(id);
  ui::BaseWindow* window = browser ? browser->GetWindow() : nullptr;
  if (!window) {
    return;
  }
  window->Show();
  window->Activate();
  RaiseWhenAppActivates(window->GetNativeWindow());
  LittleArcArchiveManager::Get().Touch(browser);
}

void CloseLittleArc(uint64_t id) {
  BrowserWindowInterface* browser = LittleArcRegistry::Get().Find(id);
  ui::BaseWindow* window = browser ? browser->GetWindow() : nullptr;
  if (window) {
    window->Close();
  }
}

bool PromoteLittleArc(uint64_t id, const std::string& target_profile_dir) {
  BrowserWindowInterface* browser = LittleArcRegistry::Get().Find(id);
  if (!browser || !IsLittleArc(*browser)) {
    return false;
  }
  const std::string own_dir =
      browser->GetProfile()->GetBaseName().AsUTF8Unsafe();
  if (target_profile_dir.empty() || target_profile_dir == own_dir) {
    return MoveLittleArcToSpace(*browser);
  }
  return MoveLittleArcToSpaceInProfile(*browser, target_profile_dir, 0);
}

BrowserWindowInterface* LittleArcMoveTarget(
    BrowserWindowInterface& little_arc) {
  std::vector<BrowserWindowInterface*> windows;
  std::vector<foundation::LittleArcMainWindow> candidates;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
          return true;
        }
        const auto* adapter = BrowserWorkspaceAdapter::ForBrowser(*browser);
        const ui::BaseWindow* window = browser->GetWindow();
        windows.push_back(browser);
        // An ordered-out window of a Profile window group can't show the
        // page; its group's shown window can.
        candidates.push_back(
            {.same_profile = browser->GetProfile() == little_arc.GetProfile(),
             .workspace_ready =
                 adapter && adapter->ready() && window &&
                 (window->IsVisible() || window->IsMinimized())});
        return true;
      });
  const int64_t index = foundation::little_arc_move_target(
      rust::Slice<const foundation::LittleArcMainWindow>(candidates.data(),
                                                         candidates.size()));
  return index >= 0 && static_cast<size_t>(index) < windows.size()
             ? windows[index]
             : nullptr;
}

bool MoveLittleArcToSpace(BrowserWindowInterface& little_arc) {
  return MoveLittleArcToSpace(little_arc, 0);
}

bool MoveLittleArcToSpace(BrowserWindowInterface& little_arc, uint64_t space) {
  if (!IsLittleArc(little_arc)) {
    return false;
  }
  BrowserWindowInterface* target = LittleArcMoveTarget(little_arc);
  auto* adapter =
      target ? BrowserWorkspaceAdapter::ForBrowser(*target) : nullptr;
  TabStripModel* tabs = little_arc.GetTabStripModel();
  const int index = tabs->active_index();
  if (!adapter || index == TabStripModel::kNoTab) {
    return false;
  }
  if (space && space != adapter->Sidebar().current_space.id &&
      !adapter->SelectSpace(space).ok) {
    return false;
  }
  // Detaching the last tab can close the browser while its page survives.
  LittleArcRegistry::Get().Forget(&little_arc);
  std::unique_ptr<content::WebContents> page =
      tabs->DetachWebContentsAtForInsertion(index);
  if (!page) {
    return false;
  }
  page->SetDelegate(nullptr);
  const foundation::MutationResult result = adapter->AdoptAsTodayTab(page);
  if (!result.ok && page) {
    // The workspace refused a new row. Keep the page as a plain tab of that
    // window rather than lose it; the adapter files it as it does any new
    // tab.
    target->GetTabStripModel()->AppendWebContents(std::move(page),
                                                  /*foreground=*/true);
  }
  target->GetWindow()->Show();
  // The Little Arc has no tabs left and closes itself.
  return true;
}

namespace {

void FinishOpenLittleArcInWindow(
    base::WeakPtr<BrowserWindowInterface> little_arc,
    base::WeakPtr<BrowserWindowInterface> target,
    uint64_t space,
    GURL url,
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive,
    int remaining_retries) {
  if (!target) {
    return;
  }
  auto* adapter = BrowserWorkspaceAdapter::ForBrowser(*target);
  const bool has_url = url.is_valid() && !url.is_empty() && !url.IsAboutBlank();
  if (adapter && adapter->ready()) {
    const auto sidebar = adapter->Sidebar();
    const uint64_t target_space =
        space ? space : (sidebar.ok ? sidebar.current_space.id : 0);
    if (has_url) {
      const foundation::MutationResult result =
          target_space ? adapter->OpenInSpace(url, target_space, nullptr)
                       : adapter->OpenInCurrentSpace(url);
      if (!result.ok) {
        if (target_space && sidebar.ok &&
            target_space != sidebar.current_space.id) {
          adapter->SelectSpace(target_space);
        }
        NavigateParams navigate(target.get(), url, ui::PAGE_TRANSITION_LINK);
        navigate.disposition = WindowOpenDisposition::kNewForegroundTab;
        navigate.window_action = NavigateParams::WindowAction::kShowWindow;
        Navigate(&navigate);
      }
    } else if (target_space && sidebar.ok &&
               target_space != sidebar.current_space.id) {
      adapter->SelectSpace(target_space);
    }
    target->GetWindow()->Show();
    if (!little_arc) {
      RaiseWhenAppActivates(target->GetWindow()->GetNativeWindow());
    }
    if (little_arc && IsLittleArc(*little_arc)) {
      LittleArcRegistry::Get().Forget(little_arc.get());
      little_arc->GetWindow()->Close();
    }
    return;
  }
  if (remaining_retries > 0) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&FinishOpenLittleArcInWindow, std::move(little_arc),
                       std::move(target), space, std::move(url),
                       std::move(keep_alive), remaining_retries - 1),
        base::Milliseconds(50));
    return;
  }
  if (has_url) {
    NavigateParams navigate(target.get(), url, ui::PAGE_TRANSITION_LINK);
    navigate.disposition = WindowOpenDisposition::kNewForegroundTab;
    navigate.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&navigate);
  } else {
    target->GetWindow()->Show();
  }
  if (little_arc && IsLittleArc(*little_arc)) {
    LittleArcRegistry::Get().Forget(little_arc.get());
    little_arc->GetWindow()->Close();
  }
}

void OpenLittleArcInLoadedProfile(
    base::WeakPtr<BrowserWindowInterface> little_arc,
    base::WeakPtr<Profile> target_profile,
    uint64_t space,
    GURL url,
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive) {
  if (!target_profile) {
    return;
  }
  BrowserWindowInterface* visible_target = nullptr;
  BrowserWindowInterface* hidden_target = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
            browser->GetProfile() != target_profile.get()) {
          return true;
        }
        const auto* adapter = BrowserWorkspaceAdapter::ForBrowser(*browser);
        const ui::BaseWindow* window = browser->GetWindow();
        if (!adapter || !adapter->ready() || !window) {
          return true;
        }
        if (window->IsVisible() || window->IsMinimized()) {
          if (!visible_target) {
            visible_target = browser;
          }
        } else if (!hidden_target) {
          hidden_target = browser;
        }
        return !visible_target;
      });
  if (BrowserWindowInterface* target =
          visible_target ? visible_target : hidden_target) {
    FinishOpenLittleArcInWindow(std::move(little_arc), target->GetWeakPtr(),
                                space, std::move(url), std::move(keep_alive),
                                /*remaining_retries=*/0);
    return;
  }
  if (GetBrowserWindowCreationStatusForProfile(*target_profile) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    return;
  }
  BrowserWindowCreateParams params(*target_profile, /*from_user_gesture=*/true);
  params.should_trigger_session_restore = false;
  BrowserWindowInterface* created = CreateBrowserWindow(std::move(params));
  if (!created) {
    return;
  }
  WorkspaceLifecycle::Notify(target_profile.get(),
                             WorkspaceLifecycle::Event::kNativeReady);
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE,
      base::BindOnce(&FinishOpenLittleArcInWindow, std::move(little_arc),
                     created->GetWeakPtr(), space, std::move(url),
                     std::move(keep_alive), /*remaining_retries=*/20));
}

}  // namespace

bool MoveLittleArcToSpaceInProfile(BrowserWindowInterface& little_arc,
                                   const std::string& profile_dir,
                                   uint64_t space) {
  if (!IsLittleArc(little_arc)) {
    return false;
  }
  Profile* own_profile = little_arc.GetProfile();
  const std::string own_dir = own_profile->GetBaseName().AsUTF8Unsafe();
  const bool same_profile = profile_dir.empty() || profile_dir == own_dir;
  if (same_profile && LittleArcMoveTarget(little_arc)) {
    return MoveLittleArcToSpace(little_arc, space);
  }
  if (!same_profile &&
      (own_profile->IsOffTheRecord() || own_profile->IsGuestSession())) {
    return false;
  }
  ProfileManager* manager = g_browser_process->profile_manager();
  const base::FilePath path =
      same_profile ? own_profile->GetPath() : ResolveProfilePath(profile_dir);
  if (!manager || path.empty()) {
    return false;
  }
  content::WebContents* contents =
      little_arc.GetTabStripModel()->GetActiveWebContents();
  const GURL url = contents ? contents->GetVisibleURL() : GURL();
  auto on_loaded = base::BindOnce(
      [](base::WeakPtr<BrowserWindowInterface> little_arc_weak, uint64_t space,
         GURL url, Profile* profile) {
        if (!profile || IsProfileDirectoryMarkedForDeletion(profile->GetPath())) {
          return;
        }
        auto keep_alive = ScopedProfileKeepAlive::TryAcquire(
            profile, ProfileKeepAliveOrigin::kSessionRestore);
        if (!keep_alive) {
          return;
        }
        WorkspaceService::ForProfile(*profile).WhenLoaded(base::BindOnce(
            &OpenLittleArcInLoadedProfile, std::move(little_arc_weak),
            profile->GetWeakPtr(), space, std::move(url),
            std::move(keep_alive)));
      },
      little_arc.GetWeakPtr(), space, url);
  if (Profile* loaded = manager->GetProfileByPath(path)) {
    std::move(on_loaded).Run(loaded);
    return true;
  }
  return manager->LoadProfileByPath(path, /*incognito=*/false,
                                    std::move(on_loaded));
}

LittleArcHeader::LittleArcHeader(BrowserWindowInterface& browser,
                                 base::RepeatingClosure edit_address)
    : browser_(browser) {
  address_ = AddChildView(
      std::make_unique<LittleArcAddressPill>(std::move(edit_address)));
  open_in_ = AddChildView(std::make_unique<LittleArcOpenInButton>(
      base::BindRepeating(&LittleArcHeader::Move, base::Unretained(this)),
      base::BindRepeating(&LittleArcHeader::ShowSpacePickerWithSource,
                          base::Unretained(this),
                          ui::mojom::MenuSourceType::kMouse)));
  GetViewAccessibility().SetRole(ax::mojom::Role::kToolbar);
  GetViewAccessibility().SetName(u"Little Arc");
#if BUILDFLAG(MYARC_TEST_HOOKS)
  size_t pick = 0;
  if (base::StringToSizeT(
          base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
              "myarc-test-little-arc-pick"),
          &pick)) {
    auto runner = base::SingleThreadTaskRunner::GetCurrentDefault();
    runner->PostDelayedTask(FROM_HERE,
                            base::BindOnce(&LittleArcHeader::ShowSpacePicker,
                                           weak_factory_.GetWeakPtr()),
                            base::Seconds(2));
    runner->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&LittleArcHeader::PickSpaceForTesting,
                       weak_factory_.GetWeakPtr(), pick),
        base::Seconds(4));
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)
}

LittleArcHeader::~LittleArcHeader() = default;

bool LittleArcHeader::IsDark() const {
  const ui::ColorProvider* colors = GetColorProvider();
  return colors && color_utils::IsDark(colors->GetColor(ui::kColorSysSurface));
}

SkColor LittleArcHeader::FrameColor() const {
  return (IsDark() ? kDark : kLight).frame;
}

void LittleArcHeader::Update() {
  const bool dark = IsDark();
  const Palette& palette = dark ? kDark : kLight;
  const TargetSpace space = FindTargetSpace(*browser_);
  const bool picker_available = HasPickerOptions(*browser_, space.found);
  content::WebContents* contents =
      browser_->GetTabStripModel()->GetActiveWebContents();
  const GURL url = contents ? contents->GetVisibleURL() : GURL();
  const bool blank = url.is_empty() || url.IsAboutBlank();
  std::u16string host;
  if (!blank) {
    host = url.has_host() ? base::UTF8ToUTF16(url_formatter::StripWWW(
                                std::string(url.host())))
                          : base::UTF8ToUTF16(url.spec().substr(0, 256));
  }
  const gfx::VectorIcon* security_icon = nullptr;
  std::u16string security_name;
  if (!blank && contents) {
    const security_state::SecurityLevel level =
        chrome_security_state::GetSecurityLevel(contents);
    const bool web = url.SchemeIsHTTPOrHTTPS();
    if (level == security_state::SECURE) {
      security_icon = &kPeekLockIcon;
      security_name = u"Connection is secure";
    } else if (level == security_state::WARNING ||
               level == security_state::DANGEROUS ||
               (web && !url.SchemeIsCryptographic())) {
      security_icon = &kPeekNotSecureIcon;
      security_name = u"Not secure";
    } else if (web) {
      // NONE on HTTPS: TLS may still be connecting, or Chromium found
      // nothing to vouch for. Neither earns the lock, and a warning
      // triangle would flash on every load.
      security_icon = &kInfoIcon;
      security_name = u"Connection not verified";
    } else {
      security_icon = &kInfoIcon;
      security_name = u"Browser page";
    }
  }
  if (has_rendered_ && last_dark_ == dark && last_space_found_ == space.found &&
      last_picker_available_ == picker_available &&
      last_space_name_ == space.name && last_space_icon_ == space.icon.value &&
      last_host_ == host && last_blank_ == blank &&
      last_security_icon_ == security_icon &&
      last_security_name_ == security_name) {
    return;
  }
  has_rendered_ = true;
  last_dark_ = dark;
  last_space_found_ = space.found;
  last_picker_available_ = picker_available;
  last_space_name_ = space.name;
  last_space_icon_ = space.icon.value;
  last_host_ = host;
  last_blank_ = blank;
  last_security_icon_ = security_icon;
  last_security_name_ = security_name;

  address_->Set(palette, space, host, !url.has_host(), blank, security_icon,
                security_name);
  open_in_->Set(palette, space, picker_available);
  InvalidateLayout();
}

bool LittleArcHeader::IsDraggableAt(const gfx::Point& point) const {
  for (const views::View* child : {static_cast<const views::View*>(address_),
                                   static_cast<const views::View*>(open_in_)}) {
    if (child->GetVisible() && child->bounds().Contains(point)) {
      return false;
    }
  }
  return true;
}

// static
int LittleArcHeader::CardRadius() {
#if BUILDFLAG(IS_MAC)
  // macOS 26 windows have a 20 pt corner (kMyarcWindowCornerRadius in
  // browser_native_widget_mac.mm). What sits kCardInset inside it is concentric
  // at that radius less the inset.
  if (base::mac::MacOSMajorVersion() >= 26) {
    return 20 - kCardInset;
  }
#endif
  return 10;
}

void LittleArcHeader::Layout(PassKey) {
  const int y = (height() - kControlHeight) / 2;
  const int button_width =
      std::min(open_in_->GetPreferredSize().width(), width() / 3 + 24);
  open_in_->SetBounds(width() - kCardInset - button_width, y, button_width,
                      kControlHeight);
#if BUILDFLAG(IS_MAC)
  const int left = kLightsWidth;
#else
  const int left = kCardInset;
#endif
  address_->SetBounds(left, y, std::max(0, open_in_->x() - kGap - left),
                      kControlHeight);
}

void LittleArcHeader::OnThemeChanged() {
  views::View::OnThemeChanged();
  Update();
}

void LittleArcHeader::Move() {
  MoveLittleArcToSpace(*browser_);
}

void LittleArcHeader::ShowSpacePicker() {
  ShowSpacePickerWithSource(ui::mojom::MenuSourceType::kKeyboard);
}

void LittleArcHeader::ShowSpacePickerWithSource(
    ui::mojom::MenuSourceType source_type) {
  if (!GetWidget() || (picker_runner_ && picker_runner_->IsRunning())) {
    return;
  }
  uint64_t current_space_id = 0;
  const std::vector<PickerProfileGroup> groups =
      CollectPickerGroups(*browser_, &current_space_id);
  if (groups.empty()) {
    return;
  }
  const Palette& palette = IsDark() ? kDark : kLight;
  const bool multi_profile = groups.size() > 1;
  picker_targets_.clear();
  picker_current_ = current_space_id;
  picker_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  for (size_t i = 0; i < groups.size(); ++i) {
    const PickerProfileGroup& group = groups[i];
    if (multi_profile) {
      if (i > 0) {
        picker_model_->AddSeparator(ui::NORMAL_SEPARATOR);
      }
      picker_model_->AddTitle(group.profile_name);
    }
    for (const PickerSpaceEntry& space : group.spaces) {
      const int command_id = static_cast<int>(picker_targets_.size());
      picker_model_->AddCheckItem(command_id, space.name);
      ui::ImageModel icon = SpaceIconImage(space.icon, palette.ink, 14);
      if (!icon.IsEmpty()) {
        picker_model_->SetIconForCommandId(command_id, icon);
      }
      picker_targets_.push_back({.profile_dir = group.profile_dir,
                                 .space_id = space.id,
                                 .same_profile = group.same_profile});
    }
  }
  if (picker_targets_.empty()) {
    return;
  }
  // CONTEXT_MENU gets the native, translucent macOS menu, as in Arc. macOS
  // opens it about 6 DIP right of and 8 DIP above the point it gets, so the
  // point sits that far from the button's bottom-left corner.
  picker_runner_ = std::make_unique<views::MenuRunner>(
      picker_model_.get(), views::MenuRunner::CONTEXT_MENU);
  picker_runner_->RunMenuAt(
      GetWidget(), nullptr,
      gfx::Rect(open_in_->GetBoundsInScreen().bottom_left() +
                    gfx::Vector2d(-6, 10),
                gfx::Size()),
      views::MenuAnchorPosition::kTopLeft, source_type);
}

void LittleArcHeader::PickSpaceForTesting(size_t index) {
  if (index < picker_targets_.size()) {
    ExecuteCommand(static_cast<int>(index), 0);
  }
  if (picker_runner_) {
    picker_runner_->Cancel();
  }
}

void LittleArcHeader::ExecuteCommand(int command_id, int event_flags) {
  if (command_id < 0 ||
      static_cast<size_t>(command_id) >= picker_targets_.size()) {
    return;
  }
  const PickerTarget target = picker_targets_[command_id];
  // The move closes this window, so it runs once the menu has unwound.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<BrowserWindowInterface> browser,
             std::string profile_dir, uint64_t space) {
            if (browser) {
              MoveLittleArcToSpaceInProfile(*browser, profile_dir, space);
            }
          },
          browser_->GetWeakPtr(), target.profile_dir, target.space_id));
}

bool LittleArcHeader::IsCommandIdChecked(int command_id) const {
  if (command_id < 0 ||
      static_cast<size_t>(command_id) >= picker_targets_.size()) {
    return false;
  }
  const PickerTarget& target = picker_targets_[command_id];
  return target.same_profile && picker_current_ != 0 &&
         target.space_id == picker_current_;
}

namespace {
LittleArcHeader* FindHeader(views::View* view) {
  if (!view) {
    return nullptr;
  }
  if (auto* header = views::AsViewClass<LittleArcHeader>(view)) {
    return header;
  }
  for (views::View* child : view->children()) {
    if (auto* header = FindHeader(child)) {
      return header;
    }
  }
  return nullptr;
}
}  // namespace

void ShowLittleArcSpacePicker(BrowserWindowInterface& little_arc) {
  if (!IsLittleArc(little_arc)) {
    return;
  }
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      little_arc.GetWindow()->GetNativeWindow());
  if (LittleArcHeader* header =
          widget ? FindHeader(widget->GetRootView()) : nullptr) {
    header->ShowSpacePicker();
  }
}

BEGIN_METADATA(LittleArcHeader)
END_METADATA

namespace {

// Option-Cmd-N from any app. The listener is Chromium's, the one extension
// commands use; on macOS it registers a Carbon hot key.
class LittleArcHotKey final : public ui::GlobalAcceleratorListener::Observer {
 public:
  static LittleArcHotKey& Get() {
    static base::NoDestructor<LittleArcHotKey> hot_key;
    return *hot_key;
  }

  void Start() {
    PrefService* local_state = g_browser_process->local_state();
    if (started_ || !local_state || !IsLittleArcMode()) {
      return;
    }
    started_ = true;
    registrar_.Init(local_state);
    registrar_.Add(
        kLittleArcHotkeyPref,
        base::BindRepeating(&LittleArcHotKey::Update, base::Unretained(this)));
    Update();
  }

 private:
  friend class base::NoDestructor<LittleArcHotKey>;
  LittleArcHotKey() = default;
  ~LittleArcHotKey() override = default;

  static ui::Accelerator Key() {
#if BUILDFLAG(MYARC_TEST_HOOKS)
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            "myarc-test-little-arc-hotkey")) {
      return ui::Accelerator(ui::VKEY_F19, ui::EF_CONTROL_DOWN |
                                               ui::EF_ALT_DOWN |
                                               ui::EF_COMMAND_DOWN);
    }
#endif
    return ui::Accelerator(ui::VKEY_N, ui::EF_ALT_DOWN | ui::EF_COMMAND_DOWN);
  }

  void Update() {
    auto* listener = ui::GlobalAcceleratorListener::GetInstance();
    if (!listener || listener->IsShortcutHandlingSuspended()) {
      return;
    }
    const bool wanted =
        IsLittleArcHotkeyEnabled(g_browser_process->local_state());
    if (wanted == registered_) {
      return;
    }
    if (!wanted) {
      listener->UnregisterAccelerator(Key(), this);
      registered_ = false;
      LOG(WARNING) << "myarc-little-arc-hotkey unregistered";
      return;
    }
    // Another app holding the key wins; the key then works only with myArc
    // in front, through the View menu.
    registered_ = listener->RegisterAccelerator(Key(), this);
    LOG(WARNING) << "myarc-little-arc-hotkey "
                 << (registered_ ? "registered " : "taken by another app: ")
                 << Key().GetShortcutText();
  }

  // ui::GlobalAcceleratorListener::Observer:
  void OnKeyPressed(const ui::Accelerator& accelerator) override {
    // The Little Arc takes the Profile of the window used last.
    BrowserWindowInterface* last = nullptr;
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&last](BrowserWindowInterface* browser) {
          last = browser;
          return false;
        });
    const bool opened = last && OpenLittleArc(*last->GetProfile(), GURL());
    LOG(WARNING) << "myarc-little-arc-hotkey pressed opened=" << opened;
  }
  void ExecuteCommand(const std::string& accelerator_group_id,
                      const std::string& command_id) override {}

  PrefChangeRegistrar registrar_;
  bool started_ = false;
  bool registered_ = false;
};

}  // namespace

void StartLittleArcHotKey() {
  LittleArcHotKey::Get().Start();
}

}  // namespace myarc
