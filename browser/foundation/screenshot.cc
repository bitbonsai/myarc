#include "myarc/screenshot.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "myarc/icons.h"
#include "myarc/toast.h"
#include "skia/ext/image_operations.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

constexpr base::TimeDelta kUiScreenshotTimeout = base::Seconds(5);

void ShowScreenshotFailureToast(views::Widget* widget) {
  if (!widget || widget->IsClosed()) {
    return;
  }
  ToastSpec spec;
  spec.id = "screenshot";
  spec.title = u"Couldn't capture this page";
  spec.trailing_icon = &kCameraIcon;
  ShowToast(widget, std::move(spec));
}

void ShowScreenshotCopiedToast(views::Widget* widget) {
  if (!widget || widget->IsClosed()) {
    return;
  }
  ToastSpec spec;
  spec.id = "screenshot";
  spec.title = u"Screenshot copied";
  spec.trailing_icon = &kCameraIcon;
  ShowToast(widget, std::move(spec));
}

void OnBitmapResized(base::WeakPtr<views::Widget> weak_widget,
                     SkBitmap bitmap) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!weak_widget || weak_widget->IsClosed()) {
    return;
  }
  if (bitmap.drawsNothing()) {
    ShowScreenshotFailureToast(weak_widget.get());
    return;
  }
  ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste).WriteImage(bitmap);
  ShowScreenshotCopiedToast(weak_widget.get());
}

void OnSurfaceCopied(
    base::WeakPtr<views::Widget> weak_widget,
    std::unique_ptr<base::ScopedClosureRunner, base::OnTaskRunnerDeleter> lock,
    SkBitmap bitmap) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  lock.reset();
  if (!weak_widget || weak_widget->IsClosed()) {
    return;
  }
  if (bitmap.drawsNothing()) {
    ShowScreenshotFailureToast(weak_widget.get());
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ResizeScreenshotBitmap, std::move(bitmap),
                     kScreenshotMaxDimension),
      base::BindOnce(&OnBitmapResized, std::move(weak_widget)));
}

}  // namespace

gfx::Size ScaleScreenshotSize(const gfx::Size& size, int max_dim) {
  if (size.width() <= 0 || size.height() <= 0 || max_dim <= 0) {
    return gfx::Size();
  }
  if (size.width() <= max_dim && size.height() <= max_dim) {
    return size;
  }
  const double scale =
      static_cast<double>(max_dim) /
      static_cast<double>(std::max(size.width(), size.height()));
  return gfx::Size(
      std::max(1, static_cast<int>(size.width() * scale)),
      std::max(1, static_cast<int>(size.height() * scale)));
}

SkBitmap ResizeScreenshotBitmap(SkBitmap bitmap, int max_dim) {
  if (bitmap.drawsNothing()) {
    return SkBitmap();
  }
  const gfx::Size source(bitmap.width(), bitmap.height());
  const gfx::Size target = ScaleScreenshotSize(source, max_dim);
  if (target.IsEmpty()) {
    return SkBitmap();
  }
  if (target == source) {
    return bitmap;
  }
  return skia::ImageOperations::Resize(
      bitmap, skia::ImageOperations::RESIZE_BEST, target.width(),
      target.height());
}

EncodedScreenshot EncodeScreenshotBitmap(SkBitmap bitmap) {
  EncodedScreenshot out;
  if (bitmap.drawsNothing()) {
    return out;
  }
  out.width = static_cast<uint32_t>(bitmap.width());
  out.height = static_cast<uint32_t>(bitmap.height());
  if (auto png = gfx::PNGCodec::FastEncodeBGRASkBitmap(
          bitmap, /*discard_transparency=*/true);
      png && png->size() <= kScreenshotMaxEncodedBytes) {
    out.mime_type = "image/png";
    out.data_base64 = base::Base64Encode(*png);
    return out;
  }
  for (int quality : {82, 60}) {
    if (auto jpg = gfx::JPEGCodec::Encode(bitmap, quality);
        jpg && jpg->size() <= kScreenshotMaxEncodedBytes) {
      out.mime_type = "image/jpeg";
      out.data_base64 = base::Base64Encode(*jpg);
      return out;
    }
  }
  return out;
}

bool IsCapturableScreenshotUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS();
}

bool CanCaptureScreenshot(content::WebContents* contents) {
  if (!contents || contents->IsCrashed()) {
    return false;
  }
  const content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  if (!entry || entry->IsInitialEntry()) {
    return false;
  }
  return IsCapturableScreenshotUrl(contents->GetLastCommittedURL()) &&
         IsCapturableScreenshotUrl(entry->GetURL()) &&
         IsCapturableScreenshotUrl(entry->GetVirtualURL());
}

void CapturePageScreenshot(views::Widget* widget,
                           content::WebContents* contents,
                           bool workspace_blank,
                           bool copy_to_clipboard) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // Off-the-record profiles always copy to the clipboard and never write to
  // disk. Disk save is out of scope for now, so false also copies to clipboard.
  (void)copy_to_clipboard;

  if (!widget || widget->IsClosed()) {
    return;
  }
  if (workspace_blank || !CanCaptureScreenshot(contents)) {
    ShowScreenshotFailureToast(widget);
    return;
  }
  content::RenderWidgetHostView* view = contents->GetRenderWidgetHostView();
  if (!view) {
    ShowScreenshotFailureToast(widget);
    return;
  }

  scoped_refptr<base::SequencedTaskRunner> ui_runner =
      base::SequencedTaskRunner::GetCurrentDefault();
  std::unique_ptr<base::ScopedClosureRunner, base::OnTaskRunnerDeleter>
      capturer_lock(
          new base::ScopedClosureRunner(contents->IncrementCapturerCount(
              gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
              /*is_activity=*/true)),
          base::OnTaskRunnerDeleter(ui_runner));
  const gfx::Size target = ScaleScreenshotSize(view->GetViewBounds().size());

  view->CopyFromSurface(
      gfx::Rect(), target, kUiScreenshotTimeout,
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner> runner,
             base::WeakPtr<views::Widget> weak_widget,
             std::unique_ptr<base::ScopedClosureRunner,
                             base::OnTaskRunnerDeleter> lock,
             const content::CopyFromSurfaceResult& result) {
            SkBitmap bitmap;
            if (result.has_value() && !result->bitmap.drawsNothing()) {
              bitmap = result->bitmap;
            }
            runner->PostTask(
                FROM_HERE,
                base::BindOnce(&OnSurfaceCopied, std::move(weak_widget),
                               std::move(lock), std::move(bitmap)));
          },
          ui_runner, widget->GetWeakPtr(), std::move(capturer_lock)));
}

}  // namespace myarc
