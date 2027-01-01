#include "myarc/settings_window.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "myarc/arc_import.h"
#include "myarc/import_picker.h"
#include "myarc/auto_pip_prefs.h"
#include "myarc/boosts_service.h"
#include "myarc/bridge.rs.h"
#include "myarc/control_prefs.h"
#include "myarc/control_views.h"
#include "myarc/glass_mac.h"
#include "myarc/direct_sync_manager.h"
#include "myarc/icloud_sync_prefs.h"
#include "myarc/iroh_sync_client.h"
#include "myarc/little_arc_prefs.h"
#include "myarc/agent_profile.h"
#include "myarc/profile_settings_helper.h"
#include "myarc/shortcut_labels.h"
#include "myarc/shortcut_prefs.h"
#include "myarc/site_search_prefs.h"
#include "myarc/spaces_index.h"
#include "myarc/test_buildflags.h"
#include "myarc/webkit_playback_prefs.h"
#include "myarc/widevine_prefs.h"
#include "myarc/workspace_service.h"
#include "third_party/widevine/cdm/buildflags.h"

#if BUILDFLAG(IS_LINUX)
#include <stdlib.h>

#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/process/launch.h"
#include "chrome/common/channel_info.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_skia_rep.h"
#endif

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT)
#include "chrome/browser/component_updater/widevine_cdm_component_installer.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "components/component_updater/component_updater_service.h"
#include "components/update_client/update_client_errors.h"
#include "third_party/widevine/cdm/widevine_cdm_common.h"
#endif
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/hit_test.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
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
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/client_view.h"

#if !BUILDFLAG(IS_MAC)
#include "myarc/running_version.h"     // nogncheck
#include "myarc/update_check_linux.h"  // nogncheck
#endif

namespace myarc {

#if BUILDFLAG(IS_MAC)
// settings_window_mac.mm: a titled window whose content fills the title bar.
views::NativeWidget* CreateSettingsNativeWidget(views::Widget* widget);
bool IsSettingsAppActive();
// Version label from the packaged bundle, else "Development build".
std::u16string MyarcVersionLabel();
ui::ImageModel AppIconImage();
// updater_mac.mm: Sparkle's SUEnableAutomaticChecks preference.
bool IsAutoUpdateEnabled();
void SetAutoUpdateEnabled(bool enabled);
// updater_mac.mm: Sparkle's manual check. False when this build has none.
bool CheckForUpdates();
// settings_window_mac.mm: dispatches IDC_MYARC_HELP_SHORTCUTS.
bool OpenMyarcShortcutsHelp();
// settings_window_mac.mm: intercepts keyDown events on the Settings window
// before AppKit (Look Up, menu equivalents) while recording a shortcut.
base::ScopedClosureRunner InstallShortcutKeyMonitor(
    views::Widget* widget,
    base::RepeatingCallback<bool(const ui::KeyEvent&)> handler);
#else
bool IsSettingsAppActive() {
  return true;
}
std::u16string MyarcVersionLabel() {
  const std::string_view version = RunningVersion();
  return version.empty() ? u"Development build" : base::ASCIIToUTF16(version);
}
bool OpenMyarcShortcutsHelp() {
  return false;
}
base::ScopedClosureRunner InstallShortcutKeyMonitor(
    views::Widget* widget,
    base::RepeatingCallback<bool(const ui::KeyEvent&)> handler) {
  return base::ScopedClosureRunner();
}
#endif

namespace {

// Lucide icons (ISC, lucide-static 1.61.0) on their 24 DIP canvas. Arc's
// toolbar symbols are lighter than Lucide's default, so tabs stroke at 1.5.
constexpr gfx::PathElement kSettingsPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 9.671f, 4.136f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 1, 4.659f, 0,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 0, 3.319f, 1.915f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 1, 2.33f, 4.033f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 0, 0, 3.831f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 1, -2.33f, 4.033f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 0, -3.319f, 1.915f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 1, -4.659f, 0,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 0, -3.32f, -1.915f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 1, -2.33f, -4.033f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 0, 0, -3.831f,
    gfx::ARC_TO, 2.34f, 2.34f, 0, 0, 1, 6.35f, 6.051f,
    gfx::R_ARC_TO, 2.34f, 2.34f, 0, 0, 0, 3.319f, -1.915f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::CIRCLE, 12, 12, 3};
constexpr gfx::PathElement kUserPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 19, 21, gfx::R_V_LINE_TO, -2,
    gfx::R_ARC_TO, 4, 4, 0, 0, 0, -4, -4, gfx::H_LINE_TO, 9,
    gfx::R_ARC_TO, 4, 4, 0, 0, 0, -4, 4, gfx::R_V_LINE_TO, 2,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::CIRCLE, 12, 7, 4};
constexpr gfx::PathElement kAppWindowPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 1.5f,
    gfx::ROUND_RECT, 2, 4, 20, 16, 2,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 10, 4, gfx::R_V_LINE_TO, 4,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 2, 8, gfx::R_H_LINE_TO, 20,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 6, 4, gfx::R_V_LINE_TO, 4};
constexpr gfx::PathElement kKeyboardPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 10, 8, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 12, 12, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 14, 8, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 16, 12, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 18, 8, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 6, 8, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 7, 16, gfx::R_H_LINE_TO, 10,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 8, 12, gfx::R_H_LINE_TO, 0.01f,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::ROUND_RECT, 2, 4, 20, 16, 2};
constexpr gfx::PathElement kSlidersPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 10, 5, gfx::H_LINE_TO, 3,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 12, 19, gfx::H_LINE_TO, 3,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 14, 3, gfx::R_V_LINE_TO, 4,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 16, 17, gfx::R_V_LINE_TO, 4,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 21, 12, gfx::R_H_LINE_TO, -9,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 21, 19, gfx::R_H_LINE_TO, -5,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 21, 5, gfx::R_H_LINE_TO, -7,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 8, 10, gfx::R_V_LINE_TO, 4,
    gfx::NEW_PATH, gfx::STROKE, 1.5f, gfx::MOVE_TO, 8, 12, gfx::H_LINE_TO, 3};
// Lucide "chevrons-up-down", the arrows of Arc's pop-up buttons.
constexpr gfx::PathElement kChevronsUpDownPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 7, 15, gfx::R_LINE_TO, 5, 5, gfx::R_LINE_TO, 5, -5,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 7, 9, gfx::R_LINE_TO, 5, -5, gfx::R_LINE_TO, 5, 5};
// Lucide "chevron-right" and "chevron-down".
constexpr gfx::PathElement kChevronRightPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2.5f,
    gfx::MOVE_TO, 9, 18, gfx::R_LINE_TO, 6, -6, gfx::R_LINE_TO, -6, -6};
constexpr gfx::PathElement kChevronDownPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2.5f,
    gfx::MOVE_TO, 6, 9, gfx::R_LINE_TO, 6, 6, gfx::R_LINE_TO, 6, -6};
// Lucide "heart", filled like Arc's banner button.
constexpr gfx::PathElement kHeartPath[] = {
    gfx::CANVAS_DIMENSIONS, 24,
    gfx::MOVE_TO, 2, 9.5f,
    gfx::R_ARC_TO, 5.5f, 5.5f, 0, 0, 1, 9.591f, -3.676f,
    gfx::R_ARC_TO, 0.56f, 0.56f, 0, 0, 0, 0.818f, 0,
    gfx::ARC_TO, 5.49f, 5.49f, 0, 0, 1, 22, 9.5f,
    gfx::R_CUBIC_TO, 0, 2.29f, -1.5f, 4, -3, 5.5f,
    gfx::R_LINE_TO, -5.492f, 5.313f,
    gfx::R_ARC_TO, 2, 2, 0, 0, 1, -3, 0.019f,
    gfx::LINE_TO, 5, 15,
    gfx::R_CUBIC_TO, -1.5f, -1.5f, -3, -3.2f, -3, -5.5f,
    gfx::CLOSE};

// A filled green disc with a white check, beside "myArc is your default
// browser."
constexpr gfx::PathElement kDefaultCheckPath[] = {
    gfx::CANVAS_DIMENSIONS, 24,
    gfx::PATH_COLOR_ARGB, 0xFF, 0x30, 0xC1, 0x59,
    gfx::CIRCLE, 12, 12, 11,
    gfx::NEW_PATH, gfx::PATH_COLOR_ARGB, 0xFF, 0xFF, 0xFF, 0xFF,
    gfx::STROKE, 2.5f,
    gfx::MOVE_TO, 7.5f, 12.5f, gfx::R_LINE_TO, 3, 3, gfx::R_LINE_TO, 6, -7};

// Lucide "plus" and "minus", for the Profile list's buttons.
constexpr gfx::PathElement kPlusPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 5, 12, gfx::H_LINE_TO, 19,
    gfx::MOVE_TO, 12, 5, gfx::V_LINE_TO, 19};
constexpr gfx::PathElement kMinusPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 5, 12, gfx::H_LINE_TO, 19};
constexpr gfx::PathElement kSearchPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::CIRCLE, 11, 11, 8,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 21, 21, gfx::R_LINE_TO, -4.35f, -4.35f};
constexpr gfx::PathElement kCommandKeyPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 15, 6, gfx::V_LINE_TO, 18,
    gfx::ARC_TO, 3, 3, 0, 1, 0, 18, 15,
    gfx::H_LINE_TO, 6,
    gfx::ARC_TO, 3, 3, 0, 1, 0, 9, 18,
    gfx::V_LINE_TO, 6,
    gfx::ARC_TO, 3, 3, 0, 1, 0, 6, 9,
    gfx::H_LINE_TO, 18,
    gfx::ARC_TO, 3, 3, 0, 1, 0, 15, 6};
constexpr gfx::PathElement kAlertTrianglePath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 10.29f, 3.86f,
    gfx::LINE_TO, 1.82f, 18,
    gfx::ARC_TO, 2, 2, 0, 0, 0, 3.53f, 21,
    gfx::H_LINE_TO, 20.47f,
    gfx::ARC_TO, 2, 2, 0, 0, 0, 22.18f, 18,
    gfx::LINE_TO, 13.71f, 3.86f,
    gfx::ARC_TO, 2, 2, 0, 0, 0, 10.29f, 3.86f,
    gfx::CLOSE,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 12, 9, gfx::V_LINE_TO, 13,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 12, 17, gfx::R_H_LINE_TO, 0.01f};
// Lucide "pencil" for editing the selected Profile in the list footer.
constexpr gfx::PathElement kPencilPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 17, 3, gfx::R_ARC_TO, 2.83f, 2.83f, 0, 1, 1, 4, 4,
    gfx::LINE_TO, 7.5f, 20.5f, gfx::LINE_TO, 2, 22, gfx::LINE_TO, 3.5f, 16.5f,
    gfx::CLOSE};
// Lucide "info" beside "Archive tabs after".
constexpr gfx::PathElement kInfoPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::CIRCLE, 12, 12, 9,
    gfx::NEW_PATH, gfx::STROKE, 2, gfx::MOVE_TO, 12, 16, gfx::V_LINE_TO, 12,
    gfx::NEW_PATH, gfx::STROKE, 2, gfx::MOVE_TO, 12, 8, gfx::R_H_LINE_TO, 0.01f};
// Lucide "folder" for Download location.
constexpr gfx::PathElement kFolderPath[] = {
    gfx::CANVAS_DIMENSIONS, 24,
    gfx::MOVE_TO, 4, 20, gfx::H_LINE_TO, 20,
    gfx::R_ARC_TO, 2, 2, 0, 0, 0, 2, -2, gfx::V_LINE_TO, 8,
    gfx::R_ARC_TO, 2, 2, 0, 0, 0, -2, -2, gfx::H_LINE_TO, 12.07f,
    gfx::R_ARC_TO, 2, 2, 0, 0, 1, -1.66f, -0.9f, gfx::R_LINE_TO, -0.82f, -1.2f,
    gfx::R_ARC_TO, 2, 2, 0, 0, 0, -1.66f, -0.9f, gfx::H_LINE_TO, 4,
    gfx::R_ARC_TO, 2, 2, 0, 0, 0, -2, 2, gfx::V_LINE_TO, 18,
    gfx::R_ARC_TO, 2, 2, 0, 0, 0, 2, 2, gfx::CLOSE};
// Lucide "arrow-right" for "Your Data and Settings" rows.
constexpr gfx::PathElement kArrowRightPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 5, 12, gfx::H_LINE_TO, 19,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 13, 6, gfx::R_LINE_TO, 6, 6, gfx::R_LINE_TO, -6, 6};
// Lucide "lock", "key-round", "credit-card", "bell", "trash-2" for Data rows.
constexpr gfx::PathElement kLockPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::ROUND_RECT, 5, 11, 14, 10, 2,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 8, 11, gfx::V_LINE_TO, 7,
    gfx::R_ARC_TO, 4, 4, 0, 0, 1, 8, 0, gfx::V_LINE_TO, 11};
constexpr gfx::PathElement kKeyPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::CIRCLE, 8, 15, 4,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 11, 12, gfx::LINE_TO, 20, 3,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 17, 6, gfx::R_LINE_TO, 3, 3,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 14, 9, gfx::R_LINE_TO, 2.5f, 2.5f};
constexpr gfx::PathElement kCreditCardPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::ROUND_RECT, 2, 5, 20, 14, 2,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 2, 10, gfx::H_LINE_TO, 22};
constexpr gfx::PathElement kBellPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 6, 8, gfx::R_ARC_TO, 6, 6, 0, 0, 1, 12, 0,
    gfx::R_CUBIC_TO, 0, 7, 3, 9, 3, 9, gfx::H_LINE_TO, 3,
    gfx::R_CUBIC_TO, 0, 0, 3, -2, 3, -9,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 10.3f, 21, gfx::R_ARC_TO, 1.94f, 1.94f, 0, 0, 0, 3.4f, 0};
constexpr gfx::PathElement kTrashPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 3, 6, gfx::H_LINE_TO, 21,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 19, 6, gfx::V_LINE_TO, 20,
    gfx::R_ARC_TO, 2, 2, 0, 0, 1, -2, 2, gfx::H_LINE_TO, 7,
    gfx::R_ARC_TO, 2, 2, 0, 0, 1, -2, -2, gfx::V_LINE_TO, 6,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 8, 6, gfx::V_LINE_TO, 4,
    gfx::R_ARC_TO, 2, 2, 0, 0, 1, 2, -2, gfx::H_LINE_TO, 4,
    gfx::R_ARC_TO, 2, 2, 0, 0, 1, 2, 2, gfx::V_LINE_TO, 6};
// Lucide "link-2", "corner-down-right", "x", "circle-minus" for Air Traffic Control.
constexpr gfx::PathElement kLinkPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 9, 17, gfx::H_LINE_TO, 7,
    gfx::R_ARC_TO, 5, 5, 0, 0, 1, 0, -10, gfx::H_LINE_TO, 2,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 15, 7, gfx::H_LINE_TO, 17,
    gfx::R_ARC_TO, 5, 5, 0, 1, 1, 0, 10, gfx::H_LINE_TO, -2,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 8, 12, gfx::H_LINE_TO, 16};
constexpr gfx::PathElement kCornerDownRightPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 15, 10, gfx::R_LINE_TO, 5, 5, gfx::R_LINE_TO, -5, 5,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 4, 4, gfx::V_LINE_TO, 11,
    gfx::R_ARC_TO, 4, 4, 0, 0, 0, 4, 4, gfx::H_LINE_TO, 20};
constexpr gfx::PathElement kClosePath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 18, 6, gfx::LINE_TO, 6, 18,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 6, 6, gfx::LINE_TO, 18, 18};
constexpr gfx::PathElement kMinusCirclePath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::CIRCLE, 12, 12, 10,
    gfx::NEW_PATH, gfx::STROKE, 2,
    gfx::MOVE_TO, 8, 12, gfx::H_LINE_TO, 16};

#define MYARC_ICON(name, path)                                   \
  constexpr gfx::VectorIconRep name##Rep[] = {{path}};           \
  constexpr gfx::VectorIcon name(name##Rep, std::size(name##Rep), \
                                 "myarc_settings_" #name)
MYARC_ICON(kSettingsIcon, kSettingsPath);
MYARC_ICON(kUserIcon, kUserPath);
MYARC_ICON(kAppWindowIcon, kAppWindowPath);
MYARC_ICON(kKeyboardIcon, kKeyboardPath);
MYARC_ICON(kSlidersIcon, kSlidersPath);
MYARC_ICON(kHeartIcon, kHeartPath);
MYARC_ICON(kChevronsUpDownIcon, kChevronsUpDownPath);
MYARC_ICON(kSyncChevronRightIcon, kChevronRightPath);
MYARC_ICON(kSyncChevronDownIcon, kChevronDownPath);
MYARC_ICON(kPlusIcon, kPlusPath);
MYARC_ICON(kMinusIcon, kMinusPath);
MYARC_ICON(kPencilIcon, kPencilPath);
MYARC_ICON(kInfoIcon, kInfoPath);
MYARC_ICON(kFolderIcon, kFolderPath);
MYARC_ICON(kArrowRightIcon, kArrowRightPath);
MYARC_ICON(kLockIcon, kLockPath);
MYARC_ICON(kKeyIcon, kKeyPath);
MYARC_ICON(kCreditCardIcon, kCreditCardPath);
MYARC_ICON(kBellIcon, kBellPath);
MYARC_ICON(kTrashIcon, kTrashPath);
MYARC_ICON(kDefaultCheckIcon, kDefaultCheckPath);
MYARC_ICON(kSearchIcon, kSearchPath);
MYARC_ICON(kCommandKeyIcon, kCommandKeyPath);
MYARC_ICON(kAlertTriangleIcon, kAlertTrianglePath);
MYARC_ICON(kLinkIcon, kLinkPath);
MYARC_ICON(kCornerDownRightIcon, kCornerDownRightPath);
MYARC_ICON(kCloseIcon, kClosePath);
MYARC_ICON(kMinusCircleIcon, kMinusCirclePath);
#undef MYARC_ICON

// Measured from Arc's dark Settings window at 2x (DIP), with room for the
// global search bar right below the tab strip.
#if BUILDFLAG(IS_LINUX)
// Without macOS's two extra switches, and with the tighter rows below, General
// fits a height that clears a panel on a 900 px tall screen.
constexpr gfx::Size kWindowSize(684, 650);
// The least a small display shrinks the window to. General then scrolls.
constexpr int kMinWindowHeight = 560;
#else
// Taller than Arc's 666 so Folder Sync fits under General's switches.
constexpr gfx::Size kWindowSize(684, 744);
#endif
constexpr int kTitleBarHeight = 30;
constexpr int kTabTop = 32;
constexpr int kTabHeight = 48;
constexpr int kTabMinWidth = 56;
constexpr int kTabLabelPad = 6;
constexpr float kTabRadius = 8;
constexpr int kTabIconSize = 22;
constexpr int kTabIconTop = 5;
constexpr int kTabIconGap = 0;
constexpr int kSettingsSearchTop = 88;
constexpr int kSettingsSearchHeight = 32;
constexpr int kSettingsSearchWidth = 360;
constexpr int kContentTop = 136;
constexpr int kSideMargin = 35;
constexpr int kBannerHeight = 40;
constexpr float kBannerRadius = 6;
constexpr int kBannerPad = 16;
constexpr int kBannerGap = 9;
constexpr float kCardRadius = 6;
constexpr int kButtonHeight = controls::kRegular.height;
constexpr float kListRowRadius = 5;
// Arc's General panels: wider margins than the other pages, 30 DIP under the
// banner, 9 DIP apart.
constexpr int kGeneralMargin = 64;
constexpr int kGeneralTop = kContentTop + kBannerHeight + 30;
// The page scrolls below the search bar.
constexpr int kGeneralScrollTop = 128;
constexpr int kGeneralGap = 9;
constexpr int kGeneralRowPad = 10;
constexpr int kSwitchRowHeight = 36;
// The Profiles page's list, as in Arc's: rows of icon, name and Spaces count.
constexpr int kListWidth = 232;
constexpr int kRowHeight = 55;
constexpr int kListRowHeight = 34;
constexpr int kListRowPad = 10;
constexpr int kListRowGap = 8;
constexpr int kListIconSize = 18;
// The myArc card at the foot of General.
#if BUILDFLAG(IS_LINUX)
constexpr int kBrandHeight = 64;
constexpr int kBrandBottom = 24;
constexpr int kBrandGap = 10;
#else
constexpr int kBrandHeight = 76;
constexpr int kBrandBottom = 40;
constexpr int kBrandGap = 10;
#endif
// What is left of the bottom margin once the page is too tall.
constexpr int kBrandMinBottom = 16;
constexpr int kBrandPad = 16;
constexpr int kBrandIconSize = 44;
constexpr float kBrandRadius = 10;

constexpr char16_t kDirectSyncLabel[] = u"Direct Sync";
constexpr char16_t kCheckForUpdatesLabel[] = u"Check for Updates";

constexpr SkColor kWindowFill = SkColorSetRGB(0x22, 0x22, 0x23);
// Frosted dark glass tint over behind-window NSVisualEffectView, calibrated
// to stay high-contrast over both bright white and dark pages behind Settings.
constexpr SkColor kWindowGlassTint = SkColorSetARGB(0x80, 0x18, 0x18, 0x1D);
// Window corners match the measured macOS 26 / 15 system window radius
// (radii::WindowCornerRadius()) so Settings aligns with the main browser window.
constexpr SkColor kTitleText = SkColorSetRGB(0xB2, 0xB2, 0xB6);
constexpr SkColor kTabText = SkColorSetRGB(0x9E, 0x9E, 0xA2);
constexpr SkColor kTabIcon = SkColorSetRGB(0xAB, 0xAB, 0xAF);
constexpr SkColor kTabDisabled = SkColorSetARGB(0x66, 0x90, 0x91, 0x91);
constexpr SkColor kTabSelectedFill = SkColorSetRGB(0x28, 0x28, 0x29);
constexpr SkColor kTabSelectedGlassFill = SkColorSetA(SK_ColorWHITE, 0x16);
constexpr SkColor kTabSelectedStroke = SkColorSetRGB(0x3B, 0x3B, 0x3C);
constexpr SkColor kTabSelectedGlassStroke = SkColorSetA(SK_ColorWHITE, 0x26);
constexpr SkColor kAccent = SkColorSetRGB(0x0B, 0x86, 0xFE);
constexpr SkColor kBannerFill = SkColorSetRGB(0x65, 0x60, 0x68);
constexpr SkColor kBannerGlassFill = SkColorSetARGB(0x78, 0x68, 0x62, 0x6E);
constexpr SkColor kBannerGlassStroke = SkColorSetA(SK_ColorWHITE, 0x22);
constexpr SkColor kBannerText = SkColorSetRGB(0xE0, 0xDF, 0xE2);
constexpr SkColor kCardFill = SkColorSetRGB(0x25, 0x25, 0x26);
constexpr SkColor kCardGlassFill = SkColorSetARGB(0x74, 0x2A, 0x2A, 0x30);
constexpr SkColor kCardStroke = SkColorSetRGB(0x3A, 0x3A, 0x3B);
constexpr SkColor kCardGlassStroke = SkColorSetA(SK_ColorWHITE, 0x1C);
constexpr SkColor kCardText = SkColorSetRGB(0xD2, 0xD2, 0xD6);
constexpr SkColor kButtonText = SkColorSetRGB(0xEC, 0xEC, 0xEF);
constexpr SkColor kListSelectedFill = SkColorSetRGB(0x26, 0x30, 0x42);
constexpr SkColor kListSelectedGlassFill = SkColorSetARGB(0x55, 0x0B, 0x86, 0xFE);
constexpr SkColor kErrorText = SkColorSetRGB(0xFF, 0x9F, 0x8F);
// Arc's grouped icon rows: a 20 DIP rounded tile 10 DIP in, the label 8 DIP
// after it, and a hairline between rows from the tile's left edge.
constexpr int kTileSize = 20;
constexpr float kTileRadius = 5;
constexpr int kTileIcon = 13;
constexpr int kGroupPad = 10;
constexpr int kGroupGap = 8;
constexpr SkColor kTileBlue = SkColorSetRGB(0x0A, 0x84, 0xFF);
constexpr SkColor kTileGreen = SkColorSetRGB(0x30, 0xC1, 0x59);
constexpr SkColor kTileYellow = SkColorSetRGB(0xF5, 0xB8, 0x1F);
constexpr SkColor kTileOrange = SkColorSetRGB(0xF5, 0x82, 0x20);
constexpr SkColor kTileRed = SkColorSetRGB(0xE8, 0x45, 0x45);
constexpr SkColor kFolderBlue = SkColorSetRGB(0x5A, 0xB4, 0xF8);
constexpr int kProfileCardRowHeight = 42;
#if BUILDFLAG(IS_LINUX)
constexpr int kDataLinkRowHeight = 34;
#else
constexpr int kDataLinkRowHeight = 38;
#endif
// Advanced page: grouped macOS-style inset cards with generous breathing room.
constexpr int kAdvancedMargin = 68;
constexpr int kAdvancedTop = 132;
constexpr int kAdvancedSectionGap = 26;
constexpr int kAdvancedHeaderGap = 8;
constexpr int kAdvancedHeaderIndent = 14;
constexpr float kAdvancedCardRadius = 10;
constexpr int kAdvancedRowHeight = 60;
constexpr int kAdvancedRowPad = 16;
constexpr SkColor kAdvancedCardFill = SkColorSetRGB(0x28, 0x28, 0x2A);
constexpr SkColor kAdvancedCardGlassFill = SkColorSetARGB(0x78, 0x2B, 0x2B, 0x32);
constexpr SkColor kAdvancedCardStroke = SkColorSetA(SK_ColorWHITE, 0x14);
constexpr SkColor kAdvancedCardGlassStroke = SkColorSetA(SK_ColorWHITE, 0x1E);
constexpr SkColor kAdvancedDivider = SkColorSetA(SK_ColorWHITE, 0x12);
constexpr SkColor kAdvancedSectionText = SkColorSetRGB(0x9C, 0x9C, 0xA2);
constexpr SkColor kAdvancedRowTitle = SkColorSetRGB(0xF2, 0xF2, 0xF5);
constexpr SkColor kAdvancedRowSubtitle = SkColorSetRGB(0xA2, 0xA2, 0xA8);
constexpr SkColor kAdvancedFootnote = SkColorSetRGB(0x90, 0x90, 0x96);

bool UseGlass() {
#if BUILDFLAG(IS_LINUX)
  // The Settings window is opened opaque, so its page stays solid.
  return false;
#else
  return !ShouldReduceTransparency();
#endif
}
// myArc brand colors (design.md): ivory name and quiet grays. The card is
// frosted glass tinted by the ribbon's blue, violet, pink and orange.
constexpr SkColor kBrandName = SkColorSetRGB(0xF5, 0xF2, 0xEC);
constexpr SkColor kBrandQuiet = SkColorSetRGB(0xB1, 0xBC, 0xC9);
constexpr SkColor kBrandFaint = SkColorSetRGB(0x7D, 0x8A, 0x99);

constexpr char16_t kComingLater[] = u"Not in myArc yet";

gfx::FontList Font(int size, gfx::Font::Weight weight) {
  const gfx::FontList base;
  return base.Derive(size - base.GetFontSize(), gfx::Font::NORMAL, weight);
}

views::Label* AddLabel(views::View* parent,
                       std::u16string text,
                       int size,
                       gfx::Font::Weight weight,
                       SkColor color) {
  auto* label = parent->AddChildView(std::make_unique<views::Label>(text));
  label->SetFontList(Font(size, weight));
  label->SetEnabledColor(color);
  label->SetAutoColorReadabilityEnabled(false);
  label->SetSubpixelRenderingEnabled(false);
  return label;
}

// Chromium gives every label the dialog text's line height, about 24 DIP with
// common Linux fonts, even at 11 px. General sets its own there to stay compact.
void SetLinuxLineHeight(views::Label* label, int height) {
#if BUILDFLAG(IS_LINUX)
  label->SetLineHeight(height);
#endif
}

// Fills a rounded rect and strokes a one-pixel hairline, as AppKit does.
void PaintPanel(gfx::Canvas* canvas,
                const gfx::Rect& bounds,
                float radius,
                SkColor fill,
                std::optional<SkColor> stroke) {
  gfx::ScopedCanvas scoped(canvas);
  const float scale = canvas->UndoDeviceScaleFactor();
  gfx::RectF rect(bounds);
  rect.Scale(scale);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(fill);
  canvas->DrawRoundRect(rect, radius * scale, flags);
  if (stroke) {
    rect.Inset(0.5f);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(*stroke);
    canvas->DrawRoundRect(rect, radius * scale - 0.5f, flags);
  }
}

// The Profiles to list, without those Direct Sync put aside when another
// device's took their place.
std::vector<SettingsWindow::ProfileRow> ListedProfiles(
    const SettingsWindow::Profiles& profiles) {
  std::vector<SettingsWindow::ProfileRow> rows = profiles.list.Run();
  std::erase_if(rows, [](const auto& row) {
    return DirectSyncManager::Get().IsArchived(row.id);
  });
  return rows;
}

// A regular myArc button: an optional icon, then the title, or the icon
// alone when the title is empty.
class PillButton : public views::Button {
  METADATA_HEADER(PillButton, views::Button)

 public:
  PillButton(PressedCallback callback,
             std::u16string text,
             controls::Kind kind,
             const gfx::VectorIcon* icon = nullptr)
      : views::Button(std::move(callback)),
        color_(controls::TextColor(kind, /*dark=*/true)) {
    const int pad = text.empty() ? 0 : controls::kRegular.padding - (icon ? 4 : 0);
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(0, pad),
        4));
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    if (icon) {
      AddChildView(std::make_unique<views::ImageView>(
          ui::ImageModel::FromVectorIcon(*icon, color_, 16)));
    }
    label_ = AddLabel(this, text, controls::kRegular.font_size,
                      gfx::Font::Weight::SEMIBOLD, color_);
    label_->SetVisible(!text.empty());
    SetBackground(controls::CreateButtonBackground(kind, controls::kRegular,
                                                   /*dark=*/true));
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  controls::kRegular.radius);
    SetAccessibleName(text);
  }

  void SetText(const std::u16string& text) {
    label_->SetText(text);
    label_->SetVisible(!text.empty());
    SetAccessibleName(text);
    PreferredSizeChanged();
  }

  SkColor color() const { return color_; }

  void StateChanged(ButtonState old_state) override {
    views::Button::StateChanged(old_state);
    if (label_) {
      label_->SetEnabledColor(
          GetState() == STATE_DISABLED
              ? SkColorSetA(color_, controls::kDisabledAlpha)
              : color_);
    }
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(
        views::Button::CalculatePreferredSize(available_size).width(),
        kButtonHeight);
  }

 private:
  const SkColor color_;
  raw_ptr<views::Label> label_ = nullptr;
};

BEGIN_METADATA(PillButton)
END_METADATA

// One icon-over-label item in the section tab row.
class SectionTab : public views::Button {
  METADATA_HEADER(SectionTab, views::Button)

 public:
  SectionTab(PressedCallback callback,
             std::u16string title,
             const gfx::VectorIcon& icon)
      : views::Button(std::move(callback)), icon_(icon) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical,
        gfx::Insets::TLBR(kTabIconTop, kTabLabelPad, 0, kTabLabelPad),
        kTabIconGap));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    image_ = AddChildView(std::make_unique<views::ImageView>());
    image_->SetImageSize(gfx::Size(kTabIconSize, kTabIconSize));
    label_ = AddLabel(this, title, 11, gfx::Font::Weight::NORMAL, kTabText);
    GetViewAccessibility().SetRole(ax::mojom::Role::kTab);
    SetAccessibleName(title);
    UpdateColors();
  }

  void SetSelected(bool selected) {
    selected_ = selected;
    GetViewAccessibility().SetIsSelected(selected);
    UpdateColors();
    SchedulePaint();
  }

  void RefreshColors() { UpdateColors(); }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int width = label_->GetPreferredSize().width() + 2 * kTabLabelPad;
    return gfx::Size(std::max(kTabMinWidth, width), kTabHeight);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    if (selected_) {
      const bool glass = UseGlass();
      PaintPanel(canvas, GetLocalBounds(), kTabRadius,
                 glass ? kTabSelectedGlassFill : kTabSelectedFill,
                 glass ? kTabSelectedGlassStroke : kTabSelectedStroke);
    }
  }

 private:
  void UpdateColors() {
    const SkColor text = !GetEnabled() ? kTabDisabled
                         : selected_   ? kAccent
                                       : kTabText;
    const SkColor icon = !GetEnabled() ? kTabDisabled
                         : selected_   ? kAccent
                                       : kTabIcon;
    label_->SetEnabledColor(text);
    image_->SetImage(
        ui::ImageModel::FromVectorIcon(*icon_, icon, kTabIconSize));
  }

  const raw_ref<const gfx::VectorIcon> icon_;
  raw_ptr<views::ImageView> image_ = nullptr;
  raw_ptr<views::Label> label_ = nullptr;
  bool selected_ = false;
};

BEGIN_METADATA(SectionTab)
END_METADATA

using controls::Switch;

// Rounded fill with a hairline edge, laid out by its own layout manager.
// When `glass_fill` is provided, switches dynamically with Reduce Transparency
// and paints a subtle top specular rim over the glass edge.
class Panel : public views::View {
  METADATA_HEADER(Panel, views::View)

 public:
  Panel(SkColor fill,
        std::optional<SkColor> stroke,
        float radius,
        std::optional<SkColor> glass_fill = std::nullopt,
        std::optional<SkColor> glass_stroke = std::nullopt)
      : fill_(fill),
        stroke_(stroke),
        glass_fill_(glass_fill),
        glass_stroke_(glass_stroke),
        radius_(radius) {}

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const bool glass = UseGlass();
    const SkColor fill = (glass && glass_fill_) ? *glass_fill_ : fill_;
    const std::optional<SkColor> stroke =
        (glass && glass_stroke_) ? glass_stroke_ : stroke_;
    PaintPanel(canvas, GetLocalBounds(), radius_, fill, stroke);
    if (glass && glass_fill_) {
      // Subtle top specular hairline so glass cards catch light cleanly.
      gfx::ScopedCanvas scoped(canvas);
      const float scale = canvas->UndoDeviceScaleFactor();
      gfx::RectF rect(GetLocalBounds());
      rect.Scale(scale);
      const float r = radius_ * scale;
      rect.Inset(0.5f);
      cc::PaintFlags rim;
      rim.setAntiAlias(true);
      rim.setStyle(cc::PaintFlags::kStroke_Style);
      rim.setStrokeWidth(1);
      const SkPoint edge[] = {{0, rect.y()}, {0, rect.bottom()}};
      const SkColor4f edge_colors[] = {{1, 1, 1, 0.18f}, {1, 1, 1, 0.0f}};
      rim.setShader(cc::PaintShader::MakeLinearGradient(
          edge, edge_colors, nullptr, 2, SkTileMode::kClamp));
      canvas->DrawRoundRect(rect, std::max(0.f, r - 0.5f), rim);
    }
  }

 private:
  const SkColor fill_;
  const std::optional<SkColor> stroke_;
  const std::optional<SkColor> glass_fill_;
  const std::optional<SkColor> glass_stroke_;
  const float radius_;
};

BEGIN_METADATA(Panel)
END_METADATA

// The myArc card: a faint white pane that catches light along its top edge,
// tinted across its width by soft glows in the ribbon's colors.
class GlassCard : public views::View {
  METADATA_HEADER(GlassCard, views::View)

 public:
  GlassCard() = default;

  void OnPaintBackground(gfx::Canvas* canvas) override {
    struct Glow {
      float x, y, radius;
      SkColor4f color;
    };
    // Centers and radii in DIPs from the card's top left. A negative x
    // counts from the right edge, so the button side keeps its tint at any
    // width.
    static constexpr Glow kGlows[] = {
        {30, 44, 150, {0.20f, 0.42f, 1.00f, 0.30f}},
        {100, 8, 140, {0.55f, 0.32f, 1.00f, 0.20f}},
        {150, 70, 140, {1.00f, 0.30f, 0.62f, 0.14f}},
        {230, 84, 130, {1.00f, 0.58f, 0.22f, 0.08f}},
        {-150, 10, 210, {0.55f, 0.32f, 1.00f, 0.14f}},
        {-40, 66, 170, {0.20f, 0.42f, 1.00f, 0.15f}},
    };

    gfx::ScopedCanvas scoped(canvas);
    const float scale = canvas->UndoDeviceScaleFactor();
    cc::PaintCanvas* paint = canvas->sk_canvas();
    gfx::RectF rect(GetLocalBounds());
    rect.Scale(scale);
    const float radius = kBrandRadius * scale;
    const SkRect sk_rect =
        SkRect::MakeXYWH(rect.x(), rect.y(), rect.width(), rect.height());
    paint->clipRRect(SkRRect::MakeRectXY(sk_rect, radius, radius), true);

    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SkColorSetA(SK_ColorWHITE, 0x0B));
    paint->drawRect(sk_rect, flags);
    // Shaders below carry their own alpha; the paint's alpha would scale it.
    flags.setColor(SK_ColorBLACK);

    for (const Glow& glow : kGlows) {
      SkColor4f clear = glow.color;
      clear.fA = 0;
      const SkColor4f colors[] = {glow.color, clear};
      flags.setShader(cc::PaintShader::MakeRadialGradient(
          SkPoint::Make(
              (glow.x < 0 ? rect.right() : rect.x()) + glow.x * scale,
              rect.y() + glow.y * scale),
          glow.radius * scale, colors, nullptr, 2, SkTileMode::kClamp));
      paint->drawRect(sk_rect, flags);
    }

    // A sheen over the top half, brightest at the edge.
    const SkPoint sheen[] = {{0, rect.y()}, {0, rect.y() + rect.height() / 2}};
    const SkColor4f sheen_colors[] = {{1, 1, 1, 0.07f}, {1, 1, 1, 0}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        sheen, sheen_colors, nullptr, 2, SkTileMode::kClamp));
    paint->drawRect(sk_rect, flags);

    // A hairline that is bright along the top and fades down the sides.
    const SkPoint edge[] = {{0, rect.y()}, {0, rect.bottom()}};
    const SkColor4f edge_colors[] = {{1, 1, 1, 0.26f}, {1, 1, 1, 0.07f}};
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        edge, edge_colors, nullptr, 2, SkTileMode::kClamp));
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    paint->drawRRect(SkRRect::MakeRectXY(sk_rect.makeInset(0.5f, 0.5f),
                                         radius - 0.5f, radius - 0.5f),
                     flags);
  }
};

BEGIN_METADATA(GlassCard)
END_METADATA

// Grouped rounded panel for General's switch rows, with a hairline between
// them.
class GeneralRowGroup : public Panel {
  METADATA_HEADER(GeneralRowGroup, Panel)

 public:
  GeneralRowGroup()
      : Panel(kCardFill,
              kCardStroke,
              kCardRadius,
              kCardGlassFill,
              kCardGlassStroke) {}

  void AddRow(std::u16string text, std::unique_ptr<views::View> control) {
    auto* row = AddChildView(std::make_unique<views::View>());
    auto* layout = row->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal,
        gfx::Insets::VH(0, kGeneralRowPad)));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    auto* label = AddLabel(row, std::move(text), 13, gfx::Font::Weight::NORMAL,
                           kCardText);
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    layout->SetFlexForView(label, 1);
    row->AddChildView(std::move(control));
    rows_.push_back(row);
  }

  int GroupHeight() const {
    return static_cast<int>(rows_.size()) * kSwitchRowHeight;
  }

  void Layout(PassKey) override {
    int y = 0;
    for (views::View* row : rows_) {
      row->SetBounds(0, y, width(), kSwitchRowHeight);
      y += kSwitchRowHeight;
    }
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    Panel::OnPaintBackground(canvas);
    const SkColor divider = UseGlass() ? kCardGlassStroke : kCardStroke;
    for (size_t i = 0; i + 1 < rows_.size(); ++i) {
      canvas->FillRect(
          gfx::Rect(1, rows_[i]->bounds().bottom(), width() - 2, 1), divider);
    }
  }

 private:
  std::vector<raw_ptr<views::View>> rows_;
};

BEGIN_METADATA(GeneralRowGroup)
END_METADATA

// "x1 · Linux", for a device that syncs or could.
std::u16string DeviceLabel(const std::string& name, const std::string& os) {
  return base::UTF8ToUTF16(name) + (os == "macos"   ? u" · macOS"
                                    : os == "linux" ? u" · Linux"
                                                    : u"");
}

// For codes people compare or type: every digit is as wide as the next.
gfx::FontList CodeFont(int size) {
#if BUILDFLAG(IS_MAC)
  constexpr char kFamily[] = "Menlo";
#else
  constexpr char kFamily[] = "monospace";
#endif
  return gfx::FontList(std::vector<std::string>{kFamily}, gfx::Font::NORMAL,
                       size, gfx::Font::Weight::SEMIBOLD);
}

// Subtle animated arc beside "Nearby" while scanning for LAN devices.
class SearchingSpinner : public views::View {
  METADATA_HEADER(SearchingSpinner, views::View)

 public:
  SearchingSpinner() { SetPreferredSize(gfx::Size(14, 14)); }
  ~SearchingSpinner() override = default;

  void SetSpinning(bool spinning) {
    if (spinning_ == spinning) {
      return;
    }
    spinning_ = spinning;
    SetVisible(spinning_);
    UpdateTimer();
    SchedulePaint();
  }

  void VisibilityChanged(views::View* starting_from, bool is_visible) override {
    views::View::VisibilityChanged(starting_from, is_visible);
    UpdateTimer();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const gfx::RectF bounds(GetLocalBounds());
    SkRect oval = SkRect::MakeXYWH(bounds.x() + 2.f, bounds.y() + 2.f,
                                   bounds.width() - 4.f, bounds.height() - 4.f);
    cc::PaintFlags track;
    track.setAntiAlias(true);
    track.setStyle(cc::PaintFlags::kStroke_Style);
    track.setStrokeWidth(1.5f);
    track.setColor(SkColorSetA(SK_ColorWHITE, 0x26));
    canvas->sk_canvas()->drawOval(oval, track);

    cc::PaintFlags arc;
    arc.setAntiAlias(true);
    arc.setStyle(cc::PaintFlags::kStroke_Style);
    arc.setStrokeCap(cc::PaintFlags::kRound_Cap);
    arc.setStrokeWidth(1.5f);
    arc.setColor(kFolderBlue);
    canvas->sk_canvas()->drawArc(oval, angle_deg_, 115.f, arc);
  }

 private:
  void UpdateTimer() {
    if (spinning_ && IsDrawn() && !gfx::Animation::PrefersReducedMotion()) {
      if (!timer_.IsRunning()) {
        timer_.Start(FROM_HERE, base::Milliseconds(33),
                     base::BindRepeating(&SearchingSpinner::Step,
                                         base::Unretained(this)));
      }
    } else {
      timer_.Stop();
    }
  }

  void Step() {
    angle_deg_ = std::fmod(angle_deg_ + 11.f, 360.f);
    SchedulePaint();
  }

  bool spinning_ = false;
  float angle_deg_ = -90.f;
  base::RepeatingTimer timer_;
};

BEGIN_METADATA(SearchingSpinner)
END_METADATA

// "Sync" above its card, then how many other devices sync, in the color of how
// that goes, and a chevron. A press shows or hides the card's details.
class SyncHeader : public views::Button {
  METADATA_HEADER(SyncHeader, views::Button)

 public:
  explicit SyncHeader(PressedCallback callback)
      : views::Button(std::move(callback)) {
    SetLayoutManager(std::make_unique<views::BoxLayout>(
                         views::BoxLayout::Orientation::kHorizontal,
                         gfx::Insets::VH(0, 4), 5))
        ->set_cross_axis_alignment(
            views::BoxLayout::CrossAxisAlignment::kCenter);
    auto* title = AddLabel(this, kTitle, 12, gfx::Font::Weight::SEMIBOLD,
                           kAdvancedSectionText);
    SetLinuxLineHeight(title, 16);
    badge_ = AddChildView(std::make_unique<views::View>());
    badge_->SetLayoutManager(std::make_unique<views::FillLayout>());
    count_ = AddLabel(badge_, std::u16string(), 9, gfx::Font::Weight::BOLD,
                      SK_ColorWHITE);
    count_->SetLineHeight(kBadgeSize);
    chevron_ = AddChildView(std::make_unique<views::ImageView>());
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 4);
    Show(0, SK_ColorTRANSPARENT, /*can_change=*/false, /*expanded=*/false);
  }

  // `color` says how syncing goes. 0 other devices hides the badge.
  void Show(size_t count, SkColor color, bool can_change, bool expanded) {
    const std::u16string number = base::NumberToString16(count);
    // Open, the card lists them.
    badge_->SetVisible(count > 0 && !expanded);
    // Muted, with the number in a light tint: white on the full color is hard
    // to read this small.
    badge_->SetBackground(views::CreateRoundedRectBackground(
        SkColorSetA(color, 0x3D), kBadgeSize / 2.f));
    count_->SetEnabledColor(
        color_utils::AlphaBlend(SK_ColorWHITE, color, 0.55f));
    count_->SetText(number);
    // A circle, until the number needs more room.
    badge_->SetPreferredSize(gfx::Size(
        number.size() < 2 ? kBadgeSize
                          : count_->GetPreferredSize().width() + 6,
        kBadgeSize));
    chevron_->SetVisible(can_change);
    chevron_->SetImage(ui::ImageModel::FromVectorIcon(
        expanded ? kSyncChevronDownIcon : kSyncChevronRightIcon,
        kAdvancedSectionText, 12));
    SetEnabled(can_change);
    std::u16string name = kTitle;
    if (count > 0) {
      name += u", " + number +
              (count == 1 ? u" other device" : u" other devices");
    }
    SetAccessibleName(name);
    if (!can_change) {
      GetViewAccessibility().RemoveExpandCollapseState();
    } else if (expanded) {
      GetViewAccessibility().SetIsExpanded();
    } else {
      GetViewAccessibility().SetIsCollapsed();
    }
    InvalidateLayout();
  }

 private:
  static constexpr char16_t kTitle[] = u"Sync";
  static constexpr int kBadgeSize = 14;

  raw_ptr<views::View> badge_ = nullptr;
  raw_ptr<views::Label> count_ = nullptr;
  raw_ptr<views::ImageView> chevron_ = nullptr;
};

BEGIN_METADATA(SyncHeader)
END_METADATA

// Grouped card for General > Direct Sync, in the manner of macOS's Bluetooth
// settings. While its switch is on it lists the devices this browser syncs with
// and the ones nearby, asks to compare codes while two devices pair, and keeps
// pairing with a typed code behind a link. The device where pairing starts is
// the source of truth, and the card says so before anything happens. It only
// shows what Show is given; GeneralPage decides.
class DirectSyncCard : public Panel, public views::TextfieldController {
  METADATA_HEADER(DirectSyncCard, Panel)

 public:
  struct Actions {
    base::RepeatingClosure toggle;
    base::RepeatingClosure sync;
    base::RepeatingClosure leave;
    base::RepeatingCallback<void(const std::string& node_id)> pair;
    base::RepeatingCallback<void(bool accept)> respond;
    base::RepeatingClosure toggle_code;
    base::RepeatingClosure rotate_code;
    base::RepeatingClosure connect;
  };

  struct State {
    // Pairing works.
    bool ready = false;
    std::u16string error;
    // The devices that sync, this one included, and how that goes. Empty while
    // there is no other.
    std::vector<IrohSyncClient::Device> paired;
    std::u16string sync_text;
    SkColor sync_color = kBrandFaint;
    std::vector<IrohSyncClient::NearbyDevice> nearby;
    // The nearby device being asked.
    std::string pairing_with;
    std::optional<IrohSyncClient::PairRequest> request;
    bool code_open = false;
    std::u16string code;
    // A typed code is on its way.
    bool connecting = false;
  };

  explicit DirectSyncCard(Actions actions)
      : Panel(kCardFill,
              kCardStroke,
              kCardRadius,
              kCardGlassFill,
              kCardGlassStroke),
        actions_(std::move(actions)) {
    title_ = AddLabel(this, kDirectSyncLabel, 13, gfx::Font::Weight::NORMAL,
                      kCardText);
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    subtitle_ = AddLabel(this, kSubtitle, 11, gfx::Font::Weight::NORMAL,
                         kAdvancedRowSubtitle);
    subtitle_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    subtitle_->SetMultiLine(true);
    SetLinuxLineHeight(title_, 18);
    SetLinuxLineHeight(subtitle_, 16);
    toggle_ = AddChildView(std::make_unique<Switch>(
        actions_.toggle, kDirectSyncLabel, /*dark=*/true));

    body_ = AddChildView(std::make_unique<views::View>());
    body_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical,
        gfx::Insets::VH(kBodyPad, kGeneralRowPad), kSectionGap));
    body_->SetVisible(false);

    error_ = AddLabel(body_, std::u16string(), 11, gfx::Font::Weight::NORMAL,
                      kErrorText);
    error_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    error_->SetMultiLine(true);
    error_->SetMaxLines(3);
    error_->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
    SetLinuxLineHeight(error_, 16);

    AddRequest();
    AddPaired();
    AddNearby();
    AddCode();
    Show(State());
  }

  static constexpr char16_t kSubtitle[] =
      u"Syncs all Profiles, Spaces, tabs, and settings across devices.";

  Switch* toggle() const { return toggle_; }
  views::View* request_view() const { return request_; }
  views::View* code_view() const { return code_panel_; }
  std::u16string request_effect() const {
    return std::u16string(request_effect_->GetText());
  }

  void SetSubtitle(const std::u16string& text) { subtitle_->SetText(text); }

  // Shows what is below the switch.
  void SetExpanded(bool expanded) {
    body_->SetVisible(expanded);
    InvalidateLayout();
  }

  void Show(const State& state) {
    error_->SetText(state.error);
    error_->SetVisible(!state.error.empty());

    request_->SetVisible(state.request.has_value());
    if (state.request) {
      const std::u16string name = base::UTF8ToUTF16(state.request->peer_name);
      const bool incoming = state.request->incoming;
      const bool accepted = state.request->accepted;
      request_title_->SetText(incoming ? name + u" wants to pair"
                                       : u"Pair with " + name);
      request_code_->SetText(base::UTF8ToUTF16(state.request->code));
      const auto mode = state.request->mode;
      const bool replaces_this = mode == IrohSyncClient::PairMode::kPreferPeer;
      request_effect_->SetText(
          accepted ? u"Waiting for " + name + u"…"
          : mode == IrohSyncClient::PairMode::kPreferSelf
              ? u"This device is the source of truth. " + name +
                    u"’s current Spaces will be backed up and replaced."
          : replaces_this
              ? u"Your current Spaces will be backed up and replaced by " +
                    name + u"’s."
              : u"Profiles from both devices will be merged.");
      decline_->SetText(incoming && !accepted ? u"Decline" : u"Cancel");
      accept_->SetText(!incoming        ? u"Confirm"
                       : replaces_this ? u"Replace & Pair"
                                       : u"Pair");
      accept_->SetVisible(!accepted);
    }

    paired_->SetVisible(!state.paired.empty());
    sync_text_->SetText(state.sync_text);
    sync_dot_->SetBackground(
        views::CreateRoundedRectBackground(state.sync_color, kDotSize / 2.f));
    leave_->SetEnabled(state.ready);
    std::vector<PairedRow> paired;
    for (const IrohSyncClient::Device& device : state.paired) {
      paired.emplace_back(DeviceLabel(device.name, device.os), device.is_main,
                          device.is_self);
    }
    // Rows are made anew only for other devices, so a button under the
    // pointer stays.
    if (paired != shown_paired_) {
      shown_paired_ = paired;
      paired_rows_->RemoveAllChildViews();
      for (const auto& [label, is_main, is_self] : paired) {
        views::View* row = AddDeviceRow(paired_rows_, label);
        if (is_main) {
          AddTag(row, u"Main", kFolderBlue);
        }
        if (is_self) {
          AddTag(row, u"This device", kAdvancedRowSubtitle);
        }
      }
    }

    nearby_section_->SetVisible(state.ready || state.error.empty());
    nearby_spinner_->SetSpinning(state.ready);
    nearby_none_->SetVisible(!state.ready && state.error.empty());
    nearby_none_->SetText(u"Starting…");
    nearby_rows_->SetVisible(!state.nearby.empty());
    std::vector<std::pair<std::string, std::u16string>> nearby;
    for (const IrohSyncClient::NearbyDevice& device : state.nearby) {
      nearby.emplace_back(device.node_id, DeviceLabel(device.name, device.os));
    }
    if (nearby != nearby_labels_) {
      nearby_labels_ = nearby;
      pair_buttons_.clear();
      nearby_rows_->RemoveAllChildViews();
      for (const auto& [node_id, label] : nearby) {
        views::View* row = AddDeviceRow(nearby_rows_, label);
        auto* button = row->AddChildView(std::make_unique<PillButton>(
            base::BindRepeating(actions_.pair, node_id), kPairLabel,
            controls::Kind::kPrimary));
        pair_buttons_.push_back(button);
      }
    }
    const bool can_pair = state.ready && !state.request &&
                          state.pairing_with.empty() && !state.connecting;
    for (size_t i = 0; i < pair_buttons_.size(); ++i) {
      const bool asking = nearby_labels_[i].first == state.pairing_with;
      pair_buttons_[i]->SetText(asking ? u"Pairing…" : kPairLabel);
      pair_buttons_[i]->SetAccessibleName(u"Pair with " +
                                          nearby_labels_[i].second);
      pair_buttons_[i]->SetEnabled(can_pair);
    }

    code_link_->SetVisible(state.ready);
    code_link_->SetText(state.code_open ? u"Hide code" : u"With code");
    code_panel_->SetVisible(state.ready && state.code_open);
    // The dots keep the row's height while a code is on its way.
    code_->SetText(state.code.empty() ? u"···" : state.code);
    code_note_->SetVisible(!state.code.empty());
    connecting_ = state.connecting;
    connect_->SetText(connecting_ ? u"Pairing…" : u"Pair");
    field_->SetEnabled(!connecting_);
    UpdateConnect();
    InvalidateLayout();
  }

  void SetCodeNote(const std::u16string& text) {
    if (code_note_->GetText() != text) {
      code_note_->SetText(text);
    }
  }

  std::u16string typed_code() const {
    return std::u16string(field_->GetText());
  }
  void ClearTypedCode() { field_->SetText(std::u16string()); }

  // views::TextfieldController:
  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& event) override {
    if (event.type() == ui::EventType::kKeyPressed &&
        event.key_code() == ui::VKEY_RETURN && connect_->GetEnabled()) {
      actions_.connect.Run();
      return true;
    }
    return false;
  }

  int CardHeightForWidth(int card_width) const {
    return TopHeight(card_width) +
           (body_->GetVisible() ? 1 + body_->GetHeightForWidth(card_width) : 0);
  }

  void Layout(PassKey) override {
    const int text_w = TopTextWidth(width());
    const int title_h = title_->GetPreferredSize().height();
    const int top_h = TopHeight(width());
    title_->SetBounds(kGeneralRowPad, kTopPad, text_w, title_h);
    subtitle_->SetBounds(kGeneralRowPad, kTopPad + title_h + kTextGap, text_w,
                         subtitle_->GetHeightForWidth(text_w));
    const gfx::Size toggle_size = toggle_->GetPreferredSize();
    toggle_->SetBounds(width() - kGeneralRowPad - toggle_size.width(),
                       (top_h - toggle_size.height()) / 2, toggle_size.width(),
                       toggle_size.height());
    body_->SetBounds(0, top_h + 1, width(),
                     std::max(0, height() - top_h - 1));
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    Panel::OnPaintBackground(canvas);
    if (body_->GetVisible()) {
      const SkColor divider = UseGlass() ? kCardGlassStroke : kCardStroke;
      canvas->FillRect(gfx::Rect(1, body_->y() - 1, width() - 2, 1), divider);
    }
  }

 private:
  // A device's label, and whether it is the main one and this one.
  using PairedRow = std::tuple<std::u16string, bool, bool>;

  static constexpr char16_t kPairLabel[] = u"Pair";
  static constexpr int kTopPad = 8;
  static constexpr int kTextGap = 2;
  static constexpr int kBodyPad = 10;
  static constexpr int kSectionGap = 10;
  static constexpr int kButtonGap = 6;
  static constexpr int kInsetPad = 10;
  static constexpr int kDeviceRowHeight = 36;
  static constexpr int kDotSize = 8;
  static constexpr float kInsetRadius = 6;
  static constexpr int kPillHeight = 16;
  static constexpr SkColor kInsetFill = SkColorSetA(SK_ColorWHITE, 0x0A);

  static views::BoxLayout* MakeRow(views::View* view,
                                   gfx::Insets insets,
                                   int gap) {
    auto* layout = view->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, insets, gap));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    return layout;
  }

  static void MakeColumn(views::View* view, gfx::Insets insets, int gap) {
    view->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, insets, gap));
  }

  static views::Label* AddText(views::View* parent,
                               std::u16string text,
                               int size,
                               gfx::Font::Weight weight,
                               SkColor color) {
    auto* label = AddLabel(parent, std::move(text), size, weight, color);
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    SetLinuxLineHeight(label, size + 5);
    return label;
  }

  static views::View* AddDeviceRow(views::View* rows,
                                   const std::u16string& text) {
    auto* row = rows->AddChildView(std::make_unique<views::View>());
    auto* layout = MakeRow(row, gfx::Insets::VH(0, kInsetPad), kButtonGap);
    layout->set_minimum_cross_axis_size(kDeviceRowHeight);
    auto* label =
        AddText(row, text, 13, gfx::Font::Weight::NORMAL, kCardText);
    layout->SetFlexForView(label, 1);
    return row;
  }

  // A tag, so no button's shape: small, with round ends and no fill.
  static void AddTag(views::View* row, std::u16string text, SkColor color) {
    auto* tag = row->AddChildView(std::make_unique<Panel>(
        SkColorSetA(color, 0x14), SkColorSetA(color, 0x73), kPillHeight / 2.f));
    MakeRow(tag, gfx::Insets::VH(0, 7), 0)
        ->set_minimum_cross_axis_size(kPillHeight);
    auto* label = AddLabel(tag, std::move(text), 10, gfx::Font::Weight::MEDIUM,
                           color);
    label->SetLineHeight(kPillHeight);
  }

  static views::View* AddInset(views::View* parent) {
    return parent->AddChildView(
        std::make_unique<Panel>(kInsetFill, std::nullopt, kInsetRadius));
  }

  // The code to compare while two devices pair.
  void AddRequest() {
    request_ = body_->AddChildView(std::make_unique<Panel>(
        SkColorSetA(kAccent, 0x24), SkColorSetA(kAccent, 0x66), 8));
    auto* layout = MakeRow(request_, gfx::Insets::VH(12, 14), kButtonGap);
    auto* text = request_->AddChildView(std::make_unique<views::View>());
    MakeColumn(text, gfx::Insets(), 3);
    request_title_ = AddText(text, std::u16string(), 13,
                             gfx::Font::Weight::SEMIBOLD, kButtonText);
    request_code_ = AddText(text, std::u16string(), 24,
                            gfx::Font::Weight::SEMIBOLD, SK_ColorWHITE);
    request_code_->SetFontList(CodeFont(24));
    request_effect_ = AddText(text, std::u16string(), 12,
                              gfx::Font::Weight::MEDIUM, kButtonText);
    // Wraps, so a long device name never hides whose Spaces go.
    request_effect_->SetMultiLine(true);
    layout->SetFlexForView(text, 1);
    decline_ = request_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(actions_.respond, false), u"Cancel",
        controls::Kind::kSecondary));
    accept_ = request_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(actions_.respond, true), kPairLabel,
        controls::Kind::kPrimary));
  }

  void AddPaired() {
    paired_ = body_->AddChildView(std::make_unique<views::View>());
    MakeColumn(paired_, gfx::Insets(), kButtonGap);
    auto* header = paired_->AddChildView(std::make_unique<views::View>());
    auto* layout = MakeRow(header, gfx::Insets(), kButtonGap);
    AddText(header, u"My Devices", 11, gfx::Font::Weight::SEMIBOLD,
            kAdvancedSectionText);
    sync_dot_ = header->AddChildView(std::make_unique<views::View>());
    sync_dot_->SetPreferredSize(gfx::Size(kDotSize, kDotSize));
    sync_text_ = AddText(header, std::u16string(), 11,
                         gfx::Font::Weight::NORMAL, kBrandQuiet);
    sync_text_->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
    layout->SetFlexForView(sync_text_, 1);
    auto* sync = header->AddChildView(std::make_unique<PillButton>(
        actions_.sync, u"Sync", controls::Kind::kSecondary));
    sync->SetTooltipText(u"Sync now");
    leave_ = header->AddChildView(std::make_unique<PillButton>(
        actions_.leave, u"Leave", controls::Kind::kSecondary));
    leave_->SetTooltipText(
        u"Stop syncing with these devices and start over. Your Spaces and "
        u"tabs stay on all of them.");
    paired_rows_ = AddInset(paired_);
    MakeColumn(paired_rows_, gfx::Insets(), 0);
  }

  void AddNearby() {
    nearby_section_ = body_->AddChildView(std::make_unique<views::View>());
    MakeColumn(nearby_section_, gfx::Insets(), kButtonGap);
    auto* header = nearby_section_->AddChildView(std::make_unique<views::View>());
    auto* header_layout = MakeRow(header, gfx::Insets(), 8);
    AddText(header, u"Nearby", 13, gfx::Font::Weight::SEMIBOLD, kCardText);
    nearby_spinner_ = header->AddChildView(std::make_unique<SearchingSpinner>());
    auto* spacer = header->AddChildView(std::make_unique<views::View>());
    header_layout->SetFlexForView(spacer, 1);
    code_link_ = header->AddChildView(std::make_unique<views::Link>());
    code_link_->SetFontList(Font(12, gfx::Font::Weight::MEDIUM));
    code_link_->SetForceUnderline(false);
    code_link_->SetAutoColorReadabilityEnabled(false);
    code_link_->SetSubpixelRenderingEnabled(false);
    code_link_->SetEnabledColor(kFolderBlue);
    SetLinuxLineHeight(code_link_, 17);
    code_link_->SetCallback(actions_.toggle_code);
    nearby_none_ = AddText(nearby_section_, std::u16string(), 12,
                           gfx::Font::Weight::NORMAL, kAdvancedFootnote);
    nearby_rows_ = AddInset(nearby_section_);
    MakeColumn(nearby_rows_, gfx::Insets(), 0);
  }

  // For devices on another network: a 6-character code to read off this
  // screen, and a field for one read off the other.
  void AddCode() {
    code_panel_ = AddInset(body_);
    MakeColumn(code_panel_, gfx::Insets::VH(10, kInsetPad), 8);
    AddText(code_panel_,
            u"Devices that enter this code will be backed up and replaced with "
            u"your Spaces.",
            11, gfx::Font::Weight::NORMAL, kCardText)
        ->SetMultiLine(true);
    auto* show = code_panel_->AddChildView(std::make_unique<views::View>());
    auto* show_layout = MakeRow(show, gfx::Insets(), 12);
    code_ = AddText(show, std::u16string(), 18, gfx::Font::Weight::SEMIBOLD,
                    SK_ColorWHITE);
    code_->SetFontList(CodeFont(18));
    code_note_ = AddText(show, std::u16string(), 11,
                         gfx::Font::Weight::NORMAL, kAdvancedFootnote);
    auto* space = show->AddChildView(std::make_unique<views::View>());
    show_layout->SetFlexForView(space, 1);
    auto* rotate = show->AddChildView(std::make_unique<PillButton>(
        actions_.rotate_code, u"Rotate", controls::Kind::kSecondary));
    rotate->SetTooltipText(u"Generate a new code");

    auto* enter = code_panel_->AddChildView(std::make_unique<views::View>());
    auto* enter_layout = MakeRow(enter, gfx::Insets(), kButtonGap);
    field_ = enter->AddChildView(std::make_unique<views::Textfield>());
    field_->set_controller(this);
    field_->SetBackgroundColor(
        UseGlass() ? SkColorSetA(SK_ColorBLACK, 0x38) : kWindowFill);
    field_->SetColor(kButtonText);
    field_->SetFontList(Font(12, gfx::Font::Weight::NORMAL));
    field_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 8)));
    field_->SetPlaceholderText(u"Enter 6-char code");
    field_->GetViewAccessibility().SetName(u"Pairing code");
    field_->SetPreferredSize(gfx::Size(120, kButtonHeight));
    // Pasting, dropping and accessibility tools count too, not only typing.
    field_changed_ = field_->AddTextChangedCallback(base::BindRepeating(
        &DirectSyncCard::UpdateConnect, base::Unretained(this)));
    enter_layout->SetFlexForView(field_, 1);
    connect_ = enter->AddChildView(std::make_unique<PillButton>(
        actions_.connect, kPairLabel, controls::Kind::kPrimary));
    AddText(code_panel_,
            u"Entering a code backs up and replaces this device’s Spaces.", 11,
            gfx::Font::Weight::NORMAL, kCardText)
        ->SetMultiLine(true);
  }

  void UpdateConnect() {
    connect_->SetEnabled(!connecting_ && !field_->GetText().empty());
  }

  int TopTextWidth(int card_width) const {
    const int toggle_w = toggle_->GetPreferredSize().width();
    return std::max(80, card_width - 2 * kGeneralRowPad - toggle_w - 14);
  }

  int TopHeight(int card_width) const {
    return 2 * kTopPad + title_->GetPreferredSize().height() + kTextGap +
           subtitle_->GetHeightForWidth(TopTextWidth(card_width));
  }

  const Actions actions_;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> subtitle_ = nullptr;
  raw_ptr<Switch> toggle_ = nullptr;
  raw_ptr<views::View> body_ = nullptr;
  raw_ptr<views::Label> error_ = nullptr;

  raw_ptr<views::View> request_ = nullptr;
  raw_ptr<views::Label> request_title_ = nullptr;
  raw_ptr<views::Label> request_code_ = nullptr;
  raw_ptr<views::Label> request_effect_ = nullptr;
  raw_ptr<PillButton> decline_ = nullptr;
  raw_ptr<PillButton> accept_ = nullptr;

  raw_ptr<views::View> paired_ = nullptr;
  raw_ptr<views::View> sync_dot_ = nullptr;
  raw_ptr<views::Label> sync_text_ = nullptr;
  raw_ptr<PillButton> leave_ = nullptr;
  raw_ptr<views::View> paired_rows_ = nullptr;
  std::vector<PairedRow> shown_paired_;

  raw_ptr<views::View> nearby_section_ = nullptr;
  raw_ptr<SearchingSpinner> nearby_spinner_ = nullptr;
  raw_ptr<views::Label> nearby_none_ = nullptr;
  raw_ptr<views::View> nearby_rows_ = nullptr;
  // The IDs and labels of the rows, and their buttons, in the same order.
  std::vector<std::pair<std::string, std::u16string>> nearby_labels_;
  std::vector<raw_ptr<PillButton>> pair_buttons_;

  raw_ptr<views::Link> code_link_ = nullptr;
  raw_ptr<views::View> code_panel_ = nullptr;
  raw_ptr<views::Label> code_ = nullptr;
  raw_ptr<views::Label> code_note_ = nullptr;
  raw_ptr<views::Textfield> field_ = nullptr;
  raw_ptr<PillButton> connect_ = nullptr;
  bool connecting_ = false;
  base::CallbackListSubscription field_changed_;
};

BEGIN_METADATA(DirectSyncCard)
END_METADATA

#if BUILDFLAG(IS_LINUX)
// The packaged 256 px ribbon icon at the brand card's size for 1x, 2x and 3x
// screens, or empty when no copy is found. Blocks on file reads.
std::vector<SkBitmap> LoadBrandIcon() {
  constexpr size_t kMaxIconBytes = 1024 * 1024;
  std::vector<base::FilePath> paths;
  base::FilePath exe;
  if (base::PathService::Get(base::FILE_EXE, &exe)) {
    paths.push_back(exe.DirName().AppendASCII("myarc.png"));
  }
  paths.emplace_back("/opt/myarc/myarc.png");
  paths.emplace_back("/usr/share/icons/hicolor/256x256/apps/myarc.png");
  for (const base::FilePath& path : paths) {
    const std::optional<std::vector<uint8_t>> png =
        base::ReadFileToBytesWithMaxSize(path, kMaxIconBytes);
    if (!png) {
      continue;
    }
    const SkBitmap source = gfx::PNGCodec::Decode(*png);
    if (source.drawsNothing()) {
      continue;
    }
    std::vector<SkBitmap> sizes;
    for (int scale = 1; scale <= 3; ++scale) {
      sizes.push_back(skia::ImageOperations::Resize(
          source, skia::ImageOperations::RESIZE_LANCZOS3,
          kBrandIconSize * scale, kBrandIconSize * scale));
    }
    return sizes;
  }
  return {};
}

// Checks, or first sets, the default browser with BROWSER and
// XDG_CURRENT_DESKTOP unset, as omarchy-default-browser does. On Hyprland,
// Chromium's own xdg-settings call reads hyprland-mimeapps.list, where Omarchy
// lists its omarchy-browser.desktop wrapper, and so never sees myArc in
// mimeapps.list. Blocks.
shell_integration::DefaultWebClientState DefaultBrowserWithoutDesktop(
    bool set) {
  const std::unique_ptr<base::Environment> env = base::Environment::Create();
  const std::string desktop_file = chrome::GetDesktopName(env.get());
  const auto run = [&desktop_file](const std::string& verb,
                                   std::string* output) {
    const std::vector<std::string> argv = {
        "env",          "-u", "BROWSER",             "-u", "XDG_CURRENT_DESKTOP",
        "xdg-settings", verb, "default-web-browser", desktop_file};
    int exit_code = EXIT_FAILURE;
    return base::GetAppOutputWithExitCode(argv, output, &exit_code) &&
           exit_code == EXIT_SUCCESS;
  };
  std::string output;
  if (set && !run("set", &output)) {
    LOG(WARNING) << "xdg-settings couldn't make myArc the default browser";
  }
  output.clear();
  if (!run("check", &output)) {
    return shell_integration::UNKNOWN_DEFAULT;
  }
  return output.starts_with("yes") ? shell_integration::IS_DEFAULT
                                   : shell_integration::NOT_DEFAULT;
}
#endif

// Soft bottom gradient over a ScrollView to signal more content below; hides
// once scrolled to the end and never intercepts pointer events.
class ScrollFadeOverlay : public views::View {
  METADATA_HEADER(ScrollFadeOverlay, views::View)

 public:
  ScrollFadeOverlay() {
    SetCanProcessEventsWithinSubtree(false);
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    if (width() <= 0 || height() <= 0) {
      return;
    }
    const bool glass = GetWidget() && HasWidgetGlass(*GetWidget());
    const SkColor base = glass ? SkColorSetRGB(0x18, 0x18, 0x1D) : kWindowFill;
    const SkPoint pts[2] = {SkPoint::Make(0.f, 0.f),
                            SkPoint::Make(0.f, static_cast<float>(height()))};
    const SkColor4f colors[3] = {
        SkColor4f::FromColor(SkColorSetA(base, 0x00)),
        SkColor4f::FromColor(SkColorSetA(base, 0x99)),
        SkColor4f::FromColor(SkColorSetA(base, 0xEE)),
    };
    const SkScalar pos[3] = {0.f, 0.55f, 1.f};
    cc::PaintFlags flags;
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        pts, colors, pos, 3, SkTileMode::kClamp));
    canvas->DrawRect(gfx::Rect(size()), flags);
  }
};

BEGIN_METADATA(ScrollFadeOverlay)
END_METADATA

// General: Arc's default-browser banner, backed by Chromium's worker, its
// auto-update and quit warning switches, Direct Sync, and a card about myArc.
class GeneralPage : public views::View {
  METADATA_HEADER(GeneralPage, views::View)

 public:
  GeneralPage(Profile* profile,
              PrefService* local_state,
              base::RepeatingClosure open_site)
      : profile_(profile), local_state_(local_state) {
    scroll_ = AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    content_ = scroll_->SetContents(std::make_unique<views::View>());

    banner_ = content_->AddChildView(std::make_unique<Panel>(
        kBannerFill, std::nullopt, kBannerRadius, kBannerGlassFill,
        kBannerGlassStroke));
    auto* layout = banner_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal,
        gfx::Insets::VH(0, kBannerPad), kBannerGap));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    default_check_ = banner_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kDefaultCheckIcon, SK_ColorWHITE, 16)));
    default_check_->SetVisible(false);
    message_ = AddLabel(banner_, u"Checking your default browser…", 13,
                        gfx::Font::Weight::NORMAL, kBannerText);
    make_default_ = banner_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&GeneralPage::MakeDefault, base::Unretained(this)),
        u"Make myArc your default", controls::Kind::kPrimary, &kHeartIcon));
    make_default_->SetVisible(false);

    options_group_ = content_->AddChildView(std::make_unique<GeneralRowGroup>());

#if BUILDFLAG(IS_MAC)
    // Sparkle and hold-to-quit exist only on macOS.
    auto auto_update_switch = std::make_unique<Switch>(
        base::BindRepeating(&GeneralPage::ToggleAutoUpdate,
                            base::Unretained(this)),
        u"Automatically update myArc", /*dark=*/true);
    auto_update_switch_ = auto_update_switch.get();
    options_group_->AddRow(u"Automatically update myArc",
                           std::move(auto_update_switch));
    UpdateAutoUpdate();

    // Chromium's Local State pref behind the app menu's "Warn Before
    // Quitting"; either side sees the other's change.
    auto quit_switch = std::make_unique<Switch>(
        base::BindRepeating(&GeneralPage::ToggleQuitWarning,
                            base::Unretained(this)),
        u"Warn before quitting", /*dark=*/true);
    quit_switch_ = quit_switch.get();
    options_group_->AddRow(u"Warn before quitting", std::move(quit_switch));
#endif
    constexpr char16_t kAutoPipLabel[] =
        u"Open Picture in Picture when leaving a video tab";
    auto auto_pip = std::make_unique<Switch>(
        base::BindRepeating(&GeneralPage::ToggleAutoPip, base::Unretained(this)),
        kAutoPipLabel, /*dark=*/true);
    auto_pip_switch_ = auto_pip.get();
    auto_pip->SetTooltipText(
        u"Eligible sites only. Change permissions in Site Controls.");
    options_group_->AddRow(kAutoPipLabel, std::move(auto_pip));
#if BUILDFLAG(IS_MAC)
    // Plays FairPlay sites in the tab with macOS WebKit, instead of asking.
    constexpr char16_t kWebKitLabel[] =
        u"Play protected video with macOS WebKit";
    auto webkit_switch = std::make_unique<Switch>(
        base::BindRepeating(&GeneralPage::ToggleWebKitPlayback,
                            base::Unretained(this)),
        kWebKitLabel, /*dark=*/true);
    webkit_switch_ = webkit_switch.get();
    webkit_switch->SetTooltipText(
        u"Netflix, Disney+ and other FairPlay sites play in the tab instead "
        u"of opening Safari.");
    options_group_->AddRow(kWebKitLabel, std::move(webkit_switch));
    webkit_sites_row_ = content_->AddChildView(std::make_unique<views::View>());
    auto* sites_layout =
        webkit_sites_row_->SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal,
            gfx::Insets::VH(0, kGeneralRowPad), 6));
    sites_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    webkit_sites_row_->SetVisible(false);
#endif
    registrar_.Init(local_state_);
    registrar_.Add(kAutoPipOnTabSwitch,
                   base::BindRepeating(&GeneralPage::UpdateAutoPip,
                                       base::Unretained(this)));
#if BUILDFLAG(IS_MAC)
    registrar_.Add(prefs::kConfirmToQuitEnabled,
                   base::BindRepeating(&GeneralPage::UpdateQuitWarning,
                                       base::Unretained(this)));
    UpdateQuitWarning();
#endif

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT)
    auto widevine_switch = std::make_unique<Switch>(
        base::BindRepeating(&GeneralPage::ToggleWidevine,
                            base::Unretained(this)),
        u"Play DRM-protected content (Widevine)", /*dark=*/true);
    widevine_switch_ = widevine_switch.get();
    options_group_->AddRow(u"Play DRM-protected content (Widevine)",
                           std::move(widevine_switch));

    widevine_status_row_ = content_->AddChildView(std::make_unique<views::View>());
    auto* wv_layout = widevine_status_row_->SetLayoutManager(
        std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal,
            gfx::Insets::VH(0, kGeneralRowPad), 8));
    wv_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    widevine_note_ = AddLabel(widevine_status_row_, std::u16string(), 11,
                              gfx::Font::Weight::NORMAL, kBrandQuiet);
    widevine_note_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    wv_layout->SetFlexForView(widevine_note_, 1);
    widevine_restart_ = widevine_status_row_->AddChildView(
        std::make_unique<PillButton>(
            base::BindRepeating(&GeneralPage::RestartForWidevine,
                                base::Unretained(this)),
            u"Restart myArc", controls::Kind::kSecondary));
    widevine_restart_->SetVisible(false);
    UpdateWidevine();
#endif

    sync_header_ = content_->AddChildView(
        std::make_unique<SyncHeader>(base::BindRepeating(
            &GeneralPage::ToggleSyncDetails, base::Unretained(this))));
    sync_card_ = content_->AddChildView(std::make_unique<DirectSyncCard>(
        DirectSyncCard::Actions{
            .toggle = base::BindRepeating(&GeneralPage::ToggleDirectSync,
                                          base::Unretained(this)),
            .sync = base::BindRepeating(&GeneralPage::DirectSyncNow,
                                        base::Unretained(this)),
            .leave = base::BindRepeating(&GeneralPage::LeaveDirectSync,
                                         base::Unretained(this)),
            .pair = base::BindRepeating(&GeneralPage::PairNearby,
                                        base::Unretained(this)),
            .respond = base::BindRepeating(&GeneralPage::RespondToPair,
                                           base::Unretained(this)),
            .toggle_code = base::BindRepeating(&GeneralPage::ToggleSyncCode,
                                               base::Unretained(this)),
            .rotate_code = base::BindRepeating(&GeneralPage::RotateSyncCode,
                                               base::Unretained(this)),
            .connect = base::BindRepeating(&GeneralPage::JoinWithCode,
                                           base::Unretained(this))}));
    if (DirectSyncPref()) {
      profile_registrar_.Init(profile_->GetPrefs());
      profile_registrar_.Add(
          kICloudSyncEnabled,
          base::BindRepeating(&GeneralPage::UpdateDirectSync,
                              base::Unretained(this)));
      sync_subscription_ = DirectSyncManager::Get().Subscribe(
          base::BindRepeating(&GeneralPage::UpdateDirectSync,
                              base::Unretained(this)));
    }
    UpdateDirectSync();

#if BUILDFLAG(IS_MAC)
    if (PrefService* prefs = WebKitPrefs()) {
      if (!profile_registrar_.prefs()) {
        profile_registrar_.Init(prefs);
      }
      for (const char* pref :
           {kWebKitPlaybackAutoPref, kWebKitPlaybackSitesPref}) {
        profile_registrar_.Add(
            pref, base::BindRepeating(&GeneralPage::UpdateWebKitPlayback,
                                      base::Unretained(this)));
      }
    }
    UpdateWebKitPlayback();
#endif

    brand_ = content_->AddChildView(std::make_unique<GlassCard>());
    auto* brand_layout =
        brand_->SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal,
            gfx::Insets::VH(0, kBrandPad), 12));
    brand_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    brand_icon_ = brand_->AddChildView(std::make_unique<views::ImageView>());
    brand_icon_->SetImageSize(gfx::Size(kBrandIconSize, kBrandIconSize));
#if BUILDFLAG(IS_MAC)
    brand_icon_->SetImage(AppIconImage());
#elif BUILDFLAG(IS_LINUX)
    // Holds the icon's place until it loads.
    brand_icon_->SetPreferredSize(gfx::Size(kBrandIconSize, kBrandIconSize));
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&LoadBrandIcon),
        base::BindOnce(&GeneralPage::OnBrandIconLoaded,
                       weak_factory_.GetWeakPtr()));
#endif
    auto* text = brand_->AddChildView(std::make_unique<views::View>());
    text->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 1));
    auto* name = AddLabel(text, u"myArc", 15, gfx::Font::Weight::SEMIBOLD,
                          kBrandName);
    name->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    SetLinuxLineHeight(name, 20);
    auto* tagline = AddLabel(text, u"forever yours.", 12,
                             gfx::Font::Weight::NORMAL, kBrandQuiet);
    tagline->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    SetLinuxLineHeight(tagline, 17);
    auto* version = AddLabel(text, MyarcVersionLabel(), 11,
                             gfx::Font::Weight::NORMAL, kBrandFaint);
    version->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    SetLinuxLineHeight(version, 16);
    brand_layout->SetFlexForView(text, 1);
    check_update_ = brand_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&GeneralPage::PressCheckForUpdates,
                            base::Unretained(this)),
        kCheckForUpdatesLabel, controls::Kind::kSecondary));
    // Keeps its width while it reads "Checking…" or the answer.
    check_update_->SetPreferredSize(check_update_->GetPreferredSize());
    brand_->AddChildView(std::make_unique<PillButton>(
        std::move(open_site), u"Visit myarc.dev", controls::Kind::kPrimary));

    bottom_fade_ = AddChildView(std::make_unique<ScrollFadeOverlay>());
    scroll_subscription_ = scroll_->AddContentsScrolledCallback(
        base::BindRepeating(&GeneralPage::UpdateScrollFade,
                            base::Unretained(this)));

    Refresh();
  }

  ~GeneralPage() override { CloseSyncCode(); }

  void RevealPairRequest() { Reveal(sync_card_->request_view()); }

  // Scrolls to 0 (top) through 1 (bottom), for a search result.
  void ScrollToFraction(float fraction) {
    if (GetWidget()) {
      GetWidget()->LayoutRootViewIfNecessary();
    }
    const int max_y = std::max(0, content_->height() - scroll_->height());
    scroll_->ScrollToOffset(
        gfx::PointF(0.0f, std::clamp(fraction, 0.0f, 1.0f) * max_y));
  }

  void Refresh() {
    RunDefaultBrowser(/*set=*/false);
    UpdateAutoPip();
    UpdateDirectSync();
#if BUILDFLAG(IS_MAC)
    UpdateAutoUpdate();
    UpdateQuitWarning();
    UpdateWebKitPlayback();
#endif
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT)
    UpdateWidevine();
#endif
  }

  void Layout(PassKey) override {
    const int scroll_height = std::max(0, height() - kGeneralScrollTop);
    const gfx::Size size = banner_->GetPreferredSize();
    banner_->SetBounds((width() - size.width()) / 2,
                       kContentTop - kGeneralScrollTop, size.width(),
                       kBannerHeight);
    const int panel_width = width() - 2 * kGeneralMargin;
    options_group_->SetBounds(kGeneralMargin, kGeneralTop - kGeneralScrollTop,
                              panel_width,
                              options_group_->GroupHeight());
    int next_y = options_group_->bounds().bottom() + kGeneralGap;
#if BUILDFLAG(IS_MAC)
    if (webkit_sites_row_->GetVisible()) {
      constexpr int kWebKitSitesHeight = 28;
      webkit_sites_row_->SetBounds(kGeneralMargin,
                                   options_group_->bounds().bottom() + 4,
                                   panel_width, kWebKitSitesHeight);
      next_y = webkit_sites_row_->bounds().bottom() + kGeneralGap;
    }
#endif
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT)
    constexpr int kWidevineStatusHeight = 28;
    widevine_status_row_->SetBounds(kGeneralMargin,
                                    options_group_->bounds().bottom() + 4,
                                    panel_width, kWidevineStatusHeight);
    next_y = widevine_status_row_->bounds().bottom() + kGeneralGap;
#endif
    const int sync_title_y = next_y + 5;
    const gfx::Size header_size = sync_header_->GetPreferredSize();
    const int sync_title_h = header_size.height();
    sync_header_->SetBounds(kGeneralMargin, sync_title_y, header_size.width(),
                            sync_title_h);
    sync_card_->SetBounds(kGeneralMargin, sync_title_y + sync_title_h + 6,
                          panel_width,
                          sync_card_->CardHeightForWidth(panel_width));
    // The brand card sits at the foot of the page. What is taller, such as
    // Direct Sync while it is on, pushes it into its bottom margin first, and
    // then the page scrolls.
    const int brand_y =
        std::max(scroll_height - kBrandBottom - kBrandHeight,
                 sync_card_->bounds().bottom() + kBrandGap);
    brand_->SetBounds(kGeneralMargin, brand_y, panel_width, kBrandHeight);
    content_->SetBounds(
        content_->x(), content_->y(), width(),
        std::max(scroll_height, brand_->bounds().bottom() + kBrandMinBottom));
    // After its content, whose new height limits how far it scrolls.
    scroll_->SetBounds(0, kGeneralScrollTop, width(), scroll_height);

    bottom_fade_->SetBounds(0, std::max(0, height() - kFadeHeight), width(),
                            kFadeHeight);
    UpdateScrollFade();
  }

 private:
  static constexpr int kFadeHeight = 32;

  void UpdateScrollFade() {
    bottom_fade_->SetVisible(scroll_->GetVisibleRect().bottom() <
                             content_->height() - 4);
  }

  // Scrolls `view`, just shown and there for good, into the window. That takes
  // a frame: until the compositor has one with the taller page, it scrolls no
  // further than the page before allowed (crbug.com/40772386).
  void Reveal(views::View* view) {
    if (!GetWidget() || !GetWidget()->GetCompositor() || !IsDrawn()) {
      return;
    }
    GetWidget()->GetCompositor()->RequestSuccessfulPresentationTimeForNextFrame(
        base::BindOnce(
            [](base::WeakPtr<GeneralPage> page, views::View* view,
               const viz::FrameTimingDetails&) {
              if (page && page->IsDrawn() && view->GetVisible()) {
                gfx::Rect rect = views::View::ConvertRectToTarget(
                    view, page->content_, view->GetLocalBounds());
                // Clear of the fade.
                rect.set_height(rect.height() + kFadeHeight);
                page->content_->ScrollRectToVisible(rect);
              }
            },
            weak_factory_.GetWeakPtr(), base::Unretained(view)));
  }

  // The button itself reports how the check goes.
  void PressCheckForUpdates() {
#if BUILDFLAG(IS_MAC)
    // Sparkle answers in the updater's own window.
    if (!CheckForUpdates()) {
      ShowUpdateNote(u"Not in this build");
    }
#else
    if (update_available_) {
      OpenUpdateDownload(*profile_);
      return;
    }
    update_note_timer_.Stop();
    check_update_->SetText(u"Checking…");
    check_update_->SetEnabled(false);
    CheckForUpdateNow(*profile_, base::BindOnce(&GeneralPage::OnUpdateChecked,
                                                weak_factory_.GetWeakPtr()));
#endif
  }

  // Shows `text` on the button for a moment.
  void ShowUpdateNote(const std::u16string& text) {
    check_update_->SetText(text);
    update_note_timer_.Start(
        FROM_HERE, base::Seconds(3),
        base::BindOnce(&PillButton::SetText, base::Unretained(check_update_),
                       std::u16string(kCheckForUpdatesLabel)));
  }

#if !BUILDFLAG(IS_MAC)
  void OnUpdateChecked(UpdateCheckResult result, const std::string& version) {
    check_update_->SetEnabled(true);
    switch (result) {
      case UpdateCheckResult::kAvailable:
        // The next press opens the download page.
        update_available_ = true;
        check_update_->SetText(u"Get " + base::UTF8ToUTF16(version));
        check_update_->SetTooltipText(u"Open the download page");
        break;
      case UpdateCheckResult::kUpToDate:
        ShowUpdateNote(u"Up to date");
        break;
      case UpdateCheckResult::kFailed:
        ShowUpdateNote(u"Couldn’t check");
        break;
      case UpdateCheckResult::kNoRelease:
        ShowUpdateNote(u"Not in this build");
        break;
    }
  }
#endif

  void UpdateAutoPip() {
    auto_pip_switch_->SetOn(local_state_->GetBoolean(kAutoPipOnTabSwitch));
  }

  void ToggleAutoPip() {
    local_state_->SetBoolean(kAutoPipOnTabSwitch,
                             !local_state_->GetBoolean(kAutoPipOnTabSwitch));
  }

#if BUILDFLAG(IS_MAC)
  void UpdateAutoUpdate() {
    auto_update_switch_->SetOn(IsAutoUpdateEnabled());
    auto_update_switch_->SetEnabled(true);
  }

  void ToggleAutoUpdate() {
    SetAutoUpdateEnabled(!IsAutoUpdateEnabled());
    UpdateAutoUpdate();
  }

  const PrefService::Preference* QuitPref() const {
    return local_state_
               ? local_state_->FindPreference(prefs::kConfirmToQuitEnabled)
               : nullptr;
  }

  void UpdateQuitWarning() {
    const PrefService::Preference* pref = QuitPref();
    quit_switch_->SetOn(pref && pref->GetValue()->is_bool() &&
                        pref->GetValue()->GetBool());
    // Like the menu item, a managed value can't be changed here.
    quit_switch_->SetEnabled(pref && pref->IsUserModifiable());
  }

  void ToggleQuitWarning() {
    const PrefService::Preference* pref = QuitPref();
    if (!pref || !pref->IsUserModifiable() || !pref->GetValue()->is_bool()) {
      return;
    }
    local_state_->SetBoolean(pref->name(), !pref->GetValue()->GetBool());
    UpdateQuitWarning();
  }

  // This Profile's prefs, unless it can't use WebKit playback (off the
  // record, guest, system or the Agent Profile).
  PrefService* WebKitPrefs() const {
    if (!profile_ || profile_->IsOffTheRecord() || profile_->IsGuestSession() ||
        profile_->IsSystemProfile() ||
        IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
      return nullptr;
    }
    PrefService* prefs = profile_->GetPrefs();
    return prefs && prefs->FindPreference(kWebKitPlaybackAutoPref) ? prefs
                                                                   : nullptr;
  }

  void UpdateWebKitPlayback() {
    PrefService* prefs = WebKitPrefs();
    webkit_switch_->SetOn(prefs && IsWebKitPlaybackAuto(*prefs));
    webkit_switch_->SetEnabled(prefs != nullptr);
    webkit_sites_row_->RemoveAllChildViews();
    const std::vector<std::string> sites =
        prefs ? RememberedWebKitPlaybackSites(*prefs)
              : std::vector<std::string>();
    if (!sites.empty()) {
      AddLabel(webkit_sites_row_, u"Always WebKit:", 11,
               gfx::Font::Weight::NORMAL, kBrandQuiet);
      // A row fits about four sites; the rest stay remembered.
      constexpr size_t kMaxShownSites = 4;
      for (size_t i = 0; i < sites.size() && i < kMaxShownSites; ++i) {
        auto* remove =
            webkit_sites_row_->AddChildView(std::make_unique<PillButton>(
                base::BindRepeating(&GeneralPage::ForgetWebKitSite,
                                    base::Unretained(this), sites[i]),
                base::UTF8ToUTF16(sites[i]) + u"  \u2715",
                controls::Kind::kSecondary));
        remove->SetTooltipText(u"Stop always using WebKit on " +
                               base::UTF8ToUTF16(sites[i]));
      }
      if (sites.size() > kMaxShownSites) {
        AddLabel(webkit_sites_row_,
                 u"+" + base::NumberToString16(sites.size() - kMaxShownSites),
                 11, gfx::Font::Weight::NORMAL, kBrandQuiet);
      }
    }
    webkit_sites_row_->SetVisible(!sites.empty());
    InvalidateLayout();
  }

  void ToggleWebKitPlayback() {
    if (PrefService* prefs = WebKitPrefs()) {
      prefs->SetBoolean(kWebKitPlaybackAutoPref, !IsWebKitPlaybackAuto(*prefs));
    }
  }

  // Runs after the click: updating the pref rebuilds the row, button
  // included.
  void ForgetWebKitSite(const std::string& site) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<GeneralPage> page, std::string site) {
                         if (!page) {
                           return;
                         }
                         if (PrefService* prefs = page->WebKitPrefs()) {
                           ForgetWebKitPlaybackSite(*prefs, site);
                         }
                       },
                       weak_factory_.GetWeakPtr(), site));
  }

#endif

  // The browser's switch, or null in a Profile that can't sync.
  const PrefService::Preference* DirectSyncPref() const {
    if (!profile_ || profile_->IsOffTheRecord() || profile_->IsGuestSession() ||
        profile_->IsSystemProfile() ||
        IsAgentProfileDir(profile_->GetBaseName().AsUTF8Unsafe())) {
      return nullptr;
    }
    const PrefService::Preference* pref =
        local_state_ ? local_state_->FindPreference(kDirectSyncEnabled)
                     : nullptr;
    return pref && pref->GetValue()->is_bool() ? pref : nullptr;
  }

  void UpdateDirectSync() {
    const PrefService::Preference* pref = DirectSyncPref();
    const bool enabled = pref && pref->GetValue()->GetBool();
    sync_card_->toggle()->SetOn(enabled);
    sync_card_->toggle()->SetEnabled(pref && pref->IsUserModifiable());
    // Folder Sync has no switch of its own anymore.
    const bool folder_sync =
        pref && !enabled && profile_->GetPrefs()->GetBoolean(kICloudSyncEnabled);
    sync_card_->SetSubtitle(
        !pref ? u"Unavailable in this Profile."
        : folder_sync
            ? u"Folder Sync is still on for this Profile. Turning on Direct "
              u"Sync replaces it."
            : DirectSyncCard::kSubtitle);
    if (enabled) {
      ShowDirectSyncStatus();
    } else {
      sync_header_->Show(0, kBrandFaint, /*can_change=*/false,
                         /*expanded=*/false);
      sync_card_->SetExpanded(false);
    }
    InvalidateLayout();
  }

  void ShowDirectSyncStatus() {
    const DirectSyncManager& manager = DirectSyncManager::Get();
    const IrohSyncClient* client = manager.client();
    using State = IrohSyncClient::State;
    const IrohSyncClient::Status status =
        client ? client->status()
               : IrohSyncClient::Status{.state = State::kStarting};

    DirectSyncCard::State card;
    card.ready = client && client->ready();
    std::string error = sync_error_;
    if (error.empty() && client) {
      error = client->pair_error();
    }
    if (error.empty() && status.state == State::kError) {
      error = status.error;
    }
    if (error.empty()) {
      error = manager.error();
    }
    card.error = base::UTF8ToUTF16(error);

    if (std::ranges::any_of(status.devices, [](const auto& device) {
          return !device.is_self;
        })) {
      card.paired = status.devices;
      std::ranges::stable_sort(card.paired, {}, [](const auto& device) {
        return device.is_main ? 0 : device.is_self ? 1 : 2;
      });
    }
    switch (status.state) {
      case State::kOff:
      case State::kStarting:
        card.sync_text = u"Starting…";
        break;
      case State::kIdle:
        card.sync_text = u"Paired";
        break;
      case State::kSyncing:
        card.sync_text = u"Syncing…";
        card.sync_color = kTileBlue;
        break;
      case State::kSynced:
        card.sync_text = u"Synced";
        card.sync_color = kTileGreen;
        break;
      case State::kOffline:
        card.sync_text = u"Offline";
        break;
      case State::kError:
        card.sync_text = u"Not syncing";
        card.sync_color = kTileRed;
        break;
    }

    card.nearby = status.nearby;
    if (client) {
      card.pairing_with = client->pairing_with();
    }
    const IrohSyncClient::PairRequest* request = manager.pair_request();
    if (request) {
      card.request = *request;
    }

    // A code is of no use once a device joined with it, or without the helper
    // that made it.
    if (!card.ready || card.paired.size() > paired_count_) {
      CloseSyncCode();
    }
    paired_count_ = card.paired.size();
    card.code_open = code_open_;
    card.code = base::UTF8ToUTF16(code_);
    card.connecting = sync_busy_;
    sync_card_->Show(card);

    // Once paired, one row says how it goes. What needs the user opens it, and
    // it stays open while this page does.
    if (card.request || code_open_ || sync_busy_ ||
        !card.pairing_with.empty()) {
      sync_details_ = true;
    }
    const bool can_hide = !card.paired.empty();
    const bool expanded = !can_hide || sync_details_;
    if (!expanded) {
      std::vector<std::u16string> names;
      for (const IrohSyncClient::Device& device : card.paired) {
        if (!device.is_self) {
          names.push_back(base::UTF8ToUTF16(device.name));
        }
      }
      sync_card_->SetSubtitle(
          (card.error.empty() ? card.sync_text : u"Needs attention") + u" · " +
          base::JoinString(names, u", "));
    }
    sync_header_->Show(
        std::ranges::count_if(card.paired,
                              [](const auto& device) { return !device.is_self; }),
        card.error.empty() ? card.sync_color : kTileRed, can_hide, expanded);
    sync_card_->SetExpanded(expanded);

    const std::string session = request ? request->session_id : std::string();
    if (session != shown_session_) {
      shown_session_ = session;
      if (request) {
        InvalidateLayout();
        Reveal(sync_card_->request_view());
        if (GetWidget()) {
          sync_card_->GetViewAccessibility().AnnounceAlert(
              u"Pair with " + base::UTF8ToUTF16(card.request->peer_name) +
              u"? Code " + base::UTF8ToUTF16(card.request->code) + u". " +
              sync_card_->request_effect());
        }
      }
    }
  }

  void ToggleDirectSync() {
    const PrefService::Preference* pref = DirectSyncPref();
    if (!pref || !pref->IsUserModifiable()) {
      return;
    }
    sync_error_.clear();
    sync_busy_ = false;
    CloseSyncCode();
    DirectSyncManager::Get().SetEnabled(!pref->GetValue()->GetBool());
    UpdateDirectSync();
  }

  void ToggleSyncDetails() {
    sync_details_ = !sync_details_;
    if (!sync_details_) {
      CloseSyncCode();
    }
    UpdateDirectSync();
  }

  void DirectSyncNow() {
    sync_error_.clear();
    DirectSyncManager::Get().SyncNow();
    UpdateDirectSync();
  }

  void LeaveDirectSync() {
    sync_error_.clear();
    DirectSyncManager::Get().Leave(
        base::BindOnce(&GeneralPage::OnSyncRequestDone,
                       weak_factory_.GetWeakPtr()));
  }

  void PairNearby(const std::string& node_id) {
    sync_error_.clear();
    DirectSyncManager::Get().PairNearbyDevice(
        node_id, base::BindOnce(&GeneralPage::OnSyncRequestDone,
                                weak_factory_.GetWeakPtr()));
  }

  void RespondToPair(bool accept) {
    sync_error_.clear();
    // What the user saw, in case another request came since.
    DirectSyncManager::Get().RespondToPairRequest(
        shown_session_, accept,
        base::BindOnce(&GeneralPage::OnSyncRequestDone,
                       weak_factory_.GetWeakPtr()));
  }

  void OnSyncRequestDone(const std::string& error) {
    const PrefService::Preference* pref = DirectSyncPref();
    // Turning the switch off ends a request too, which is no error.
    if (pref && pref->GetValue()->GetBool()) {
      sync_error_ = error;
    }
    UpdateDirectSync();
  }

  void ToggleSyncCode() {
    if (code_open_) {
      CloseSyncCode();
      UpdateDirectSync();
      return;
    }
    code_open_ = true;
    RotateSyncCode();
    Reveal(sync_card_->code_view());
  }

  // Stops the code from working, unless someone just used it.
  void CloseSyncCode() {
    if (!code_open_) {
      return;
    }
    code_open_ = false;
    code_.clear();
    code_timer_.Stop();
    DirectSyncManager::Get().CancelCodePair();
  }

  void RotateSyncCode() {
    sync_error_.clear();
    code_.clear();
    code_timer_.Stop();
    DirectSyncManager::Get().StartCodePair(base::BindOnce(
        &GeneralPage::OnSyncCode, weak_factory_.GetWeakPtr()));
    UpdateDirectSync();
  }

  void OnSyncCode(base::expected<IrohSyncClient::PairCode, std::string> code) {
    if (!code_open_) {
      return;
    }
    if (code.has_value()) {
      code_ = code->code;
      code_expires_ = base::TimeTicks::Now() + code->expires_in;
      code_timer_.Start(FROM_HERE, base::Seconds(1), this,
                        &GeneralPage::UpdateCodeNote);
      UpdateCodeNote();
    } else {
      sync_error_ = code.error();
    }
    UpdateDirectSync();
  }

  void UpdateCodeNote() {
    const base::TimeDelta left = code_expires_ - base::TimeTicks::Now();
    if (left > base::Minutes(1)) {
      sync_card_->SetCodeNote(base::NumberToString16(left.InMinutes() + 1) +
                              u"m left");
    } else if (left.is_positive()) {
      sync_card_->SetCodeNote(base::NumberToString16(left.InSeconds() + 1) +
                              u"s left");
    } else if (IsDrawn()) {
      RotateSyncCode();
    } else {
      // Nobody is looking at it.
      CloseSyncCode();
      UpdateDirectSync();
    }
  }

  void JoinWithCode() {
    sync_error_.clear();
    sync_busy_ = true;
    UpdateDirectSync();
    DirectSyncManager::Get().JoinWithCode(
        base::UTF16ToUTF8(sync_card_->typed_code()),
        base::BindOnce(&GeneralPage::OnJoinedWithCode,
                       weak_factory_.GetWeakPtr()));
  }

  void OnJoinedWithCode(const std::string& error) {
    sync_busy_ = false;
    if (error.empty()) {
      sync_card_->ClearTypedCode();
      CloseSyncCode();
    }
    OnSyncRequestDone(error);
  }

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT)
  void UpdateWidevine() {
    const bool enabled = IsWidevineEnabled(local_state_);
    widevine_switch_->SetOn(enabled);
    widevine_switch_->SetEnabled(local_state_ != nullptr);
    if (widevine_downloading_) {
      widevine_note_->SetText(u"Downloading Google\u2019s Widevine component\u2026");
      widevine_restart_->SetVisible(false);
    } else if (widevine_needs_restart_) {
      widevine_note_->SetText(
          enabled ? u"Restart myArc to finish enabling Widevine DRM."
                  : u"Restart myArc to finish disabling Widevine DRM.");
      widevine_restart_->SetVisible(true);
    } else if (enabled) {
      widevine_note_->SetText(
          u"Enabled (Google Widevine; Google\u2019s terms apply).");
      widevine_restart_->SetVisible(false);
    } else {
      widevine_note_->SetText(
          u"Off by default. Downloads Google\u2019s Widevine component "
          u"(Google\u2019s terms apply).");
      widevine_restart_->SetVisible(false);
    }
    widevine_status_row_->InvalidateLayout();
  }

  void ToggleWidevine() {
    if (!local_state_) {
      return;
    }
    const bool enable = !IsWidevineEnabled(local_state_);
    local_state_->SetBoolean(kWidevineEnabledPref, enable);
    if (enable) {
      widevine_downloading_ = true;
      widevine_needs_restart_ = true;
      UpdateWidevine();
      if (auto* cus = g_browser_process->component_updater()) {
        component_updater::RegisterWidevineCdmComponentOnDemand(
            cus, base::BindOnce(&GeneralPage::OnWidevineDownloadFinished,
                                weak_factory_.GetWeakPtr()));
      } else {
        widevine_downloading_ = false;
        UpdateWidevine();
      }
    } else {
      widevine_downloading_ = false;
      widevine_needs_restart_ = true;
      base::FilePath user_data_dir;
      if (base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir)) {
        base::FilePath wv_dir =
            user_data_dir.AppendASCII(kWidevineCdmBaseDirectory);
        base::ThreadPool::PostTask(
            FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
            base::BindOnce(
                [](base::FilePath dir) { base::DeletePathRecursively(dir); },
                std::move(wv_dir)));
      }
      UpdateWidevine();
    }
  }

  void OnWidevineDownloadFinished(update_client::Error error) {
    widevine_downloading_ = false;
    if (error != update_client::Error::NONE &&
        error != update_client::Error::UPDATE_IN_PROGRESS) {
      widevine_note_->SetText(
          u"Couldn\u2019t download Widevine right now. Restart myArc to retry.");
      widevine_restart_->SetVisible(true);
      widevine_status_row_->InvalidateLayout();
      return;
    }
    UpdateWidevine();
  }

  void RestartForWidevine() { chrome::AttemptRestart(); }
#endif

  void MakeDefault() {
    make_default_->SetEnabled(false);
    RunDefaultBrowser(/*set=*/true);
  }

  // Checks, or first sets, the default browser and shows the answer.
  void RunDefaultBrowser(bool set) {
    auto done = base::BindOnce(&GeneralPage::OnDefaultState,
                               weak_factory_.GetWeakPtr());
#if BUILDFLAG(IS_LINUX)
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&DefaultBrowserWithoutDesktop, set), std::move(done));
#else
    auto worker =
        base::MakeRefCounted<shell_integration::DefaultBrowserWorker>();
    if (set) {
      worker->StartSetAsDefault(std::move(done));
    } else {
      worker->StartCheckIsDefault(std::move(done));
    }
#endif
  }

#if BUILDFLAG(IS_LINUX)
  void OnBrandIconLoaded(std::vector<SkBitmap> sizes) {
    gfx::ImageSkia image;
    for (size_t i = 0; i < sizes.size(); ++i) {
      image.AddRepresentation(
          gfx::ImageSkiaRep(sizes[i], static_cast<float>(i + 1)));
    }
    if (!image.isNull()) {
      brand_icon_->SetImage(ui::ImageModel::FromImageSkia(image));
    }
  }
#endif

  void OnDefaultState(shell_integration::DefaultWebClientState state) {
    const bool is_default = state == shell_integration::IS_DEFAULT;
    message_->SetText(
        is_default ? u"myArc is your default browser."
        : state == shell_integration::UNKNOWN_DEFAULT
            ? u"myArc can\u2019t tell which browser is your default."
            : u"myArc isn\u2019t your default browser.");
    default_check_->SetVisible(is_default);
    make_default_->SetVisible(!is_default);
    make_default_->SetEnabled(true);
    InvalidateLayout();
  }

  const raw_ptr<Profile> profile_;
  PrefChangeRegistrar profile_registrar_;
  raw_ptr<SyncHeader> sync_header_ = nullptr;
  raw_ptr<DirectSyncCard> sync_card_ = nullptr;
  base::CallbackListSubscription sync_subscription_;
  // A typed code is on its way.
  bool sync_busy_ = false;
  // The session of the pairing on screen, or empty.
  std::string shown_session_;
  // Direct Sync shows its devices although it could be one row.
  bool sync_details_ = false;
  size_t paired_count_ = 0;
  // Pairing with a code: open, the code once it came, and until when it works.
  bool code_open_ = false;
  std::string code_;
  base::TimeTicks code_expires_;
  base::RepeatingTimer code_timer_;
  // Why the last thing asked for here failed.
  std::string sync_error_;
#if BUILDFLAG(IS_MAC)
  raw_ptr<Switch> webkit_switch_ = nullptr;
  raw_ptr<views::View> webkit_sites_row_ = nullptr;
  raw_ptr<Switch> auto_update_switch_ = nullptr;
  raw_ptr<Switch> quit_switch_ = nullptr;
#endif
  const raw_ptr<PrefService> local_state_;
  PrefChangeRegistrar registrar_;
  raw_ptr<Panel> banner_ = nullptr;
  raw_ptr<views::Label> message_ = nullptr;
  raw_ptr<views::ImageView> default_check_ = nullptr;
  raw_ptr<PillButton> make_default_ = nullptr;
  raw_ptr<GeneralRowGroup> options_group_ = nullptr;
  raw_ptr<Switch> auto_pip_switch_ = nullptr;
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT)
  raw_ptr<Switch> widevine_switch_ = nullptr;
  raw_ptr<views::View> widevine_status_row_ = nullptr;
  raw_ptr<views::Label> widevine_note_ = nullptr;
  raw_ptr<PillButton> widevine_restart_ = nullptr;
  bool widevine_downloading_ = false;
  bool widevine_needs_restart_ = false;
#endif
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> content_ = nullptr;
  raw_ptr<ScrollFadeOverlay> bottom_fade_ = nullptr;
  base::CallbackListSubscription scroll_subscription_;
  raw_ptr<PillButton> check_update_ = nullptr;
  base::OneShotTimer update_note_timer_;
#if !BUILDFLAG(IS_MAC)
  bool update_available_ = false;
#endif
  raw_ptr<views::View> brand_ = nullptr;
  raw_ptr<views::ImageView> brand_icon_ = nullptr;
  base::WeakPtrFactory<GeneralPage> weak_factory_{this};
};

BEGIN_METADATA(GeneralPage)
END_METADATA

// One row inside a grouped Advanced card: title and muted subtitle at left,
// button or switch at right.
class ActionRow : public views::View {
  METADATA_HEADER(ActionRow, views::View)

 public:
  ActionRow(std::u16string title,
            std::u16string subtitle,
            std::unique_ptr<views::View> control) {
    title_ = AddLabel(this, std::move(title), 13, gfx::Font::Weight::MEDIUM,
                      kAdvancedRowTitle);
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    subtitle_ = AddLabel(this, std::move(subtitle), 11,
                         gfx::Font::Weight::NORMAL, kAdvancedRowSubtitle);
    subtitle_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    control_ = AddChildView(std::move(control));
  }

  void Layout(PassKey) override {
    const gfx::Size size = control_->GetPreferredSize();
    control_->SetBounds(width() - kAdvancedRowPad - size.width(),
                        (height() - size.height()) / 2, size.width(),
                        size.height());
    const int text_width =
        std::max(0, control_->x() - kAdvancedRowPad - kAdvancedRowPad);
    const int title_h = title_->GetPreferredSize().height();
    const int sub_h = subtitle_->GetPreferredSize().height();
    const int gap = 2;
    const int top = (height() - title_h - gap - sub_h) / 2;
    title_->SetBounds(kAdvancedRowPad, top, text_width, title_h);
    subtitle_->SetBounds(kAdvancedRowPad, top + title_h + gap, text_width,
                         sub_h);
  }

 private:
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> subtitle_ = nullptr;
  raw_ptr<views::View> control_ = nullptr;
};

BEGIN_METADATA(ActionRow)
END_METADATA

// Grouped rounded panel for Advanced rows, with subtle hairlines between them.
class ActionGroup : public Panel {
  METADATA_HEADER(ActionGroup, Panel)

 public:
  ActionGroup()
      : Panel(kAdvancedCardFill,
              kAdvancedCardStroke,
              kAdvancedCardRadius,
              kAdvancedCardGlassFill,
              kAdvancedCardGlassStroke) {}

  void AddRow(std::u16string title,
              std::u16string subtitle,
              std::unique_ptr<views::View> control) {
    rows_.push_back(AddChildView(std::make_unique<ActionRow>(
        std::move(title), std::move(subtitle), std::move(control))));
  }

  void SetStatusText(const std::u16string& text) {
    if (!status_label_) {
      status_label_ = AddLabel(this, u"", 11, gfx::Font::Weight::MEDIUM,
                               SkColorSetARGB(0xE0, 0xF5, 0xB9, 0x42));
      status_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      status_label_->SetMultiLine(true);
    }
    status_label_->SetText(text);
    status_label_->SetVisible(!text.empty());
    InvalidateLayout();
    SchedulePaint();
  }

  int GroupHeight() const {
    int h = static_cast<int>(rows_.size()) * kAdvancedRowHeight;
    if (status_label_ && status_label_->GetVisible()) {
      h += kStatusRowHeight;
    }
    return h;
  }

  void Layout(PassKey) override {
    int y = 0;
    for (ActionRow* row : rows_) {
      row->SetBounds(0, y, width(), kAdvancedRowHeight);
      y += kAdvancedRowHeight;
    }
    if (status_label_ && status_label_->GetVisible()) {
      const int text_w = std::max(0, width() - 2 * kAdvancedRowPad);
      const int label_h = status_label_->GetHeightForWidth(text_w);
      status_label_->SetBounds(kAdvancedRowPad,
                               y + (kStatusRowHeight - label_h) / 2, text_w,
                               label_h);
    }
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    Panel::OnPaintBackground(canvas);
    for (size_t i = 0; i + 1 < rows_.size(); ++i) {
      canvas->FillRect(
          gfx::Rect(1, rows_[i]->bounds().bottom(), width() - 2, 1),
          kAdvancedDivider);
    }
    if (status_label_ && status_label_->GetVisible() && !rows_.empty()) {
      canvas->FillRect(
          gfx::Rect(1, rows_.back()->bounds().bottom(), width() - 2, 1),
          kAdvancedDivider);
    }
  }

 private:
  static constexpr int kStatusRowHeight = 32;
  std::vector<raw_ptr<ActionRow>> rows_;
  raw_ptr<views::Label> status_label_ = nullptr;
};

BEGIN_METADATA(ActionGroup)
END_METADATA

std::unique_ptr<PillButton> MakeActionButton(base::RepeatingClosure callback,
                                             std::u16string text,
                                             bool primary = false) {
  return std::make_unique<PillButton>(
      std::move(callback), std::move(text),
      primary ? controls::Kind::kPrimary : controls::Kind::kSecondary);
}

views::Label* AddSectionHeader(views::View* parent, std::u16string text) {
  auto* label = AddLabel(parent, std::move(text), 12,
                         gfx::Font::Weight::SEMIBOLD, kAdvancedSectionText);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  return label;
}

// Advanced: Data (Arc import and full backup / bookmarks export), Browsing
// Modal confirmation sheet requiring the user to type an exact phrase before
// enabling a power-user Agent Control capability.
class TypedConfirmOverlay : public views::View,
                            public views::TextfieldController {
  METADATA_HEADER(TypedConfirmOverlay, views::View)

 public:
  TypedConfirmOverlay() {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetVisible(false);

    card_ = AddChildView(std::make_unique<Panel>(
        SkColorSetRGB(0x16, 0x1B, 0x2E), kAdvancedCardStroke, 14.f,
        SkColorSetARGB(0xF4, 0x16, 0x1B, 0x2E), kAdvancedCardGlassStroke));
    title_ = AddLabel(card_, u"", 15, gfx::Font::Weight::SEMIBOLD, kBrandName);
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_->SetMultiLine(true);

    body_ = AddLabel(card_, u"", 12, gfx::Font::Weight::NORMAL,
                     kAdvancedRowSubtitle);
    body_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    body_->SetMultiLine(true);

    prompt_ =
        AddLabel(card_, u"", 12, gfx::Font::Weight::MEDIUM, kAdvancedRowTitle);
    prompt_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    input_frame_ = card_->AddChildView(std::make_unique<Panel>(
        SkColorSetA(SK_ColorBLACK, 0x48), kAdvancedCardStroke, 8.f,
        SkColorSetA(SK_ColorBLACK, 0x58), kAdvancedCardGlassStroke));
    input_ = input_frame_->AddChildView(std::make_unique<views::Textfield>());
    input_->set_controller(this);
    input_->SetBackgroundColor(SK_ColorTRANSPARENT);
    input_->SetColor(kButtonText);
    input_->SetFontList(Font(13, gfx::Font::Weight::NORMAL));
    input_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 10)));

    cancel_btn_ = card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&TypedConfirmOverlay::Close,
                            base::Unretained(this)),
        u"Cancel", controls::Kind::kSecondary));
    confirm_btn_ = card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&TypedConfirmOverlay::Confirm,
                            base::Unretained(this)),
        u"Confirm", controls::Kind::kDanger));
    confirm_btn_->SetEnabled(false);
  }

  void Open(std::u16string title,
            std::u16string body,
            std::u16string expected_phrase,
            base::OnceClosure on_confirm) {
    expected_phrase_ = std::move(expected_phrase);
    on_confirm_ = std::move(on_confirm);
    title_->SetText(title);
    body_->SetText(body);
    prompt_->SetText(u"Type " + expected_phrase_ + u" to confirm:");
    input_->SetText(u"");
    input_->SetPlaceholderText(expected_phrase_);
    input_->GetViewAccessibility().SetName(u"Confirmation phrase");
    confirm_btn_->SetEnabled(false);
    if (parent()) {
      parent()->ReorderChildView(this, parent()->children().size());
    }
    SetVisible(true);
    InvalidateLayout();
    SchedulePaint();
    input_->RequestFocus();
  }

  void Close() {
    on_confirm_.Reset();
    expected_phrase_.clear();
    input_->SetText(u"");
    confirm_btn_->SetEnabled(false);
    SetVisible(false);
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (!card_->bounds().Contains(event.location())) {
      Close();
    }
    return true;
  }

  void OnPaint(gfx::Canvas* canvas) override {
    canvas->DrawColor(SkColorSetARGB(0x99, 0x08, 0x09, 0x0E));
  }

  void Layout(PassKey) override {
    constexpr int kCardW = 440;
    constexpr int kPad = 24;
    constexpr int kInputH = 34;
    const int inner_w = kCardW - 2 * kPad;

    const int title_h = title_->GetHeightForWidth(inner_w);
    const int body_h = body_->GetHeightForWidth(inner_w);
    const int prompt_h = prompt_->GetPreferredSize().height();
    const int card_h = kPad + title_h + 10 + body_h + 16 + prompt_h + 8 +
                       kInputH + 20 + kButtonHeight + kPad;

    const int cx = (width() - kCardW) / 2;
    const int cy = (height() - card_h) / 2;
    card_->SetBounds(cx, cy, kCardW, card_h);

    int y = kPad;
    title_->SetBounds(kPad, y, inner_w, title_h);
    y += title_h + 10;
    body_->SetBounds(kPad, y, inner_w, body_h);
    y += body_h + 16;
    prompt_->SetBounds(kPad, y, inner_w, prompt_h);
    y += prompt_h + 8;
    input_frame_->SetBounds(kPad, y, inner_w, kInputH);
    input_->SetBounds(0, 0, inner_w, kInputH);
    y += kInputH + 20;

    const int confirm_w = confirm_btn_->GetPreferredSize().width();
    const int cancel_w = cancel_btn_->GetPreferredSize().width();
    confirm_btn_->SetBounds(kCardW - kPad - confirm_w, y, confirm_w,
                            kButtonHeight);
    cancel_btn_->SetBounds(confirm_btn_->x() - 10 - cancel_w, y, cancel_w,
                           kButtonHeight);
  }

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    if (sender != input_) {
      return;
    }
    const std::u16string trimmed(
        base::TrimWhitespace(new_contents, base::TRIM_ALL));
    const bool matches =
        !expected_phrase_.empty() &&
        base::EqualsCaseInsensitiveASCII(trimmed, expected_phrase_);
    confirm_btn_->SetEnabled(matches);
  }

  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override {
    if (sender != input_ || key_event.type() != ui::EventType::kKeyPressed) {
      return false;
    }
    if (key_event.key_code() == ui::VKEY_RETURN) {
      if (confirm_btn_->GetEnabled()) {
        Confirm();
      }
      return true;
    }
    if (key_event.key_code() == ui::VKEY_ESCAPE) {
      Close();
      return true;
    }
    return false;
  }

 private:
  void Confirm() {
    if (!confirm_btn_->GetEnabled()) {
      return;
    }
    base::OnceClosure callback = std::move(on_confirm_);
    Close();
    if (callback) {
      std::move(callback).Run();
    }
  }

  raw_ptr<Panel> card_ = nullptr;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> body_ = nullptr;
  raw_ptr<views::Label> prompt_ = nullptr;
  raw_ptr<Panel> input_frame_ = nullptr;
  raw_ptr<views::Textfield> input_ = nullptr;
  raw_ptr<PillButton> cancel_btn_ = nullptr;
  raw_ptr<PillButton> confirm_btn_ = nullptr;
  std::u16string expected_phrase_;
  base::OnceClosure on_confirm_;
};

BEGIN_METADATA(TypedConfirmOverlay)
END_METADATA

// (Boosts toggle), Agent Control for tools such as Claude Code, and More
// (Chromium Settings and Welcome tour).
class AdvancedPage : public views::View, public BoostsService::Observer {
  METADATA_HEADER(AdvancedPage, views::View)

 public:
  using ConfirmCallback = base::RepeatingCallback<void(std::u16string title,
                                                       std::u16string body,
                                                       std::u16string phrase,
                                                       base::OnceClosure)>;

  AdvancedPage(Profile* profile,
               PrefService* local_state,
               base::RepeatingClosure more_settings,
               base::RepeatingClosure import,
               base::RepeatingClosure export_pins,
               base::RepeatingClosure replay_tour,
               ConfirmCallback request_confirm)
      : local_state_(local_state),
        request_confirm_(std::move(request_confirm)) {
    scroll_ = AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    content_ = scroll_->SetContents(std::make_unique<views::View>());

    data_title_ = AddSectionHeader(content_, u"Data");
    data_group_ = content_->AddChildView(std::make_unique<ActionGroup>());
    data_group_->AddRow(
        u"Import from another browser",
        u"Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, or HTML bookmarks",
        MakeActionButton(std::move(import), u"Import…", /*primary=*/true));
    data_group_->AddRow(
        u"Export Data",
        u"Save Spaces, Boosts and feeds as a backup, or bookmarks HTML",
        MakeActionButton(std::move(export_pins), u"Export…"));

    browsing_title_ = AddSectionHeader(content_, u"Browsing");
    browsing_group_ = content_->AddChildView(std::make_unique<ActionGroup>());
    auto boosts_switch = std::make_unique<Switch>(
        base::BindRepeating(&AdvancedPage::ToggleBoosts,
                            base::Unretained(this)),
        u"Enable Boosts on websites you visit", /*dark=*/true);
    boosts_switch_ = boosts_switch.get();
    browsing_group_->AddRow(
        u"Enable Boosts on websites you visit",
        u"Apply your custom CSS Boosts across sites in this Profile",
        std::move(boosts_switch));

    control_title_ = AddSectionHeader(content_, u"Agent Control");
    control_group_ = content_->AddChildView(std::make_unique<ActionGroup>());
    auto control_switch = std::make_unique<Switch>(
        base::BindRepeating(&AdvancedPage::ToggleControl,
                            base::Unretained(this)),
        u"Allow agents to control myArc", /*dark=*/true);
    control_switch_ = control_switch.get();
    control_group_->AddRow(
        u"Allow agents to control myArc",
        u"Let tools like Claude Code open and use tabs in your Agent Space",
        std::move(control_switch));

    auto eval_switch = std::make_unique<Switch>(
        base::BindRepeating(&AdvancedPage::ToggleEval, base::Unretained(this)),
        u"Allow JavaScript evaluation in Agent Space", /*dark=*/true);
    eval_switch_ = eval_switch.get();
    control_group_->AddRow(
        u"Allow JavaScript evaluation in Agent Space",
        u"Let approved agents run JavaScript inside Agent Space tabs",
        std::move(eval_switch));

    auto auto_approve_switch = std::make_unique<Switch>(
        base::BindRepeating(&AdvancedPage::ToggleAutoApprove,
                            base::Unretained(this)),
        u"Auto-approve CLI & MCP clients (this session)", /*dark=*/true);
    auto_approve_switch_ = auto_approve_switch.get();
    control_group_->AddRow(
        u"Auto-approve CLI & MCP clients (this session)",
        u"Approve incoming local control clients without prompting until "
        u"restart",
        std::move(auto_approve_switch));

    auto skill_button = MakeActionButton(
        base::BindRepeating(&AdvancedPage::InstallSkill,
                            base::Unretained(this)),
        u"Install");
    skill_button_ = skill_button.get();
    control_group_->AddRow(
        u"CLI, Agent Skill & MCP",
        u"Link myarc, install the skill, and register myarc mcp for detected "
        u"tools",
        std::move(skill_button));

    control_help_ = AddLabel(
        content_, u"You approve each tool the first time it connects.", 11,
        gfx::Font::Weight::NORMAL, kAdvancedFootnote);
    control_help_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    control_help_->SetMultiLine(true);

    more_title_ = AddSectionHeader(content_, u"More");
    more_group_ = content_->AddChildView(std::make_unique<ActionGroup>());
    more_group_->AddRow(
        u"Chromium Settings",
        u"Privacy, passwords, extensions and site permissions",
        MakeActionButton(std::move(more_settings), u"Open…"));
    more_group_->AddRow(u"Welcome", u"Replay the welcome and its animation",
                        MakeActionButton(std::move(replay_tour), u"Replay"));

    bottom_fade_ = AddChildView(std::make_unique<ScrollFadeOverlay>());
    scroll_subscription_ = scroll_->AddContentsScrolledCallback(
        base::BindRepeating(&AdvancedPage::UpdateScrollFade,
                            base::Unretained(this)));

    if (profile) {
      boosts_service_ = &BoostsService::ForProfile(*profile);
      boosts_observation_.Observe(boosts_service_);
    }
    if (local_state_) {
      registrar_.Init(local_state_);
      registrar_.Add(kControlEnabledPref,
                     base::BindRepeating(&AdvancedPage::UpdateControl,
                                         base::Unretained(this)));
      registrar_.Add(kControlEvalEnabledPref,
                     base::BindRepeating(&AdvancedPage::UpdateControl,
                                         base::Unretained(this)));
    }
    UpdateBoosts();
    UpdateControl();
    RefreshSkillStatus();
  }

  void Refresh() {
    UpdateBoosts();
    UpdateControl();
    RefreshSkillStatus();
  }

  void ScrollToFraction(float fraction) {
    if (!scroll_ || !content_) {
      return;
    }
    const int max_y = std::max(0, content_->height() - scroll_->height());
    scroll_->ScrollToOffset(
        gfx::PointF(0.0f, std::clamp(fraction, 0.0f, 1.0f) * max_y));
    UpdateScrollFade();
  }

  // Puts the Agent Control section at the top, or as near as the page allows.
  void ScrollToAgentControl() {
    const int max_y = std::max(0, content_->height() - scroll_->height());
    scroll_->ScrollToOffset(
        gfx::PointF(0.0f, std::min(control_title_->y(), max_y)));
    UpdateScrollFade();
  }

  // BoostsService::Observer:
  void OnBoostsChanged() override { UpdateBoosts(); }

  void Layout(PassKey) override {
    const int scroll_height = std::max(0, height() - kAdvancedTop);
    scroll_->SetBounds(0, kAdvancedTop, width(), scroll_height);

    const int panel_width = width() - 2 * kAdvancedMargin;
    const int label_x = kAdvancedMargin + kAdvancedHeaderIndent;
    const int label_w = panel_width - 2 * kAdvancedHeaderIndent;
    int y = 0;

    const auto place_header = [&](views::Label* header) {
      const int h = header->GetPreferredSize().height();
      header->SetBounds(label_x, y, label_w, h);
      y += h + kAdvancedHeaderGap;
    };
    const auto place_group = [&](ActionGroup* group) {
      const int h = group->GroupHeight();
      group->SetBounds(kAdvancedMargin, y, panel_width, h);
      y += h;
    };

    place_header(data_title_);
    place_group(data_group_);
    y += kAdvancedSectionGap;

    place_header(browsing_title_);
    place_group(browsing_group_);
    y += kAdvancedSectionGap;

    place_header(control_title_);
    place_group(control_group_);
    y += kAdvancedHeaderGap;
    const int help_h = control_help_->GetHeightForWidth(label_w);
    control_help_->SetBounds(label_x, y, label_w, help_h);
    y += help_h + kAdvancedSectionGap;

    place_header(more_title_);
    place_group(more_group_);
    y += 32;

    content_->SetBounds(0, 0, width(), std::max(y, scroll_height));

    constexpr int kFadeHeight = 48;
    bottom_fade_->SetBounds(0, std::max(kAdvancedTop, height() - kFadeHeight),
                            width(), std::min(kFadeHeight, scroll_height));
    UpdateScrollFade();
  }

 private:
  void UpdateScrollFade() {
    if (!bottom_fade_ || !scroll_ || !content_) {
      return;
    }
    const bool has_more =
        scroll_->GetVisibleRect().bottom() < content_->height() - 4;
    bottom_fade_->SetVisible(has_more);
  }

  void UpdateBoosts() {
    const bool ready =
        boosts_service_ &&
        boosts_service_->storage_state() !=
            BoostsService::StorageState::kLoading &&
        boosts_service_->storage_state() !=
            BoostsService::StorageState::kLoadError;
    boosts_switch_->SetOn(ready && boosts_service_->GlobalEnabled());
    boosts_switch_->SetEnabled(ready);
  }

  void ToggleBoosts() {
    if (!boosts_service_) {
      return;
    }
    boosts_service_->ToggleGlobalEnabled();
    UpdateBoosts();
  }

  void UpdateControl() {
    const bool control_on = IsControlEnabled(local_state_);
    const bool eval_on = IsControlEvalEnabled(local_state_);
    const bool eval_forced = IsControlEvalForcedOn();
    const bool auto_on = IsControlAutoApproveEnabled();
    const bool auto_forced = IsControlAutoApproveForcedOn();

    control_switch_->SetOn(control_on);
    // --myarc-enable-control keeps it on for this run.
    control_switch_->SetEnabled(local_state_ && !IsControlForcedOn());

    eval_switch_->SetOn(eval_on);
    eval_switch_->SetEnabled(local_state_ && control_on && !eval_forced);

    auto_approve_switch_->SetOn(auto_on);
    auto_approve_switch_->SetEnabled(control_on && !auto_forced);

    std::vector<std::u16string> status_parts;
    if (eval_on) {
      status_parts.push_back(eval_forced
                                 ? u"JavaScript eval: Enabled via launch flag"
                                 : u"JavaScript eval: Enabled");
    }
    if (auto_on) {
      status_parts.push_back(
          auto_forced ? u"Auto-approve: Enabled via launch flag"
                      : u"Auto-approve: Active for this session");
    }
    if (!skill_status_.empty()) {
      status_parts.push_back(skill_status_);
    }
    control_group_->SetStatusText(base::JoinString(status_parts, u" · "));
    InvalidateLayout();
  }

  void RefreshSkillStatus() {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&IsAgentSkillInstalled),
        base::BindOnce(&AdvancedPage::OnSkillStatusChecked,
                       weak_factory_.GetWeakPtr()));
  }

  void OnSkillStatusChecked(bool installed) {
    if (skill_button_) {
      skill_button_->SetText(installed ? u"Reinstall" : u"Install");
    }
    if (installed && skill_status_.empty()) {
      skill_status_ = u"Agent skill: Installed";
      UpdateControl();
    }
  }

  void InstallSkill() {
    if (skill_button_) {
      skill_button_->SetEnabled(false);
    }
    skill_status_ = u"Installing CLI, agent skill & MCP…";
    // Installing is asking for agents to work, so their switch goes on too.
    EnableControl(local_state_);
    UpdateControl();
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&InstallCliSkillAndMcp),
        base::BindOnce(&AdvancedPage::OnSkillInstalled,
                       weak_factory_.GetWeakPtr()));
  }

  void OnSkillInstalled(AgentSetupResult result) {
    if (skill_button_) {
      skill_button_->SetEnabled(true);
      if (result.error.empty()) {
        skill_button_->SetText(u"Reinstall");
      }
    }
    if (!result.error.empty()) {
      skill_status_ = base::UTF8ToUTF16("Install failed: " + result.error);
    } else if (!result.mcp_ok) {
      skill_status_ =
          u"CLI & agent skill: Installed · MCP: run myarc mcp install to see "
          u"which tool was skipped";
    } else {
      skill_status_ = u"CLI, agent skill & MCP: Installed";
    }
    UpdateControl();
  }

  void ToggleControl() {
    if (!local_state_ || IsControlForcedOn()) {
      return;
    }
    local_state_->SetBoolean(kControlEnabledPref,
                             !local_state_->GetBoolean(kControlEnabledPref));
    UpdateControl();
  }

  void ToggleEval() {
    if (!local_state_ || !IsControlEnabled(local_state_) ||
        IsControlEvalForcedOn()) {
      return;
    }
    if (local_state_->GetBoolean(kControlEvalEnabledPref)) {
      local_state_->SetBoolean(kControlEvalEnabledPref, false);
      UpdateControl();
      return;
    }
    request_confirm_.Run(
        u"Allow JavaScript evaluation in Agent Space?",
        u"Any approved agent will be able to run arbitrary JavaScript inside "
        u"Agent Space and shared tabs. Your personal and work Profiles remain "
        u"isolated. Tip: launch with --myarc-allow-control-eval for scripts.",
        u"I understand",
        base::BindOnce(&AdvancedPage::ConfirmEnableEval,
                       weak_factory_.GetWeakPtr()));
  }

  void ConfirmEnableEval() {
    if (local_state_ && IsControlEnabled(local_state_) &&
        !IsControlEvalForcedOn()) {
      local_state_->SetBoolean(kControlEvalEnabledPref, true);
    }
    UpdateControl();
  }

  void ToggleAutoApprove() {
    if (!IsControlEnabled(local_state_) || IsControlAutoApproveForcedOn()) {
      return;
    }
    if (IsControlAutoApproveEnabled()) {
      SetControlAutoApproveForSession(false);
      UpdateControl();
      return;
    }
    request_confirm_.Run(
        u"Auto-approve CLI & MCP clients?",
        u"Any local process connecting to myArc's control socket will be "
        u"approved without prompting until myArc restarts. Tip: launch with "
        u"--myarc-auto-approve-control to skip this prompt.",
        u"I understand",
        base::BindOnce(&AdvancedPage::ConfirmEnableAutoApprove,
                       weak_factory_.GetWeakPtr()));
  }

  void ConfirmEnableAutoApprove() {
    if (IsControlEnabled(local_state_) && !IsControlAutoApproveForcedOn()) {
      SetControlAutoApproveForSession(true);
    }
    UpdateControl();
  }

  const raw_ptr<PrefService> local_state_;
  ConfirmCallback request_confirm_;
  raw_ptr<BoostsService> boosts_service_ = nullptr;
  base::ScopedObservation<BoostsService, BoostsService::Observer>
      boosts_observation_{this};
  PrefChangeRegistrar registrar_;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> content_ = nullptr;
  raw_ptr<ScrollFadeOverlay> bottom_fade_ = nullptr;
  base::CallbackListSubscription scroll_subscription_;
  raw_ptr<views::Label> data_title_ = nullptr;
  raw_ptr<ActionGroup> data_group_ = nullptr;
  raw_ptr<views::Label> browsing_title_ = nullptr;
  raw_ptr<ActionGroup> browsing_group_ = nullptr;
  raw_ptr<Switch> boosts_switch_ = nullptr;
  raw_ptr<views::Label> control_title_ = nullptr;
  raw_ptr<ActionGroup> control_group_ = nullptr;
  raw_ptr<Switch> control_switch_ = nullptr;
  raw_ptr<Switch> eval_switch_ = nullptr;
  raw_ptr<Switch> auto_approve_switch_ = nullptr;
  raw_ptr<PillButton> skill_button_ = nullptr;
  std::u16string skill_status_;
  raw_ptr<views::Label> control_help_ = nullptr;
  raw_ptr<views::Label> more_title_ = nullptr;
  raw_ptr<ActionGroup> more_group_ = nullptr;
  base::WeakPtrFactory<AdvancedPage> weak_factory_{this};
};

BEGIN_METADATA(AdvancedPage)
END_METADATA

// Arc's "Archive tabs after" choices; Auto Archive can't be turned off.
struct ArchiveChoice {
  uint64_t secs;
  const char16_t* label;
};

constexpr uint64_t kHourSecs = 60 * 60;
constexpr std::array<ArchiveChoice, 4> kArchiveChoices = {{
    {12 * kHourSecs, u"12 hours (default)"},
    {24 * kHourSecs, u"24 hours"},
    {7 * 24 * kHourSecs, u"7 days"},
    {30 * 24 * kHourSecs, u"30 days"},
}};

constexpr std::array<ArchiveChoice, 5> kLittleArcArchiveChoices = {{
    {6 * kHourSecs, u"6 hours (default)"},
    {12 * kHourSecs, u"12 hours"},
    {24 * kHourSecs, u"24 hours"},
    {7 * 24 * kHourSecs, u"7 days"},
    {30 * 24 * kHourSecs, u"30 days"},
}};

std::u16string MatchKindLabel(AirTrafficMatchKind kind) {
  switch (kind) {
    case AirTrafficMatchKind::kContains:
      return u"Contains";
    case AirTrafficMatchKind::kStartsWith:
      return u"Starts with";
    case AirTrafficMatchKind::kEndsWith:
      return u"Ends with";
    case AirTrafficMatchKind::kEquals:
      return u"Equals";
  }
}

std::vector<IndexedSpace> NonAgentSpaces(const PrefService* local_state) {
  std::vector<IndexedSpace> out;
  if (!local_state) {
    return out;
  }
  for (const IndexedSpace& space : ReadSpacesIndex(*local_state)) {
    if (!space.agent) {
      out.push_back(space);
    }
  }
  return out;
}

std::u16string SpaceDisplayLabel(const IndexedSpace& space,
                                 bool show_profile) {
  std::u16string name = base::UTF8ToUTF16(space.name);
  if (show_profile && !space.profile_dir.empty()) {
    name += u" (" + base::UTF8ToUTF16(space.profile_dir) + u")";
  }
  return name;
}

bool HasMultipleProfiles(const std::vector<IndexedSpace>& spaces) {
  if (spaces.size() < 2) {
    return false;
  }
  const std::string& first = spaces.front().profile_dir;
  for (const IndexedSpace& space : spaces) {
    if (space.profile_dir != first) {
      return true;
    }
  }
  return false;
}

std::u16string TargetLabel(const AirTrafficTarget& target,
                           const std::vector<IndexedSpace>& spaces) {
  switch (target.kind) {
    case AirTrafficTargetKind::kLittleArc:
      return u"Little Arc";
    case AirTrafficTargetKind::kMostRecentSpace:
      return u"Most Recent Space";
    case AirTrafficTargetKind::kSpace: {
      const bool multi = HasMultipleProfiles(spaces);
      for (const IndexedSpace& space : spaces) {
        if (space.profile_dir == target.profile_dir &&
            space.space_id == target.space_id) {
          return SpaceDisplayLabel(space, multi);
        }
      }
      return u"Most Recent Space";
    }
  }
}

// One row inside a Links card: label (with optional muted note) on the left,
// switch or popup button on the right.
class LinksCardRow : public views::View {
  METADATA_HEADER(LinksCardRow, views::View)

 public:
  LinksCardRow(std::u16string title,
               std::u16string note,
               std::unique_ptr<views::View> control) {
    title_ = AddLabel(this, std::move(title), 13, gfx::Font::Weight::NORMAL,
                      kCardText);
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    if (!note.empty()) {
      note_ = AddLabel(this, std::move(note), 11, gfx::Font::Weight::NORMAL,
                       kAdvancedRowSubtitle);
      note_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    }
    control_ = AddChildView(std::move(control));
  }

  int RowHeight() const { return note_ ? 56 : 44; }

  void Layout(PassKey) override {
    const gfx::Size size = control_->GetPreferredSize();
    control_->SetBounds(width() - 14 - size.width(),
                        (height() - size.height()) / 2, size.width(),
                        size.height());
    const int text_w = std::max(0, control_->x() - 14 - 14);
    const int title_h = title_->GetPreferredSize().height();
    if (!note_) {
      title_->SetBounds(14, (height() - title_h) / 2, text_w, title_h);
      return;
    }
    const int note_h = note_->GetPreferredSize().height();
    const int top = (height() - title_h - 2 - note_h) / 2;
    title_->SetBounds(14, top, text_w, title_h);
    note_->SetBounds(14, top + title_h + 2, text_w, note_h);
  }

 private:
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> note_ = nullptr;
  raw_ptr<views::View> control_ = nullptr;
};

BEGIN_METADATA(LinksCardRow)
END_METADATA

class LinksCard : public Panel {
  METADATA_HEADER(LinksCard, Panel)

 public:
  LinksCard()
      : Panel(kAdvancedCardFill,
              kAdvancedCardStroke,
              kAdvancedCardRadius,
              kAdvancedCardGlassFill,
              kAdvancedCardGlassStroke) {}

  void AddRow(std::u16string title,
              std::u16string note,
              std::unique_ptr<views::View> control) {
    rows_.push_back(AddChildView(std::make_unique<LinksCardRow>(
        std::move(title), std::move(note), std::move(control))));
  }

  int CardHeight() const {
    int h = 0;
    for (const LinksCardRow* row : rows_) {
      h += row->RowHeight();
    }
    return h;
  }

  void Layout(PassKey) override {
    int y = 0;
    for (LinksCardRow* row : rows_) {
      const int h = row->RowHeight();
      row->SetBounds(0, y, width(), h);
      y += h;
    }
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    Panel::OnPaintBackground(canvas);
    for (size_t i = 0; i + 1 < rows_.size(); ++i) {
      canvas->FillRect(
          gfx::Rect(14, rows_[i]->bounds().bottom(), width() - 28, 1),
          kAdvancedDivider);
    }
  }

 private:
  std::vector<raw_ptr<LinksCardRow>> rows_;
};

BEGIN_METADATA(LinksCard)
END_METADATA

// Modal sheet over Settings for Air Traffic Control URL routing rules.
class AirTrafficControlOverlay : public views::View,
                                 public ui::SimpleMenuModel::Delegate,
                                 public views::TextfieldController {
  METADATA_HEADER(AirTrafficControlOverlay, views::View)

 public:
  AirTrafficControlOverlay(PrefService* local_state,
                           base::RepeatingClosure on_close)
      : local_state_(local_state), on_close_(std::move(on_close)) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetVisible(false);
    card_ = AddChildView(std::make_unique<Panel>(
        SkColorSetRGB(0x16, 0x1B, 0x2E), kAdvancedCardStroke, 14.f,
        SkColorSetARGB(0xF4, 0x16, 0x1B, 0x2E), kAdvancedCardGlassStroke));
    header_title_ = AddLabel(card_, u"Air Traffic Control", 15,
                             gfx::Font::Weight::SEMIBOLD, kBrandName);
    header_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    new_route_ = card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&AirTrafficControlOverlay::AddRoute,
                            base::Unretained(this)),
        u"New Route", controls::Kind::kSecondary));
    close_btn_ = card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&AirTrafficControlOverlay::Close,
                            base::Unretained(this)),
        u"", controls::Kind::kQuiet, &kCloseIcon));
    close_btn_->SetAccessibleName(u"Close Air Traffic Control");

    scroll_ = card_->AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    scroll_->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    list_ = scroll_->SetContents(std::make_unique<views::View>());

    footer_divider_ = card_->AddChildView(std::make_unique<views::View>());
    footer_divider_->SetBackground(
        views::CreateSolidBackground(kAdvancedDivider));

    default_label_ = AddLabel(card_, u"Default", 13, gfx::Font::Weight::MEDIUM,
                              kAdvancedRowTitle);
    default_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    default_btn_ = card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&AirTrafficControlOverlay::OpenDefaultMenu,
                            base::Unretained(this)),
        u"Little Arc", controls::Kind::kSecondary));
    default_btn_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon,
                                       default_btn_->color(), 12)));
    default_btn_->GetViewAccessibility().SetRole(
        ax::mojom::Role::kPopUpButton);
    default_btn_->GetViewAccessibility().SetHasPopup(
        ax::mojom::HasPopup::kMenu);

    if (local_state_) {
      registrar_.Init(local_state_);
      const auto reload =
          base::BindRepeating(&AirTrafficControlOverlay::ReloadIfChanged,
                              base::Unretained(this));
      registrar_.Add(kAirTrafficControlPref, reload);
      // The default destination of a config that names none.
      registrar_.Add(kLittleArcLinksPref, reload);
    }
  }

  void Open() {
    spaces_ = NonAgentSpaces(local_state_);
    config_ = ReadAirTrafficConfig(local_state_);
    RebuildRows();
    if (parent()) {
      parent()->ReorderChildView(this, parent()->children().size());
    }
    SetVisible(true);
    InvalidateLayout();
    SchedulePaint();
  }

  void Close() {
    runner_.reset();
    SetVisible(false);
    on_close_.Run();
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (!card_->bounds().Contains(event.location())) {
      Close();
    }
    return true;
  }

  void OnPaint(gfx::Canvas* canvas) override {
    canvas->DrawColor(SkColorSetARGB(0x99, 0x08, 0x09, 0x0E));
  }

  void Layout(PassKey) override {
    constexpr int kCardW = 544;
    constexpr int kCardH = 472;
    const int cx = (width() - kCardW) / 2;
    const int cy = (height() - kCardH) / 2;
    card_->SetBounds(cx, cy, kCardW, kCardH);

    constexpr int kPad = 24;
    constexpr int kHeaderH = 62;
    constexpr int kFooterH = 64;
    const int close_w = kButtonHeight + 4;
    close_btn_->SetBounds(kCardW - kPad - close_w,
                          (kHeaderH - kButtonHeight) / 2, close_w,
                          kButtonHeight);
    const int new_w = new_route_->GetPreferredSize().width();
    new_route_->SetBounds(close_btn_->x() - 12 - new_w,
                          (kHeaderH - kButtonHeight) / 2, new_w, kButtonHeight);
    const int title_h = header_title_->GetPreferredSize().height();
    header_title_->SetBounds(kPad, (kHeaderH - title_h) / 2,
                             std::max(0, new_route_->x() - kPad - 12), title_h);

    const int body_h = kCardH - kHeaderH - kFooterH;
    scroll_->SetBounds(kPad, kHeaderH, kCardW - 2 * kPad, body_h);
    LayoutRows();

    const int footer_y = kCardH - kFooterH;
    footer_divider_->SetBounds(kPad, footer_y, kCardW - 2 * kPad, 1);
    const int def_lbl_h = default_label_->GetPreferredSize().height();
    default_label_->SetBounds(kPad + 16, footer_y + (kFooterH - def_lbl_h) / 2,
                              96, def_lbl_h);
    const int def_btn_w =
        std::max(160, default_btn_->GetPreferredSize().width());
    default_btn_->SetBounds(default_label_->bounds().right() + 12,
                            footer_y + (kFooterH - kButtonHeight) / 2,
                            std::min(def_btn_w, kCardW - 2 * kPad - 130),
                            kButtonHeight);
  }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override {
    if (menu_mode_ == MenuMode::kMatch && menu_row_ < config_.rules.size()) {
      return static_cast<int>(config_.rules[menu_row_].match_kind) ==
             command_id;
    }
    const AirTrafficTarget* current = nullptr;
    if (menu_mode_ == MenuMode::kDefaultTarget) {
      current = &config_.default_target;
    } else if (menu_mode_ == MenuMode::kRuleTarget &&
               menu_row_ < config_.rules.size()) {
      current = &config_.rules[menu_row_].target;
    }
    if (!current) {
      return false;
    }
    if (command_id == kTargetMostRecent) {
      return current->kind == AirTrafficTargetKind::kMostRecentSpace;
    }
    if (command_id == kTargetLittleArc) {
      return current->kind == AirTrafficTargetKind::kLittleArc;
    }
    const int idx = command_id - kTargetSpaceBase;
    if (idx >= 0 && static_cast<size_t>(idx) < spaces_.size()) {
      const IndexedSpace& s = spaces_[idx];
      return current->kind == AirTrafficTargetKind::kSpace &&
             current->profile_dir == s.profile_dir &&
             current->space_id == s.space_id;
    }
    return false;
  }

  void ExecuteCommand(int command_id, int event_flags) override {
    if (menu_mode_ == MenuMode::kMatch && menu_row_ < config_.rules.size()) {
      config_.rules[menu_row_].match_kind =
          static_cast<AirTrafficMatchKind>(command_id);
      Save();
      RebuildRows();
      return;
    }
    AirTrafficTarget chosen;
    if (command_id == kTargetMostRecent) {
      chosen.kind = AirTrafficTargetKind::kMostRecentSpace;
    } else if (command_id == kTargetLittleArc) {
      chosen.kind = AirTrafficTargetKind::kLittleArc;
    } else {
      const int idx = command_id - kTargetSpaceBase;
      if (idx < 0 || static_cast<size_t>(idx) >= spaces_.size()) {
        return;
      }
      chosen.kind = AirTrafficTargetKind::kSpace;
      chosen.profile_dir = spaces_[idx].profile_dir;
      chosen.space_id = spaces_[idx].space_id;
    }
    if (menu_mode_ == MenuMode::kDefaultTarget) {
      config_.default_target = std::move(chosen);
      Save();
      UpdateDefaultButton();
    } else if (menu_mode_ == MenuMode::kRuleTarget &&
               menu_row_ < config_.rules.size()) {
      config_.rules[menu_row_].target = std::move(chosen);
      Save();
      RebuildRows();
    }
  }

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    for (size_t i = 0; i < row_views_.size() && i < config_.rules.size(); ++i) {
      if (row_views_[i].pattern == sender) {
        config_.rules[i].pattern = base::UTF16ToUTF8(new_contents);
        Save();
        return;
      }
    }
  }

 private:
  enum class MenuMode { kNone, kMatch, kRuleTarget, kDefaultTarget };
  static constexpr int kTargetMostRecent = 100;
  static constexpr int kTargetLittleArc = 101;
  static constexpr int kTargetSpaceBase = 200;

  struct RowControls {
    raw_ptr<views::View> container = nullptr;
    raw_ptr<views::ImageView> link_icon = nullptr;
    raw_ptr<views::Label> url_label = nullptr;
    raw_ptr<PillButton> match_btn = nullptr;
    raw_ptr<views::Textfield> pattern = nullptr;
    raw_ptr<PillButton> remove_btn = nullptr;
    raw_ptr<views::ImageView> arrow_icon = nullptr;
    raw_ptr<views::Label> open_in_label = nullptr;
    raw_ptr<PillButton> target_btn = nullptr;
  };

  void Save() {
    base::AutoReset<bool> saving(&saving_, true);
    WriteAirTrafficConfig(local_state_, config_);
  }

  // Shows what Folder Sync or another window wrote, so the next Save here
  // doesn't undo it. Every edit here is saved at once, so none is lost.
  void ReloadIfChanged() {
    if (saving_ || !GetVisible()) {
      return;
    }
    AirTrafficConfig config = ReadAirTrafficConfig(local_state_);
    if (config == config_) {
      return;
    }
    // An open menu points at a row that may have moved.
    runner_.reset();
    menu_mode_ = MenuMode::kNone;

    // Typing goes on in the same rule, wherever it is now.
    std::optional<size_t> focused;
    gfx::Range selection;
    for (size_t i = 0; i < row_views_.size() && i < config_.rules.size(); ++i) {
      if (row_views_[i].pattern->HasFocus()) {
        const AirTrafficRule& rule = config_.rules[i];
        const auto it = std::ranges::find(config.rules, rule);
        if (i < config.rules.size() && config.rules[i] == rule) {
          focused = i;
        } else if (it != config.rules.end()) {
          focused = static_cast<size_t>(it - config.rules.begin());
        }
        selection = row_views_[i].pattern->GetSelectedRange();
        break;
      }
    }
    spaces_ = NonAgentSpaces(local_state_);
    config_ = std::move(config);
    RebuildRows();
    if (focused) {
      row_views_[*focused].pattern->RequestFocus();
      row_views_[*focused].pattern->SetSelectedRange(selection);
    }
  }

  void UpdateDefaultButton() {
    const std::u16string text = TargetLabel(config_.default_target, spaces_);
    default_btn_->SetText(text);
    default_btn_->SetAccessibleName(u"Default link destination: " + text);
    InvalidateLayout();
  }

  void AddRoute() {
    if (config_.rules.size() >= 128) {
      return;
    }
    AirTrafficRule rule;
    rule.match_kind = AirTrafficMatchKind::kContains;
    rule.target = {.kind = AirTrafficTargetKind::kMostRecentSpace};
    config_.rules.push_back(std::move(rule));
    Save();
    RebuildRows();
    if (!row_views_.empty()) {
      row_views_.back().pattern->RequestFocus();
    }
  }

  // Posted, so the button isn't deleted under its own click. A reload in
  // between may have moved `rule`, and then nothing is removed.
  void RemoveRoute(size_t index, const AirTrafficRule& rule) {
    if (index >= config_.rules.size() || config_.rules[index] != rule) {
      return;
    }
    config_.rules.erase(config_.rules.begin() + static_cast<ptrdiff_t>(index));
    Save();
    RebuildRows();
  }

  void RebuildRows() {
    list_->RemoveAllChildViews();
    row_views_.clear();
    empty_label_ = nullptr;
    UpdateDefaultButton();
    if (config_.rules.empty()) {
      empty_label_ = AddLabel(
          list_,
          u"No custom routes yet. Click New Route to send matching links to a "
          u"specific Space.",
          13, gfx::Font::Weight::NORMAL, kAdvancedRowSubtitle);
      empty_label_->SetMultiLine(true);
      empty_label_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
      LayoutRows();
      return;
    }
    for (size_t i = 0; i < config_.rules.size(); ++i) {
      const AirTrafficRule& rule = config_.rules[i];
      RowControls rc;
      rc.container = list_->AddChildView(std::make_unique<views::View>());
      rc.link_icon =
          rc.container->AddChildView(std::make_unique<views::ImageView>(
              ui::ImageModel::FromVectorIcon(kLinkIcon, kTabIcon, 14)));
      rc.url_label = AddLabel(rc.container, u"URL", 13,
                              gfx::Font::Weight::NORMAL, kAdvancedRowSubtitle);
      rc.match_btn = rc.container->AddChildView(std::make_unique<PillButton>(
          base::BindRepeating(&AirTrafficControlOverlay::OpenMatchMenu,
                              base::Unretained(this), i),
          MatchKindLabel(rule.match_kind), controls::Kind::kSecondary));
      rc.match_btn->AddChildView(std::make_unique<views::ImageView>(
          ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon,
                                         rc.match_btn->color(), 12)));
      rc.pattern =
          rc.container->AddChildView(std::make_unique<views::Textfield>());
      rc.pattern->set_controller(this);
      rc.pattern->SetText(base::UTF8ToUTF16(rule.pattern));
      rc.pattern->SetPlaceholderText(u"meet.google.com");
      rc.pattern->SetBackgroundColor(SkColorSetA(SK_ColorBLACK, 0x48));
      rc.pattern->SetColor(kButtonText);
      rc.pattern->SetFontList(Font(13, gfx::Font::Weight::NORMAL));
      rc.pattern->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 8)));
      rc.pattern->GetViewAccessibility().SetName(u"URL pattern");

      rc.remove_btn = rc.container->AddChildView(std::make_unique<PillButton>(
          base::BindRepeating(
              [](base::WeakPtr<AirTrafficControlOverlay> self, size_t idx) {
                if (!self || idx >= self->config_.rules.size()) {
                  return;
                }
                const AirTrafficRule rule = self->config_.rules[idx];
                base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                    FROM_HERE,
                    base::BindOnce(&AirTrafficControlOverlay::RemoveRoute,
                                   std::move(self), idx, rule));
              },
              weak_factory_.GetWeakPtr(), i),
          u"", controls::Kind::kQuiet, &kMinusCircleIcon));
      rc.remove_btn->SetAccessibleName(u"Remove route");
      rc.remove_btn->SetTooltipText(u"Remove route");

      rc.arrow_icon =
          rc.container->AddChildView(std::make_unique<views::ImageView>(
              ui::ImageModel::FromVectorIcon(kCornerDownRightIcon, kTabIcon,
                                             14)));
      rc.open_in_label =
          AddLabel(rc.container, u"Open in", 13, gfx::Font::Weight::NORMAL,
                   kAdvancedRowSubtitle);
      rc.target_btn = rc.container->AddChildView(std::make_unique<PillButton>(
          base::BindRepeating(&AirTrafficControlOverlay::OpenRuleTargetMenu,
                              base::Unretained(this), i),
          TargetLabel(rule.target, spaces_), controls::Kind::kSecondary));
      rc.target_btn->AddChildView(std::make_unique<views::ImageView>(
          ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon,
                                         rc.target_btn->color(), 12)));
      row_views_.push_back(rc);
    }
    LayoutRows();
  }

  void LayoutRows() {
    const int w = std::max(0, scroll_->width() - 4);
    if (empty_label_) {
      const int h = empty_label_->GetHeightForWidth(std::max(100, w - 32));
      empty_label_->SetBounds(16, 48, std::max(100, w - 32), h);
      list_->SetSize(gfx::Size(w, std::max(120, h + 96)));
      return;
    }
    constexpr int kRowH = 78;
    constexpr int kRowGap = 10;
    int y = 8;
    for (RowControls& rc : row_views_) {
      rc.container->SetBounds(0, y, w, kRowH);
      rc.link_icon->SetBounds(4, 10, 16, 16);
      rc.url_label->SetBounds(26, 8, 30, 20);
      const int match_w = std::max(104, rc.match_btn->GetPreferredSize().width());
      rc.match_btn->SetBounds(62, 4, match_w, kButtonHeight);
      const int remove_w = kButtonHeight + 2;
      rc.remove_btn->SetBounds(w - remove_w, 4, remove_w, kButtonHeight);
      const int pat_x = rc.match_btn->bounds().right() + 8;
      const int pat_w = std::max(60, rc.remove_btn->x() - 8 - pat_x);
      rc.pattern->SetBounds(pat_x, 4, pat_w, kButtonHeight);

      rc.arrow_icon->SetBounds(64, 46, 16, 16);
      rc.open_in_label->SetBounds(86, 44, 52, 20);
      const int target_w =
          std::min(std::max(160, rc.target_btn->GetPreferredSize().width()),
                   std::max(160, w - 146));
      rc.target_btn->SetBounds(144, 40, target_w, kButtonHeight);
      y += kRowH + kRowGap;
    }
    list_->SetSize(gfx::Size(w, std::max(scroll_->height(), y)));
  }

  void OpenMatchMenu(size_t row) {
    if (!GetWidget() || row >= row_views_.size()) {
      return;
    }
    menu_mode_ = MenuMode::kMatch;
    menu_row_ = row;
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    for (AirTrafficMatchKind kind : {AirTrafficMatchKind::kContains,
                                     AirTrafficMatchKind::kStartsWith,
                                     AirTrafficMatchKind::kEndsWith,
                                     AirTrafficMatchKind::kEquals}) {
      model_->AddRadioItem(static_cast<int>(kind), MatchKindLabel(kind), 0);
    }
    RunMenu(row_views_[row].match_btn);
  }

  void OpenRuleTargetMenu(size_t row) {
    if (!GetWidget() || row >= row_views_.size()) {
      return;
    }
    menu_mode_ = MenuMode::kRuleTarget;
    menu_row_ = row;
    BuildTargetMenu();
    RunMenu(row_views_[row].target_btn);
  }

  void OpenDefaultMenu() {
    if (!GetWidget()) {
      return;
    }
    menu_mode_ = MenuMode::kDefaultTarget;
    menu_row_ = 0;
    BuildTargetMenu();
    RunMenu(default_btn_);
  }

  void BuildTargetMenu() {
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    model_->AddRadioItem(kTargetLittleArc, u"Little Arc", 0);
    model_->AddRadioItem(kTargetMostRecent, u"Most Recent Space", 0);
    if (!spaces_.empty()) {
      model_->AddSeparator(ui::NORMAL_SEPARATOR);
      const bool multi = HasMultipleProfiles(spaces_);
      for (size_t i = 0; i < spaces_.size(); ++i) {
        model_->AddRadioItem(kTargetSpaceBase + static_cast<int>(i),
                             SpaceDisplayLabel(spaces_[i], multi), 0);
      }
    }
  }

  void RunMenu(views::View* anchor) {
    runner_ = std::make_unique<views::MenuRunner>(
        model_.get(), views::MenuRunner::CONTEXT_MENU);
    runner_->RunMenuAt(
        GetWidget(), nullptr,
        gfx::Rect(anchor->GetBoundsInScreen().bottom_left() +
                      gfx::Vector2d(-6, 10),
                  gfx::Size()),
        views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone);
  }

  const raw_ptr<PrefService> local_state_;
  base::RepeatingClosure on_close_;
  PrefChangeRegistrar registrar_;
  // Holds while this view writes the prefs it watches.
  bool saving_ = false;
  AirTrafficConfig config_;
  std::vector<IndexedSpace> spaces_;
  MenuMode menu_mode_ = MenuMode::kNone;
  size_t menu_row_ = 0;

  raw_ptr<Panel> card_ = nullptr;
  raw_ptr<views::Label> header_title_ = nullptr;
  raw_ptr<PillButton> new_route_ = nullptr;
  raw_ptr<PillButton> close_btn_ = nullptr;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> list_ = nullptr;
  raw_ptr<views::Label> empty_label_ = nullptr;
  std::vector<RowControls> row_views_;
  raw_ptr<views::View> footer_divider_ = nullptr;
  raw_ptr<views::Label> default_label_ = nullptr;
  raw_ptr<PillButton> default_btn_ = nullptr;
  std::unique_ptr<ui::SimpleMenuModel> model_;
  std::unique_ptr<views::MenuRunner> runner_;
  base::WeakPtrFactory<AirTrafficControlOverlay> weak_factory_{this};
};

BEGIN_METADATA(AirTrafficControlOverlay)
END_METADATA

// Links: Little Arc settings, Peek settings, and Air Traffic Control.
class LinksPage : public views::View, public ui::SimpleMenuModel::Delegate {
  METADATA_HEADER(LinksPage, views::View)

 public:
  LinksPage(PrefService* local_state, base::RepeatingClosure open_atc)
      : local_state_(local_state), open_atc_(std::move(open_atc)) {
    scroll_ = AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    scroll_->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    content_ = scroll_->SetContents(std::make_unique<views::View>());

    little_arc_intro_ = AddLabel(
        content_,
        u"Little Arc is a smaller, simpler window for quick lookups and links "
        u"from other apps.",
        13, gfx::Font::Weight::NORMAL, kCardText);
    little_arc_intro_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    little_arc_intro_->SetMultiLine(true);

    little_arc_card_ = content_->AddChildView(std::make_unique<LinksCard>());
    auto hotkey_sw = std::make_unique<Switch>(
        base::BindRepeating(&LinksPage::ToggleHotkey, base::Unretained(this)),
        u"Open Little Arc in any app", /*dark=*/true);
    hotkey_switch_ = hotkey_sw.get();
    little_arc_card_->AddRow(
        u"Open Little Arc when I press " +
            ShortcutLabel(u"⌥⌘N", u"Ctrl+Alt+N") + u" in any app",
        std::u16string(), std::move(hotkey_sw));

    auto mod_sw = std::make_unique<Switch>(
        base::BindRepeating(&LinksPage::ToggleModifierClick,
                            base::Unretained(this)),
        u"Open Little Arc when clicking on links with modifier held",
        /*dark=*/true);
    modifier_click_switch_ = mod_sw.get();
    little_arc_card_->AddRow(
        u"Open Little Arc when clicking on links with " +
            ShortcutLabel(u"⌥⌘", u"Ctrl+Alt") + u" held",
        std::u16string(), std::move(mod_sw));

    auto ext_sw = std::make_unique<Switch>(
        base::BindRepeating(&LinksPage::ToggleLittleArcLinks,
                            base::Unretained(this)),
        u"Links from other apps open in Little Arc", /*dark=*/true);
    little_arc_links_switch_ = ext_sw.get();
    little_arc_card_->AddRow(u"Links from other apps open in Little Arc",
                             std::u16string(), std::move(ext_sw));

    auto archive_btn = std::make_unique<PillButton>(
        base::BindRepeating(&LinksPage::OpenArchiveMenu,
                            base::Unretained(this)),
        u"6 hours (default)", controls::Kind::kSecondary);
    archive_btn->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon,
                                       archive_btn->color(), 12)));
    archive_btn->GetViewAccessibility().SetRole(ax::mojom::Role::kPopUpButton);
    archive_btn->GetViewAccessibility().SetHasPopup(
        ax::mojom::HasPopup::kMenu);
    little_arc_archive_btn_ = archive_btn.get();
    little_arc_card_->AddRow(u"Archive Little Arcs after:", std::u16string(),
                             std::move(archive_btn));

    peek_intro_ = AddLabel(
        content_,
        u"Peek is a way to preview a link without opening a new tab.", 13,
        gfx::Font::Weight::NORMAL, kCardText);
    peek_intro_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    peek_intro_->SetMultiLine(true);

    peek_card_ = content_->AddChildView(std::make_unique<LinksCard>());
    auto shift_sw = std::make_unique<Switch>(
        base::BindRepeating(&LinksPage::TogglePeekShiftClick,
                            base::Unretained(this)),
        u"Open a Peek window when clicking on links with Shift held",
        /*dark=*/true);
    peek_shift_switch_ = shift_sw.get();
    peek_card_->AddRow(
        u"Open a Peek window when clicking on links with Shift held",
        std::u16string(), std::move(shift_sw));

    auto peek_sw = std::make_unique<Switch>(
        base::BindRepeating(&LinksPage::TogglePeek, base::Unretained(this)),
        u"Open a Peek window when clicking on links to other sites",
        /*dark=*/true);
    peek_switch_ = peek_sw.get();
    peek_card_->AddRow(
        u"Open a Peek window when clicking on links to other sites",
        u"Note: This only affects Favorites and Pinned tabs",
        std::move(peek_sw));

    atc_card_ = content_->AddChildView(std::make_unique<LinksCard>());
    atc_card_->AddRow(
        u"Choose where links open inside myArc.", std::u16string(),
        MakeActionButton(open_atc_, u"Air Traffic Control…"));

    if (local_state_) {
      registrar_.Init(local_state_);
      const auto update = base::BindRepeating(&LinksPage::UpdateControls,
                                              base::Unretained(this));
      registrar_.Add(kLittleArcLinksPref, update);
      registrar_.Add(kLittleArcHotkeyPref, update);
      registrar_.Add(kLittleArcModifierClickPref, update);
      registrar_.Add(kLittleArcArchiveAfterSecsPref, update);
      registrar_.Add(kPeekEnabledPref, update);
      registrar_.Add(kPeekShiftClickPref, update);
      registrar_.Add(kAirTrafficControlPref, update);
    }
    UpdateControls();
  }

  void Layout(PassKey) override {
    const int top = kContentTop - 10;
    scroll_->SetBounds(0, top, width(), std::max(0, height() - top));

    const int margin = 56;
    const int card_w = std::max(200, width() - 2 * margin);
    const int text_w = card_w - 8;
    int y = 6;

    const int la_intro_h = little_arc_intro_->GetHeightForWidth(text_w);
    little_arc_intro_->SetBounds(margin + 4, y, text_w, la_intro_h);
    y += la_intro_h + 12;

    const int la_card_h = little_arc_card_->CardHeight();
    little_arc_card_->SetBounds(margin, y, card_w, la_card_h);
    y += la_card_h + 26;

    const int peek_intro_h = peek_intro_->GetHeightForWidth(text_w);
    peek_intro_->SetBounds(margin + 4, y, text_w, peek_intro_h);
    y += peek_intro_h + 12;

    const int peek_card_h = peek_card_->CardHeight();
    peek_card_->SetBounds(margin, y, card_w, peek_card_h);
    y += peek_card_h + 22;

    const int atc_card_h = atc_card_->CardHeight();
    atc_card_->SetBounds(margin, y, card_w, atc_card_h);
    y += atc_card_h + 28;

    content_->SetSize(gfx::Size(width(), std::max(scroll_->height(), y)));
  }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override {
    if (command_id < 0 ||
        static_cast<size_t>(command_id) >= kLittleArcArchiveChoices.size()) {
      return false;
    }
    return kLittleArcArchiveChoices[command_id].secs ==
           LittleArcArchiveAfterSecs(local_state_);
  }

  void ExecuteCommand(int command_id, int event_flags) override {
    if (command_id < 0 ||
        static_cast<size_t>(command_id) >= kLittleArcArchiveChoices.size()) {
      return;
    }
    SetLittleArcArchiveAfterSecs(local_state_,
                                 kLittleArcArchiveChoices[command_id].secs);
    UpdateControls();
  }

 private:
  void UpdateControls() {
    const bool enabled = local_state_ != nullptr;
    hotkey_switch_->SetOn(IsLittleArcHotkeyEnabled(local_state_));
    hotkey_switch_->SetEnabled(enabled);
    modifier_click_switch_->SetOn(IsLittleArcModifierClickEnabled(local_state_));
    modifier_click_switch_->SetEnabled(enabled);
    little_arc_links_switch_->SetOn(IsLittleArcLinksEnabled(local_state_));
    little_arc_links_switch_->SetEnabled(enabled);
    peek_shift_switch_->SetOn(IsPeekShiftClickEnabled(local_state_));
    peek_shift_switch_->SetEnabled(enabled);
    peek_switch_->SetOn(IsPeekEnabled(local_state_));
    peek_switch_->SetEnabled(enabled);

    const uint64_t secs = LittleArcArchiveAfterSecs(local_state_);
    std::u16string label = kLittleArcArchiveChoices.front().label;
    for (const ArchiveChoice& choice : kLittleArcArchiveChoices) {
      if (choice.secs == secs) {
        label = choice.label;
        break;
      }
    }
    little_arc_archive_btn_->SetText(label);
    little_arc_archive_btn_->SetAccessibleName(u"Archive Little Arcs after: " +
                                               label);
    little_arc_archive_btn_->SetEnabled(enabled);
    InvalidateLayout();
  }

  void ToggleHotkey() {
    if (local_state_) {
      local_state_->SetBoolean(kLittleArcHotkeyPref,
                               !IsLittleArcHotkeyEnabled(local_state_));
      UpdateControls();
    }
  }

  void ToggleModifierClick() {
    if (local_state_) {
      local_state_->SetBoolean(kLittleArcModifierClickPref,
                               !IsLittleArcModifierClickEnabled(local_state_));
      UpdateControls();
    }
  }

  void ToggleLittleArcLinks() {
    if (local_state_) {
      SetLittleArcLinksEnabled(local_state_,
                               !IsLittleArcLinksEnabled(local_state_));
      UpdateControls();
    }
  }

  void TogglePeekShiftClick() {
    if (local_state_) {
      local_state_->SetBoolean(kPeekShiftClickPref,
                               !IsPeekShiftClickEnabled(local_state_));
      UpdateControls();
    }
  }

  void TogglePeek() {
    if (local_state_) {
      local_state_->SetBoolean(kPeekEnabledPref, !IsPeekEnabled(local_state_));
      UpdateControls();
    }
  }

  void OpenArchiveMenu() {
    if (!GetWidget() || (runner_ && runner_->IsRunning())) {
      return;
    }
    runner_.reset();
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    for (size_t i = 0; i < kLittleArcArchiveChoices.size(); ++i) {
      model_->AddRadioItem(static_cast<int>(i),
                           kLittleArcArchiveChoices[i].label, 0);
    }
    runner_ = std::make_unique<views::MenuRunner>(
        model_.get(), views::MenuRunner::CONTEXT_MENU);
    runner_->RunMenuAt(
        GetWidget(), nullptr,
        gfx::Rect(little_arc_archive_btn_->GetBoundsInScreen().bottom_left() +
                      gfx::Vector2d(-6, 10),
                  gfx::Size()),
        views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone);
  }

  const raw_ptr<PrefService> local_state_;
  base::RepeatingClosure open_atc_;
  PrefChangeRegistrar registrar_;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> content_ = nullptr;
  raw_ptr<views::Label> little_arc_intro_ = nullptr;
  raw_ptr<LinksCard> little_arc_card_ = nullptr;
  raw_ptr<Switch> hotkey_switch_ = nullptr;
  raw_ptr<Switch> modifier_click_switch_ = nullptr;
  raw_ptr<Switch> little_arc_links_switch_ = nullptr;
  raw_ptr<PillButton> little_arc_archive_btn_ = nullptr;
  raw_ptr<views::Label> peek_intro_ = nullptr;
  raw_ptr<LinksCard> peek_card_ = nullptr;
  raw_ptr<Switch> peek_shift_switch_ = nullptr;
  raw_ptr<Switch> peek_switch_ = nullptr;
  raw_ptr<LinksCard> atc_card_ = nullptr;
  std::unique_ptr<ui::SimpleMenuModel> model_;
  std::unique_ptr<views::MenuRunner> runner_;
};

BEGIN_METADATA(LinksPage)
END_METADATA

// One Profile in the Profiles page's list: its icon, its name and how many
// Spaces use it.
class ProfileListRow : public views::Button {
  METADATA_HEADER(ProfileListRow, views::Button)

 public:
  ProfileListRow(PressedCallback callback,
                 const SettingsWindow::ProfileRow& row,
                 bool selected)
      : views::Button(std::move(callback)), selected_(selected) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal,
        gfx::Insets::VH(0, kListRowPad), kListRowGap));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    auto* icon = AddChildView(std::make_unique<views::ImageView>(row.icon));
    icon->SetImageSize(gfx::Size(kListIconSize, kListIconSize));
    icon->SetPreferredSize(gfx::Size(kListIconSize, kListIconSize));
    auto* name =
        AddLabel(this, row.name, 13, gfx::Font::Weight::NORMAL, kButtonText);
    name->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    name->SetElideBehavior(gfx::ELIDE_TAIL);
    layout->SetFlexForView(name, 1);
    const std::u16string used = SpacesCount(row.in_use ? row.spaces.size() : 0);
    AddLabel(this, used, 12, gfx::Font::Weight::NORMAL, kTabText);
    SetAccessibleName(row.name + u", " + used);
    GetViewAccessibility().SetRole(ax::mojom::Role::kListBoxOption);
    GetViewAccessibility().SetIsSelected(selected);
  }

  static std::u16string SpacesCount(size_t spaces) {
    if (!spaces) {
      return u"Not used";
    }
    return base::NumberToString16(spaces) +
           (spaces == 1 ? u" Space" : u" Spaces");
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(
        views::Button::CalculatePreferredSize(available_size).width(),
        kListRowHeight);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    if (selected_) {
      PaintPanel(canvas, GetLocalBounds(), kListRowRadius,
                 UseGlass() ? kListSelectedGlassFill : kListSelectedFill,
                 std::nullopt);
    }
  }

 private:
  const bool selected_;
};

BEGIN_METADATA(ProfileListRow)
END_METADATA

// A rounded card that draws 1 DIP horizontal hairlines between equal rows.
class DividedPanel : public Panel {
  METADATA_HEADER(DividedPanel, Panel)

 public:
  explicit DividedPanel(int rows, int row_height)
      : Panel(kCardFill,
              kCardStroke,
              kCardRadius,
              kCardGlassFill,
              kCardGlassStroke),
        rows_(rows),
        row_height_(row_height) {}

  void OnPaintBackground(gfx::Canvas* canvas) override {
    Panel::OnPaintBackground(canvas);
    for (int i = 1; i < rows_; ++i) {
      canvas->FillRect(
          gfx::Rect(kBannerPad, i * row_height_, width() - 2 * kBannerPad, 1),
          kCardStroke);
    }
  }

 private:
  const int rows_;
  const int row_height_;
};

BEGIN_METADATA(DividedPanel)
END_METADATA

// One row in "Your Data and Settings": colored icon tile, label, and right
// arrow that opens a Chromium settings subpage in the selected Profile.
class DataLinkRow : public views::Button {
  METADATA_HEADER(DataLinkRow, views::Button)

 public:
  DataLinkRow(const gfx::VectorIcon& icon,
              SkColor tile,
              std::u16string label,
              PressedCallback callback)
      : views::Button(std::move(callback)), tile_(tile) {
    icon_ = gfx::CreateVectorIcon(icon, kTileIcon, SK_ColorWHITE);
    arrow_ = gfx::CreateVectorIcon(kArrowRightIcon, 14, kAccent);
    label_ = AddLabel(this, label, 13, gfx::Font::Weight::NORMAL, kButtonText);
    label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    SetAccessibleName(label);
  }

  void Layout(PassKey) override {
    const int x = kGroupPad + kTileSize + kGroupGap;
    const int text_w = std::max(0, width() - x - kGroupPad - 18);
    const int h = label_->GetPreferredSize().height();
    label_->SetBounds(x, (height() - h) / 2, text_w, h);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    if (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED) {
      canvas->FillRect(
          GetLocalBounds(),
          SkColorSetA(SK_ColorWHITE,
                      GetState() == STATE_PRESSED ? 0x14 : 0x0A));
    }
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const gfx::Rect tile(kGroupPad, (height() - kTileSize) / 2, kTileSize,
                         kTileSize);
    PaintPanel(canvas, tile, kTileRadius, tile_, std::nullopt);
    canvas->DrawImageInt(icon_, tile.x() + (kTileSize - icon_.width()) / 2,
                         tile.y() + (kTileSize - icon_.height()) / 2);
    canvas->DrawImageInt(arrow_, width() - kGroupPad - arrow_.width(),
                         (height() - arrow_.height()) / 2);
  }

 private:
  const SkColor tile_;
  gfx::ImageSkia icon_;
  gfx::ImageSkia arrow_;
  raw_ptr<views::Label> label_ = nullptr;
};

BEGIN_METADATA(DataLinkRow)
END_METADATA

class DataLinkGroup : public Panel {
  METADATA_HEADER(DataLinkGroup, Panel)

 public:
  DataLinkGroup()
      : Panel(kCardFill,
              kCardStroke,
              kCardRadius,
              kCardGlassFill,
              kCardGlassStroke) {}

  DataLinkRow* AddRow(std::unique_ptr<DataLinkRow> row) {
    rows_.push_back(AddChildView(std::move(row)));
    return rows_.back();
  }

  int GroupHeight() const {
    return static_cast<int>(rows_.size()) * kDataLinkRowHeight;
  }

  void Layout(PassKey) override {
    int y = 0;
    for (DataLinkRow* row : rows_) {
      row->SetBounds(0, y, width(), kDataLinkRowHeight);
      y += kDataLinkRowHeight;
    }
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    Panel::OnPaintBackground(canvas);
    for (size_t i = 0; i + 1 < rows_.size(); ++i) {
      canvas->FillRect(gfx::Rect(kGroupPad, rows_[i]->bounds().bottom(),
                                 width() - 2 * kGroupPad, 1),
                       kCardStroke);
    }
  }

 private:
  std::vector<raw_ptr<DataLinkRow>> rows_;
};

BEGIN_METADATA(DataLinkGroup)
END_METADATA

// Profiles: Arc's tab. Left panel lists Profiles with Space counts and a
// footer (+, -, edit). Right column shows per-Profile Search controls,
// Archive/Download settings, and "Your Data and Settings" deep links.
class ProfilesPage : public views::View,
                     public ui::SimpleMenuModel::Delegate,
                     public views::TextfieldController {
  METADATA_HEADER(ProfilesPage, views::View)

 public:
  ProfilesPage(Profile* owner_profile, SettingsWindow::Profiles profiles)
      : owner_profile_(owner_profile), profiles_(std::move(profiles)) {
    const std::u16string body =
        u"Profiles keep your data separate across Spaces, including history, "
        u"logins, cookies, and extensions. You can use any Profile across one "
        u"or more Spaces. ";
    const std::u16string learn = u"Learn more.";
    intro_ = AddChildView(std::make_unique<views::StyledLabel>());
    intro_->SetText(body + learn);
    intro_->SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT);
    intro_->SetAutoColorReadabilityEnabled(false);
    intro_->SetSubpixelRenderingEnabled(false);
    views::StyledLabel::RangeStyleInfo body_style;
    body_style.override_color = kCardText;
    intro_->AddStyleRange(gfx::Range(0, body.size()), body_style);
    views::StyledLabel::RangeStyleInfo link_style =
        views::StyledLabel::RangeStyleInfo::CreateForLink(base::BindRepeating(
            &ProfilesPage::OpenLearnMore, base::Unretained(this)));
    link_style.override_color = kAccent;
    intro_->AddStyleRange(gfx::Range(body.size(), body.size() + learn.size()),
                          link_style);

    list_panel_ = AddChildView(std::make_unique<Panel>(
        kCardFill, kCardStroke, kCardRadius, kCardGlassFill, kCardGlassStroke));
    list_title_ = AddLabel(list_panel_, u"Your Profiles", 12,
                           gfx::Font::Weight::MEDIUM, kTabText);
    list_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rows_ = list_panel_->AddChildView(std::make_unique<views::View>());
    rows_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 2));
    rows_->GetViewAccessibility().SetRole(ax::mojom::Role::kListBox);
    rows_->GetViewAccessibility().SetName(u"Your Profiles");

    // Inline editor drawer inside list_panel_ (toggled by edit button or +).
    edit_drawer_ = list_panel_->AddChildView(std::make_unique<views::View>());
    name_title_ =
        AddLabel(edit_drawer_, u"Name", 11, gfx::Font::Weight::MEDIUM, kTabText);
    name_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    name_ = edit_drawer_->AddChildView(std::make_unique<views::Textfield>());
    name_->set_controller(this);
    name_->SetBackgroundColor(
        UseGlass() ? SkColorSetA(SK_ColorBLACK, 0x38) : kWindowFill);
    name_->SetColor(kButtonText);
    name_->SetFontList(Font(13, gfx::Font::Weight::NORMAL));
    name_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 6)));
    name_->GetViewAccessibility().SetName(u"Profile name");
    icon_ = edit_drawer_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::OpenIconMenu,
                            base::Unretained(this)),
        u"Icon…", controls::Kind::kSecondary));
    icon_->GetViewAccessibility().SetRole(ax::mojom::Role::kPopUpButton);
    icon_->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);
    icon_image_ =
        icon_->AddChildViewAt(std::make_unique<views::ImageView>(), 0);
    icon_image_->SetImageSize(gfx::Size(kListIconSize, kListIconSize));
    edit_done_ = edit_drawer_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::FinishEdit, base::Unretained(this)),
        u"Done", controls::Kind::kPrimary));
    spaces_ = AddLabel(edit_drawer_, u"", 11, gfx::Font::Weight::NORMAL,
                       kTabText);
    spaces_->SetMultiLine(true);
    spaces_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    // Status / delete confirmation area inside list_panel_ above the footer.
    status_ = AddLabel(list_panel_, u"", 11, gfx::Font::Weight::NORMAL,
                       kCardText);
    status_->SetMultiLine(true);
    status_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    status_->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
    cancel_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::CancelRemove,
                            base::Unretained(this)),
        u"Cancel", controls::Kind::kSecondary));
    confirm_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::Remove, base::Unretained(this)),
        u"Delete", controls::Kind::kDanger));

    add_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::Create, base::Unretained(this)), u"",
        controls::Kind::kQuiet, &kPlusIcon));
    add_->SetAccessibleName(u"New Profile");
    add_->SetTooltipText(u"New Profile");
    remove_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::AskRemove, base::Unretained(this)),
        u"", controls::Kind::kQuiet, &kMinusIcon));
    remove_->SetAccessibleName(u"Delete Profile");
    remove_->SetTooltipText(u"Delete Profile");
    edit_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::ToggleEdit, base::Unretained(this)),
        u"", controls::Kind::kQuiet, &kPencilIcon));
    edit_->SetAccessibleName(u"Rename Profile");
    edit_->SetTooltipText(u"Rename Profile or change icon");

    // Right card 1: Search.
    search_card_ = AddChildView(
        std::make_unique<DividedPanel>(3, kProfileCardRowHeight));
    search_engine_title_ = AddLabel(search_card_, u"Search engine", 13,
                                    gfx::Font::Weight::NORMAL, kButtonText);
    search_engine_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    search_engine_ = search_card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::OpenSearchEngineMenu,
                            base::Unretained(this)),
        u"Loading…", controls::Kind::kSecondary));
    search_engine_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon,
                                       search_engine_->color(), 12)));
    search_engine_->GetViewAccessibility().SetRole(
        ax::mojom::Role::kPopUpButton);
    search_engine_->GetViewAccessibility().SetHasPopup(
        ax::mojom::HasPopup::kMenu);

    manage_search_title_ = AddLabel(search_card_, u"Manage search", 13,
                                    gfx::Font::Weight::NORMAL, kButtonText);
    manage_search_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    manage_search_ = search_card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::OpenLink, base::Unretained(this),
                            ProfileSettingsLink::kSearchEngines),
        u"Search Settings…", controls::Kind::kSecondary));

    suggestions_title_ =
        AddLabel(search_card_, u"Include search engine suggestions", 13,
                 gfx::Font::Weight::NORMAL, kButtonText);
    suggestions_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    suggestions_switch_ = search_card_->AddChildView(std::make_unique<Switch>(
        base::BindRepeating(&ProfilesPage::ToggleSuggestions,
                            base::Unretained(this)),
        u"Include search engine suggestions", /*dark=*/true));

    // Right card 2: Archive tabs after + Download location.
    archive_card_ = AddChildView(
        std::make_unique<DividedPanel>(2, kProfileCardRowHeight));
    archive_title_ = AddLabel(archive_card_, u"Archive tabs after", 13,
                              gfx::Font::Weight::NORMAL, kButtonText);
    archive_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    archive_info_ = archive_card_->AddChildView(
        std::make_unique<views::ImageView>(
            ui::ImageModel::FromVectorIcon(kInfoIcon, kTabText, 13)));
    archive_info_->SetTooltipText(
        u"Unpinned tabs you haven’t viewed for this long move to "
        u"Archived Tabs.");
    archive_ = archive_card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::OpenArchiveMenu,
                            base::Unretained(this)),
        u"Loading…", controls::Kind::kSecondary));
    archive_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon, archive_->color(),
                                       12)));
    archive_->GetViewAccessibility().SetRole(ax::mojom::Role::kPopUpButton);
    archive_->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);

    download_title_ = AddLabel(archive_card_, u"Download location", 13,
                               gfx::Font::Weight::NORMAL, kButtonText);
    download_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    download_ = archive_card_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ProfilesPage::OpenDownloadMenu,
                            base::Unretained(this)),
        u"Downloads", controls::Kind::kSecondary));
    download_->AddChildViewAt(
        std::make_unique<views::ImageView>(
            ui::ImageModel::FromVectorIcon(kFolderIcon, kFolderBlue, 14)),
        0);
    download_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon, download_->color(),
                                       12)));
    download_->GetViewAccessibility().SetRole(ax::mojom::Role::kPopUpButton);
    download_->GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kMenu);

    // Right section 3: Your Data and Settings.
    data_title_ = AddLabel(this, u"Your Data and Settings", 12,
                           gfx::Font::Weight::MEDIUM, kTabText);
    data_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    data_group_ = AddChildView(std::make_unique<DataLinkGroup>());
    data_group_->AddRow(std::make_unique<DataLinkRow>(
        kLockIcon, kTileBlue, u"Privacy and Security",
        base::BindRepeating(&ProfilesPage::OpenLink, base::Unretained(this),
                            ProfileSettingsLink::kPrivacy)));
    data_group_->AddRow(std::make_unique<DataLinkRow>(
        kKeyIcon, kTileGreen, u"Passwords",
        base::BindRepeating(&ProfilesPage::OpenLink, base::Unretained(this),
                            ProfileSettingsLink::kPasswords)));
    data_group_->AddRow(std::make_unique<DataLinkRow>(
        kCreditCardIcon, kTileYellow, u"Credit Cards",
        base::BindRepeating(&ProfilesPage::OpenLink, base::Unretained(this),
                            ProfileSettingsLink::kCreditCards)));
    data_group_->AddRow(std::make_unique<DataLinkRow>(
        kBellIcon, kTileOrange, u"Notifications",
        base::BindRepeating(&ProfilesPage::OpenLink, base::Unretained(this),
                            ProfileSettingsLink::kNotifications)));
    data_group_->AddRow(std::make_unique<DataLinkRow>(
        kTrashIcon, kTileRed, u"Clear Browsing Data",
        base::BindRepeating(&ProfilesPage::OpenLink, base::Unretained(this),
                            ProfileSettingsLink::kClearBrowsingData)));

    Refresh();
#if BUILDFLAG(MYARC_TEST_HOOKS)
    ScheduleTestSteps();
#endif
  }

  // Answers an open "Delete Profile?" with Cancel. False when none is open.
  bool CancelConfirm() {
    if (!confirming_) {
      return false;
    }
    CancelRemove();
    return true;
  }

  void Refresh() {
    rows_data_ = ListedProfiles(profiles_);
    if (std::ranges::none_of(rows_data_, [this](const auto& row) {
          return row.id == selected_;
        })) {
      selected_.clear();
      for (const auto& row : rows_data_) {
        if (selected_.empty() || row.current) {
          selected_ = row.id;
        }
      }
    }
    rows_->RemoveAllChildViews();
    for (const auto& row : rows_data_) {
      // Selecting rebuilds the rows, so it runs after the press unwinds.
      rows_->AddChildView(std::make_unique<ProfileListRow>(
          base::BindRepeating(
              [](base::WeakPtr<ProfilesPage> page, std::string id) {
                base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                    FROM_HERE, base::BindOnce(&ProfilesPage::Select,
                                              std::move(page), std::move(id)));
              },
              weak_factory_.GetWeakPtr(), row.id),
          row, row.id == selected_));
    }

    const SettingsWindow::ProfileRow* row = Selected();
    const bool has_row = row != nullptr;
    search_card_->SetVisible(has_row);
    archive_card_->SetVisible(has_row);
    data_title_->SetVisible(has_row);
    data_group_->SetVisible(has_row);
    // Enabled for the last Profile too: pressing it says why that one stays.
    remove_->SetEnabled(has_row);
    edit_->SetEnabled(has_row);
    edit_drawer_->SetVisible(has_row && editing_);

    if (row) {
      if (!name_->HasFocus() || named_ != row->id) {
        name_->SetText(row->name);
        named_ = row->id;
      }
      icon_image_->SetImage(row->icon);
      icon_->SetAccessibleName(u"Change icon of " + row->name);
      std::u16string used;
      for (const std::u16string& space : row->spaces) {
        used += (used.empty() ? u"" : u", ") + space;
      }
      spaces_->SetText(!row->in_use || used.empty()
                           ? u"Not used by any Space yet."
                           : u"Used by: " + used);

      if (!FindLoadedProfileById(row->id) && loading_id_ != row->id) {
        loading_id_ = row->id;
        EnsureProfileLoadedById(
            row->id, base::BindOnce(&ProfilesPage::OnProfileLoaded,
                                    weak_factory_.GetWeakPtr(), row->id));
      }

      // Search card.
      search_state_ = GetProfileSearchState(
          row->id, base::BindOnce(&ProfilesPage::OnSearchEnginesLoaded,
                                  weak_factory_.GetWeakPtr(), row->id));
      std::u16string engine_text = u"Loading…";
      if (search_state_.profile_loaded && search_state_.service_loaded) {
        engine_text = u"Unavailable";
        for (const SearchEngineOption& opt : search_state_.engines) {
          if (opt.is_default) {
            engine_text = opt.name;
            break;
          }
        }
      }
      search_engine_->SetText(engine_text);
      search_engine_->SetAccessibleName(u"Search engine: " + engine_text);
      search_engine_->SetEnabled(search_state_.profile_loaded &&
                                 search_state_.service_loaded &&
                                 search_state_.editable &&
                                 !search_state_.engines.empty());
      suggestions_switch_->SetOn(search_state_.suggestions);
      suggestions_switch_->SetEnabled(search_state_.profile_loaded);
      manage_search_->SetEnabled(true);

      // Archive timer.
      secs_ = profiles_.get_archive.Run(row->id);
      std::u16string archive_text =
          loading_id_ == row->id ? u"Loading…" : u"Unavailable";
      for (const ArchiveChoice& choice : kArchiveChoices) {
        if (choice.secs == secs_) {
          archive_text = choice.label;
        }
      }
      archive_->SetText(archive_text);
      archive_->SetAccessibleName(u"Archive tabs after: " + archive_text);
      archive_->SetEnabled(secs_ != 0);

      // Download location.
      download_state_ = GetProfileDownloadState(row->id);
      std::u16string download_text = u"Loading…";
      std::u16string download_tip;
      if (download_state_.profile_loaded) {
        if (download_state_.prompt_for_download) {
          download_text = u"Ask where to save";
          download_tip = u"Ask where to save each file before downloading";
        } else {
          const base::FilePath& dir = download_state_.path.empty()
                                          ? download_state_.default_path
                                          : download_state_.path;
          download_text = dir.BaseName().LossyDisplayName();
          if (download_text.empty()) {
            download_text = u"Downloads";
          }
          download_tip = dir.LossyDisplayName();
        }
      }
      download_->SetText(download_text);
      download_->SetAccessibleName(u"Download location: " + download_text);
      download_->SetTooltipText(download_tip);
      download_->SetEnabled(download_state_.profile_loaded &&
                            !download_state_.managed);
    } else {
      secs_ = 0;
      search_state_ = {};
      download_state_ = {};
    }

    if (!confirming_) {
      cancel_->SetVisible(false);
      confirm_->SetVisible(false);
    }
    status_->SetVisible(!status_->GetText().empty());
    InvalidateLayout();
    SchedulePaint();
  }

  void Layout(PassKey) override {
    const int content = width() - 2 * kSideMargin;
    intro_->SizeToFit(content);
    intro_->SetPosition(gfx::Point(kSideMargin, kContentTop));

    const int top = intro_->bounds().bottom() + 14;
    const int bottom = height() - 24;
    list_panel_->SetBounds(kSideMargin, top, kListWidth, bottom - top);
    list_title_->SetBounds(kListRowPad, 8, kListWidth - 2 * kListRowPad, 20);

    const int footer = kButtonHeight + 12;
    const int footer_y = list_panel_->height() - footer;
    add_->SetBounds(8, footer_y + 6, kButtonHeight + 4, kButtonHeight);
    remove_->SetBounds(add_->bounds().right() + 4, add_->y(), kButtonHeight + 4,
                       kButtonHeight);
    edit_->SetBounds(remove_->bounds().right() + 4, add_->y(),
                     kButtonHeight + 4, kButtonHeight);

    int rows_bottom = footer_y - 6;
    if (confirming_ || !status_->GetText().empty()) {
      const int inner_w = kListWidth - 2 * kListRowPad;
      int box_h = 0;
      if (confirming_) {
        box_h += kButtonHeight + 8;
      }
      status_->SetMaximumWidth(inner_w);
      const int sh = status_->GetHeightForWidth(inner_w);
      box_h += sh + 6;
      const int box_top = rows_bottom - box_h;
      status_->SetBounds(kListRowPad, box_top, inner_w, sh);
      if (confirming_) {
        const int cy = status_->bounds().bottom() + 6;
        const int cw = confirm_->GetPreferredSize().width();
        const int xw = cancel_->GetPreferredSize().width();
        confirm_->SetBounds(kListWidth - kListRowPad - cw, cy, cw,
                            kButtonHeight);
        cancel_->SetBounds(confirm_->x() - 6 - xw, cy, xw, kButtonHeight);
      }
      rows_bottom = box_top - 6;
    }

    if (editing_) {
      const int inner_w = kListWidth - 2 * kListRowPad;
      spaces_->SetMaximumWidth(inner_w);
      const int spaces_h = spaces_->GetHeightForWidth(inner_w);
      const int drawer_h = 16 + 4 + (kButtonHeight + 4) + 8 + kButtonHeight +
                           8 + spaces_h + 6;
      const int drawer_y = rows_bottom - drawer_h;
      edit_drawer_->SetBounds(0, drawer_y, kListWidth, drawer_h);
      name_title_->SetBounds(kListRowPad, 0, inner_w, 16);
      name_->SetBounds(kListRowPad, 20, inner_w, kButtonHeight + 4);
      const int btn_y = name_->bounds().bottom() + 8;
      const int done_w = edit_done_->GetPreferredSize().width();
      edit_done_->SetBounds(kListWidth - kListRowPad - done_w, btn_y, done_w,
                            kButtonHeight);
      const int icon_w =
          std::min(icon_->GetPreferredSize().width(),
                   edit_done_->x() - kListRowPad - 6);
      icon_->SetBounds(kListRowPad, btn_y, icon_w, kButtonHeight);
      spaces_->SetBounds(kListRowPad, icon_->bounds().bottom() + 8, inner_w,
                         spaces_h);
      rows_bottom = drawer_y - 6;
    }

    rows_->SetBounds(6, 34, kListWidth - 12, std::max(0, rows_bottom - 34));

    // Right column: three Arc-style cards.
    const int x = list_panel_->bounds().right() + 14;
    const int w = width() - kSideMargin - x;
    const auto row_y = [](int row, int h) {
      return row * kProfileCardRowHeight + (kProfileCardRowHeight - h) / 2;
    };

    int y = top;
    search_card_->SetBounds(x, y, w, 3 * kProfileCardRowHeight);
    const int se_w = std::min(190, search_engine_->GetPreferredSize().width());
    search_engine_->SetBounds(w - kBannerPad - se_w, row_y(0, kButtonHeight),
                              se_w, kButtonHeight);
    search_engine_title_->SetBounds(kBannerPad, row_y(0, 20),
                                    search_engine_->x() - kBannerPad - 8, 20);

    const int ms_w = manage_search_->GetPreferredSize().width();
    manage_search_->SetBounds(w - kBannerPad - ms_w, row_y(1, kButtonHeight),
                              ms_w, kButtonHeight);
    manage_search_title_->SetBounds(kBannerPad, row_y(1, 20),
                                    manage_search_->x() - kBannerPad - 8, 20);

    const gfx::Size sw_sz = suggestions_switch_->GetPreferredSize();
    suggestions_switch_->SetBounds(w - kBannerPad - sw_sz.width(),
                                   row_y(2, sw_sz.height()), sw_sz.width(),
                                   sw_sz.height());
    suggestions_title_->SetBounds(kBannerPad, row_y(2, 20),
                                  suggestions_switch_->x() - kBannerPad - 8,
                                  20);

    y = search_card_->bounds().bottom() + 10;
    archive_card_->SetBounds(x, y, w, 2 * kProfileCardRowHeight);
    const int ar_w = std::min(196, archive_->GetPreferredSize().width());
    archive_->SetBounds(w - kBannerPad - ar_w, row_y(0, kButtonHeight), ar_w,
                        kButtonHeight);
    const int at_w = archive_title_->GetPreferredSize().width();
    archive_title_->SetBounds(kBannerPad, row_y(0, 20), at_w, 20);
    archive_info_->SetBounds(archive_title_->bounds().right() + 5,
                             row_y(0, 13), 13, 13);

    const int dl_w = std::min(190, download_->GetPreferredSize().width());
    download_->SetBounds(w - kBannerPad - dl_w, row_y(1, kButtonHeight), dl_w,
                         kButtonHeight);
    download_title_->SetBounds(kBannerPad, row_y(1, 20),
                               download_->x() - kBannerPad - 8, 20);

    y = archive_card_->bounds().bottom() + 12;
    data_title_->SetBounds(x + 2, y, w, 16);
    y += 22;
    data_group_->SetBounds(x, y, w, data_group_->GroupHeight());
  }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override {
    if (command_id >= kDownloadChooseCommand) {
      if (command_id == kDownloadPromptCommand) {
        return download_state_.prompt_for_download;
      }
      if (command_id == kDownloadDefaultCommand) {
        return !download_state_.prompt_for_download &&
               download_state_.path == download_state_.default_path;
      }
      return false;
    }
    if (command_id >= kSearchEngineCommand) {
      const size_t idx =
          static_cast<size_t>(command_id - kSearchEngineCommand);
      return idx < search_state_.engines.size() &&
             search_state_.engines[idx].is_default;
    }
    if (command_id >= kArchiveCommand) {
      return kArchiveChoices[command_id - kArchiveCommand].secs == secs_;
    }
    return false;
  }

  void ExecuteCommand(int command_id, int event_flags) override {
    const SettingsWindow::ProfileRow* row = Selected();
    if (!row) {
      return;
    }
    if (command_id == kDownloadChooseCommand) {
      gfx::NativeWindow parent =
          GetWidget() ? GetWidget()->GetNativeWindow() : gfx::NativeWindow();
      PickProfileDownloadFolder(
          row->id, parent,
          base::BindOnce(&ProfilesPage::Refresh, weak_factory_.GetWeakPtr()));
      return;
    }
    if (command_id == kDownloadDefaultCommand) {
      SetProfileDownloadPath(row->id, download_state_.default_path,
                             /*prompt_for_download=*/false);
      Refresh();
      return;
    }
    if (command_id == kDownloadPromptCommand) {
      SetProfileDownloadPath(row->id, base::FilePath(),
                             /*prompt_for_download=*/true);
      Refresh();
      return;
    }
    if (command_id >= kSearchEngineCommand) {
      const size_t idx =
          static_cast<size_t>(command_id - kSearchEngineCommand);
      if (idx < search_state_.engines.size()) {
        SetProfileDefaultSearchEngine(row->id, search_state_.engines[idx].id);
        Refresh();
      }
      return;
    }
    if (command_id >= kArchiveCommand) {
      profiles_.set_archive.Run(
          row->id, kArchiveChoices[command_id - kArchiveCommand].secs);
      Refresh();
      return;
    }
    Show(profiles_.set_icon.Run(row->id, static_cast<size_t>(command_id)));
  }

  // views::TextfieldController:
  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override {
    if (key_event.type() != ui::EventType::kKeyPressed) {
      return false;
    }
    if (key_event.key_code() == ui::VKEY_RETURN) {
      FinishEdit();
      return true;
    }
    if (key_event.key_code() == ui::VKEY_ESCAPE) {
      if (const SettingsWindow::ProfileRow* row = Selected()) {
        name_->SetText(row->name);
      }
      editing_ = false;
      Refresh();
      return true;
    }
    return false;
  }

 private:
  static constexpr int kArchiveCommand = 1000;
  static constexpr int kSearchEngineCommand = 2000;
  static constexpr int kDownloadChooseCommand = 3000;
  static constexpr int kDownloadDefaultCommand = 3001;
  static constexpr int kDownloadPromptCommand = 3002;

  const SettingsWindow::ProfileRow* Selected() const {
    for (const auto& row : rows_data_) {
      if (row.id == selected_) {
        return &row;
      }
    }
    return nullptr;
  }

  // By value: Refresh replaces the rows `id` may come from.
  void Select(std::string id) {
    CommitName();
    selected_ = std::move(id);
    confirming_ = false;
    editing_ = false;
    status_->SetText(u"");
    Refresh();
  }

  void OnProfileLoaded(std::string id, bool loaded) {
    if (loading_id_ == id) {
      loading_id_.clear();
    }
    if (id == selected_) {
      Refresh();
    }
  }

  void OnSearchEnginesLoaded(std::string id) {
    if (id == selected_) {
      Refresh();
    }
  }

  // Shows `error`, or refreshes the page once an action is done.
  void Show(const std::u16string& error) {
    confirming_ = false;
    status_->SetText(error);
    status_->SetEnabledColor(error.empty() ? kCardText : kErrorText);
    Refresh();
  }

  void ToggleEdit() {
    if (!Selected()) {
      return;
    }
    if (editing_) {
      FinishEdit();
      return;
    }
    confirming_ = false;
    status_->SetText(u"");
    editing_ = true;
    Refresh();
    name_->RequestFocus();
    name_->SelectAll(false);
  }

  void FinishEdit() {
    CommitName();
    editing_ = false;
    Refresh();
  }

  void CommitName() {
    const SettingsWindow::ProfileRow* row = Selected();
    if (!row || name_->GetText() == row->name) {
      return;
    }
    Show(profiles_.rename.Run(row->id, std::u16string(name_->GetText())));
  }

  void Create() {
    if (creating_) {
      return;
    }
    // "Profile 2", or the next number no Profile uses.
    std::u16string name;
    for (size_t n = rows_data_.size() + 1;; ++n) {
      name = u"Profile " + base::NumberToString16(n);
      if (std::ranges::none_of(rows_data_, [&name](const auto& row) {
            return row.name == name;
          })) {
        break;
      }
    }
    creating_ = true;
    add_->SetEnabled(false);
    status_->SetText(u"Creating " + name + u"…");
    profiles_.create.Run(
        name, base::BindOnce(&ProfilesPage::Created, weak_factory_.GetWeakPtr(),
                             name));
  }

  void Created(const std::u16string& name, const std::u16string& error) {
    creating_ = false;
    add_->SetEnabled(true);
    if (error.empty()) {
      for (const auto& row : ListedProfiles(profiles_)) {
        if (row.name == name) {
          selected_ = row.id;
        }
      }
      editing_ = true;
    }
    Show(error);
    if (error.empty()) {
      name_->RequestFocus();
      name_->SelectAll(false);
    }
  }

  void AskRemove() {
    const SettingsWindow::ProfileRow* row = Selected();
    if (!row) {
      return;
    }
    editing_ = false;
    // The refusals Delete gives, before asking, each with its way out. No
    // Profile is special: the default one goes by the same rules.
    // Delete Space goes by the listed Spaces. `in_use` is stricter: it is false
    // for a loaded Profile whose only Space is empty.
    const bool others_have_spaces =
        std::ranges::any_of(rows_data_, [row](const auto& other) {
          return other.id != row->id && !other.spaces.empty();
        });
    std::u16string refusal;
    if (rows_data_.size() < 2) {
      refusal =
          u"myArc needs at least one Profile. Add another with + before "
          u"deleting this one.";
    } else if (row->in_use && !others_have_spaces) {
      // Delete Space is off for the only Space left anywhere.
      refusal = row->name +
                u" has your only Spaces, and myArc keeps at least one. Create "
                u"a Space in another Profile first, then delete the ones in " +
                row->name + u".";
    } else if (row->in_use) {
      refusal = row->name + u" still has " +
                ProfileListRow::SpacesCount(row->spaces.size()) +
                u". Choose Delete Space in each one’s menu, then delete the "
                u"Profile here.";
    } else if (ProfileHasOpenWindows(row->id)) {
      // Showing another Profile's Space only hides this Profile's window.
      refusal = row->name +
                u" is still open, maybe hidden behind another Profile’s "
                u"Space. Open a new window in another Profile, close the older "
                u"windows, then delete it from Settings there.";
    }
    if (!refusal.empty()) {
      Show(refusal);
      return;
    }
    confirming_ = true;
    status_->SetEnabledColor(kCardText);
    status_->SetText(u"Delete " + row->name +
                     u"? Its history, logins, cookies and extensions are "
#if BUILDFLAG(IS_MAC)
                     u"removed from this Mac.");
#else
                     u"removed from this computer.");
#endif
    status_->SetVisible(true);
    cancel_->SetVisible(true);
    confirm_->SetVisible(true);
    edit_drawer_->SetVisible(false);
    InvalidateLayout();
  }

  void CancelRemove() { Show(u""); }

  void Remove() {
    const SettingsWindow::ProfileRow* row = Selected();
    if (!row || !confirming_) {
      return;
    }
    const std::string id = row->id;
    Show(profiles_.remove.Run(id));
  }

  void ToggleSuggestions() {
    const SettingsWindow::ProfileRow* row = Selected();
    if (!row || !search_state_.profile_loaded) {
      return;
    }
    SetProfileSearchSuggestions(row->id, !search_state_.suggestions);
    Refresh();
  }

  void OpenLink(ProfileSettingsLink link) {
    const SettingsWindow::ProfileRow* row = Selected();
    if (!row) {
      return;
    }
    OpenProfileSettingsLink(row->id, link);
  }

  void OpenLearnMore() { OpenProfilesLearnMore(owner_profile_); }

  void OpenIconMenu() {
    if (!GetWidget() || (runner_ && runner_->IsRunning()) || !Selected()) {
      return;
    }
    runner_.reset();
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    const auto icons = profiles_.icons.Run();
    for (size_t i = 0; i < icons.size(); ++i) {
      model_->AddItemWithIcon(static_cast<int>(i), icons[i].second,
                              icons[i].first);
    }
    RunMenu(icon_);
  }

  void OpenSearchEngineMenu() {
    if (!GetWidget() || (runner_ && runner_->IsRunning()) ||
        !search_state_.profile_loaded || !search_state_.service_loaded ||
        !search_state_.editable || search_state_.engines.empty()) {
      return;
    }
    runner_.reset();
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    for (size_t i = 0; i < search_state_.engines.size(); ++i) {
      model_->AddRadioItem(kSearchEngineCommand + static_cast<int>(i),
                           search_state_.engines[i].name, /*group_id=*/0);
    }
    RunMenu(search_engine_);
  }

  void OpenArchiveMenu() {
    if (!GetWidget() || (runner_ && runner_->IsRunning())) {
      return;
    }
    // Another window may have changed the timer, or the workspace finished
    // loading, since the page last looked.
    Refresh();
    if (!secs_) {
      return;
    }
    runner_.reset();
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    for (size_t i = 0; i < kArchiveChoices.size(); ++i) {
      model_->AddRadioItem(kArchiveCommand + static_cast<int>(i),
                           kArchiveChoices[i].label, /*group_id=*/0);
    }
    RunMenu(archive_);
  }

  void OpenDownloadMenu() {
    if (!GetWidget() || (runner_ && runner_->IsRunning()) ||
        !download_state_.profile_loaded || download_state_.managed) {
      return;
    }
    runner_.reset();
    model_ = std::make_unique<ui::SimpleMenuModel>(this);
    std::u16string default_name =
        download_state_.default_path.BaseName().LossyDisplayName();
    if (default_name.empty()) {
      default_name = u"Downloads";
    }
    model_->AddRadioItem(kDownloadDefaultCommand,
                         default_name + u" (default)", /*group_id=*/0);
    model_->AddRadioItem(kDownloadPromptCommand, u"Ask where to save",
                         /*group_id=*/0);
    model_->AddSeparator(ui::NORMAL_SEPARATOR);
    model_->AddItem(kDownloadChooseCommand, u"Choose Folder…");
    RunMenu(download_);
  }

  void RunMenu(views::View* anchor) {
    // CONTEXT_MENU gets the native, translucent macOS menu. macOS opens it
    // about 6 DIP right of and 8 DIP above the point it gets, so the point
    // sits that far from the anchor's bottom-left corner.
    runner_ = std::make_unique<views::MenuRunner>(
        model_.get(), views::MenuRunner::CONTEXT_MENU);
    runner_->RunMenuAt(
        GetWidget(), nullptr,
        gfx::Rect(anchor->GetBoundsInScreen().bottom_left() +
                      gfx::Vector2d(-6, 10),
                  gfx::Size()),
        views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kNone);
  }

#if BUILDFLAG(MYARC_TEST_HOOKS)
  // --myarc-test-settings-profiles=<step>[,<step>…] runs one step every two
  // seconds and logs the page after each: "select:<n>" selects the nth
  // Profile, "create" presses +, "rename:<name>" types a name and Return,
  // "icon:<n>" picks the nth icon, "delete" presses - and "confirm" presses
  // Delete Profile. For background captures.
  void ScheduleTestSteps() {
    const std::string steps =
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            "myarc-test-settings-profiles");
    int delay = 0;
    for (const std::string& step : base::SplitString(
             steps, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
      delay += 2;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&ProfilesPage::RunTestStep, weak_factory_.GetWeakPtr(),
                         step),
          base::Seconds(delay));
    }
  }

  void RunTestStep(const std::string& step) {
    const auto [verb, value] = [&step] {
      const size_t colon = step.find(':');
      return std::pair(step.substr(0, colon), colon == std::string::npos
                                                  ? std::string()
                                                  : step.substr(colon + 1));
    }();
    size_t index = 0;
    if (verb == "select" && base::StringToSizeT(value, &index) &&
        index < rows_data_.size()) {
      Select(rows_data_[index].id);
    } else if (verb == "create") {
      Create();
    } else if (verb == "rename") {
      name_->SetText(base::UTF8ToUTF16(value));
      CommitName();
    } else if (verb == "icon" && base::StringToSizeT(value, &index)) {
      ExecuteCommand(static_cast<int>(index), 0);
    } else if (verb == "delete") {
      AskRemove();
    } else if (verb == "confirm") {
      Remove();
    }
    std::string rows;
    for (const auto& row : rows_data_) {
      rows += " [" + row.id + " \"" + base::UTF16ToUTF8(row.name) + "\" " +
              base::NumberToString(row.spaces.size()) + " spaces" +
              (row.in_use ? "" : " unused") +
              (row.id == selected_ ? " selected" : "") + "]";
    }
    LOG(WARNING) << "Test settings profiles: " << step << " ->" << rows
                 << " status=\"" << base::UTF16ToUTF8(status_->GetText())
                 << "\"";
  }
#endif  // BUILDFLAG(MYARC_TEST_HOOKS)

  const raw_ptr<Profile> owner_profile_;
  SettingsWindow::Profiles profiles_;
  std::vector<SettingsWindow::ProfileRow> rows_data_;
  std::string selected_;
  std::string loading_id_;
  // The Profile whose name the field shows.
  std::string named_;
  uint64_t secs_ = 0;
  ProfileSearchState search_state_;
  ProfileDownloadState download_state_;
  bool editing_ = false;
  bool confirming_ = false;
  bool creating_ = false;
  raw_ptr<views::StyledLabel> intro_ = nullptr;
  raw_ptr<Panel> list_panel_ = nullptr;
  raw_ptr<views::Label> list_title_ = nullptr;
  raw_ptr<views::View> rows_ = nullptr;
  raw_ptr<views::View> edit_drawer_ = nullptr;
  raw_ptr<views::Label> name_title_ = nullptr;
  raw_ptr<views::Textfield> name_ = nullptr;
  raw_ptr<PillButton> icon_ = nullptr;
  raw_ptr<views::ImageView> icon_image_ = nullptr;
  raw_ptr<PillButton> edit_done_ = nullptr;
  raw_ptr<views::Label> spaces_ = nullptr;
  raw_ptr<views::Label> status_ = nullptr;
  raw_ptr<PillButton> cancel_ = nullptr;
  raw_ptr<PillButton> confirm_ = nullptr;
  raw_ptr<PillButton> add_ = nullptr;
  raw_ptr<PillButton> remove_ = nullptr;
  raw_ptr<PillButton> edit_ = nullptr;
  raw_ptr<DividedPanel> search_card_ = nullptr;
  raw_ptr<views::Label> search_engine_title_ = nullptr;
  raw_ptr<PillButton> search_engine_ = nullptr;
  raw_ptr<views::Label> manage_search_title_ = nullptr;
  raw_ptr<PillButton> manage_search_ = nullptr;
  raw_ptr<views::Label> suggestions_title_ = nullptr;
  raw_ptr<Switch> suggestions_switch_ = nullptr;
  raw_ptr<DividedPanel> archive_card_ = nullptr;
  raw_ptr<views::Label> archive_title_ = nullptr;
  raw_ptr<views::ImageView> archive_info_ = nullptr;
  raw_ptr<PillButton> archive_ = nullptr;
  raw_ptr<views::Label> download_title_ = nullptr;
  raw_ptr<PillButton> download_ = nullptr;
  raw_ptr<views::Label> data_title_ = nullptr;
  raw_ptr<DataLinkGroup> data_group_ = nullptr;
  std::unique_ptr<ui::SimpleMenuModel> model_;
  std::unique_ptr<views::MenuRunner> runner_;
  base::WeakPtrFactory<ProfilesPage> weak_factory_{this};
};

BEGIN_METADATA(ProfilesPage)
END_METADATA

// Arc's light rounded keycap pill ("⌃⇧=", "⌘W", "---"), or blue-ringed when
// actively recording a new keystroke.
class ShortcutKeycapButton : public views::Button {
  METADATA_HEADER(ShortcutKeycapButton, views::Button)

 public:
  ShortcutKeycapButton(PressedCallback callback, int height, int min_width)
      : views::Button(std::move(callback)),
        height_(height),
        min_width_(min_width) {
    label_ = AddLabel(this, u"---", 12, gfx::Font::Weight::SEMIBOLD,
                      SkColorSetRGB(0x1E, 0x1E, 0x20));
    label_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 6.f);
  }

  void SetDisplay(const std::u16string& text, bool recording) {
    recording_ = recording;
    label_->SetText(recording ? u"Press keys\u2026" : text);
    label_->SetEnabledColor(recording ? kAccent
                                      : SkColorSetRGB(0x1E, 0x1E, 0x20));
    SetAccessibleName(recording ? u"Press new shortcut, Escape to cancel"
                                : text);
    PreferredSizeChanged();
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int text_w = label_->GetPreferredSize().width();
    return gfx::Size(std::max(min_width_, text_w + 18), height_);
  }

  void Layout(PassKey) override { label_->SetBoundsRect(GetLocalBounds()); }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const SkColor fill = recording_ ? SkColorSetRGB(0xE6, 0xF2, 0xFF)
                                    : SkColorSetRGB(0xF4, 0xF4, 0xF6);
    const std::optional<SkColor> stroke =
        recording_ ? std::optional<SkColor>(kAccent)
                   : std::optional<SkColor>(SkColorSetA(SK_ColorBLACK, 0x18));
    PaintPanel(canvas, GetLocalBounds(), 6.f, fill, stroke);
    if (recording_) {
      gfx::Rect inner = GetLocalBounds();
      inner.Inset(1);
      PaintPanel(canvas, inner, 5.f, SK_ColorTRANSPARENT, kAccent);
    }
  }

 private:
  const int height_;
  const int min_width_;
  bool recording_ = false;
  raw_ptr<views::Label> label_ = nullptr;
};

BEGIN_METADATA(ShortcutKeycapButton)
END_METADATA

// Sculpted mechanical keycap painter modeled on real tapered PBT/ABS keycaps:
// neutral silver-gray chamfered bevels (no garish blue), crisp outer rim,
// subtle inner face gradient, and muted recessed empty slots when unbound.
void PaintSculptedKeycap(gfx::Canvas* canvas,
                         const gfx::Rect& cap,
                         bool hovered,
                         bool recording,
                         bool empty_slot) {
  constexpr float kOuterRadius = 9.f;
  constexpr float kFaceRadius = 6.f;
  constexpr int kSideInset = 5;
  constexpr int kTopInset = 3;
  constexpr int kBottomInset = 7;

  const SkColor rim_stroke = recording
                                 ? kAccent
                                 : empty_slot ? SkColorSetRGB(0x4E, 0x53, 0x5E)
                                              : SkColorSetRGB(0x5E, 0x62, 0x6B);
  const SkColor shell_top =
      empty_slot ? SkColorSetRGB(0x36, 0x3A, 0x44)
      : recording ? SkColorSetRGB(0xDC, 0xEC, 0xFF)
      : hovered   ? SkColorSetRGB(0xFA, 0xFA, 0xFC)
                  : SkColorSetRGB(0xF0, 0xF1, 0xF4);
  const SkColor shell_bottom =
      empty_slot ? SkColorSetRGB(0x28, 0x2B, 0x33)
      : recording ? SkColorSetRGB(0xB4, 0xD2, 0xF8)
      : hovered   ? SkColorSetRGB(0xC6, 0xCA, 0xD2)
                  : SkColorSetRGB(0xB8, 0xBC, 0xC5);
  const SkColor face_top =
      empty_slot ? SkColorSetRGB(0x40, 0x45, 0x50)
      : recording ? SkColorSetRGB(0xEC, 0xF5, 0xFF)
      : hovered   ? SkColorSetRGB(0xF8, 0xF9, 0xFB)
                  : SkColorSetRGB(0xEE, 0xF0, 0xF3);
  const SkColor face_bottom =
      empty_slot ? SkColorSetRGB(0x39, 0x3E, 0x48)
      : recording ? SkColorSetRGB(0xDF, 0xEE, 0xFF)
      : hovered   ? SkColorSetRGB(0xEC, 0xEE, 0xF3)
                  : SkColorSetRGB(0xE2, 0xE5, 0xEA);
  const SkColor face_highlight =
      empty_slot ? SkColorSetA(SK_ColorWHITE, 0x1A)
                 : SkColorSetA(SK_ColorWHITE, 0xB8);

  // Outer sculpted shell with vertical chamfer gradient (light top, shaded skirt).
  {
    const SkPoint pts[2] = {
        SkPoint::Make(cap.x(), cap.y()),
        SkPoint::Make(cap.x(), cap.bottom()),
    };
    const SkColor4f colors[2] = {SkColor4f::FromColor(shell_top),
                                 SkColor4f::FromColor(shell_bottom)};
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        pts, colors, nullptr, 2, SkTileMode::kClamp));
    canvas->DrawRoundRect(gfx::RectF(cap), kOuterRadius, flags);
  }

  // Subtle side bevel shading (left & right angled walls).
  {
    const SkPoint pts[2] = {
        SkPoint::Make(cap.x(), cap.y()),
        SkPoint::Make(cap.right(), cap.y()),
    };
    const SkColor edge =
        empty_slot ? SkColorSetA(SK_ColorBLACK, 0x22)
                   : SkColorSetA(SK_ColorBLACK, 0x12);
    const SkColor4f colors[3] = {SkColor4f::FromColor(edge),
                                 SkColor4f::FromColor(SK_ColorTRANSPARENT),
                                 SkColor4f::FromColor(edge)};
    const SkScalar pos[3] = {0.f, 0.5f, 1.f};
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        pts, colors, pos, 3, SkTileMode::kClamp));
    canvas->DrawRoundRect(gfx::RectF(cap), kOuterRadius, flags);
  }

  // Crisp outer keycap outline.
  {
    cc::PaintFlags stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(cc::PaintFlags::kStroke_Style);
    stroke.setStrokeWidth(recording ? 1.75f : 1.25f);
    stroke.setColor(rim_stroke);
    gfx::RectF r(cap);
    r.Inset(0.75f);
    canvas->DrawRoundRect(r, kOuterRadius - 0.5f, stroke);
  }

  // Recessed top keycap face with subtle gradient and crisp top-edge sheen.
  gfx::Rect face(cap.x() + kSideInset, cap.y() + kTopInset,
                 std::max(0, cap.width() - kSideInset * 2),
                 std::max(0, cap.height() - kTopInset - kBottomInset));
  if (!face.IsEmpty()) {
    const SkPoint pts[2] = {
        SkPoint::Make(face.x(), face.y()),
        SkPoint::Make(face.x(), face.bottom()),
    };
    const SkColor4f colors[2] = {SkColor4f::FromColor(face_top),
                                 SkColor4f::FromColor(face_bottom)};
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        pts, colors, nullptr, 2, SkTileMode::kClamp));
    canvas->DrawRoundRect(gfx::RectF(face), kFaceRadius, flags);

    cc::PaintFlags sheen;
    sheen.setAntiAlias(true);
    sheen.setStyle(cc::PaintFlags::kStroke_Style);
    sheen.setStrokeWidth(1.f);
    sheen.setColor(face_highlight);
    gfx::RectF fr(face);
    fr.Inset(0.5f);
    canvas->DrawRoundRect(fr, kFaceRadius - 0.5f, sheen);
  }
}

// Individual tactile sculpted keycap tiles for the selected shortcut in the
// detail pane, with proportional widths for wide keys (Shift, Cmd/Ctrl, Tab,
// Caps Lock, Enter, Space, Backspace).
class ShortcutDetailKeycapsButton : public views::Button {
  METADATA_HEADER(ShortcutDetailKeycapsButton, views::Button)

 public:
  explicit ShortcutDetailKeycapsButton(PressedCallback callback)
      : views::Button(std::move(callback)) {
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 10.f);
  }

  void SetDisplay(const std::vector<std::u16string>& parts,
                  const std::u16string& accessible_text,
                  bool recording) {
    recording_ = recording;
    unbound_ = !recording && parts.empty();
    parts_ = recording  ? std::vector<std::u16string>{u"Press keys\u2026"}
             : unbound_ ? std::vector<std::u16string>{u"", u""}
                        : parts;
    labels_.clear();
    RemoveAllChildViews();
    const SkColor text_color =
        recording_ ? kAccent : SkColorSetRGB(0x1E, 0x20, 0x24);
    for (const std::u16string& part : parts_) {
      const int size =
          recording_ ? 13 : (part.size() <= 1 ? 18 : (part.size() <= 3 ? 13 : 12));
      const gfx::Font::Weight weight =
          (!recording_ && part.size() <= 1) ? gfx::Font::Weight::BOLD
                                            : gfx::Font::Weight::SEMIBOLD;
      auto* label = AddLabel(this, part, size, weight, text_color);
      label->SetHorizontalAlignment(gfx::ALIGN_CENTER);
      labels_.push_back(label);
    }
    SetAccessibleName(recording_ ? u"Press new shortcut, Escape to cancel"
                                 : accessible_text);
    PreferredSizeChanged();
    InvalidateLayout();
    SchedulePaint();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    int total_w = 0;
    for (size_t i = 0; i < labels_.size(); ++i) {
      if (i > 0) {
        total_w += kCapGap;
      }
      total_w += BaseCapWidth(i);
    }
    return gfx::Size(std::max(kCapHeight, total_w), kCapHeight);
  }

  void Layout(PassKey) override {
    cap_rects_.clear();
    if (labels_.empty()) {
      return;
    }
    std::vector<int> widths;
    widths.reserve(labels_.size());
    int total_w = 0;
    for (size_t i = 0; i < labels_.size(); ++i) {
      const int w = BaseCapWidth(i);
      widths.push_back(w);
      total_w += w + (i > 0 ? kCapGap : 0);
    }
    const int avail = width();
    if (avail > 0 && total_w > avail) {
      const int gaps = kCapGap * static_cast<int>(labels_.size() - 1);
      const float scale =
          static_cast<float>(std::max(1, avail - gaps)) /
          static_cast<float>(std::max(1, total_w - gaps));
      for (int& w : widths) {
        w = std::max(32, static_cast<int>(std::floor(w * scale)));
      }
    }
    int x = 0;
    for (size_t i = 0; i < labels_.size(); ++i) {
      const int w = widths[i];
      const gfx::Rect cap(x, 0, w, kCapHeight);
      cap_rects_.push_back(cap);
      labels_[i]->SetBounds(x + kFaceInsetX, kFaceInsetTop,
                            std::max(0, w - kFaceInsetX * 2),
                            kCapHeight - kFaceInsetTop - kFaceInsetBottom);
      x += w + kCapGap;
    }
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const bool hovered = GetState() == STATE_HOVERED ||
                         GetState() == STATE_PRESSED;
    for (const gfx::Rect& cap : cap_rects_) {
      PaintSculptedKeycap(canvas, cap, hovered, recording_, unbound_);
    }
  }

  void StateChanged(ButtonState old_state) override {
    views::Button::StateChanged(old_state);
    SchedulePaint();
  }

 private:
  static constexpr int kCapHeight = 46;
  static constexpr int kCapMinWidth = 46;
  static constexpr int kRecordingMinWidth = 152;
  static constexpr int kCapGap = 7;
  static constexpr int kFaceInsetX = 5;
  static constexpr int kFaceInsetTop = 3;
  static constexpr int kFaceInsetBottom = 7;

  int BaseCapWidth(size_t i) const {
    if (recording_) {
      return kRecordingMinWidth;
    }
    if (unbound_) {
      return kCapMinWidth;
    }
    const std::u16string& p = parts_[i];
    int key_min = kCapMinWidth;
    if (p == u"\u21E7" || p == u"Shift") {
      key_min = 68;
    } else if (p == u"\u2318" || p == u"Cmd" || p == u"Command" ||
               p == u"Super" || p == u"Ctrl" || p == u"Control") {
      key_min = 58;
    } else if (p == u"\u21E5" || p == u"Tab" || p == u"\u21EA" ||
               p == u"Caps" || p == u"Caps Lock") {
      key_min = 64;
    } else if (p == u"\u21A9" || p == u"\u23CE" || p == u"Enter" ||
               p == u"Return" || p == u"\u232B" || p == u"Delete" ||
               p == u"Backspace") {
      key_min = 68;
    } else if (p == u"Space") {
      key_min = 84;
    } else if (p == u"\u2325" || p == u"Opt" || p == u"Option" ||
               p == u"Alt" || p == u"\u2303") {
      key_min = 50;
    }
    const int text_w = labels_[i]->GetPreferredSize().width();
    return std::max(key_min, text_w + kFaceInsetX * 2 + 16);
  }

  bool recording_ = false;
  bool unbound_ = false;
  std::vector<std::u16string> parts_;
  std::vector<raw_ptr<views::Label>> labels_;
  std::vector<gfx::Rect> cap_rects_;
};

BEGIN_METADATA(ShortcutDetailKeycapsButton)
END_METADATA

// Two blank sculpted keycap tiles in the Shortcuts idle (unselected) right pane.
class HeroKeycapsView : public views::View {
  METADATA_HEADER(HeroKeycapsView, views::View)

 public:
  HeroKeycapsView() = default;

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(118, 50);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintSculptedKeycap(canvas, gfx::Rect(0, 0, 58, 50), false, false, true);
    PaintSculptedKeycap(canvas, gfx::Rect(65, 0, 48, 50), false, false, true);
  }
};

BEGIN_METADATA(HeroKeycapsView)
END_METADATA

// One row in the Shortcuts list: action title, optional conflict badge, and
// clickable keycap pill.
class ShortcutRowView : public views::Button {
  METADATA_HEADER(ShortcutRowView, views::Button)

 public:
  ShortcutRowView(PressedCallback on_select,
                  PressedCallback on_record,
                  std::string action_id,
                  std::u16string title,
                  std::u16string keycap,
                  bool selected,
                  bool recording,
                  bool conflict)
      : views::Button(std::move(on_select)),
        action_id_(std::move(action_id)),
        selected_(selected) {
    title_ = AddLabel(this, title, 13, gfx::Font::Weight::NORMAL, kCardText);
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_->SetElideBehavior(gfx::ELIDE_TAIL);
    if (conflict) {
      conflict_ = AddChildView(std::make_unique<views::ImageView>(
          ui::ImageModel::FromVectorIcon(kAlertTriangleIcon,
                                         SkColorSetRGB(0xF5, 0xA6, 0x23), 15)));
    }
    keycap_ = AddChildView(std::make_unique<ShortcutKeycapButton>(
        std::move(on_record), 24, 62));
    keycap_->SetDisplay(keycap, recording);
    SetAccessibleName(title + u", " + keycap);
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
  }

  const std::string& action_id() const { return action_id_; }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int w = available_size.width().is_bounded()
                      ? available_size.width().value()
                      : 332;
    return gfx::Size(w, 40);
  }

  void Layout(PassKey) override {
    const int w = width();
    const int h = height();
    const gfx::Size pill = keycap_->GetPreferredSize();
    const int pill_x = std::max(0, w - 12 - pill.width());
    keycap_->SetBounds(pill_x, (h - pill.height()) / 2, pill.width(),
                       pill.height());
    int title_right = pill_x - 8;
    if (conflict_) {
      conflict_->SetBounds(pill_x - 22, (h - 15) / 2, 15, 15);
      title_right = pill_x - 28;
    }
    title_->SetBounds(14, 0, std::max(0, title_right - 14), h);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    if (selected_) {
      const bool glass = UseGlass();
      gfx::Rect r = GetLocalBounds();
      r.Inset(gfx::Insets::VH(2, 4));
      PaintPanel(canvas, r, kListRowRadius,
                 glass ? kListSelectedGlassFill : kListSelectedFill,
                 std::nullopt);
    }
    // Subtle hairline separator along the bottom edge.
    gfx::ScopedCanvas scoped(canvas);
    const float scale = canvas->UndoDeviceScaleFactor();
    cc::PaintFlags line;
    line.setColor(kAdvancedDivider);
    canvas->DrawRect(
        gfx::RectF(14 * scale, (height() - 1) * scale,
                   std::max(0, width() - 28) * scale, 1.f),
        line);
  }

 private:
  const std::string action_id_;
  const bool selected_;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::ImageView> conflict_ = nullptr;
  raw_ptr<ShortcutKeycapButton> keycap_ = nullptr;
};

BEGIN_METADATA(ShortcutRowView)
END_METADATA

// One option inside the "Prefer Websites | Prefer myArc" segmented control.
class PrioritySegmentButton : public views::Button {
  METADATA_HEADER(PrioritySegmentButton, views::Button)

 public:
  PrioritySegmentButton(PressedCallback callback, std::u16string text)
      : views::Button(std::move(callback)) {
    label_ = AddLabel(this, text, 11, gfx::Font::Weight::SEMIBOLD, kButtonText);
    label_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 5.f);
    GetViewAccessibility().SetRole(ax::mojom::Role::kRadioButton);
    SetAccessibleName(text);
    UpdateVisuals();
  }

  void SetSelected(bool selected) {
    if (selected_ == selected) {
      return;
    }
    selected_ = selected;
    GetViewAccessibility().SetCheckedState(
        selected_ ? ax::mojom::CheckedState::kTrue
                  : ax::mojom::CheckedState::kFalse);
    UpdateVisuals();
  }

  void StateChanged(ButtonState old_state) override {
    views::Button::StateChanged(old_state);
    UpdateVisuals();
  }

  void Layout(PassKey) override { label_->SetBoundsRect(GetLocalBounds()); }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    if (selected_) {
      const SkColor fill =
          GetEnabled() ? kAccent : SkColorSetA(kAccent, 0x70);
      PaintPanel(canvas, GetLocalBounds(), 5.f, fill, std::nullopt);
      return;
    }
    if (GetEnabled() && GetState() == STATE_HOVERED) {
      PaintPanel(canvas, GetLocalBounds(), 5.f,
                 SkColorSetA(SK_ColorWHITE, 0x10), std::nullopt);
    }
  }

 private:
  void UpdateVisuals() {
    if (!label_) {
      return;
    }
    if (!GetEnabled()) {
      label_->SetEnabledColor(selected_ ? SkColorSetA(SK_ColorWHITE, 0xCC)
                                        : kTabDisabled);
    } else {
      label_->SetEnabledColor(selected_ ? SK_ColorWHITE : kCardText);
    }
    SchedulePaint();
  }

  bool selected_ = false;
  raw_ptr<views::Label> label_ = nullptr;
};

BEGIN_METADATA(PrioritySegmentButton)
END_METADATA

// Arc's Shortcuts page: top essentials banner, searchable left list of all
// remappable commands, right detail/hero column, and Reset All Shortcuts.
class ShortcutsPage : public views::View, public views::TextfieldController {
  METADATA_HEADER(ShortcutsPage, views::View)

 public:
  ShortcutsPage(PrefService* local_state, base::RepeatingClosure open_help)
      : local_state_(local_state), open_help_(std::move(open_help)) {
    // Top banner pill: "Start with the basics [⌘ Learn the Essential Shortcuts]"
    banner_ = AddChildView(std::make_unique<Panel>(
        kBannerFill, std::nullopt, kBannerRadius, kBannerGlassFill,
        kBannerGlassStroke));
    banner_text_ = AddLabel(banner_, u"Start with the basics", 13,
                            gfx::Font::Weight::NORMAL, kBannerText);
    banner_button_ = banner_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ShortcutsPage::OpenHelp, base::Unretained(this)),
        u"Learn the Essential Shortcuts", controls::Kind::kSecondary,
        &kCommandKeyIcon));

    // Left panel: search box + scrollable list.
    list_panel_ = AddChildView(std::make_unique<Panel>(
        kCardFill, kCardStroke, 8.f, kCardGlassFill, kCardGlassStroke));
    search_icon_ = list_panel_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kSearchIcon, kAdvancedRowSubtitle, 14)));
    search_ = list_panel_->AddChildView(std::make_unique<views::Textfield>());
    search_->set_controller(this);
    search_->SetPlaceholderText(
        u"Type a feature name or shortcut (like \"Command\")");
    search_->SetBackgroundColor(SK_ColorTRANSPARENT);
    search_->SetColor(kButtonText);
    search_->SetFontList(Font(12, gfx::Font::Weight::NORMAL));
    search_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 4)));
    search_->GetViewAccessibility().SetName(u"Search shortcuts");

    scroll_ = list_panel_->AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    scroll_->ClipHeightTo(0, 1000);
    rows_container_ = scroll_->SetContents(std::make_unique<views::View>());
    rows_container_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));

    // Right column: idle hero state.
    hero_caps_ = AddChildView(std::make_unique<HeroKeycapsView>());
    hero_title_ = AddLabel(this, u"Custom Shortcuts", 14,
                           gfx::Font::Weight::BOLD, kAdvancedRowTitle);
    hero_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    hero_body_ = AddLabel(
        this,
        u"Change shortcuts for your favorite actions, or clear any you don't "
        u"use.",
        12, gfx::Font::Weight::NORMAL, kAdvancedRowSubtitle);
    hero_body_->SetMultiLine(true);
    hero_body_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    // Right column: selected shortcut detail state.
    detail_title_ = AddLabel(this, u"", 15, gfx::Font::Weight::BOLD,
                             kAdvancedRowTitle);
    detail_title_->SetMultiLine(true);
    detail_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    detail_status_ = AddLabel(this, u"", 12, gfx::Font::Weight::NORMAL,
                              kAdvancedRowSubtitle);
    detail_status_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    detail_keycap_ = AddChildView(std::make_unique<ShortcutDetailKeycapsButton>(
        base::BindRepeating(&ShortcutsPage::ToggleRecordSelected,
                            base::Unretained(this))));
    detail_hint_ = AddLabel(
        this, u"Click to record, Backspace to clear, Esc to cancel.", 11,
        gfx::Font::Weight::NORMAL, kAdvancedFootnote);
    detail_hint_->SetMultiLine(true);
    detail_hint_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    priority_label_ = AddLabel(this, u"When a website uses this shortcut", 12,
                               gfx::Font::Weight::MEDIUM, kAdvancedRowTitle);
    priority_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    priority_group_ = AddChildView(std::make_unique<Panel>(
        kCardFill, kCardStroke, 7.f, kCardGlassFill, kCardGlassStroke));
    prefer_website_ =
        priority_group_->AddChildView(std::make_unique<PrioritySegmentButton>(
            base::BindRepeating(&ShortcutsPage::SetSelectedPriority,
                                base::Unretained(this),
                                ShortcutPriority::kPreferWebsite),
            u"Prefer Websites"));
    prefer_browser_ =
        priority_group_->AddChildView(std::make_unique<PrioritySegmentButton>(
            base::BindRepeating(&ShortcutsPage::SetSelectedPriority,
                                base::Unretained(this),
                                ShortcutPriority::kPreferBrowser),
            u"Prefer myArc"));
    priority_note_ = AddLabel(this, u"", 11, gfx::Font::Weight::NORMAL,
                              kAdvancedFootnote);
    priority_note_->SetMultiLine(true);
    priority_note_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    conflict_panel_ = AddChildView(std::make_unique<Panel>(
        SkColorSetARGB(0x28, 0xF5, 0xA6, 0x23),
        SkColorSetARGB(0x66, 0xF5, 0xA6, 0x23), 8.f));
    conflict_text_ = AddLabel(conflict_panel_, u"", 11,
                              gfx::Font::Weight::NORMAL,
                              SkColorSetRGB(0xFF, 0xD2, 0x7D));
    conflict_text_->SetMultiLine(true);
    conflict_text_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    clear_conflict_ = conflict_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ShortcutsPage::ClearConflicts,
                            base::Unretained(this)),
        u"Clear conflict", controls::Kind::kSecondary));

    reset_one_ = AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ShortcutsPage::ResetSelected,
                            base::Unretained(this)),
        u"Reset to Default", controls::Kind::kSecondary));
    clear_one_ = AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ShortcutsPage::ClearSelected,
                            base::Unretained(this)),
        u"Clear", controls::Kind::kSecondary));

    reset_all_ = AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&ShortcutsPage::ResetAll, base::Unretained(this)),
        u"Reset All Shortcuts", controls::Kind::kSecondary));

    SetFocusBehavior(FocusBehavior::ALWAYS);
    Refresh();
  }

  bool IsRecording() const { return recording_; }

  void CancelRecording() {
    if (!recording_ && reserved_notice_.empty()) {
      return;
    }
    reserved_notice_.clear();
    SetRecording(false);
    Refresh();
  }

  void Refresh() {
    // Read Space names from Local State so "Go to Space N" shows real names.
    space_names_.clear();
    if (local_state_) {
      for (const IndexedSpace& s : ReadSpacesIndex(*local_state_)) {
        if (!s.name.empty()) {
          space_names_.push_back(base::UTF8ToUTF16(s.name));
        }
      }
    }
    RebuildList();
    UpdateDetail();
    reset_all_->SetEnabled(HasAnyShortcutOverrides(local_state_));
    InvalidateLayout();
  }

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    if (recording_ || !reserved_notice_.empty()) {
      reserved_notice_.clear();
      SetRecording(false);
    }
    RebuildList();
    UpdateDetail();
    InvalidateLayout();
  }

  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override {
    if (key_event.type() != ui::EventType::kKeyPressed || recording_) {
      return false;
    }
    const ui::KeyboardCode code = key_event.key_code();
    if (code == ui::VKEY_DOWN) {
      MoveSelection(1);
      return true;
    }
    if (code == ui::VKEY_UP) {
      MoveSelection(-1);
      return true;
    }
    if (code == ui::VKEY_RETURN && !selected_id_.empty()) {
      reserved_notice_.clear();
      SetRecording(true);
      Refresh();
      return true;
    }
    return false;
  }

  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override {
    return recording_;
  }

  bool OnKeyPressed(const ui::KeyEvent& event) override {
    const ui::KeyboardCode code = event.key_code();
    if (!recording_) {
      if (code == ui::VKEY_DOWN) {
        MoveSelection(1);
        return true;
      }
      if (code == ui::VKEY_UP) {
        MoveSelection(-1);
        return true;
      }
      if (code == ui::VKEY_RETURN && !selected_id_.empty()) {
        reserved_notice_.clear();
        SetRecording(true);
        Refresh();
        return true;
      }
      return false;
    }
    if (selected_id_.empty() || !local_state_) {
      return false;
    }
    if (code == ui::VKEY_ESCAPE) {
      CancelRecording();
      return true;
    }
    if (code == ui::VKEY_BACK || code == ui::VKEY_DELETE) {
      reserved_notice_.clear();
      SetShortcutOverride(*local_state_, selected_id_, std::nullopt);
      SetRecording(false);
      Refresh();
      return true;
    }
    ui::Accelerator accel(code, event.flags());
    if (!IsValidCustomAccelerator(accel)) {
      return true;  // Ignore bare modifier/character presses while recording.
    }
    if (auto reason = ReservedSystemShortcutReason(accel)) {
      reserved_notice_ = FormatShortcutKeycap(accel) +
                         u" is reserved by macOS (" + *reason +
                         u"). Choose another shortcut.";
      UpdateDetail();
      InvalidateLayout();
      return true;
    }
    reserved_notice_.clear();
    SetShortcutOverride(*local_state_, selected_id_, accel);
    SetRecording(false);
    Refresh();
    return true;
  }

  void Layout(PassKey) override {
    // Top banner centered under tabs.
    const gfx::Size btn_sz = banner_button_->GetPreferredSize();
    const gfx::Size txt_sz = banner_text_->GetPreferredSize();
    const int banner_w = std::min(
        width() - 2 * kSideMargin, txt_sz.width() + btn_sz.width() + 44);
    banner_->SetBounds((width() - banner_w) / 2, kContentTop, banner_w,
                       kBannerHeight);
    banner_text_->SetBounds(16, 0, txt_sz.width(), kBannerHeight);
    banner_button_->SetBounds(banner_w - btn_sz.width() - 8,
                              (kBannerHeight - btn_sz.height()) / 2,
                              btn_sz.width(), btn_sz.height());

    const int body_top = kContentTop + kBannerHeight + 22;
    const int body_h = std::max(0, height() - body_top - 22);
    const int list_w = 348;
    list_panel_->SetBounds(kSideMargin, body_top, list_w, body_h);

    // Search bar at top of list panel.
    const int search_h = 38;
    search_icon_->SetBounds(12, (search_h - 14) / 2, 14, 14);
    search_->SetBounds(30, 4, list_w - 40, search_h - 8);
    scroll_->SetBounds(1, search_h, list_w - 2, std::max(0, body_h - search_h - 1));
    rows_container_->SizeToPreferredSize();
    rows_container_->SetSize(
        gfx::Size(scroll_->width() - 2, rows_container_->height()));

    // Right column.
    const int rx = kSideMargin + list_w + 22;
    const int rw = std::max(0, width() - rx - kSideMargin);

    if (selected_id_.empty()) {
      hero_caps_->SetBounds(rx, body_top + 4, 118, 50);
      hero_title_->SetBounds(rx, body_top + 68, rw, 20);
      const int bh = hero_body_->GetHeightForWidth(rw);
      hero_body_->SetBounds(rx, body_top + 94, rw, bh);
    } else {
      int y = body_top + 4;
      const gfx::Size kc = detail_keycap_->GetPreferredSize();
      detail_keycap_->SetBounds(rx, y, std::min(rw, kc.width()), kc.height());
      y += kc.height() + 14;
      const int th = detail_title_->GetHeightForWidth(rw);
      detail_title_->SetBounds(rx, y, rw, th);
      y += th + 4;
      detail_status_->SetBounds(rx, y, rw, 18);
      y += 24;
      if (detail_hint_->GetVisible()) {
        const int hh = detail_hint_->GetHeightForWidth(rw);
        detail_hint_->SetBounds(rx, y, rw, hh);
        y += hh + 14;
      }
      if (priority_group_->GetVisible()) {
        const int plh = priority_label_->GetHeightForWidth(rw);
        priority_label_->SetBounds(rx, y, rw, plh);
        y += plh + 6;
        constexpr int kSegH = 30;
        priority_group_->SetBounds(rx, y, rw, kSegH);
        const int seg_w = std::max(0, (rw - 6) / 2);
        prefer_website_->SetBounds(2, 2, seg_w, kSegH - 4);
        prefer_browser_->SetBounds(4 + seg_w, 2, rw - 6 - seg_w, kSegH - 4);
        y += kSegH + 6;
        const int pnh = priority_note_->GetHeightForWidth(rw);
        priority_note_->SetBounds(rx, y, rw, pnh);
        y += pnh + 14;
      }
      if (conflict_panel_->GetVisible()) {
        const int cw = rw - 20;
        const int cth = conflict_text_->GetHeightForWidth(cw);
        int ch = cth + 20;
        conflict_text_->SetBounds(10, 10, cw, cth);
        if (clear_conflict_->GetVisible()) {
          const gfx::Size cb = clear_conflict_->GetPreferredSize();
          ch = cth + cb.height() + 26;
          clear_conflict_->SetBounds(10, cth + 16, cb.width(), cb.height());
        }
        conflict_panel_->SetBounds(rx, y, rw, ch);
        y += ch + 14;
      }
      int bx = rx;
      if (reset_one_->GetVisible()) {
        const gfx::Size rsz = reset_one_->GetPreferredSize();
        reset_one_->SetBounds(bx, y, rsz.width(), rsz.height());
        bx += rsz.width() + 8;
      }
      if (clear_one_->GetVisible()) {
        const gfx::Size csz = clear_one_->GetPreferredSize();
        clear_one_->SetBounds(bx, y, csz.width(), csz.height());
      }
    }

    const gfx::Size ra = reset_all_->GetPreferredSize();
    reset_all_->SetBounds(width() - kSideMargin - ra.width(),
                          body_top + body_h - ra.height(), ra.width(),
                          ra.height());
  }

 private:
  std::u16string DisplayLabelFor(const ShortcutSpec& spec) const {
    if (spec.space_slot >= 0) {
      if (spec.space_slot < 8 &&
          static_cast<size_t>(spec.space_slot) < space_names_.size()) {
        return u"Go to \u201c" + space_names_[spec.space_slot] + u"\u201d";
      }
      if (spec.space_slot == 8 && !space_names_.empty()) {
        return u"Go to \u201c" + space_names_.back() + u"\u201d";
      }
    }
    return spec.label;
  }

  void RebuildList() {
    rows_container_->RemoveAllChildViews();
    visible_ids_.clear();
    selected_row_view_ = nullptr;
    const std::u16string_view query = search_->GetText();

    std::vector<const ShortcutSpec*> custom_specs;
    std::vector<const ShortcutSpec*> default_specs;
    for (const auto& spec : ShortcutCatalog()) {
      const auto current = GetEffectiveShortcut(local_state_, spec.id);
      const std::u16string label = DisplayLabelFor(spec);
      if (!ShortcutMatchesQuery(spec, label, current, query)) {
        continue;
      }
      if (HasShortcutOverrideById(local_state_, spec.id)) {
        custom_specs.push_back(&spec);
      } else {
        default_specs.push_back(&spec);
      }
    }

    const auto add_header = [&](const std::u16string& text) {
      auto* hdr = AddLabel(rows_container_, text, 11,
                           gfx::Font::Weight::SEMIBOLD, kAdvancedSectionText);
      hdr->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      hdr->SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(10, 14, 4, 14)));
    };

    const auto add_rows = [&](const std::vector<const ShortcutSpec*>& list) {
      for (const ShortcutSpec* spec : list) {
        const auto current = GetEffectiveShortcut(local_state_, spec->id);
        const bool is_selected = (selected_id_ == spec->id);
        const bool is_recording = is_selected && recording_;
        const bool has_conflict =
            !FindConflictingShortcuts(local_state_, spec->id).empty();
        auto* row = rows_container_->AddChildView(std::make_unique<ShortcutRowView>(
            base::BindRepeating(&ShortcutsPage::SelectRow,
                                base::Unretained(this), std::string(spec->id),
                                /*start_recording=*/false),
            base::BindRepeating(&ShortcutsPage::SelectRow,
                                base::Unretained(this), std::string(spec->id),
                                /*start_recording=*/true),
            spec->id, DisplayLabelFor(*spec), FormatShortcutKeycap(current),
            is_selected, is_recording, has_conflict));
        visible_ids_.emplace_back(spec->id);
        if (is_selected) {
          selected_row_view_ = row;
        }
      }
    };

    if (!custom_specs.empty()) {
      add_header(u"Custom Shortcuts");
      add_rows(custom_specs);
    }
    add_header(u"Default Shortcuts");
    add_rows(default_specs);
  }

  void UpdateDetail() {
    const bool has_sel = !selected_id_.empty();
    hero_caps_->SetVisible(!has_sel);
    hero_title_->SetVisible(!has_sel);
    hero_body_->SetVisible(!has_sel);

    detail_title_->SetVisible(has_sel);
    detail_status_->SetVisible(has_sel);
    detail_keycap_->SetVisible(has_sel);
    detail_hint_->SetVisible(has_sel);
    priority_label_->SetVisible(false);
    priority_group_->SetVisible(false);
    priority_note_->SetVisible(false);
    conflict_panel_->SetVisible(false);
    reset_one_->SetVisible(false);
    clear_one_->SetVisible(false);
#if BUILDFLAG(IS_LINUX)
    reset_all_->SetVisible(true);
#endif

    if (!has_sel) {
      return;
    }
    const ShortcutSpec* spec = FindShortcutById(selected_id_);
    if (!spec) {
      return;
    }
    const auto current = GetEffectiveShortcut(local_state_, spec->id);
    const bool overridden = HasShortcutOverrideById(local_state_, spec->id);
    detail_title_->SetText(DisplayLabelFor(*spec));
    detail_status_->SetText(overridden ? u"Custom shortcut"
                                       : u"Default shortcut");
    detail_status_->SetEnabledColor(overridden ? kAccent
                                               : kAdvancedRowSubtitle);
    detail_keycap_->SetDisplay(FormatShortcutKeycapParts(current),
                               FormatShortcutKeycap(current), recording_);

    if (current.has_value()) {
      const ShortcutPriority priority =
          GetEffectiveShortcutPriority(local_state_, spec->id);
      const bool locked = IsShortcutPriorityLocked(spec->command_id);
      priority_label_->SetVisible(true);
      priority_group_->SetVisible(true);
      priority_note_->SetVisible(true);
      prefer_website_->SetEnabled(!locked);
      prefer_browser_->SetEnabled(!locked);
      prefer_website_->SetSelected(priority ==
                                   ShortcutPriority::kPreferWebsite);
      prefer_browser_->SetSelected(priority ==
                                   ShortcutPriority::kPreferBrowser);
      if (locked) {
        priority_note_->SetText(u"Always handled by myArc.");
      } else if (priority == ShortcutPriority::kPreferWebsite) {
        priority_note_->SetText(
            u"Press twice quickly to trigger myArc anyway.");
      } else {
        priority_note_->SetText(
            u"myArc handles this before the website sees it.");
      }
    }

    if (!reserved_notice_.empty()) {
      conflict_text_->SetText(reserved_notice_);
      clear_conflict_->SetVisible(false);
      conflict_panel_->SetVisible(true);
    } else {
      const auto conflicts = FindConflictingShortcuts(local_state_, spec->id);
      if (!conflicts.empty()) {
        std::u16string names;
        for (size_t i = 0; i < conflicts.size(); ++i) {
          if (i > 0) {
            names += u", ";
          }
          names += DisplayLabelFor(*conflicts[i]);
        }
        conflict_text_->SetText(u"Also used by " + names + u".");
        clear_conflict_->SetVisible(true);
        conflict_panel_->SetVisible(true);
      }
    }

    reset_one_->SetVisible(overridden);
    clear_one_->SetVisible(current.has_value());
#if BUILDFLAG(IS_LINUX)
    // The shorter window has no room for these beside a conflict.
    if (conflict_panel_->GetVisible()) {
      detail_hint_->SetVisible(false);
      reset_all_->SetVisible(false);
    }
#endif
  }

  void SetRecording(bool recording) {
    recording_ = recording;
    if (recording_) {
      RequestFocus();
      key_monitor_ = InstallShortcutKeyMonitor(
          GetWidget(), base::BindRepeating(&ShortcutsPage::OnKeyPressed,
                                           base::Unretained(this)));
    } else {
      key_monitor_ = base::ScopedClosureRunner();
    }
  }

  void MoveSelection(int delta) {
    if (visible_ids_.empty()) {
      return;
    }
    size_t next = delta > 0 ? 0 : visible_ids_.size() - 1;
    if (!selected_id_.empty()) {
      auto it = std::ranges::find(visible_ids_, selected_id_);
      if (it != visible_ids_.end()) {
        const ptrdiff_t cur = std::distance(visible_ids_.begin(), it);
        const ptrdiff_t target = std::clamp<ptrdiff_t>(
            cur + delta, 0, static_cast<ptrdiff_t>(visible_ids_.size()) - 1);
        next = static_cast<size_t>(target);
      }
    }
    selected_id_ = visible_ids_[next];
    reserved_notice_.clear();
    SetRecording(false);
    Refresh();
    if (selected_row_view_) {
      rows_container_->SizeToPreferredSize();
      rows_container_->SetSize(
          gfx::Size(scroll_->width() - 2, rows_container_->height()));
      selected_row_view_->ScrollViewToVisible();
    }
  }

  void SelectRow(std::string id, bool start_recording) {
    selected_id_ = std::move(id);
    reserved_notice_.clear();
    SetRecording(start_recording);
    if (!start_recording) {
      RequestFocus();
    }
    Refresh();
  }

  void ToggleRecordSelected() {
    if (selected_id_.empty()) {
      return;
    }
    reserved_notice_.clear();
    SetRecording(!recording_);
    Refresh();
  }

  void ResetSelected() {
    if (!local_state_ || selected_id_.empty()) {
      return;
    }
    reserved_notice_.clear();
    SetRecording(false);
    ResetShortcutOverride(*local_state_, selected_id_);
    Refresh();
  }

  void ClearSelected() {
    if (!local_state_ || selected_id_.empty()) {
      return;
    }
    reserved_notice_.clear();
    SetRecording(false);
    SetShortcutOverride(*local_state_, selected_id_, std::nullopt);
    Refresh();
  }

  void SetSelectedPriority(ShortcutPriority priority) {
    if (!local_state_ || selected_id_.empty()) {
      return;
    }
    reserved_notice_.clear();
    SetRecording(false);
    SetShortcutPriority(*local_state_, selected_id_, priority);
    Refresh();
  }

  void ClearConflicts() {
    if (!local_state_ || selected_id_.empty()) {
      return;
    }
    const auto conflicts = FindConflictingShortcuts(local_state_, selected_id_);
    for (const ShortcutSpec* other : conflicts) {
      SetShortcutOverride(*local_state_, other->id, std::nullopt);
    }
    Refresh();
  }

  void ResetAll() {
    if (!local_state_) {
      return;
    }
    reserved_notice_.clear();
    SetRecording(false);
    ResetAllShortcuts(*local_state_);
    Refresh();
  }

  void OpenHelp() {
    if (!OpenMyarcShortcutsHelp() && open_help_) {
      open_help_.Run();
    }
  }

  const raw_ptr<PrefService> local_state_;
  base::RepeatingClosure open_help_;
  std::vector<std::u16string> space_names_;
  std::vector<std::string> visible_ids_;
  raw_ptr<views::View> selected_row_view_ = nullptr;
  std::string selected_id_;
  std::u16string reserved_notice_;
  bool recording_ = false;
  base::ScopedClosureRunner key_monitor_;

  raw_ptr<Panel> banner_ = nullptr;
  raw_ptr<views::Label> banner_text_ = nullptr;
  raw_ptr<PillButton> banner_button_ = nullptr;

  raw_ptr<Panel> list_panel_ = nullptr;
  raw_ptr<views::ImageView> search_icon_ = nullptr;
  raw_ptr<views::Textfield> search_ = nullptr;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> rows_container_ = nullptr;

  raw_ptr<HeroKeycapsView> hero_caps_ = nullptr;
  raw_ptr<views::Label> hero_title_ = nullptr;
  raw_ptr<views::Label> hero_body_ = nullptr;

  raw_ptr<views::Label> detail_title_ = nullptr;
  raw_ptr<views::Label> detail_status_ = nullptr;
  raw_ptr<ShortcutDetailKeycapsButton> detail_keycap_ = nullptr;
  raw_ptr<views::Label> detail_hint_ = nullptr;
  raw_ptr<views::Label> priority_label_ = nullptr;
  raw_ptr<Panel> priority_group_ = nullptr;
  raw_ptr<PrioritySegmentButton> prefer_website_ = nullptr;
  raw_ptr<PrioritySegmentButton> prefer_browser_ = nullptr;
  raw_ptr<views::Label> priority_note_ = nullptr;
  raw_ptr<Panel> conflict_panel_ = nullptr;
  raw_ptr<views::Label> conflict_text_ = nullptr;
  raw_ptr<PillButton> clear_conflict_ = nullptr;
  raw_ptr<PillButton> reset_one_ = nullptr;
  raw_ptr<PillButton> clear_one_ = nullptr;
  raw_ptr<PillButton> reset_all_ = nullptr;
};

BEGIN_METADATA(ShortcutsPage)
END_METADATA

constexpr std::array<uint32_t, 10> kSiteSearchColors = {
    0xFF0000,  // Red (YouTube)
    0xFF9900,  // Orange (Amazon)
    0xFA243C,  // Pink-Red (Apple Music)
    0xFF4500,  // Orange-Red (Reddit)
    0x34A853,  // Green (Maps)
    0x1DB954,  // Emerald (Spotify)
    0x1D9BF0,  // Sky Blue
    0x4148D7,  // Indigo (Actions)
    0x6E40C9,  // Purple (GitHub)
    0x71767B,  // Slate (X / Wikipedia)
};

SkColor SiteSearchColor(uint32_t rgb) {
  return SkColorSetRGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

// Colored dot for a Site Search list row.
class ColorDot : public views::View {
  METADATA_HEADER(ColorDot, views::View)

 public:
  explicit ColorDot(SkColor color) : color_(color) {
    SetPreferredSize(gfx::Size(10, 10));
  }

  void OnPaint(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(color_);
    canvas->DrawCircle(gfx::PointF(width() / 2.f, height() / 2.f), 5.f, flags);
  }

 private:
  const SkColor color_;
};

BEGIN_METADATA(ColorDot)
END_METADATA

// Selectable color swatch in the Site Search detail card.
class ColorSwatchButton : public views::Button {
  METADATA_HEADER(ColorSwatchButton, views::Button)

 public:
  ColorSwatchButton(PressedCallback callback, uint32_t rgb, bool selected)
      : views::Button(std::move(callback)), rgb_(rgb), selected_(selected) {
    SetPreferredSize(gfx::Size(20, 20));
    SetAccessibleName(u"Pick color");
  }

  void SetSelected(bool selected) {
    if (selected_ == selected) {
      return;
    }
    selected_ = selected;
    SchedulePaint();
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const gfx::PointF center(width() / 2.f, height() / 2.f);
    cc::PaintFlags fill;
    fill.setAntiAlias(true);
    fill.setColor(SiteSearchColor(rgb_));
    canvas->DrawCircle(center, 7.f, fill);
    if (selected_) {
      cc::PaintFlags ring;
      ring.setAntiAlias(true);
      ring.setStyle(cc::PaintFlags::kStroke_Style);
      ring.setStrokeWidth(1.5f);
      ring.setColor(SK_ColorWHITE);
      canvas->DrawCircle(center, 9.f, ring);
    }
  }

 private:
  const uint32_t rgb_;
  bool selected_ = false;
};

BEGIN_METADATA(ColorSwatchButton)
END_METADATA

// One row in Settings > Search's shortcut list.
class SiteSearchListRow : public views::Button {
  METADATA_HEADER(SiteSearchListRow, views::Button)

 public:
  SiteSearchListRow(PressedCallback callback,
                    const SiteSearchEntry& entry,
                    bool selected)
      : views::Button(std::move(callback)), selected_(selected) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal,
        gfx::Insets::VH(0, kListRowPad), kListRowGap));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    AddChildView(std::make_unique<ColorDot>(SiteSearchColor(entry.color_rgb)));
    const std::u16string name_text = base::UTF8ToUTF16(entry.name);
    auto* name =
        AddLabel(this, name_text, 13, gfx::Font::Weight::NORMAL, kButtonText);
    name->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    name->SetElideBehavior(gfx::ELIDE_TAIL);
    layout->SetFlexForView(name, 1);
    const std::u16string shortcut_text = base::UTF8ToUTF16(entry.shortcut);
    AddLabel(this, shortcut_text, 12, gfx::Font::Weight::NORMAL, kTabText);
    SetAccessibleName(name_text + u", " + shortcut_text);
    GetViewAccessibility().SetRole(ax::mojom::Role::kListBoxOption);
    GetViewAccessibility().SetIsSelected(selected);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(
        views::Button::CalculatePreferredSize(available_size).width(),
        kListRowHeight);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    if (selected_) {
      PaintPanel(canvas, GetLocalBounds(), kListRowRadius,
                 UseGlass() ? kListSelectedGlassFill : kListSelectedFill,
                 std::nullopt);
    }
  }

 private:
  const bool selected_;
};

BEGIN_METADATA(SiteSearchListRow)
END_METADATA

// Search: default search engine plus Site Search shortcuts (stock nine and
// custom searches). Type a shortcut or site name in the command bar and press
// Tab to search that site directly with its colored chip and glow.
class SearchPage : public views::View,
                   public ui::SimpleMenuModel::Delegate,
                   public views::TextfieldController {
  METADATA_HEADER(SearchPage, views::View)

 public:
  SearchPage(PrefService* local_state,
             SettingsWindow::SearchEngines search_engines)
      : local_state_(local_state),
        search_engines_(std::move(search_engines)) {
    default_panel_ = AddChildView(std::make_unique<Panel>(
        kCardFill, kCardStroke, kCardRadius, kCardGlassFill, kCardGlassStroke));
    default_title_ = AddLabel(default_panel_, u"Default search engine", 13,
                              gfx::Font::Weight::NORMAL, kCardText);
    default_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    default_button_ = default_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&SearchPage::OpenEngineMenu,
                            base::Unretained(this)),
        u"Startpage", controls::Kind::kSecondary));
    default_button_->AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(kChevronsUpDownIcon,
                                       default_button_->color(), 12)));
    default_button_->GetViewAccessibility().SetRole(
        ax::mojom::Role::kPopUpButton);
    default_button_->GetViewAccessibility().SetHasPopup(
        ax::mojom::HasPopup::kMenu);

    intro_ = AddLabel(
        this,
        u"Type a shortcut or site name in the command bar and press Tab to "
        u"search that site directly.",
        13, gfx::Font::Weight::NORMAL, kCardText);
    intro_->SetMultiLine(true);
    intro_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    list_panel_ = AddChildView(std::make_unique<Panel>(
        kCardFill, kCardStroke, kCardRadius, kCardGlassFill, kCardGlassStroke));
    list_title_ = AddLabel(list_panel_, u"Site Search", 12,
                           gfx::Font::Weight::MEDIUM, kTabText);
    list_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    scroll_ = list_panel_->AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    auto rows = std::make_unique<views::View>();
    rows->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 2));
    rows_ = scroll_->SetContents(std::move(rows));

    add_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&SearchPage::StartNew, base::Unretained(this)), u"",
        controls::Kind::kQuiet, &kPlusIcon));
    add_->SetAccessibleName(u"Add Site Search");
    add_->SetTooltipText(u"Add Site Search");
    remove_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&SearchPage::RemoveSelected,
                            base::Unretained(this)),
        u"", controls::Kind::kQuiet, &kMinusIcon));
    remove_->SetAccessibleName(u"Remove Site Search");
    remove_->SetTooltipText(u"Remove Site Search");
    reset_ = list_panel_->AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&SearchPage::ResetDefaults, base::Unretained(this)),
        u"Reset", controls::Kind::kQuiet));
    reset_->SetTooltipText(u"Restore default Site Search shortcuts");

    detail_ = AddChildView(std::make_unique<Panel>(
        kCardFill, kCardStroke, kCardRadius, kCardGlassFill, kCardGlassStroke));
    const auto make_field = [this](const std::u16string& accessible_name,
                                   const std::u16string& placeholder) {
      auto* field = detail_->AddChildView(std::make_unique<views::Textfield>());
      field->set_controller(this);
      field->SetBackgroundColor(
          UseGlass() ? SkColorSetA(SK_ColorBLACK, 0x38) : kWindowFill);
      field->SetColor(kButtonText);
      field->SetFontList(Font(13, gfx::Font::Weight::NORMAL));
      field->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(0, 6)));
      field->SetPlaceholderText(placeholder);
      field->GetViewAccessibility().SetName(accessible_name);
      return field;
    };
    name_title_ =
        AddLabel(detail_, u"Name", 13, gfx::Font::Weight::NORMAL, kCardText);
    name_ = make_field(u"Site name", u"YouTube");
    shortcut_title_ = AddLabel(detail_, u"Shortcut", 13,
                               gfx::Font::Weight::NORMAL, kCardText);
    shortcut_ = make_field(u"Shortcut", u"yt");
    url_title_ =
        AddLabel(detail_, u"URL", 13, gfx::Font::Weight::NORMAL, kCardText);
    url_ = make_field(u"Search URL", u"https://example.com/search?q=%s");
    color_title_ =
        AddLabel(detail_, u"Color", 13, gfx::Font::Weight::NORMAL, kCardText);
    swatches_container_ =
        detail_->AddChildView(std::make_unique<views::View>());
    auto* swatch_layout = swatches_container_->SetLayoutManager(
        std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 6));
    swatch_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    for (uint32_t rgb : kSiteSearchColors) {
      swatches_.push_back(swatches_container_->AddChildView(
          std::make_unique<ColorSwatchButton>(
              base::BindRepeating(&SearchPage::PickColor,
                                  base::Unretained(this), rgb),
              rgb, false)));
    }

    hint_ = AddLabel(this, u"Use %s where the search query goes.", 12,
                     gfx::Font::Weight::NORMAL, kTabText);
    hint_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    status_ = AddLabel(this, u"", 12, gfx::Font::Weight::NORMAL, kCardText);
    status_->SetMultiLine(true);
    status_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    status_->GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);

    save_ = AddChildView(std::make_unique<PillButton>(
        base::BindRepeating(&SearchPage::Save, base::Unretained(this)), u"Save",
        controls::Kind::kPrimary));

    if (local_state_) {
      registrar_.Init(local_state_);
      const auto reload = base::BindRepeating(&SearchPage::ReloadIfChanged,
                                              base::Unretained(this));
      registrar_.Add(kSiteSearchEntriesPref, reload);
      registrar_.Add(kSiteSearchCustomizedPref, reload);
    }
    Refresh();
  }

  void Refresh() {
    engines_ = search_engines_.list
                   ? search_engines_.list.Run()
                   : std::vector<SettingsWindow::SearchEngineChoice>();
    std::u16string current_engine = u"Startpage";
    for (const auto& engine : engines_) {
      if (engine.is_default) {
        current_engine = engine.name;
        break;
      }
    }
    default_button_->SetText(current_engine);
    default_button_->SetEnabled(!engines_.empty() &&
                                !!search_engines_.set_default);

    entries_ = GetSiteSearchEntries(local_state_);
    if (!adding_ &&
        (selected_ < 0 || selected_ >= static_cast<int>(entries_.size()))) {
      selected_ = entries_.empty() ? -1 : 0;
    }
    RebuildRows();
    PopulateFields();
  }

  void RebuildRows() {
    rows_->RemoveAllChildViews();
    for (size_t i = 0; i < entries_.size(); ++i) {
      const bool sel = !adding_ && static_cast<int>(i) == selected_;
      rows_->AddChildView(std::make_unique<SiteSearchListRow>(
          base::BindRepeating(&SearchPage::SelectIndex, base::Unretained(this),
                              static_cast<int>(i)),
          entries_[i], sel));
    }
    rows_->SizeToPreferredSize();
    remove_->SetEnabled(!adding_ && selected_ >= 0 &&
                        selected_ < static_cast<int>(entries_.size()));
    InvalidateLayout();
    SchedulePaint();
  }

  void Layout(PassKey) override {
    const int content = width() - 2 * kSideMargin;
    default_panel_->SetBounds(kSideMargin, kContentTop, content, kRowHeight);
    const int engine_w = default_button_->GetPreferredSize().width();
    default_button_->SetBounds(content - kBannerPad - engine_w,
                               (kRowHeight - kButtonHeight) / 2, engine_w,
                               kButtonHeight);
    default_title_->SetBounds(
        kBannerPad, (kRowHeight - 20) / 2,
        std::max(0, default_button_->x() - kBannerPad - 12), 20);

    const int intro_top = default_panel_->bounds().bottom() + 14;
    intro_->SetMaximumWidth(content);
    intro_->SetBounds(kSideMargin, intro_top, content,
                      intro_->GetHeightForWidth(content));
    const int top = intro_->bounds().bottom() + 14;
    const int bottom = height() - kSideMargin;
    list_panel_->SetBounds(kSideMargin, top, kListWidth, bottom - top);
    list_title_->SetBounds(kListRowPad, 8, kListWidth - 2 * kListRowPad, 20);
    const int footer = kButtonHeight + 12;
    scroll_->SetBounds(6, 34, kListWidth - 12,
                       list_panel_->height() - 34 - footer);
    rows_->SetBounds(0, 0, scroll_->width(),
                     std::max(scroll_->height(),
                              rows_->GetPreferredSize().height()));
    add_->SetBounds(8, list_panel_->height() - footer + 6, kButtonHeight + 6,
                    kButtonHeight);
    remove_->SetBounds(add_->bounds().right() + 4, add_->y(), kButtonHeight + 6,
                       kButtonHeight);
    const int reset_w = reset_->GetPreferredSize().width();
    reset_->SetBounds(list_panel_->width() - 8 - reset_w, add_->y(), reset_w,
                      kButtonHeight);

    const int x = list_panel_->bounds().right() + 14;
    const int w = width() - kSideMargin - x;
    detail_->SetBounds(x, top, w, 4 * kRowHeight);
    const int label_w = 72;
    const int field_x = kBannerPad + label_w;
    const int field_w = w - field_x - kBannerPad;
    const auto row_y = [](int i, int h) {
      return i * kRowHeight + (kRowHeight - h) / 2;
    };
    name_title_->SetBounds(kBannerPad, row_y(0, 20), label_w, 20);
    name_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    name_->SetBounds(field_x, row_y(0, kButtonHeight + 4), field_w,
                     kButtonHeight + 4);
    shortcut_title_->SetBounds(kBannerPad, row_y(1, 20), label_w, 20);
    shortcut_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    shortcut_->SetBounds(field_x, row_y(1, kButtonHeight + 4), field_w,
                         kButtonHeight + 4);
    url_title_->SetBounds(kBannerPad, row_y(2, 20), label_w, 20);
    url_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    url_->SetBounds(field_x, row_y(2, kButtonHeight + 4), field_w,
                    kButtonHeight + 4);
    color_title_->SetBounds(kBannerPad, row_y(3, 20), label_w, 20);
    color_title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    swatches_container_->SetBounds(field_x, row_y(3, 24), field_w, 24);

    int y = detail_->bounds().bottom() + 12;
    hint_->SetBounds(x + 2, y, w, 18);
    y += 26;
    const int save_w = save_->GetPreferredSize().width();
    save_->SetBounds(x + w - save_w, y, save_w, kButtonHeight);
    const int status_w = std::max(0, save_->x() - x - 12);
    status_->SetMaximumWidth(status_w);
    status_->SetBounds(x + 2, y + 4, status_w,
                       status_->GetHeightForWidth(status_w));
  }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override {
    return command_id >= 0 &&
           static_cast<size_t>(command_id) < engines_.size() &&
           engines_[static_cast<size_t>(command_id)].is_default;
  }

  void ExecuteCommand(int command_id, int event_flags) override {
    if (command_id < 0 || static_cast<size_t>(command_id) >= engines_.size() ||
        !search_engines_.set_default) {
      return;
    }
    search_engines_.set_default.Run(
        engines_[static_cast<size_t>(command_id)].id);
    Refresh();
  }

  // views::TextfieldController:
  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override {
    if (key_event.type() != ui::EventType::kKeyPressed) {
      return false;
    }
    if (key_event.key_code() == ui::VKEY_RETURN) {
      Save();
      return true;
    }
    return false;
  }

 private:
  SiteSearchEntry FieldsEntry() const {
    return {base::UTF16ToUTF8(name_->GetText()),
            base::UTF16ToUTF8(shortcut_->GetText()),
            base::UTF16ToUTF8(url_->GetText()), selected_color_};
  }

  // Shows what Folder Sync or another window wrote, so the next save here
  // doesn't undo it. The selection follows its entry, and unsaved text stays.
  void ReloadIfChanged() {
    if (saving_) {
      return;
    }
    std::vector<SiteSearchEntry> entries = GetSiteSearchEntries(local_state_);
    if (entries == entries_) {
      return;
    }
    const bool had_selection =
        !adding_ && selected_ >= 0 &&
        selected_ < static_cast<int>(entries_.size());
    bool unsaved = adding_;
    if (had_selection) {
      const SiteSearchEntry old = entries_[static_cast<size_t>(selected_)];
      unsaved = FieldsEntry() != old;
      auto it = std::ranges::find(entries, old);
      if (it == entries.end()) {
        it = std::ranges::find(entries, old.shortcut,
                               &SiteSearchEntry::shortcut);
      }
      if (it != entries.end()) {
        selected_ = static_cast<int>(it - entries.begin());
      } else if (unsaved) {
        adding_ = true;
        status_->SetEnabledColor(kCardText);
        status_->SetText(u"This entry was removed. Save adds it back.");
      } else {
        selected_ = entries.empty() ? -1 : 0;
      }
    } else if (!adding_) {
      selected_ = entries.empty() ? -1 : 0;
    }
    entries_ = std::move(entries);
    RebuildRows();
    if (!unsaved) {
      PopulateFields();
    }
  }

  void WriteEntries() {
    base::AutoReset<bool> saving(&saving_, true);
    SaveSiteSearchEntries(local_state_, entries_);
  }

  void OpenEngineMenu() {
    if (engines_.empty() || !GetWidget()) {
      return;
    }
    engine_model_ = std::make_unique<ui::SimpleMenuModel>(this);
    for (size_t i = 0; i < engines_.size(); ++i) {
      engine_model_->AddCheckItem(static_cast<int>(i), engines_[i].name);
    }
    engine_runner_ = std::make_unique<views::MenuRunner>(
        engine_model_.get(), views::MenuRunner::COMBOBOX);
    engine_runner_->RunMenuAt(
        GetWidget(), nullptr, default_button_->GetBoundsInScreen(),
        views::MenuAnchorPosition::kTopRight, ui::mojom::MenuSourceType::kMouse);
  }

  void PopulateFields() {
    if (adding_) {
      name_->SetText(u"");
      shortcut_->SetText(u"");
      url_->SetText(u"");
      selected_color_ = kSiteSearchColors[7];
    } else if (selected_ >= 0 && selected_ < static_cast<int>(entries_.size())) {
      const SiteSearchEntry& entry = entries_[static_cast<size_t>(selected_)];
      name_->SetText(base::UTF8ToUTF16(entry.name));
      shortcut_->SetText(base::UTF8ToUTF16(entry.shortcut));
      url_->SetText(base::UTF8ToUTF16(entry.url_template));
      selected_color_ = entry.color_rgb;
    } else {
      name_->SetText(u"");
      shortcut_->SetText(u"");
      url_->SetText(u"");
      selected_color_ = kSiteSearchColors[7];
    }
    name_->SetSelectedRange(gfx::Range(0, 0));
    shortcut_->SetSelectedRange(gfx::Range(0, 0));
    url_->SetSelectedRange(gfx::Range(0, 0));
    UpdateSwatches();
  }

  void UpdateSwatches() {
    for (size_t i = 0; i < swatches_.size() && i < kSiteSearchColors.size();
         ++i) {
      swatches_[i]->SetSelected(kSiteSearchColors[i] == selected_color_);
    }
  }

  void SelectIndex(int index) {
    adding_ = false;
    selected_ = index;
    status_->SetText(u"");
    Refresh();
  }

  void StartNew() {
    adding_ = true;
    status_->SetText(u"");
    Refresh();
    name_->RequestFocus();
  }

  void PickColor(uint32_t rgb) {
    selected_color_ = rgb;
    UpdateSwatches();
  }

  void Save() {
    SiteSearchEntry entry = FieldsEntry();
    const std::string err = ValidateSiteSearchEntry(entry);
    if (!err.empty()) {
      status_->SetEnabledColor(kErrorText);
      status_->SetText(base::UTF8ToUTF16(err));
      InvalidateLayout();
      return;
    }
    if (adding_ || selected_ < 0 ||
        selected_ >= static_cast<int>(entries_.size())) {
      entries_.push_back(std::move(entry));
      selected_ = static_cast<int>(entries_.size()) - 1;
      adding_ = false;
    } else {
      entries_[static_cast<size_t>(selected_)] = std::move(entry);
    }
    WriteEntries();
    status_->SetEnabledColor(kCardText);
    status_->SetText(u"Saved.");
    Refresh();
  }

  void RemoveSelected() {
    if (adding_ || selected_ < 0 ||
        selected_ >= static_cast<int>(entries_.size())) {
      return;
    }
    entries_.erase(entries_.begin() + selected_);
    if (selected_ >= static_cast<int>(entries_.size())) {
      selected_ = static_cast<int>(entries_.size()) - 1;
    }
    WriteEntries();
    status_->SetEnabledColor(kCardText);
    status_->SetText(u"Removed.");
    Refresh();
  }

  void ResetDefaults() {
    {
      base::AutoReset<bool> saving(&saving_, true);
      ResetSiteSearchEntries(local_state_);
    }
    adding_ = false;
    selected_ = 0;
    status_->SetEnabledColor(kCardText);
    status_->SetText(u"Restored default shortcuts.");
    Refresh();
  }

  raw_ptr<PrefService> local_state_;
  SettingsWindow::SearchEngines search_engines_;
  std::vector<SettingsWindow::SearchEngineChoice> engines_;
  std::unique_ptr<ui::SimpleMenuModel> engine_model_;
  std::unique_ptr<views::MenuRunner> engine_runner_;
  raw_ptr<Panel> default_panel_ = nullptr;
  raw_ptr<views::Label> default_title_ = nullptr;
  raw_ptr<PillButton> default_button_ = nullptr;
  PrefChangeRegistrar registrar_;
  // Holds while this page writes the prefs it watches.
  bool saving_ = false;
  std::vector<SiteSearchEntry> entries_;
  int selected_ = 0;
  bool adding_ = false;
  uint32_t selected_color_ = 0x4148D7;
  raw_ptr<views::Label> intro_ = nullptr;
  raw_ptr<Panel> list_panel_ = nullptr;
  raw_ptr<views::Label> list_title_ = nullptr;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> rows_ = nullptr;
  raw_ptr<PillButton> add_ = nullptr;
  raw_ptr<PillButton> remove_ = nullptr;
  raw_ptr<PillButton> reset_ = nullptr;
  raw_ptr<Panel> detail_ = nullptr;
  raw_ptr<views::Label> name_title_ = nullptr;
  raw_ptr<views::Textfield> name_ = nullptr;
  raw_ptr<views::Label> shortcut_title_ = nullptr;
  raw_ptr<views::Textfield> shortcut_ = nullptr;
  raw_ptr<views::Label> url_title_ = nullptr;
  raw_ptr<views::Textfield> url_ = nullptr;
  raw_ptr<views::Label> color_title_ = nullptr;
  raw_ptr<views::View> swatches_container_ = nullptr;
  std::vector<raw_ptr<ColorSwatchButton>> swatches_;
  raw_ptr<views::Label> hint_ = nullptr;
  raw_ptr<views::Label> status_ = nullptr;
  raw_ptr<PillButton> save_ = nullptr;
};

BEGIN_METADATA(SearchPage)
END_METADATA

struct SectionSpec {
  const char16_t* title;
  // Static icons in a constexpr table.
  RAW_PTR_EXCLUSION const gfx::VectorIcon* icon;
  std::optional<SettingsWindow::Section> section;  // Unset: not built yet.
};

// Arc's tab row minus Account (myArc has no account), Max (AI is off) and
// Icon (no app icon picker).
constexpr std::array<SectionSpec, 6> kSections = {{
    {u"General", &kSettingsIcon, SettingsWindow::Section::kGeneral},
    {u"Profiles", &kUserIcon, SettingsWindow::Section::kProfiles},
    {u"Links", &kAppWindowIcon, SettingsWindow::Section::kLinks},
    {u"Search", &kSearchIcon, SettingsWindow::Section::kSearch},
    {u"Shortcuts", &kKeyboardIcon, SettingsWindow::Section::kShortcuts},
    {u"Advanced", &kSlidersIcon, SettingsWindow::Section::kAdvanced},
}};

struct SettingSearchEntry {
  const char16_t* title;
  const char16_t* description;
  const char16_t* section_name;
  const char16_t* keywords;
  SettingsWindow::Section section;
  float scroll_hint;
};

constexpr auto kSettingSearchIndex = std::to_array<SettingSearchEntry>({
    {u"Default browser",
     u"Check or set myArc as your system default browser",
     u"General", u"default browser heart", SettingsWindow::Section::kGeneral,
     0.0f},
#if BUILDFLAG(IS_MAC)
    {u"Automatically update myArc",
     u"Check for and install signed updates automatically",
     u"General", u"sparkle updates version check",
     SettingsWindow::Section::kGeneral, 0.0f},
    {u"Warn before quitting",
     u"Require holding Cmd+Q before quitting myArc",
     u"General", u"quit confirm cmd+q accidental",
     SettingsWindow::Section::kGeneral, 0.0f},
#endif
    {u"Automatic Picture-in-Picture",
     u"Pop out playing video when switching away from a tab",
     u"General", u"pip video mini player background media",
     SettingsWindow::Section::kGeneral, 0.0f},
    {u"Show Library Media",
#if BUILDFLAG(IS_MAC)
     u"Show macOS screenshots and Desktop media in Library",
#else
     u"Show screenshots and downloaded media in Library",
#endif
     u"General", u"library media screenshots desktop",
     SettingsWindow::Section::kGeneral, 0.0f},
    {u"Auto-archive Today tabs",
     u"Automatically archive inactive Today tabs after a set interval",
     u"General", u"archive tabs clean clear tidy",
     SettingsWindow::Section::kGeneral, 0.0f},
    {kDirectSyncLabel,
     u"Sync all Profiles, Spaces, tabs and settings with other devices",
     u"General",
     u"sync iroh peer to peer devices pair pairing code nearby bluetooth "
     u"main device profiles",
     SettingsWindow::Section::kGeneral, 1.0f},
    {kCheckForUpdatesLabel,
     u"See whether a newer version of myArc is out",
     u"General", u"update version upgrade release download",
     SettingsWindow::Section::kGeneral, 1.0f},
    {u"Profiles & Spaces",
     u"Create, rename, and isolate cookies, logins, and extensions per Profile",
     u"Profiles", u"profiles spaces cookies logins extensions isolate",
     SettingsWindow::Section::kProfiles, 0.0f},
    {u"Links from other apps (Little Arc)",
     u"Open external links in a lightweight Little Arc window",
     u"Links", u"little arc external links apps global shortcut",
     SettingsWindow::Section::kLinks, 0.0f},
    {u"Air Traffic Control",
     u"Route links matching URL patterns directly into a chosen Space",
     u"Links", u"air traffic control routing rules url patterns",
     SettingsWindow::Section::kLinks, 0.0f},
    {u"Peek",
     u"Preview links from Favorites and pinned tabs in a floating card",
     u"Links", u"peek preview overlay card", SettingsWindow::Section::kLinks,
     0.0f},
    {u"Default search engine",
     u"Choose the search engine used in the Command Bar and address bar",
     u"Search", u"search engine google duckduckgo kagi perplexity",
     SettingsWindow::Section::kSearch, 0.0f},
    {u"Keyboard shortcuts",
     u"View, record, and customize key bindings across myArc",
     u"Shortcuts", u"shortcuts keybindings keys hotkeys record",
     SettingsWindow::Section::kShortcuts, 0.0f},
    {u"Prefer websites for shortcuts",
     u"Let web apps handle a shortcut before myArc triggers it",
     u"Shortcuts", u"prefer websites override shortcut double press",
     SettingsWindow::Section::kShortcuts, 0.0f},
    {u"Allow agents to control myArc",
     u"Enable the local CLI and MCP control server in the Agent Space",
     u"Advanced", u"agent control cli mcp automation bot",
     SettingsWindow::Section::kAdvanced, 0.0f},
    {u"CLI, Agent Skill & MCP installer",
     u"Link myarc, install the agent skill, and register myarc mcp",
     u"Advanced", u"cli skill mcp install claude codex cursor pi antigravity",
     SettingsWindow::Section::kAdvanced, 0.0f},
    {u"JavaScript evaluation for agents",
     u"Opt in to running myarc eval / MCP page_eval in the Agent Space",
     u"Advanced", u"eval javascript agent control",
     SettingsWindow::Section::kAdvanced, 0.1f},
    {u"Content blocker & ad blocking",
     u"Block ads and trackers with EasyList and EasyPrivacy rules",
     u"Advanced", u"ad blocker ads trackers privacy easylist",
     SettingsWindow::Section::kAdvanced, 0.3f},
    {u"Boosts (Custom CSS)",
     u"Manage per-site custom CSS and style overrides",
     u"Advanced", u"boosts custom css styles themes",
     SettingsWindow::Section::kAdvanced, 0.5f},
    {u"Widevine DRM",
     u"Enable Widevine component for protected streaming playback",
     u"Advanced", u"widevine drm netflix spotify disney video",
     SettingsWindow::Section::kAdvanced, 0.65f},
    {u"Import from another browser",
     u"Arc, Chrome, Safari, Firefox, Brave, Zen, Dia, or HTML bookmarks",
     u"Advanced",
     u"import arc dia chrome safari firefox brave zen bookmarks html "
     u"storablesidebar migration",
     SettingsWindow::Section::kAdvanced, 0.85f},
    {u"Export pinned tabs & backup",
     u"Export your myArc workspace or pinned tabs",
     u"Advanced", u"export backup json pins workspace",
     SettingsWindow::Section::kAdvanced, 0.95f},
    {u"More Chromium settings & Welcome Tour",
     u"Open chrome://settings or replay the animated onboarding tour",
     u"Advanced", u"chrome settings passwords history replay welcome tour",
     SettingsWindow::Section::kAdvanced, 1.0f},
});

bool SettingMatchesQuery(const SettingSearchEntry& entry,
                         const std::u16string& query_lower) {
  auto contains = [&](const char16_t* field) {
    return base::ToLowerASCII(std::u16string(field)).find(query_lower) !=
           std::u16string::npos;
  };
  return contains(entry.title) || contains(entry.description) ||
         contains(entry.section_name) || contains(entry.keywords);
}

class SettingsSearchBar : public views::View,
                          public views::TextfieldController {
  METADATA_HEADER(SettingsSearchBar, views::View)

 public:
  SettingsSearchBar(
      base::RepeatingCallback<void(const std::u16string&)> on_change,
      base::RepeatingCallback<void(int)> on_move,
      base::RepeatingClosure on_activate,
      base::RepeatingClosure on_escape)
      : on_change_(std::move(on_change)),
        on_move_(std::move(on_move)),
        on_activate_(std::move(on_activate)),
        on_escape_(std::move(on_escape)) {
    icon_ = AddChildView(std::make_unique<views::ImageView>(
        ui::ImageModel::FromVectorIcon(
            kSearchIcon, SkColorSetA(SK_ColorWHITE, 0x78), 13)));
    placeholder_ = AddLabel(this, u"Search settings…", 12,
                            gfx::Font::Weight::NORMAL,
                            SkColorSetA(SK_ColorWHITE, 0x62));
    placeholder_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    placeholder_->SetCanProcessEventsWithinSubtree(false);

    textfield_ = AddChildView(std::make_unique<views::Textfield>());
    textfield_->set_controller(this);
    textfield_->SetBackgroundEnabled(false);
    textfield_->SetBackgroundColor(SK_ColorTRANSPARENT);
    textfield_->RemoveHoverEffect();
    textfield_->SetColor(kButtonText);
    textfield_->SetFontList(Font(12, gfx::Font::Weight::NORMAL));
    textfield_->SetBorder(views::CreateEmptyBorder(gfx::Insets()));
    textfield_->GetViewAccessibility().SetName(u"Search settings");

#if BUILDFLAG(IS_MAC)
    constexpr char16_t kShortcutHint[] = u"⌘F";
#else
    constexpr char16_t kShortcutHint[] = u"Ctrl+F";
#endif
    hint_ = AddLabel(this, kShortcutHint, 10, gfx::Font::Weight::MEDIUM,
                     SkColorSetA(SK_ColorWHITE, 0x72));
    hint_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    hint_->SetCanProcessEventsWithinSubtree(false);

    clear_ = AddChildView(std::make_unique<views::ImageButton>(
        base::BindRepeating(&SettingsSearchBar::Clear,
                            base::Unretained(this))));
    clear_->SetImageModel(
        views::Button::STATE_NORMAL,
        ui::ImageModel::FromVectorIcon(kCloseIcon, kTabText, 12));
    clear_->SetImageModel(
        views::Button::STATE_HOVERED,
        ui::ImageModel::FromVectorIcon(kCloseIcon, kButtonText, 12));
    clear_->SetImageHorizontalAlignment(views::ImageButton::ALIGN_CENTER);
    clear_->SetImageVerticalAlignment(views::ImageButton::ALIGN_MIDDLE);
    clear_->SetTooltipText(u"Clear search");
    clear_->GetViewAccessibility().SetName(u"Clear search");
    clear_->SetVisible(false);
  }

  void FocusInput() {
    textfield_->RequestFocus();
    textfield_->SelectAll(false);
    SchedulePaint();
  }

  bool HasQuery() const { return !textfield_->GetText().empty(); }

  void Clear() {
    if (textfield_->GetText().empty()) {
      return;
    }
    textfield_->SetText(u"");
    placeholder_->SetVisible(true);
    hint_->SetVisible(true);
    clear_->SetVisible(false);
    on_change_.Run(u"");
    InvalidateLayout();
    SchedulePaint();
  }

  void Layout(PassKey) override {
    const int left_pad = 13;
    const int icon_size = 13;
    icon_->SetBounds(left_pad, (height() - icon_size) / 2, icon_size,
                     icon_size);

    const bool has_text = !textfield_->GetText().empty();
    const int clear_size = 20;
    clear_->SetBounds(width() - clear_size - 7, (height() - clear_size) / 2,
                      clear_size, clear_size);

    const gfx::Size hint_sz = hint_->GetPreferredSize();
    const int hint_w = hint_sz.width() + 12;
    const int hint_h = 18;
    hint_->SetBounds(width() - hint_w - 8, (height() - hint_h) / 2, hint_w,
                     hint_h);

    const int right_reserve = has_text ? (clear_size + 14) : (hint_w + 16);
    const int text_x = left_pad + icon_size + 8;
    const int text_w = std::max(40, width() - text_x - right_reserve);
    textfield_->SetBounds(text_x, 4, text_w, height() - 8);
    const int ph_h = placeholder_->GetPreferredSize().height();
    placeholder_->SetBounds(text_x + 2, (height() - ph_h) / 2, text_w - 2,
                            ph_h);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    const bool focused = textfield_->HasFocus();
    const float radius = height() / 2.0f;
    gfx::Rect box = GetLocalBounds();
    box.Inset(2);

    if (focused) {
      // Soft focus halo around the capsule.
      PaintPanel(canvas, GetLocalBounds(), radius,
                 SkColorSetA(kAccent, 0x26), std::nullopt);
    }

    const SkColor fill = UseGlass() ? SkColorSetA(SK_ColorBLACK, 0x36)
                                    : SkColorSetRGB(0x18, 0x18, 0x1A);
    const SkColor stroke =
        focused ? SkColorSetA(kAccent, 0xD8)
                : (UseGlass() ? SkColorSetA(SK_ColorWHITE, 0x16) : kCardStroke);
    PaintPanel(canvas, box, box.height() / 2.0f, fill, stroke);

    // Subtle bottom catchlight for a carved-in glass well look.
    if (!focused && UseGlass()) {
      gfx::ScopedCanvas scoped(canvas);
      const float scale = canvas->UndoDeviceScaleFactor();
      gfx::RectF inner(box);
      inner.Inset(1.0f);
      inner.Scale(scale);
      cc::PaintFlags sheen;
      sheen.setAntiAlias(true);
      sheen.setStyle(cc::PaintFlags::kStroke_Style);
      sheen.setStrokeWidth(1.0f);
      const SkPoint pts[] = {{0, inner.y()}, {0, inner.bottom()}};
      const SkColor4f cols[] = {{0, 0, 0, 0.22f}, {1, 1, 1, 0.09f}};
      sheen.setShader(cc::PaintShader::MakeLinearGradient(
          pts, cols, nullptr, 2, SkTileMode::kClamp));
      canvas->DrawRoundRect(inner, inner.height() / 2.0f, sheen);
    }

    // Sculpted keycap pill behind the ⌘F hint when empty.
    if (hint_->GetVisible()) {
      PaintPanel(canvas, hint_->bounds(), 5.0f,
                 UseGlass() ? SkColorSetA(SK_ColorWHITE, 0x0C)
                            : SkColorSetRGB(0x28, 0x28, 0x2B),
                 UseGlass() ? SkColorSetA(SK_ColorWHITE, 0x18)
                            : SkColorSetRGB(0x3C, 0x3C, 0x40));
    }
  }

  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override {
    const bool has_text = !new_contents.empty();
    placeholder_->SetVisible(!has_text);
    hint_->SetVisible(!has_text);
    clear_->SetVisible(has_text);
    InvalidateLayout();
    SchedulePaint();
    on_change_.Run(new_contents);
  }

  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override {
    if (key_event.type() != ui::EventType::kKeyPressed) {
      return false;
    }
    if (key_event.key_code() == ui::VKEY_DOWN) {
      on_move_.Run(1);
      return true;
    }
    if (key_event.key_code() == ui::VKEY_UP) {
      on_move_.Run(-1);
      return true;
    }
    if (key_event.key_code() == ui::VKEY_RETURN) {
      on_activate_.Run();
      return true;
    }
    if (key_event.key_code() == ui::VKEY_ESCAPE && HasQuery()) {
      on_escape_.Run();
      return true;
    }
    return false;
  }

  void OnAfterUserAction(views::Textfield* sender) override { SchedulePaint(); }

 private:
  base::RepeatingCallback<void(const std::u16string&)> on_change_;
  base::RepeatingCallback<void(int)> on_move_;
  base::RepeatingClosure on_activate_;
  base::RepeatingClosure on_escape_;
  raw_ptr<views::ImageView> icon_ = nullptr;
  raw_ptr<views::Label> placeholder_ = nullptr;
  raw_ptr<views::Label> hint_ = nullptr;
  raw_ptr<views::Textfield> textfield_ = nullptr;
  raw_ptr<views::ImageButton> clear_ = nullptr;
};

BEGIN_METADATA(SettingsSearchBar)
END_METADATA

class SearchResultRow : public views::Button {
  METADATA_HEADER(SearchResultRow, views::Button)

 public:
  SearchResultRow(const SettingSearchEntry& entry,
                  base::RepeatingClosure on_pick)
      : views::Button(std::move(on_pick)),
        title_text_(entry.title),
        desc_text_(entry.description),
        badge_text_(entry.section_name) {
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
    GetViewAccessibility().SetName(std::u16string(entry.title) + u", " +
                                   entry.section_name);
    title_ = AddLabel(this, title_text_, 13, gfx::Font::Weight::MEDIUM,
                      kButtonText);
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    desc_ = AddLabel(this, desc_text_, 11, gfx::Font::Weight::NORMAL,
                     kAdvancedRowSubtitle);
    desc_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    badge_ = AddLabel(this, badge_text_, 11, gfx::Font::Weight::MEDIUM,
                      kTabText);
    badge_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  }

  void SetSelected(bool selected) {
    if (selected_ == selected) {
      return;
    }
    selected_ = selected;
    SchedulePaint();
  }

  void Layout(PassKey) override {
    const int pad = 12;
    const gfx::Size badge_sz = badge_->GetPreferredSize();
    const int badge_w = badge_sz.width() + 14;
    const int badge_h = 20;
    badge_->SetBounds(width() - pad - badge_w, (height() - badge_h) / 2,
                      badge_w, badge_h);
    const int text_w = std::max(80, width() - 2 * pad - badge_w - 12);
    const int title_h = title_->GetPreferredSize().height();
    const int desc_h = desc_->GetPreferredSize().height();
    const int top = (height() - title_h - 2 - desc_h) / 2;
    title_->SetBounds(pad, top, text_w, title_h);
    desc_->SetBounds(pad, top + title_h + 2, text_w, desc_h);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    if (selected_ || GetState() == STATE_HOVERED ||
        GetState() == STATE_PRESSED) {
      const SkColor fill =
          selected_
              ? (UseGlass() ? kListSelectedGlassFill : kListSelectedFill)
              : (UseGlass() ? kTabSelectedGlassFill : kTabSelectedFill);
      PaintPanel(canvas, GetLocalBounds(), 7.0f, fill, std::nullopt);
    }
    const gfx::Rect badge_rect = badge_->bounds();
    PaintPanel(canvas, badge_rect, 5.0f,
                UseGlass() ? SkColorSetA(SK_ColorWHITE, 0x10)
                           : SkColorSetRGB(0x2F, 0x2F, 0x31),
                std::nullopt);
  }

 private:
  std::u16string title_text_;
  std::u16string desc_text_;
  std::u16string badge_text_;
  bool selected_ = false;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> desc_ = nullptr;
  raw_ptr<views::Label> badge_ = nullptr;
};

BEGIN_METADATA(SearchResultRow)
END_METADATA

class SettingsSearchResults : public views::View {
  METADATA_HEADER(SettingsSearchResults, views::View)

 public:
  explicit SettingsSearchResults(
      base::RepeatingCallback<void(const SettingSearchEntry&)> on_pick)
      : on_pick_(std::move(on_pick)) {
    scroll_ = AddChildView(std::make_unique<views::ScrollView>());
    scroll_->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetDrawOverflowIndicator(false);
    list_ = scroll_->SetContents(std::make_unique<views::View>());
    empty_ = AddLabel(this, u"No matching settings", 13,
                      gfx::Font::Weight::NORMAL, kTabText);
    empty_->SetVisible(false);
    SetVisible(false);
  }

  void SetQuery(const std::u16string& raw_query) {
    const std::u16string query =
        base::ToLowerASCII(base::TrimWhitespace(raw_query, base::TRIM_ALL));
    matches_.clear();
    rows_.clear();
    list_->RemoveAllChildViews();
    selected_index_ = 0;

    if (query.empty()) {
      SetVisible(false);
      return;
    }

    for (const SettingSearchEntry& entry : kSettingSearchIndex) {
      if (SettingMatchesQuery(entry, query)) {
        matches_.push_back(&entry);
        auto* row = list_->AddChildView(std::make_unique<SearchResultRow>(
            entry, base::BindRepeating(on_pick_, entry)));
        rows_.push_back(row);
      }
    }
    if (!rows_.empty()) {
      rows_[0]->SetSelected(true);
    }
    empty_->SetVisible(matches_.empty());
    scroll_->SetVisible(!matches_.empty());
    SetVisible(true);
    LayoutImmediately();
  }

  void MoveSelection(int delta) {
    if (rows_.empty()) {
      return;
    }
    rows_[selected_index_]->SetSelected(false);
    const int count = static_cast<int>(rows_.size());
    selected_index_ = (selected_index_ + delta + count) % count;
    rows_[selected_index_]->SetSelected(true);
    rows_[selected_index_]->ScrollViewToVisible();
  }

  void ActivateSelected() {
    if (selected_index_ < matches_.size()) {
      on_pick_.Run(*matches_[selected_index_]);
    }
  }

  void Layout(PassKey) override {
    const int margin = kSideMargin;
    const int w = std::max(0, width() - 2 * margin);
    const int h = std::max(0, height() - 16);
    scroll_->SetBounds(margin, 0, w, h);
    int y = 0;
    constexpr int kRowH = 48;
    constexpr int kGap = 4;
    for (SearchResultRow* row : rows_) {
      row->SetBounds(0, y, w, kRowH);
      y += kRowH + kGap;
    }
    list_->SetBounds(0, 0, w, std::max(y, h));
    const gfx::Size empty_sz = empty_->GetPreferredSize();
    empty_->SetBounds((width() - empty_sz.width()) / 2, 48, empty_sz.width(),
                      empty_sz.height());
  }

 private:
  void LayoutImmediately() {
    InvalidateLayout();
    DeprecatedLayoutImmediately();
  }

  base::RepeatingCallback<void(const SettingSearchEntry&)> on_pick_;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<views::View> list_ = nullptr;
  raw_ptr<views::Label> empty_ = nullptr;
  std::vector<const SettingSearchEntry*> matches_;
  std::vector<raw_ptr<SearchResultRow>> rows_;
  size_t selected_index_ = 0;
};

BEGIN_METADATA(SettingsSearchResults)
END_METADATA

class SettingsView : public views::View {
  METADATA_HEADER(SettingsView, views::View)

 public:
  SettingsView(Profile* profile,
               PrefService* local_state,
               base::RepeatingClosure more_settings,
               base::RepeatingClosure open_site,
               base::RepeatingClosure import,
               base::RepeatingClosure export_pins,
               base::RepeatingClosure replay_tour,
               SettingsWindow::Profiles profiles,
               SettingsWindow::SearchEngines search_engines,
               base::RepeatingClosure close)
      : close_(std::move(close)) {
    title_ = AddLabel(this, u"", 13, gfx::Font::Weight::BOLD, kTitleText);
    for (const SectionSpec& spec : kSections) {
      auto* tab = AddChildView(std::make_unique<SectionTab>(
          views::Button::PressedCallback(), spec.title, *spec.icon));
      if (spec.section) {
        tab->SetCallback(base::BindRepeating(&SettingsView::Select,
                                             base::Unretained(this),
                                             *spec.section));
      } else {
        tab->SetEnabled(false);
        tab->RefreshColors();
        tab->SetTooltipText(kComingLater);
      }
      tabs_.push_back(tab);
    }
    general_ = AddChildView(std::make_unique<GeneralPage>(
        profile, local_state, open_site));
    profiles_ = AddChildView(
        std::make_unique<ProfilesPage>(profile, std::move(profiles)));
    links_ = AddChildView(std::make_unique<LinksPage>(
        local_state,
        base::BindRepeating(&SettingsView::OpenAirTrafficControl,
                            base::Unretained(this))));
    search_ = AddChildView(
        std::make_unique<SearchPage>(local_state, std::move(search_engines)));
    shortcuts_ = AddChildView(
        std::make_unique<ShortcutsPage>(local_state, std::move(open_site)));
    advanced_ = AddChildView(std::make_unique<AdvancedPage>(
        profile, local_state, more_settings, std::move(import),
        std::move(export_pins), std::move(replay_tour),
        base::BindRepeating(&SettingsView::OpenTypedConfirm,
                            base::Unretained(this))));
    // The pages fill the whole view, so the tabs and search bar go above them
    // or the shown page takes their clicks.
    for (SectionTab* tab : tabs_) {
      ReorderChildView(tab, children().size());
    }
    search_results_ = AddChildView(std::make_unique<SettingsSearchResults>(
        base::BindRepeating(&SettingsView::OpenSearchResult,
                            base::Unretained(this))));
    search_bar_ = AddChildView(std::make_unique<SettingsSearchBar>(
        base::BindRepeating(&SettingsView::OnSearchQueryChanged,
                            base::Unretained(this)),
        base::BindRepeating(&SettingsView::MoveSearchSelection,
                            base::Unretained(this)),
        base::BindRepeating(&SettingsView::ActivateSearchResult,
                            base::Unretained(this)),
        base::BindRepeating(&SettingsView::ClearSearch,
                            base::Unretained(this))));
    atc_overlay_ = AddChildView(std::make_unique<AirTrafficControlOverlay>(
        local_state, base::BindRepeating([] {})));
    confirm_overlay_ = AddChildView(std::make_unique<TypedConfirmOverlay>());
    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
    AddAccelerator(ui::Accelerator(ui::VKEY_W, ui::EF_PLATFORM_ACCELERATOR));
    AddAccelerator(ui::Accelerator(ui::VKEY_F, ui::EF_PLATFORM_ACCELERATOR));
    GetViewAccessibility().SetRole(ax::mojom::Role::kTabList);
  }

  void OnSearchQueryChanged(const std::u16string& query) {
    const bool searching =
        !base::TrimWhitespace(query, base::TRIM_ALL).empty();
    search_results_->SetQuery(query);
    if (searching) {
      general_->SetVisible(false);
      profiles_->SetVisible(false);
      links_->SetVisible(false);
      search_->SetVisible(false);
      shortcuts_->SetVisible(false);
      advanced_->SetVisible(false);
    } else {
      Select(active_section_);
    }
  }

  void MoveSearchSelection(int delta) {
    if (search_results_ && search_results_->GetVisible()) {
      search_results_->MoveSelection(delta);
    }
  }

  void ActivateSearchResult() {
    if (search_results_ && search_results_->GetVisible()) {
      search_results_->ActivateSelected();
    }
  }

  void ClearSearch() {
    if (search_bar_) {
      search_bar_->Clear();
    }
  }

  void OpenSearchResult(const SettingSearchEntry& entry) {
    if (search_bar_) {
      search_bar_->Clear();
    }
    Select(entry.section);
    if (entry.section == SettingsWindow::Section::kAdvanced && advanced_) {
      advanced_->ScrollToFraction(entry.scroll_hint);
    } else if (entry.section == SettingsWindow::Section::kGeneral) {
      general_->ScrollToFraction(entry.scroll_hint);
    }
  }

  void ScrollToAgentControl() { advanced_->ScrollToAgentControl(); }

  bool IsGeneralShown() const { return general_->GetVisible(); }
  void RevealPairRequest() { general_->RevealPairRequest(); }

  void OpenAirTrafficControl() {
    if (atc_overlay_) {
      atc_overlay_->Open();
    }
  }

  void OpenTypedConfirm(std::u16string title,
                        std::u16string body,
                        std::u16string phrase,
                        base::OnceClosure on_confirm) {
    if (confirm_overlay_) {
      confirm_overlay_->Open(std::move(title), std::move(body),
                             std::move(phrase), std::move(on_confirm));
    }
  }

  void Select(SettingsWindow::Section section) {
    active_section_ = section;
    if (search_bar_ && search_bar_->HasQuery()) {
      search_bar_->Clear();
    }
    if (search_results_) {
      search_results_->SetVisible(false);
    }
    if (shortcuts_->IsRecording()) {
      shortcuts_->CancelRecording();
    }
    general_->SetVisible(section == SettingsWindow::Section::kGeneral);
    profiles_->SetVisible(section == SettingsWindow::Section::kProfiles);
    links_->SetVisible(section == SettingsWindow::Section::kLinks);
    search_->SetVisible(section == SettingsWindow::Section::kSearch);
    shortcuts_->SetVisible(section == SettingsWindow::Section::kShortcuts);
    advanced_->SetVisible(section == SettingsWindow::Section::kAdvanced);
    if (section == SettingsWindow::Section::kGeneral) {
      general_->Refresh();
    } else if (section == SettingsWindow::Section::kProfiles) {
      profiles_->Refresh();
    } else if (section == SettingsWindow::Section::kSearch) {
      search_->Refresh();
    } else if (section == SettingsWindow::Section::kShortcuts) {
      shortcuts_->Refresh();
    } else if (section == SettingsWindow::Section::kAdvanced) {
      advanced_->Refresh();
    }
    std::u16string title;
    for (size_t i = 0; i < kSections.size(); ++i) {
      tabs_[i]->SetSelected(kSections[i].section == section);
      if (kSections[i].section == section) {
        title = kSections[i].title;
      }
    }
    title_->SetText(title);
    if (GetWidget() && GetWidget()->widget_delegate()) {
      GetWidget()->widget_delegate()->SetTitle(title);
    }
    InvalidateLayout();
  }

  void RefreshProfiles() { profiles_->Refresh(); }

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    if (accelerator.key_code() == ui::VKEY_F) {
      if (search_bar_) {
        search_bar_->FocusInput();
      }
      return true;
    }
    if (accelerator.key_code() == ui::VKEY_ESCAPE && confirm_overlay_ &&
        confirm_overlay_->GetVisible()) {
      confirm_overlay_->Close();
      return true;
    }
    if (accelerator.key_code() == ui::VKEY_ESCAPE && atc_overlay_ &&
        atc_overlay_->GetVisible()) {
      atc_overlay_->Close();
      return true;
    }
    // Escape answers "Delete Profile?" with Cancel.
    if (accelerator.key_code() == ui::VKEY_ESCAPE && profiles_->GetVisible() &&
        profiles_->CancelConfirm()) {
      return true;
    }
    if (accelerator.key_code() == ui::VKEY_ESCAPE && search_bar_ &&
        search_bar_->HasQuery()) {
      search_bar_->Clear();
      return true;
    }
    if (shortcuts_->IsRecording()) {
      if (accelerator.key_code() == ui::VKEY_ESCAPE) {
        shortcuts_->CancelRecording();
      }
      return true;
    }
    close_.Run();
    return true;
  }

  void OnPaint(gfx::Canvas* canvas) override {
    if (!UseGlass()) {
      canvas->DrawColor(kWindowFill);
      return;
    }
    canvas->DrawColor(kWindowGlassTint);
    // Subtle top sheen + 1px specular hairline across the glass header.
    gfx::ScopedCanvas scoped(canvas);
    const float scale = canvas->UndoDeviceScaleFactor();
    gfx::RectF bounds(GetLocalBounds());
    bounds.Scale(scale);
    cc::PaintFlags sheen;
    sheen.setAntiAlias(true);
    const SkPoint pts[] = {{0, 0}, {0, 104 * scale}};
    const SkColor4f colors[] = {{1, 1, 1, 0.06f}, {1, 1, 1, 0.0f}};
    sheen.setShader(cc::PaintShader::MakeLinearGradient(
        pts, colors, nullptr, 2, SkTileMode::kClamp));
    canvas->DrawRect(gfx::RectF(0, 0, bounds.width(), 104 * scale), sheen);

    cc::PaintFlags rim;
    rim.setAntiAlias(true);
    rim.setStyle(cc::PaintFlags::kStroke_Style);
    rim.setStrokeWidth(1);
    const SkPoint edge[] = {{0, 0}, {0, bounds.height()}};
    const SkColor4f edge_colors[] = {{1, 1, 1, 0.24f}, {1, 1, 1, 0.06f}};
    rim.setShader(cc::PaintShader::MakeLinearGradient(
        edge, edge_colors, nullptr, 2, SkTileMode::kClamp));
    gfx::RectF inset = bounds;
    inset.Inset(0.5f);
    canvas->DrawRoundRect(inset, radii::WindowCornerRadius() * scale - 0.5f,
                          rim);
  }

  void Layout(PassKey) override {
    const gfx::Size title = title_->GetPreferredSize();
    title_->SetBounds((width() - title.width()) / 2,
                      (kTitleBarHeight - title.height()) / 2, title.width(),
                      title.height());
    int row = 0;
    for (views::View* tab : tabs_) {
      row += tab->GetPreferredSize().width();
    }
    int x = (width() - row) / 2;
    for (views::View* tab : tabs_) {
      const int w = tab->GetPreferredSize().width();
      tab->SetBounds(x, kTabTop, w, kTabHeight);
      x += w;
    }
    general_->SetBoundsRect(GetLocalBounds());
    profiles_->SetBoundsRect(GetLocalBounds());
    links_->SetBoundsRect(GetLocalBounds());
    search_->SetBoundsRect(GetLocalBounds());
    shortcuts_->SetBoundsRect(GetLocalBounds());
    advanced_->SetBoundsRect(GetLocalBounds());
    if (search_bar_) {
      const int sw = std::min(kSettingsSearchWidth, width() - 2 * kSideMargin);
      search_bar_->SetBounds((width() - sw) / 2, kSettingsSearchTop, sw,
                             kSettingsSearchHeight);
    }
    if (search_results_) {
      search_results_->SetBounds(0, kContentTop, width(),
                                 std::max(0, height() - kContentTop));
    }
    if (atc_overlay_) {
      atc_overlay_->SetBoundsRect(GetLocalBounds());
    }
    if (confirm_overlay_) {
      confirm_overlay_->SetBoundsRect(GetLocalBounds());
    }
  }

 private:
  base::RepeatingClosure close_;
  SettingsWindow::Section active_section_ = SettingsWindow::Section::kGeneral;
  raw_ptr<views::Label> title_ = nullptr;
  std::vector<raw_ptr<SectionTab>> tabs_;
  raw_ptr<SettingsSearchBar> search_bar_ = nullptr;
  raw_ptr<SettingsSearchResults> search_results_ = nullptr;
  raw_ptr<GeneralPage> general_ = nullptr;
  raw_ptr<ProfilesPage> profiles_ = nullptr;
  raw_ptr<LinksPage> links_ = nullptr;
  raw_ptr<SearchPage> search_ = nullptr;
  raw_ptr<ShortcutsPage> shortcuts_ = nullptr;
  raw_ptr<AdvancedPage> advanced_ = nullptr;
  raw_ptr<AirTrafficControlOverlay> atc_overlay_ = nullptr;
  raw_ptr<TypedConfirmOverlay> confirm_overlay_ = nullptr;
};

BEGIN_METADATA(SettingsView)
END_METADATA

// The content reaches under the transparent title bar; its strip drags the
// window like a title bar.
class SettingsClientView : public views::ClientView {
  METADATA_HEADER(SettingsClientView, views::ClientView)

 public:
  SettingsClientView(views::Widget* widget,
                     views::View* contents,
                     const gfx::Size& size)
      : views::ClientView(widget, contents), size_(size) {}

  int NonClientHitTest(const gfx::Point& point) override {
    if (bounds().Contains(point) && point.y() < kTitleBarHeight) {
      return HTCAPTION;
    }
    return views::ClientView::NonClientHitTest(point);
  }

#if BUILDFLAG(IS_LINUX)
  // Equal minimum and maximum sizes make tiling window managers such as
  // Hyprland float the window. A parent window wouldn't: Chromium's Wayland
  // backend never sends xdg_toplevel.set_parent.
  gfx::Size GetMinimumSize() const override { return size_; }
  gfx::Size GetMaximumSize() const override { return size_; }
#endif

 private:
  // Only Linux reports it as the minimum and maximum.
  [[maybe_unused]] const gfx::Size size_;
};

BEGIN_METADATA(SettingsClientView)
END_METADATA

// The window's fixed size, cut to a display too short for it on Linux.
gfx::Size SettingsSize() {
  gfx::Size size = kWindowSize;
#if BUILDFLAG(IS_LINUX)
  // Wayland's work area doesn't leave out panels such as Waybar.
  if (const auto* screen = display::Screen::Get()) {
    const int available =
        screen->GetDisplayForNewWindows().work_area().height();
    if (available > 0) {
      size.set_height(
          std::clamp(available, kMinWindowHeight, kWindowSize.height()));
    }
  }
#endif
  return size;
}

SettingsWindow* g_open = nullptr;

}  // namespace

SettingsWindow::SettingsWindow(Profile* profile,
                               PrefService* local_state,
                               base::RepeatingClosure open_more_settings,
                               base::RepeatingClosure open_site,
                               base::RepeatingClosure replay_tour,
                               Profiles profiles,
                               SearchEngines search_engines)
    : profile_(profile),
      local_state_(local_state),
      open_more_settings_(std::move(open_more_settings)),
      open_site_(std::move(open_site)),
      replay_tour_(std::move(replay_tour)),
      profiles_(std::move(profiles)),
      search_engines_(std::move(search_engines)) {
  BindShortcutLocalState(local_state_);
}

SettingsWindow::~SettingsWindow() {
  widget_.reset();
  delegate_.reset();
  if (g_open == this) {
    g_open = nullptr;
  }
}

// static
bool SettingsWindow::ActivateOpen(const Profile* profile, bool inactive) {
  if (!g_open || !g_open->widget_) {
    return false;
  }
  if (g_open->profile_ != profile) {
    // Settings of another Profile: the caller opens its own in its place.
    g_open->widget_->Hide();
    g_open->Close();
    g_open = nullptr;
    return false;
  }
  static_cast<SettingsView*>(g_open->delegate_->GetContentsView())
      ->RefreshProfiles();
  // Widget::Show() activates the app; a background app stays behind.
  if (!inactive && IsSettingsAppActive() && !g_open->widget_->IsActive()) {
    g_open->widget_->Show();
  }
  return true;
}

// static
void SettingsWindow::ShowAgentControlInOpen() {
  if (!g_open || !g_open->widget_) {
    return;
  }
  g_open->Show(Section::kAdvanced, /*inactive=*/false);
  // The page has no height to scroll until its first layout.
  g_open->widget_->LayoutRootViewIfNecessary();
  static_cast<SettingsView*>(g_open->delegate_->GetContentsView())
      ->ScrollToAgentControl();
}

// static
bool SettingsWindow::IsGeneralActive() {
  return g_open && g_open->IsShowing() && g_open->widget_->IsActive() &&
         static_cast<SettingsView*>(g_open->delegate_->GetContentsView())
             ->IsGeneralShown();
}

// static
void SettingsWindow::ShowPairRequestInOpen() {
  if (!g_open || !g_open->widget_) {
    return;
  }
  g_open->Show(Section::kGeneral, /*inactive=*/false);
  static_cast<SettingsView*>(g_open->delegate_->GetContentsView())
      ->RevealPairRequest();
}

void SettingsWindow::Show(Section section, bool inactive) {
  SettingsView* view = nullptr;
  if (!widget_) {
    const gfx::Size size = SettingsSize();
    delegate_ = std::make_unique<views::WidgetDelegate>();
    delegate_->SetCanResize(false);
    delegate_->SetCanMaximize(false);
    delegate_->SetCanFullscreen(false);
    delegate_->SetCanMinimize(true);
    delegate_->SetTitle(u"Settings");
    view = delegate_->SetContentsView(std::make_unique<SettingsView>(
        profile_, local_state_,
        base::BindRepeating(&SettingsWindow::OpenMoreSettings,
                            weak_factory_.GetWeakPtr()),
        base::BindRepeating(&SettingsWindow::OpenSite,
                            weak_factory_.GetWeakPtr()),
        base::BindRepeating(&SettingsWindow::ImportFromAnotherBrowser,
                            weak_factory_.GetWeakPtr()),
        base::BindRepeating(&SettingsWindow::ExportPins,
                            weak_factory_.GetWeakPtr()),
        base::BindRepeating(&SettingsWindow::ReplayTour,
                            weak_factory_.GetWeakPtr()),
        profiles_, search_engines_,
        base::BindRepeating(&SettingsWindow::Close,
                            weak_factory_.GetWeakPtr())));
    delegate_->SetClientViewFactory(
        base::BindOnce([](gfx::Size size, views::Widget* widget,
                          views::View* contents)
                           -> std::unique_ptr<views::ClientView> {
          return std::make_unique<SettingsClientView>(widget, contents, size);
        }, size));

    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW);
    params.delegate = delegate_.get();
    params.name = "MyarcSettingsWindow";
    params.bounds = gfx::Rect(size);
#if BUILDFLAG(IS_MAC)
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
#endif
    widget_ = std::make_unique<views::Widget>();
#if BUILDFLAG(IS_MAC)
    params.native_widget = CreateSettingsNativeWidget(widget_.get());
#endif
    widget_->Init(std::move(params));
    ApplyWidgetGlass(*widget_, GlassMaterial::kWindow,
                     radii::WindowCornerRadius(),
                     /*dark=*/true);
    widget_->MakeCloseSynchronous(base::BindOnce(
        [](base::WeakPtr<SettingsWindow> self,
           views::Widget::ClosedReason reason) {
          if (self) {
            self->Close();
          }
        },
        weak_factory_.GetWeakPtr()));
#if BUILDFLAG(IS_LINUX)
    // The fixed size plus the frame drawn around it.
    widget_->CenterWindow(widget_->GetMinimumSize());
#else
    widget_->CenterWindow(size);
#endif
    g_open = this;
  } else {
    view = static_cast<SettingsView*>(delegate_->GetContentsView());
  }
  view->Select(section);
  if (inactive || !IsSettingsAppActive()) {
    widget_->ShowInactive();
  } else {
    widget_->Show();
  }
}

bool SettingsWindow::IsShowing() const {
  return widget_ && widget_->IsVisible();
}

void SettingsWindow::PressMoreSettingsForCapture() {
  if (widget_) {
    OpenMoreSettings();
  }
}

void SettingsWindow::PressReplayForCapture() {
  if (widget_) {
    ReplayTour();
  }
}

void SettingsWindow::Close() {
  // Callers may be inside the widget's own event dispatch; destroy it later.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<SettingsWindow> self) {
                       if (self) {
                         self->widget_.reset();
                         self->delegate_.reset();
                         if (g_open == self.get()) {
                           g_open = nullptr;
                         }
                       }
                     },
                     weak_factory_.GetWeakPtr()));
}

void SettingsWindow::OpenMoreSettings() {
  open_more_settings_.Run();
  Close();
}

void SettingsWindow::OpenSite() {
  open_site_.Run();
  Close();
}

void SettingsWindow::ReplayTour() {
  // The welcome shows in the owning browser window, so Settings gets out of
  // its way.
  replay_tour_.Run();
  Close();
}

void SettingsWindow::ImportFromAnotherBrowser() {
  // The picker sits over Settings, which stays open.
  if (widget_) {
    ShowImportPicker(*profile_, widget_->GetNativeWindow());
  }
}

void SettingsWindow::ExportPins() {
  // The save panel sits over Settings, which stays open.
  if (widget_) {
    ExportPinsAndFavorites(profiles_.bookmarks, widget_->GetNativeWindow());
  }
}

}  // namespace myarc
