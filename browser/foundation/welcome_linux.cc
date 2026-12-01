// Linux side of the welcome classes in welcome_intro.h, welcome_ribbon.h and
// welcome_sound.h. The macOS versions are Core Animation, AVFoundation and an
// HEVC-with-alpha video; on Linux the welcome shows its window and views with
// no desktop dim, no blob and no sound, so these are no-ops. The controller
// owns them the same way, which is why the destructors and Next() still have to
// exist.

#include "myarc/welcome_intro.h"
#include "myarc/welcome_ribbon.h"
#include "myarc/welcome_sound.h"

namespace myarc {

WelcomeIntro::~WelcomeIntro() = default;

WelcomeRibbon::~WelcomeRibbon() = default;

gfx::ImageSkia WelcomeRibbon::Next() {
  // No frames: the caller keeps whatever it last showed, which is nothing.
  return gfx::ImageSkia();
}

WelcomeSound::~WelcomeSound() = default;

}  // namespace myarc
