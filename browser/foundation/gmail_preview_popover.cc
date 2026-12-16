#include "myarc/gmail_preview_popover.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "cc/paint/paint_flags.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/glass_mac.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/event_monitor.h"
#include "ui/views/widget/widget.h"

namespace myarc {
namespace {

constexpr int kWidth = 300;
constexpr int kRowHeight = 82;
constexpr int kRadius = 15;
constexpr int kCompose = -1;

// Keep weak row identities in the isolated world. A refresh can reuse an
// index or recycle a DOM node between hovering and pressing the button.
constexpr char16_t kReadInbox[] =
    uR"JS((() => {
  const clean = value => (value || '').slice(0, 160)
    .replace(/[\x00-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069]/g, ' ').trim()
  const rows = document.getElementsByClassName('zA')
  const messages = []
  const refs = new WeakMap()
  const thread = row => clean(row.querySelector('[data-legacy-thread-id]')?.getAttribute('data-legacy-thread-id') || row.id)
  const visible = row => row.matches('tr.zA') && row.checkVisibility({visibilityProperty: true})
  for (let index = 0; index < 50 && messages.length < 5; ++index) {
    const row = rows[index]
    if (!row) break
    if (!visible(row)) continue
    const senderNode = row.querySelector('.yW [name], .yW, .zF, .yP')
    const sender = clean(senderNode?.getAttribute('name') || senderNode?.textContent)
    const subject = clean(row.querySelector('.bog')?.textContent)
    if (!sender && !subject) continue
    messages.push({index, sender, subject, unread: row.classList.contains('zE'),
      time: clean(row.querySelector('.xW')?.textContent),
      snippet: clean(row.querySelector('.y2')?.textContent).replace(/^[-–]\s*/, '')})
    refs.set(row, {index, id: thread(row)})
  }
  globalThis.myarcOpenGmailRow = index => {
    const row = rows[index]
    const ref = refs.get(row)
    if (ref?.index === index && visible(row) && ref.id === thread(row)) row.click()
  }
  return messages
})())JS";

constexpr char16_t kComposeScript[] =
    uR"JS((() => {
  const compose = document.querySelector('[gh="cm"]')
  if (compose) compose.click()
  else location.hash = 'inbox?compose=new'
})())JS";

content::RenderFrameHost* GmailFrame(BrowserWorkspaceAdapter* adapter,
                                     uint64_t item) {
  if (!adapter || !adapter->ready()) {
    return nullptr;
  }
  BrowserWorkspaceAdapter* owner = nullptr;
  auto* page = adapter->FindPage(item, &owner);
  if (!page || owner != adapter) {
    return nullptr;
  }
  auto* frame = page->GetPrimaryMainFrame();
  const auto& url = frame->GetLastCommittedURL();
  return frame->IsRenderFrameLive() && frame->IsActive() &&
                 url.SchemeIs("https") && url.host() == "mail.google.com"
             ? frame
             : nullptr;
}

std::u16string Field(const base::DictValue& row, const char* key) {
  const auto* value = row.FindString(key);
  return value && value->size() <= 640 ? base::UTF8ToUTF16(*value)
                                       : std::u16string();
}

gfx::FontList Font(int size, gfx::Font::Weight weight) {
  const gfx::FontList font;
  return font.Derive(size - font.GetFontSize(), gfx::Font::NORMAL, weight);
}

class MessageButton final : public views::Button {
  METADATA_HEADER(MessageButton, views::Button)
 public:
  MessageButton(PressedCallback callback, const base::DictValue& row, bool dark)
      : Button(std::move(callback)),
        sender_(Field(row, "sender")),
        time_(Field(row, "time")),
        subject_(Field(row, "subject")),
        snippet_(Field(row, "snippet")),
        unread_(row.FindBool("unread").value_or(false)),
        ink_(dark ? SK_ColorWHITE : SK_ColorBLACK) {
    GetViewAccessibility().SetName((unread_ ? u"Unread, " : u"") + sender_ +
                                   u", " + time_ + u", " + subject_ + u", " +
                                   snippet_);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    if (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED) {
      flags.setColor(SkColorSetA(ink_, 22));
      canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), 10, flags);
    }
    if (unread_) {
      flags.setColor(SkColorSetRGB(0xE5, 0x48, 0x4D));
      canvas->DrawCircle(gfx::Point(8, 16), 3, flags);
    }
    constexpr int left = 16;
    const int w = width() - left - 10;
    const auto muted = SkColorSetA(ink_, 160);
    canvas->DrawStringRectWithFlags(sender_, Font(13, gfx::Font::Weight::BOLD),
                                    ink_, gfx::Rect(left, 7, w - 80, 18),
                                    gfx::Canvas::TEXT_ALIGN_LEFT);
    canvas->DrawStringRectWithFlags(time_, Font(12, gfx::Font::Weight::NORMAL),
                                    muted, gfx::Rect(left + w - 76, 7, 76, 18),
                                    gfx::Canvas::TEXT_ALIGN_RIGHT);
    canvas->DrawStringRectWithFlags(
        subject_, Font(13, gfx::Font::Weight::MEDIUM), ink_,
        gfx::Rect(left, 25, w, 18), gfx::Canvas::TEXT_ALIGN_LEFT);
    canvas->DrawStringRectWithFlags(
        snippet_, Font(12, gfx::Font::Weight::NORMAL), muted,
        gfx::Rect(left, 43, w, 32),
        gfx::Canvas::TEXT_ALIGN_LEFT | gfx::Canvas::MULTI_LINE);
  }

 private:
  const std::u16string sender_, time_, subject_, snippet_;
  const bool unread_;
  const SkColor ink_;
};
BEGIN_METADATA(MessageButton)
END_METADATA

