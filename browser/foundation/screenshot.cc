#include "myarc/screenshot.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "cc/paint/paint_flags.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "myarc/icons.h"
#include "myarc/toast.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/font.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

constexpr base::TimeDelta kUiScreenshotTimeout = base::Seconds(5);
constexpr base::TimeDelta kFullPageScreenshotTimeout = base::Seconds(15);
constexpr int kMinRegionSize = 4;
constexpr size_t kMaxFullPageBase64Bytes = 32 * 1024 * 1024;
constexpr size_t kMaxFullPageDecodedBytes = 24 * 1024 * 1024;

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

void FinishCapturedBitmap(base::WeakPtr<views::Widget> weak_widget,
                          SkBitmap bitmap) {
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

gfx::Rect RectBetween(const gfx::Point& a, const gfx::Point& b) {
  const int left = std::min(a.x(), b.x());
  const int top = std::min(a.y(), b.y());
  const int right = std::max(a.x(), b.x());
  const int bottom = std::max(a.y(), b.y());
  return gfx::Rect(left, top, right - left, bottom - top);
}

gfx::Rect MapSelectionToBitmap(const gfx::Rect& selection,
                               const gfx::Size& view_size,
                               const gfx::Size& bitmap_size) {
  if (selection.IsEmpty() || view_size.IsEmpty() || bitmap_size.IsEmpty()) {
    return gfx::Rect();
  }
  const double sx =
      static_cast<double>(bitmap_size.width()) / view_size.width();
  const double sy =
      static_cast<double>(bitmap_size.height()) / view_size.height();
  const int left =
      std::clamp(static_cast<int>(std::floor(selection.x() * sx)), 0,
                 bitmap_size.width());
  const int top =
      std::clamp(static_cast<int>(std::floor(selection.y() * sy)), 0,
                 bitmap_size.height());
  const int right =
      std::clamp(static_cast<int>(std::ceil(selection.right() * sx)), 0,
                 bitmap_size.width());
  const int bottom =
      std::clamp(static_cast<int>(std::ceil(selection.bottom() * sy)), 0,
                 bitmap_size.height());
  return gfx::Rect(left, top, right - left, bottom - top);
}

enum class RegionSelectionAction {
  kCancel,
  kBitmap,
  kFullPage,
};

struct RegionSelectionResult {
  RegionSelectionAction action = RegionSelectionAction::kCancel;
  SkBitmap bitmap;
};

std::unique_ptr<views::LabelButton> MakeToolbarButton(
    const std::u16string& text,
    bool primary,
    views::Button::PressedCallback callback) {
  auto button =
      std::make_unique<views::LabelButton>(std::move(callback), text);
  const gfx::FontList base_font;
  for (views::View* child : button->children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      label->SetFontList(base_font.Derive(
          12 - base_font.GetFontSize(), gfx::Font::NORMAL,
          gfx::Font::Weight::SEMIBOLD));
      label->SetSubpixelRenderingEnabled(false);
    }
  }
  button->SetTextSubpixelRenderingEnabled(false);
  button->SetEnabledTextColors(SK_ColorWHITE);
  button->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  button->SetAppearDisabledInInactiveWidget(false);
  button->SetBackground(views::CreateRoundedRectBackground(
      primary ? SkColorSetRGB(0x0A, 0x84, 0xFF)
              : SkColorSetA(SK_ColorWHITE, 0x24),
      8));
  button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(5, 12)));
  return button;
}

class RegionSelectionView final : public views::View {
  METADATA_HEADER(RegionSelectionView, views::View)

 public:
  using DoneCallback = base::OnceCallback<void(RegionSelectionResult)>;

  RegionSelectionView(SkBitmap bitmap, DoneCallback done)
      : bitmap_(std::move(bitmap)), done_(std::move(done)) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    GetViewAccessibility().SetName(u"Select screenshot region");

