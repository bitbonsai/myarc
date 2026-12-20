#ifndef MYARC_SCREENSHOT_H_
#define MYARC_SCREENSHOT_H_

#include <cstddef>
#include <cstdint>
#include <string>

#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}  // namespace content

namespace views {
class Widget;
}  // namespace views

namespace myarc {

// Maximum long-side dimension (in pixels) for captured screenshots.
inline constexpr int kScreenshotMaxDimension = 1280;

// Maximum page extent (in CSS pixels) requested from a full-page capture.
// Larger pages are clipped to this bound before rasterizing.
inline constexpr int kFullPageMaxCssDimension = 32767;

// Maximum encoded byte size for CLI screenshot replies.
inline constexpr size_t kScreenshotMaxEncodedBytes = 600 * 1024;

enum class ScreenshotCaptureMode {
  // The currently visible page viewport.
  kViewport,
  // The whole document, bounded by `kFullPageMaxCssDimension` and scaled to
  // `kScreenshotMaxDimension`.
  kFullPage,
  // Interactive drag selection over a frozen viewport capture.
  kRegion,
};

struct EncodedScreenshot {
  std::string mime_type;
  std::string data_base64;
  uint32_t width = 0;
  uint32_t height = 0;
};

// Scales `size` proportionally so its longer side does not exceed `max_dim`,
// preserving at least 1 px on each side. Returns an empty size for empty inputs
// or non-positive `max_dim`.
gfx::Size ScaleScreenshotSize(const gfx::Size& size,
                              int max_dim = kScreenshotMaxDimension);

// Resizes `bitmap` so its longer side does not exceed `max_dim`. Safe to run on
// a ThreadPool worker sequence.
SkBitmap ResizeScreenshotBitmap(SkBitmap bitmap,
                                int max_dim = kScreenshotMaxDimension);

// Crops `bitmap` to `region` in bitmap pixel coordinates, clamping to the
// bitmap bounds. Returns an empty bitmap when either input is empty or the
// clamped region is empty.
SkBitmap CropScreenshotBitmap(const SkBitmap& bitmap, const gfx::Rect& region);

// Encodes `bitmap` as PNG if it fits within `kScreenshotMaxEncodedBytes`,
// otherwise falls back to JPEG (quality 82 then 60). Returns an empty
// `data_base64` on failure. Safe to run on a ThreadPool worker sequence.
EncodedScreenshot EncodeScreenshotBitmap(SkBitmap bitmap);

// Returns true when `url` is a valid http(s) URL eligible for screenshot
// capture.
bool IsCapturableScreenshotUrl(const GURL& url);

// Returns true when `contents` has a live, committed http(s) page eligible for
// screenshot capture.
bool CanCaptureScreenshot(content::WebContents* contents);

// Captures `contents` into the clipboard and shows a status toast on `widget`,
// using `mode` to choose the viewport, full page, or an interactive region.
// Rejects blank workspaces, crashed tabs, uncommitted navigations, and non-http(s)
// pages without modifying the clipboard. Off-the-record profiles always copy to
// the clipboard and never write to disk; disk save is out of scope, so
// `copy_to_clipboard == false` also copies to the clipboard. Region selection
// exits without touching the clipboard when cancelled. UI thread only.
void CapturePageScreenshot(
    views::Widget* widget,
    content::WebContents* contents,
    bool workspace_blank,
    bool copy_to_clipboard,
    ScreenshotCaptureMode mode = ScreenshotCaptureMode::kViewport);

}  // namespace myarc

#endif  // MYARC_SCREENSHOT_H_
