#ifndef MYARC_CALENDAR_PREVIEW_POPOVER_H_
#define MYARC_CALENDAR_PREVIEW_POPOVER_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/values.h"

class GURL;
namespace views {
class View;
}

namespace myarc {

extern const char16_t kReadCalendar[];
extern const char16_t kCreateEvent[];

std::unique_ptr<views::View> CalendarPanel(
    const base::Value& result,
    bool dark,
    base::RepeatingCallback<void(int, GURL)> select);

}  // namespace myarc

#endif  // MYARC_CALENDAR_PREVIEW_POPOVER_H_