    toolbar_ = AddChildView(std::make_unique<views::View>());
    toolbar_->SetBackground(views::CreateRoundedRectBackground(
        SkColorSetARGB(0xE6, 0x18, 0x18, 0x1F), 12));
    auto* layout = toolbar_->SetLayoutManager(
        std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(6, 6),
            6));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    toolbar_->AddChildView(MakeToolbarButton(
        u"Visible Page", /*primary=*/true,
        base::BindRepeating(&RegionSelectionView::FinishVisiblePage,
                            base::Unretained(this))));
    toolbar_->AddChildView(MakeToolbarButton(
        u"Full Page", /*primary=*/false,
        base::BindRepeating(&RegionSelectionView::FinishFullPage,
                            base::Unretained(this))));
    toolbar_->AddChildView(MakeToolbarButton(
        u"Cancel", /*primary=*/false,
        base::BindRepeating(&RegionSelectionView::FinishCancel,
                            base::Unretained(this))));
  }

  void Layout(PassKey) override {
    if (!toolbar_) {
      return;
    }
    const gfx::Size preferred = toolbar_->GetPreferredSize();
    const int width = std::min(preferred.width(), std::max(0, this->width() - 24));
    const int x = (this->width() - width) / 2;
    toolbar_->SetBounds(x, 14, width, preferred.height());
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const gfx::Size size = GetLocalBounds().size();
    if (size.IsEmpty()) {
      return;
    }
    if (!bitmap_.drawsNothing()) {
      const gfx::ImageSkia frozen = gfx::ImageSkia::CreateFrom1xBitmap(bitmap_);
      canvas->DrawImageInt(frozen, 0, 0, bitmap_.width(), bitmap_.height(), 0,
                           0, size.width(), size.height(), true);
    }

    const gfx::Rect selection =
        dragging_ ? RectBetween(start_, current_) : gfx::Rect();
    cc::PaintFlags dim;
    dim.setAntiAlias(true);
    dim.setColor(SkColorSetARGB(0xA6, 0, 0, 0));
    if (selection.IsEmpty()) {
      dim.setColor(SkColorSetARGB(0x66, 0, 0, 0));
      canvas->DrawRect(gfx::RectF(size), dim);
    } else {
      const int top = selection.y();
      const int bottom = selection.bottom();
      const int left = selection.x();
      const int right = selection.right();
      if (top > 0) {
        canvas->DrawRect(gfx::RectF(0, 0, size.width(), top), dim);
      }
      if (bottom < size.height()) {
        canvas->DrawRect(
            gfx::RectF(0, bottom, size.width(), size.height() - bottom), dim);
      }
      if (left > 0) {
        canvas->DrawRect(gfx::RectF(0, top, left, selection.height()), dim);
      }
      if (right < size.width()) {
        canvas->DrawRect(
            gfx::RectF(right, top, size.width() - right, selection.height()),
            dim);
      }
      cc::PaintFlags border;
      border.setAntiAlias(true);
      border.setStyle(cc::PaintFlags::kStroke_Style);
      border.setStrokeWidth(2.0f);
      border.setColor(SkColorSetRGB(0x0A, 0x84, 0xFF));
      canvas->DrawRoundRect(gfx::RectF(selection), 2.0f, border);
    }
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (finished_ || !event.IsOnlyLeftMouseButton()) {
      return false;
    }
    if (toolbar_ && toolbar_->bounds().Contains(event.location())) {
      return false;
    }
    RequestFocus();
    start_ = ClampToView(event.location());
    current_ = start_;
    dragging_ = true;
    if (GetWidget()) {
      GetWidget()->SetCapture(this);
    }
    SchedulePaint();
    return true;
  }

  bool OnMouseDragged(const ui::MouseEvent& event) override {
    if (finished_ || !dragging_) {
      return false;
    }
    current_ = ClampToView(event.location());
    SchedulePaint();
    return true;
  }

  void OnMouseReleased(const ui::MouseEvent& event) override {
    if (finished_ || !dragging_) {
      return;
    }
    current_ = ClampToView(event.location());
    dragging_ = false;
    if (GetWidget()) {
      GetWidget()->ReleaseCapture();
    }
    const gfx::Rect selection = RectBetween(start_, current_);
    if (selection.width() < kMinRegionSize ||
        selection.height() < kMinRegionSize) {
      SchedulePaint();
      return;
    }
    const gfx::Rect crop =
        MapSelectionToBitmap(selection, GetLocalBounds().size(),
                             gfx::Size(bitmap_.width(), bitmap_.height()));
    Finish(RegionSelectionAction::kBitmap, CropScreenshotBitmap(bitmap_, crop));
  }

  void OnMouseCaptureLost() override {
    if (finished_) {
      return;
    }
    dragging_ = false;
    Finish(RegionSelectionAction::kCancel, SkBitmap());
  }

  bool OnKeyPressed(const ui::KeyEvent& event) override {
    if (!finished_ && event.key_code() == ui::VKEY_ESCAPE) {
      Finish(RegionSelectionAction::kCancel, SkBitmap());
      return true;
    }
    return views::View::OnKeyPressed(event);
  }

 private:
  gfx::Point ClampToView(const gfx::Point& point) const {
    return gfx::Point(std::clamp(point.x(), 0, width()),
                      std::clamp(point.y(), 0, height()));
  }

  void FinishVisiblePage() {
    if (!bitmap_.drawsNothing()) {
      Finish(RegionSelectionAction::kBitmap, bitmap_);
    }
  }

  void FinishFullPage() {
    Finish(RegionSelectionAction::kFullPage, SkBitmap());
  }

  void FinishCancel() {
    Finish(RegionSelectionAction::kCancel, SkBitmap());
  }

  void Finish(RegionSelectionAction action, SkBitmap bitmap) {
    if (finished_) {
      return;
    }
    finished_ = true;
    dragging_ = false;
    if (GetWidget()) {
      GetWidget()->ReleaseCapture();
    }
    auto done = std::move(done_);
    RegionSelectionResult result;
    result.action = action;
    result.bitmap = std::move(bitmap);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](DoneCallback callback, RegionSelectionResult outcome) {
              std::move(callback).Run(std::move(outcome));
            },
            std::move(done), std::move(result)));
  }

  SkBitmap bitmap_;
  DoneCallback done_;
  raw_ptr<views::View> toolbar_ = nullptr;
  gfx::Point start_;
  gfx::Point current_;
  bool dragging_ = false;
  bool finished_ = false;
};

