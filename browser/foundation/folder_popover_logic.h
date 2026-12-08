#ifndef MYARC_FOLDER_POPOVER_LOGIC_H_
#define MYARC_FOLDER_POPOVER_LOGIC_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/time/time.h"

namespace myarc::folder_popover {

// The pointer rests on a closed folder row this long before its panel opens,
// and leaves both the row and the panel this long before it closes, so the
// diagonal move from the row to the panel keeps it open.
inline constexpr base::TimeDelta kOpenDelay = base::Milliseconds(300);
inline constexpr base::TimeDelta kCloseGrace = base::Milliseconds(200);

// A link's host and path for the search and the muted fallback line: "host"
// for an empty or root path, else "host/path". The query and fragment are left
// out.
std::u16string HostAndPath(std::string_view host, std::string_view path);

// Whether a link matches the search `query`: a case-insensitive substring of
// its own name, its page title, or its host and path. Spaces around the query
// are ignored, and an empty query matches everything.
bool MatchesLink(std::u16string_view name,
                 std::u16string_view title,
                 std::u16string_view host_path,
                 std::u16string_view query);

// The muted line under a link's title: "Open now" for a link with a live page,
// else how long ago history last saw it ("Just now", "N minutes ago", "N hours
// ago", "N days ago", "N weeks ago", "N months ago", "N years ago"). A link
// history has not seen (never visited, history cleared, a private window)
// shows `host` so every row keeps one shape. A last visit after `now`, from a
// clock set back, reads "Just now".
std::u16string LastVisitText(std::optional<base::Time> last_visit,
                             bool live,
                             base::Time now,
                             std::u16string_view host);

// The count VoiceOver hears when the panel opens or the query changes:
// "No results", "1 link" or "N links".
std::u16string CountText(size_t count);

}  // namespace myarc::folder_popover

#endif  // MYARC_FOLDER_POPOVER_LOGIC_H_
