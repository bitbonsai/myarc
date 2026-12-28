#include "myarc/running_version.h"

namespace myarc {

std::string_view RunningVersion() {
  return MYARC_VERSION;
}

}  // namespace myarc