class ComposeButton final : public views::Button {
  METADATA_HEADER(ComposeButton, views::Button)
 public:
  explicit ComposeButton(PressedCallback callback)
      : Button(std::move(callback)) {
    GetViewAccessibility().SetName(u"Compose");
    SetTooltipText(u"Compose");
  }
  void PaintButtonContents(gfx::Canvas* canvas) override {
    PaintGlassSurface(canvas, gfx::RectF(GetLocalBounds()), 16,
                      {.dark = true, .ambient_glow = false, .rim = true});
    const auto color =
        SkColorSetA(SK_ColorWHITE, GetState() == STATE_NORMAL ? 210 : 255);
    canvas->FillRect(gfx::Rect(9, 15, 14, 2), color);
    canvas->FillRect(gfx::Rect(15, 9, 2, 14), color);
  }
};
BEGIN_METADATA(ComposeButton)
END_METADATA

class InboxPanel final : public views::View {
  METADATA_HEADER(InboxPanel, views::View)
 public:
  explicit InboxPanel(bool dark) : dark_(dark) {}
  void OnPaint(gfx::Canvas* canvas) override {
    PaintGlassSurface(canvas, gfx::RectF(GetLocalBounds()), kRadius,
                      {.dark = dark_, .ambient_glow = false, .rim = true});
    for (int y = 5 + kRowHeight; y < height() - 44; y += kRowHeight) {
      canvas->FillRect(gfx::Rect(18, y, width() - 36, 1),
                       SkColorSetA(dark_ ? SK_ColorWHITE : SK_ColorBLACK, 26));
    }
  }

 private:
  const bool dark_;
};
BEGIN_METADATA(InboxPanel)
END_METADATA

}  // namespace

GmailPreviewPopover::GmailPreviewPopover() = default;
GmailPreviewPopover::~GmailPreviewPopover() = default;

void GmailPreviewPopover::Enter(views::View& tile, uint64_t item, bool dark) {
  if (tile_.view() == &tile && widget_) {
    delay_.Stop();
    return;
  }
  Close();
  tile_.SetView(&tile);
  item_ = item;
  dark_ = dark;
  monitor_ = views::EventMonitor::CreateApplicationMonitor(
      this, tile.GetWidget()->GetNativeWindow(),
      {ui::EventType::kMousePressed, ui::EventType::kMousewheel,
       ui::EventType::kScroll, ui::EventType::kKeyPressed,
       ui::EventType::kTouchPressed});
  delay_.Start(FROM_HERE, base::Milliseconds(250), this,
               &GmailPreviewPopover::Read);
}

void GmailPreviewPopover::Exit(views::View& tile) {
  if (tile_.view() != &tile) {
    return;
  }
  if (!widget_) {
    Close();
  } else {
    CheckPointer();
  }
}

