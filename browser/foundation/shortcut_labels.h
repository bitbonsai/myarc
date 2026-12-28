#ifndef MYARC_SHORTCUT_LABELS_H_
#define MYARC_SHORTCUT_LABELS_H_

#include <string>
#include <string_view>

#include "build/build_config.h"

namespace myarc {

// The modifier keycaps myArc's shortcuts show, as Arc's Mac glyphs on macOS and
// spelled out elsewhere: a Linux or Windows user reads Ctrl, Alt and Shift.
#if BUILDFLAG(IS_MAC)
inline constexpr char16_t kControlKey[] = u"\u2303";
inline constexpr char16_t kAltKey[] = u"\u2325";
inline constexpr char16_t kShiftKey[] = u"\u21E7";
inline constexpr char16_t kCommandKey[] = u"\u2318";
#else
inline constexpr char16_t kControlKey[] = u"Ctrl";
inline constexpr char16_t kAltKey[] = u"Alt";
inline constexpr char16_t kShiftKey[] = u"Shift";
// Chromium's Command modifier is Control here, as "+" replaces Command.
inline constexpr char16_t kCommandKey[] = u"Ctrl";
#endif

// A shortcut named in running text: "⌘L" on macOS, "Ctrl+L" elsewhere.
inline std::u16string ShortcutLabel(std::u16string_view mac,
                                    std::u16string_view other) {
#if BUILDFLAG(IS_MAC)
  return std::u16string(mac);
#else
  return std::u16string(other);
#endif
}

// The file actions of Library > Media, in each platform's own words.
#if BUILDFLAG(IS_MAC)
inline constexpr char16_t kOpenMediaLabel[] = u"Open in Preview";
inline constexpr char16_t kRevealMediaLabel[] = u"Reveal in Finder";
#else
inline constexpr char16_t kOpenMediaLabel[] = u"Open";
inline constexpr char16_t kRevealMediaLabel[] = u"Show in Folder";
#endif

}  // namespace myarc

#endif  // MYARC_SHORTCUT_LABELS_H_