BEGIN_METADATA(RegionSelectionView)
END_METADATA

class RegionSelector {
 public:
  RegionSelector(views::Widget* parent,
                 const gfx::Rect& bounds,
                 SkBitmap bitmap,
                 RegionSelectionView::DoneCallback done)
      : parent_(parent),
        bounds_(bounds),
        bitmap_(std::move(bitmap)),
        done_(std::move(done)) {}

  void Run() {
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.SetParent(parent_);
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    params.activatable = views::Widget::InitParams::Activatable::kYes;
    params.accept_events = true;
    params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
    params.name = "MyarcScreenshotRegion";
    widget_ = std::make_unique<views::Widget>(std::move(params));
    auto view = std::make_unique<RegionSelectionView>(
        std::move(bitmap_),
        base::BindOnce(&RegionSelector::OnViewDone, weak_factory_.GetWeakPtr()));
    RegionSelectionView* view_ptr = view.get();
    widget_->SetContentsView(std::move(view));
    widget_->SetBounds(bounds_);
    widget_->Show();
    view_ptr->RequestFocus();
  }

 private:
  void OnViewDone(RegionSelectionResult result) {
    widget_.reset();
    auto done = std::move(done_);
    delete this;
    std::move(done).Run(std::move(result));
  }

  raw_ptr<views::Widget> parent_ = nullptr;
  gfx::Rect bounds_;
  SkBitmap bitmap_;
  RegionSelectionView::DoneCallback done_;
  std::unique_ptr<views::Widget> widget_;
  base::WeakPtrFactory<RegionSelector> weak_factory_{this};
};

void StartFullPageCapture(base::WeakPtr<views::Widget> weak_widget,
                          base::WeakPtr<content::WebContents> weak_contents);

void StartRegionSelection(base::WeakPtr<views::Widget> weak_widget,
                          base::WeakPtr<content::WebContents> weak_contents,
                          const gfx::Rect& bounds,
                          SkBitmap bitmap) {
  if (!weak_widget || weak_widget->IsClosed()) {
    return;
  }
  if (bounds.IsEmpty() || bitmap.drawsNothing()) {
    ShowScreenshotFailureToast(weak_widget.get());
    return;
  }
  auto* selector = new RegionSelector(
      weak_widget.get(), bounds, std::move(bitmap),
      base::BindOnce(
          [](base::WeakPtr<views::Widget> weak,
             base::WeakPtr<content::WebContents> weak_contents,
             RegionSelectionResult result) {
            if (!weak || weak->IsClosed()) {
              return;
            }
            switch (result.action) {
              case RegionSelectionAction::kCancel:
                return;
              case RegionSelectionAction::kFullPage:
                StartFullPageCapture(weak, weak_contents);
                return;
              case RegionSelectionAction::kBitmap:
                if (!result.bitmap.drawsNothing()) {
                  FinishCapturedBitmap(weak, std::move(result.bitmap));
                }
                return;
            }
          },
          weak_widget, weak_contents));
  selector->Run();
}

