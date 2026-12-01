// Linux side of crash_report.h. macOS offers to file a GitHub issue from the
// newest crash log in ~/Library/Logs/DiagnosticReports; Linux has no equivalent
// wired up yet, so nothing is offered rather than offering something empty.

#include "myarc/crash_report.h"

namespace myarc {

void MaybeOfferCrashReport(BrowserWindowInterface& /*browser*/) {}

}  // namespace myarc