void GmailPreviewPopover::Read() {
  auto* tile = tile_.view();
  if (!tile || !tile->IsDrawn() || !tile->GetWidget()->IsActive() ||
      !tile->IsMouseHovered()) {
    return Close();
  }
  auto* frame = GmailFrame(
      BrowserWorkspaceAdapter::ForWindow(tile->GetWidget()->GetNativeWindow()),
      item_);
  if (!frame) {
    return Close();
  }
  document_ = frame->GetWeakDocumentPtr();
  delay_.Start(FROM_HERE, base::Seconds(2), this, &GmailPreviewPopover::Close);
  frame->ExecuteJavaScriptInIsolatedWorld(
      kReadInbox,
      base::BindOnce(&GmailPreviewPopover::Show, weak_factory_.GetWeakPtr()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void GmailPreviewPopover::Show(base::Value result) {
  delay_.Stop();
  auto* tile = tile_.view();
  const auto* rows = result.GetIfList();
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (!tile || !tile->IsDrawn() || !tile->GetWidget()->IsActive() ||
      !tile->IsMouseHovered() || !frame || !frame->IsActive() || !rows ||
      rows->empty() || rows->size() > 5) {
    return Close();
  }
  auto panel = std::make_unique<InboxPanel>(dark_);
  int y = 5;
  for (const auto& value : *rows) {
    const auto* row = value.GetIfDict();
    const int index = row ? row->FindInt("index").value_or(-1) : -1;
    if (index < 0 || index >= 50) {
      return Close();
    }
    panel
        ->AddChildView(std::make_unique<MessageButton>(
            base::BindRepeating(&GmailPreviewPopover::Open,
                                weak_factory_.GetWeakPtr(), index),
            *row, dark_))
        ->SetBounds(5, y, kWidth - 10, kRowHeight);
    y += kRowHeight;
  }
  panel
      ->AddChildView(std::make_unique<ComposeButton>(base::BindRepeating(
          &GmailPreviewPopover::Open, weak_factory_.GetWeakPtr(), kCompose)))
      ->SetBounds(kWidth - 42, y + 2, 32, 32);
  auto* parent = tile->GetWidget();
  const gfx::Rect anchor = tile->GetBoundsInScreen();
  const gfx::Rect work =
      display::Screen::Get()
          ->GetDisplayNearestWindow(parent->GetNativeWindow())
          .work_area();
  gfx::Rect bounds(anchor.right() + 5, anchor.y(), kWidth, y + 44);
  bounds.AdjustToFit(work);
  if (bounds.x() <= anchor.right() || bounds.height() < y + 44) {
    return Close();
  }
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.SetParent(parent);
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.activatable = views::Widget::InitParams::Activatable::kNo;
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
  params.name = "MyarcGmailPreview";
  widget_ = std::make_unique<views::Widget>(std::move(params));
  widget_->SetContentsView(std::move(panel));
  widget_->SetBounds(bounds);
  ApplyWidgetGlass(*widget_, GlassMaterial::kPopover, kRadius, dark_);
  widget_->ShowInactive();
  pointer_.Start(FROM_HERE, base::Milliseconds(45), this,
                 &GmailPreviewPopover::CheckPointer);
}

void GmailPreviewPopover::CheckPointer() {
  auto* tile = tile_.view();
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (!tile || !tile->IsDrawn() || !tile->GetWidget()->IsActive() || !frame ||
      !frame->IsActive() || !widget_->IsVisible()) {
    return Close();
  }
  const auto point = display::Screen::Get()->GetCursorScreenPoint();
  if (tile->GetBoundsInScreen().Contains(point) ||
      widget_->GetWindowBoundsInScreen().Contains(point)) {
    delay_.Stop();
  } else if (!delay_.IsRunning()) {
    delay_.Start(FROM_HERE, base::Milliseconds(180), this,
                 &GmailPreviewPopover::Close);
  }
}

void GmailPreviewPopover::OnEvent(const ui::Event& event) {
  if (event.IsKeyEvent() && event.AsKeyEvent()->key_code() != ui::VKEY_ESCAPE) {
    return;
  }
  if (widget_ && event.type() == ui::EventType::kMousePressed &&
      event.AsMouseEvent()->IsOnlyLeftMouseButton()) {
    const auto point = display::Screen::Get()->GetCursorScreenPoint();
    for (views::View* button : widget_->GetContentsView()->children()) {
      if (button->GetBoundsInScreen().Contains(point)) {
        return;
      }
    }
  }
  Close();
}

void GmailPreviewPopover::Open(int index) {
  auto* tile = tile_.view();
  auto* adapter = tile && tile->GetWidget()
                      ? BrowserWorkspaceAdapter::ForWindow(
                            tile->GetWidget()->GetNativeWindow())
                      : nullptr;
  const auto document = document_;
  const auto item = item_;
  Close();
  auto* frame = document.AsRenderFrameHostIfValid();
  if (!frame || frame != GmailFrame(adapter, item) ||
      !adapter->ActivateItem(item).ok) {
    return;
  }
  frame = document.AsRenderFrameHostIfValid();
  if (!frame || !frame->IsActive()) {
    return;
  }
  frame->ExecuteJavaScriptInIsolatedWorld(
      index == kCompose ? kComposeScript
                        : u"globalThis.myarcOpenGmailRow?.(" +
                              base::NumberToString16(index) + u")",
      base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void GmailPreviewPopover::Close() {
  weak_factory_.InvalidateWeakPtrs();
  delay_.Stop();
  pointer_.Stop();
  monitor_.reset();
  tile_.SetView(nullptr);
  document_ = {};
  widget_.reset();
}

}  // namespace myarc