double ReadNumber(const base::DictValue& dict, const char* key) {
  if (std::optional<double> value = dict.FindDouble(key)) {
    return *value;
  }
  if (std::optional<int> value = dict.FindInt(key)) {
    return *value;
  }
  return 0.0;
}

class FullPageCapture final : public content::DevToolsAgentHostClient {
 public:
  FullPageCapture(views::Widget* widget, content::WebContents* contents)
      : widget_(widget->GetWeakPtr()), contents_(contents) {}

  ~FullPageCapture() override {
    if (attached_ && agent_) {
      agent_->DetachClient(this);
    }
  }

  void Start() {
    agent_ = content::DevToolsAgentHost::GetOrCreateFor(contents_);
    if (!agent_ || !agent_->AttachClient(this)) {
      Finish(SkBitmap());
      return;
    }
    attached_ = true;
    timer_.Start(FROM_HERE, kFullPageScreenshotTimeout,
                 base::BindOnce(&FullPageCapture::Finish, base::Unretained(this),
                                SkBitmap()));
    if (!Send(1, "Page.getLayoutMetrics", base::DictValue())) {
      Finish(SkBitmap());
    }
  }

  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    if (finished_) {
      return;
    }
    const std::string_view json(
        reinterpret_cast<const char*>(message.data()), message.size());
    std::optional<base::DictValue> parsed =
        base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC, 32);
    if (!parsed || parsed->FindDict("error")) {
      Finish(SkBitmap());
      return;
    }
    const int id = parsed->FindInt("id").value_or(0);
    const base::DictValue* result = parsed->FindDict("result");
    if (!result) {
      return;
    }
    if (id == kLayoutMetricsRequestId) {
      OnLayoutMetrics(*result);
    } else if (id == kCaptureRequestId) {
      OnCaptured(*result);
    }
  }

  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {
    agent_.reset();
    attached_ = false;
    Finish(SkBitmap());
  }

 private:
  static constexpr int kLayoutMetricsRequestId = 1;
  static constexpr int kCaptureRequestId = 2;

  bool Send(int id, std::string_view method, base::DictValue params) {
    if (!agent_) {
      return false;
    }
    base::DictValue message;
    message.Set("id", id);
    message.Set("method", method);
    message.Set("params", std::move(params));
    std::optional<std::string> json = base::WriteJson(message);
    if (!json) {
      return false;
    }
    agent_->DispatchProtocolMessage(this, base::as_byte_span(*json));
    return true;
  }

  void OnLayoutMetrics(const base::DictValue& result) {
    const base::DictValue* size = result.FindDict("cssContentSize");
    if (!size) {
      size = result.FindDict("contentSize");
    }
    const double raw_width = size ? ReadNumber(*size, "width") : 0.0;
    const double raw_height = size ? ReadNumber(*size, "height") : 0.0;
    if (!std::isfinite(raw_width) || !std::isfinite(raw_height) ||
        raw_width <= 0.0 || raw_height <= 0.0) {
      Finish(SkBitmap());
      return;
    }
    const double max_css = kFullPageMaxCssDimension;
    const double width = std::clamp(raw_width, 1.0, max_css);
    const double height = std::clamp(raw_height, 1.0, max_css);
    const double scale =
        std::min({1.0, static_cast<double>(kScreenshotMaxDimension) / width,
                  static_cast<double>(kScreenshotMaxDimension) / height});
    base::DictValue clip;
    clip.Set("x", 0.0);
    clip.Set("y", 0.0);
    clip.Set("width", width);
    clip.Set("height", height);
    clip.Set("scale", scale);
    base::DictValue params;
    params.Set("format", "png");
    params.Set("fromSurface", true);
    params.Set("captureBeyondViewport", true);
    params.Set("clip", std::move(clip));
    if (!Send(kCaptureRequestId, "Page.captureScreenshot", std::move(params))) {
      Finish(SkBitmap());
    }
  }

  void OnCaptured(const base::DictValue& result) {
    const std::string* data = result.FindString("data");
    if (!data || data->empty() || data->size() > kMaxFullPageBase64Bytes) {
      Finish(SkBitmap());
      return;
    }
    std::string decoded;
    if (!base::Base64Decode(*data, &decoded) ||
        decoded.size() > kMaxFullPageDecodedBytes) {
      Finish(SkBitmap());
      return;
    }
    Finish(gfx::PNGCodec::Decode(base::as_byte_span(decoded)));
  }

  void Finish(SkBitmap bitmap) {
    if (finished_) {
      return;
    }
    finished_ = true;
    timer_.Stop();
    scoped_refptr<content::DevToolsAgentHost> agent = std::move(agent_);
    if (attached_) {
      attached_ = false;
      if (agent) {
        agent->DetachClient(this);
      }
    }
    const base::WeakPtr<views::Widget> widget = widget_;
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE, this);
    if (bitmap.drawsNothing()) {
      if (widget && !widget->IsClosed()) {
        ShowScreenshotFailureToast(widget.get());
      }
      return;
    }
    FinishCapturedBitmap(widget, std::move(bitmap));
  }

  base::WeakPtr<views::Widget> widget_;
  raw_ptr<content::WebContents> contents_ = nullptr;
  scoped_refptr<content::DevToolsAgentHost> agent_;
  base::OneShotTimer timer_;
  bool attached_ = false;
  bool finished_ = false;
};

