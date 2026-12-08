#include "myarc/folder_popover_logic.h"

#include <string>
#include <string_view>

#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "myarc/library_logic.h"

namespace myarc::folder_popover {

std::u16string HostAndPath(std::string_view host, std::string_view path) {
  std::string out(host);
  if (path != "/") {
    out += path;
  }
  return base::UTF8ToUTF16(out);
}

bool MatchesLink(std::u16string_view name,
                 std::u16string_view title,
                 std::u16string_view host_path,
                 std::u16string_view query) {
  query = base::TrimWhitespace(query, base::TRIM_ALL);
  return library::MatchesSearch(name, query) ||
         library::MatchesSearch(title, query) ||
         library::MatchesSearch(host_path, query);
}

std::u16string LastVisitText(std::optional<base::Time> last_visit,
                             bool live,
                             base::Time now,
                             std::u16string_view host) {
  if (live) {
    return u"Open now";
  }
  if (!last_visit.has_value() || last_visit->is_null()) {
    return std::u16string(host);
  }
  const auto ago = [](int64_t count, std::u16string_view unit) {
    std::u16string label = base::NumberToString16(count) + u" ";
    label += unit;
    if (count != 1) {
      label += u"s";
    }
    return label + u" ago";
  };
  const base::TimeDelta age = now - *last_visit;
  if (age < base::Minutes(1)) {
    return u"Just now";
  }
  if (age < base::Hours(1)) {
    return ago(age.InMinutes(), u"minute");
  }
  if (age < base::Days(1)) {
    return ago(age.InHours(), u"hour");
  }
  if (age < base::Days(7)) {
    return ago(age.InDays(), u"day");
  }
  if (age < base::Days(30)) {
    return ago(age.InDays() / 7, u"week");
  }
  if (age < base::Days(365)) {
    return ago(age.InDays() / 30, u"month");
  }
  return ago(age.InDays() / 365, u"year");
}

std::u16string CountText(size_t count) {
  if (count == 0) {
    return u"No results";
  }
  if (count == 1) {
    return u"1 link";
  }
  return base::NumberToString16(count) + u" links";
}

}  // namespace myarc::folder_popover
