#ifndef MYARC_RUNNING_VERSION_H_
#define MYARC_RUNNING_VERSION_H_

#include <string_view>

namespace myarc {

// The release label this build carries, from the myarc_version GN arg that the
// packaging step sets. Empty in dev builds. macOS reads its label from the
// app's Info.plist instead.
std::string_view RunningVersion();

}  // namespace myarc

#endif  // MYARC_RUNNING_VERSION_H_