void StartFullPageCapture(base::WeakPtr<views::Widget> weak_widget,
                          base::WeakPtr<content::WebContents> weak_contents) {
  if (!weak_widget || weak_widget->IsClosed()) {
    return;
  }
  if (!weak_contents || !CanCaptureScreenshot(weak_contents.get())) {
    ShowScreenshotFailureToast(weak_widget.get());
    return;
  }
  auto* capturer = new FullPageCapture(weak_widget.get(), weak_contents.get());
  capturer->Start();
}

void OnSurfaceCopied(
    base::WeakPtr<views::Widget> weak_widget,
    std::unique_ptr<base::ScopedClosureRunner, base::OnTaskRunnerDeleter> lock,
    ScreenshotCaptureMode mode,
    base::WeakPtr<content::WebContents> weak_contents,
    const gfx::Rect& view_bounds,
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
  if (mode == ScreenshotCaptureMode::kRegion) {
    StartRegionSelection(weak_widget, weak_contents, view_bounds,
                         std::move(bitmap));
    return;
  }
  FinishCapturedBitmap(weak_widget, std::move(bitmap));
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

SkBitmap CropScreenshotBitmap(const SkBitmap& bitmap, const gfx::Rect& region) {
  if (bitmap.drawsNothing() || region.IsEmpty()) {
    return SkBitmap();
  }
  SkIRect bounds = SkIRect::MakeWH(bitmap.width(), bitmap.height());
  SkIRect requested =
      SkIRect::MakeXYWH(region.x(), region.y(), region.width(), region.height());
  if (!requested.intersect(bounds)) {
    return SkBitmap();
  }
  SkBitmap subset;
  if (!bitmap.extractSubset(&subset, requested)) {
    return SkBitmap();
  }
  return subset;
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
                           bool copy_to_clipboard,
                           ScreenshotCaptureMode mode) {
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
  if (mode == ScreenshotCaptureMode::kFullPage) {
    StartFullPageCapture(widget->GetWeakPtr(), contents->GetWeakPtr());
    return;
  }

  const gfx::Rect view_bounds = view->GetViewBounds();
  scoped_refptr<base::SequencedTaskRunner> ui_runner =
      base::SequencedTaskRunner::GetCurrentDefault();
  std::unique_ptr<base::ScopedClosureRunner, base::OnTaskRunnerDeleter>
      capturer_lock(
          new base::ScopedClosureRunner(contents->IncrementCapturerCount(
              gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/true,
              /*is_activity=*/true)),
          base::OnTaskRunnerDeleter(ui_runner));
  const gfx::Size target = ScaleScreenshotSize(view_bounds.size());

  view->CopyFromSurface(
      gfx::Rect(), target, kUiScreenshotTimeout,
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner> runner,
             base::WeakPtr<views::Widget> weak_widget,
             std::unique_ptr<base::ScopedClosureRunner,
                             base::OnTaskRunnerDeleter> lock,
             ScreenshotCaptureMode capture_mode,
             base::WeakPtr<content::WebContents> weak_contents,
             gfx::Rect bounds,
             const content::CopyFromSurfaceResult& result) {
            SkBitmap bitmap;
            if (result.has_value() && !result->bitmap.drawsNothing()) {
              bitmap = result->bitmap;
            }
            runner->PostTask(
                FROM_HERE,
                base::BindOnce(&OnSurfaceCopied, std::move(weak_widget),
                               std::move(lock), capture_mode,
                               std::move(weak_contents), bounds,
                               std::move(bitmap)));
          },
          ui_runner, widget->GetWeakPtr(), std::move(capturer_lock), mode,
          contents->GetWeakPtr(), view_bounds));
}

}  // namespace myarc
