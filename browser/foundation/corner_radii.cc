#include "myarc/corner_radii.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

namespace myarc::radii {

float WindowCornerRadius() {
#if BUILDFLAG(IS_MAC)
  if (base::mac::MacOSMajorVersion() >= 26) {
    return 20.0f;
  }
#endif
  return 16.0f;
}

float SheetCornerRadius() {
  return WindowCornerRadius();
}

float PopoverCornerRadius() {
  return WindowCornerRadius();
}

}  // namespace myarc::radii
