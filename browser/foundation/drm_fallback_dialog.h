#ifndef MYARC_DRM_FALLBACK_DIALOG_H_
#define MYARC_DRM_FALLBACK_DIALOG_H_

#include "myarc/drm_fallback_policy.h"

namespace content {
class WebContents;
}  // namespace content

namespace myarc {

// Shows the macOS Widevine DRM fallback modal sheet anchored to the active
// visible tab's window, at most once per origin per browser session. When the
// tab can use WebKit playback, "Play in myArc" is the default action, and a
// remembered site (or Settings' "Play protected video with macOS WebKit")
// starts WebKit playback right away with a toast instead. No-ops when
// `web_contents` is inactive/hidden, not on an HTTP(S) URL, another fallback
// dialog is already open, or this origin was already shown.
void MaybeShowDrmFallbackDialog(content::WebContents* web_contents);

}  // namespace myarc

#endif  // MYARC_DRM_FALLBACK_DIALOG_H_
