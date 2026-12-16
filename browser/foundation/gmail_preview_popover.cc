#include "myarc/gmail_preview_popover.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "cc/paint/paint_flags.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "myarc/browser_workspace_adapter.h"
#include "myarc/calendar_preview_popover.h"
#include "myarc/glass_mac.h"
#include "myarc/icons.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/event_monitor.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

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
  const candidates = []
  const refs = new Map()
  const thread = row => row.querySelector('[data-legacy-thread-id]')?.getAttribute('data-legacy-thread-id') || row.id
  const shown = node => node.checkVisibility({visibilityProperty: true})
  const visible = (row, rect = row.getBoundingClientRect?.()) =>
    row.matches('tr.zA') && shown(row) && (!rect || (rect.height > 0 && rect.width > 0))
  for (let index = 0; index < 50; ++index) {
    const row = rows[index]
    if (!row) break
    const rect = row.getBoundingClientRect?.()
    if (!visible(row, rect)) continue
    const senderNode = row.querySelector('.yW [name], .yW, .zF, .yP')
    const sender = clean(senderNode?.getAttribute('name') || senderNode?.textContent)
    const subject = clean(row.querySelector('.bog')?.textContent)
    if (!sender && !subject) continue
    const date = row.querySelector('.xW [title], td.xW span[title]') ||
      row.querySelector('.xW [aria-label], .xW[aria-label]')
    const ts = Date.parse(clean(date?.getAttribute('title') || date?.getAttribute('aria-label')))
    candidates.push({row, index, sender, subject, ts, top: rect?.top ?? index})
  }
  candidates.sort((a, b) => {
    if (Number.isFinite(a.ts) && Number.isFinite(b.ts) && a.ts !== b.ts) return b.ts - a.ts
    return a.top - b.top || a.index - b.index
  })
  const messages = candidates.slice(0, 5).map(({row, index, sender, subject}) => {
    refs.set(index, {node: new WeakRef(row), id: thread(row)})
    return {index, sender, subject, unread: row.classList.contains('zE'),
      time: clean(row.querySelector('.xW')?.textContent),
      snippet: clean(row.querySelector('.y2')?.textContent).replace(/^[-–]\s*/, '')}
  })
  const trash = (row, valid) => {
    for (const type of ['mouseenter', 'mouseover']) {
      row.dispatchEvent(new MouseEvent(type, {bubbles: type === 'mouseover'}))
    }
    if (!valid()) return false
    const button = row.querySelector('[data-tooltip="Delete"], [aria-label="Delete"], li[data-tooltip="Delete"]')
    if (button) {
      button.click()
      return true
    }
    // Never apply a toolbar action to an existing selection.
    const box = row.querySelector('[role="checkbox"]')
    const selected = () => document.querySelectorAll('tr.zA [role="checkbox"][aria-checked="true"]')
    if (!box || box.getAttribute('aria-checked') !== 'false' || selected().length) return false
    box.click()
    const checked = selected()
    const buttons = [...document.querySelectorAll('[act="10"], [role="toolbar"] [aria-label="Delete"], [role="toolbar"] [data-tooltip="Delete"]')]
      .filter(node => !node.closest('tr.zA') && shown(node) && node.getAttribute('aria-disabled') !== 'true')
    if (valid() && checked.length === 1 && checked[0] === box && buttons.length === 1) {
      buttons[0].click()
      return true
    }
    if (valid() && box.getAttribute('aria-checked') === 'true') box.click()
    return false
  }
  globalThis.myarcOpenGmailRow = (index, action) => {
    const ref = refs.get(index)
    const row = ref?.node.deref()
    // Gmail's live collection shifts when a previous Delete completes.
    const valid = () => {
      let position = index
      for (const [i, earlier] of refs) {
        if (i < index && earlier.deleted && !earlier.node.deref()?.isConnected) --position
      }
      return row && !ref.deleted && rows[position] === row && visible(row) && ref.id && ref.id === thread(row)
    }
    if (!valid()) return false
    if (action === 'delete') {
      ref.deleted = trash(row, valid)
      return ref.deleted
    }
    if (action === 'reply') {
      const replies = () => [...document.querySelectorAll('[aria-label="Reply"], [data-tooltip^="Reply"]')]
        .filter(node => shown(node) && !node.closest('tr.zA') && !/^Reply all/i.test(node.dataset.tooltip || ''))
      const previous = new Set(replies())
      const start = location.href
      const deadline = performance.now() + 1500
      let target
      const current = globalThis.myarcOpenGmailRow
      const poll = () => {
        if (performance.now() > deadline || globalThis.myarcOpenGmailRow !== current) return
        if (location.href !== start) target ??= location.href
        if (target && location.href !== target) return
        const reply = replies().findLast(node => !previous.has(node))
        if (reply) reply.click()
        else setTimeout(poll, 75)
      }
      row.click()
      setTimeout(poll, 75)
    } else {
      row.click()
    }
    return true
  }
  return messages
})())JS";

constexpr char16_t kComposeScript[] =
    uR"JS((() => {
  const compose = document.querySelector('[gh="cm"]')
  if (compose) compose.click()
  else location.hash = 'inbox?compose=new'
})())JS";

content::RenderFrameHost* PreviewFrame(BrowserWorkspaceAdapter* adapter,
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
                 SidebarPreviewPopover::Supports(url)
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

class RowActionButton final : public views::Button {
  METADATA_HEADER(RowActionButton, views::Button)
 public:
  RowActionButton(PressedCallback callback,
                  SkColor ink,
                  bool trash,
                  const std::u16string& sender)
      : Button(std::move(callback)), ink_(ink), trash_(trash) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    SetTooltipText(trash ? u"Delete" : u"Reply");
    GetViewAccessibility().SetName(
        (trash ? u"Delete message from " : u"Reply to ") + sender);
    SetVisible(false);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const bool hot = GetState() == STATE_HOVERED || GetState() == STATE_PRESSED;
    if (hot) {
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setColor(SkColorSetA(ink_, 26));
      canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), 7, flags);
    }
    const auto color = hot && trash_ ? SkColorSetRGB(0xFF, 0x5A, 0x5F)
                                     : SkColorSetA(ink_, hot ? 255 : 180);
    canvas->DrawImageInt(
        gfx::CreateVectorIcon(trash_ ? kTrashIcon : kReplyIcon, 16, color),
        4, 4);
  }

 private:
  const SkColor ink_;
  const bool trash_;
};
BEGIN_METADATA(RowActionButton)
END_METADATA

class MessageButton final : public views::Button,
                            public views::FocusChangeListener {
  METADATA_HEADER(MessageButton, views::Button)
 public:
  MessageButton(PressedCallback callback,
                PressedCallback reply,
                PressedCallback trash,
                const base::DictValue& row,
                bool dark)
      : Button(std::move(callback)),
        sender_(Field(row, "sender")),
        time_(Field(row, "time")),
        subject_(Field(row, "subject")),
        snippet_(Field(row, "snippet")),
        unread_(row.FindBool("unread").value_or(false)),
        ink_(dark ? SK_ColorWHITE : SK_ColorBLACK) {
    SetNotifyEnterExitOnChild(true);
    SetFocusBehavior(FocusBehavior::ALWAYS);
    reply_ = AddChildView(std::make_unique<RowActionButton>(
        std::move(reply), ink_, false, sender_));
    trash_ = AddChildView(std::make_unique<RowActionButton>(
        std::move(trash), ink_, true, sender_));
    reply_->SetBounds(kWidth - 68, 3, 24, 24);
    trash_->SetBounds(kWidth - 42, 3, 24, 24);
    GetViewAccessibility().SetName((unread_ ? u"Unread, " : u"") + sender_ +
                                   u", " + time_ + u", " + subject_ + u", " +
                                   snippet_);
  }

  void AddedToWidget() override {
    Button::AddedToWidget();
    focus_observation_.Observe(GetFocusManager());
  }
  void RemovedFromWidget() override {
    focus_observation_.Reset();
    Button::RemovedFromWidget();
  }
  void WillClearFocusManager() override {
    focus_observation_.Reset();
    Button::WillClearFocusManager();
  }
  void OnDidChangeFocus(views::View*, views::View*) override {
    UpdateActions();
  }
  void StateChanged(ButtonState old_state) override {
    Button::StateChanged(old_state);
    UpdateActions();
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    if (reply_->GetVisible()) {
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
    if (!reply_->GetVisible()) {
      canvas->DrawStringRectWithFlags(
          time_, Font(12, gfx::Font::Weight::NORMAL), muted,
          gfx::Rect(left + w - 76, 7, 76, 18), gfx::Canvas::TEXT_ALIGN_RIGHT);
    }
    canvas->DrawStringRectWithFlags(
        subject_, Font(13, gfx::Font::Weight::MEDIUM), ink_,
        gfx::Rect(left, 25, w, 18), gfx::Canvas::TEXT_ALIGN_LEFT);
    canvas->DrawStringRectWithFlags(
        snippet_, Font(12, gfx::Font::Weight::NORMAL), muted,
        gfx::Rect(left, 43, w, 32),
        gfx::Canvas::TEXT_ALIGN_LEFT | gfx::Canvas::MULTI_LINE);
  }

 private:
  void UpdateActions() {
    const bool show =
        GetState() == STATE_HOVERED || GetState() == STATE_PRESSED ||
        (GetFocusManager() && Contains(GetFocusManager()->GetFocusedView()));
    reply_->SetVisible(show);
    trash_->SetVisible(show);
    SchedulePaint();
  }

  raw_ptr<RowActionButton> reply_;
  raw_ptr<RowActionButton> trash_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_observation_{this};
  const std::u16string sender_, time_, subject_, snippet_;
  const bool unread_;
  const SkColor ink_;
};
BEGIN_METADATA(MessageButton)
END_METADATA

class ComposeButton final : public views::Button {
  METADATA_HEADER(ComposeButton, views::Button)
 public:
  ComposeButton(PressedCallback callback, bool calendar)
      : Button(std::move(callback)) {
    const auto* label = calendar ? u"Create event" : u"Compose";
    GetViewAccessibility().SetName(label);
    SetTooltipText(label);
    SetFocusBehavior(FocusBehavior::ALWAYS);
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

SidebarPreviewPopover::SidebarPreviewPopover() = default;
SidebarPreviewPopover::~SidebarPreviewPopover() = default;

bool SidebarPreviewPopover::Supports(const GURL& url) {
  return url.SchemeIs("https") && (url.host() == "mail.google.com" ||
                                   url.host() == "calendar.google.com");
}

void SidebarPreviewPopover::Enter(views::View& tile, uint64_t item, bool dark) {
  if (tile_.view() == &tile && widget_ && item_ == item) {
    delay_.Stop();
    if (exiting_) {
      Transition(true);
    }
    return;
  }
  Reset();
  tile_.SetView(&tile);
  item_ = item;
  dark_ = dark;
  monitor_ = views::EventMonitor::CreateApplicationMonitor(
      this, tile.GetWidget()->GetNativeWindow(),
      {ui::EventType::kMousePressed, ui::EventType::kMousewheel,
       ui::EventType::kScroll, ui::EventType::kKeyPressed,
       ui::EventType::kTouchPressed});
  delay_.Start(FROM_HERE, base::Milliseconds(250), this,
               &SidebarPreviewPopover::Read);
}

void SidebarPreviewPopover::Exit(views::View& tile) {
  if (tile_.view() != &tile) {
    return;
  }
  if (!widget_) {
    Close();
  } else {
    CheckPointer();
  }
}

void SidebarPreviewPopover::Read() {
  auto* tile = tile_.view();
  if (!tile || !tile->IsDrawn() || !tile->GetWidget()->IsActive() ||
      !tile->IsMouseHovered()) {
    return Close();
  }
  auto* frame = PreviewFrame(
      BrowserWorkspaceAdapter::ForWindow(tile->GetWidget()->GetNativeWindow()),
      item_);
  if (!frame) {
    return Close();
  }
  calendar_ = frame->GetLastCommittedURL().host() == "calendar.google.com";
  document_ = frame->GetWeakDocumentPtr();
  delay_.Start(FROM_HERE, base::Seconds(2), this,
               &SidebarPreviewPopover::Close);
  frame->ExecuteJavaScriptInIsolatedWorld(
      calendar_ ? kReadCalendar : kReadInbox,
      base::BindOnce(&SidebarPreviewPopover::Show, weak_factory_.GetWeakPtr()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void SidebarPreviewPopover::Show(base::Value result) {
  delay_.Stop();
  auto* tile = tile_.view();
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (!tile || !tile->IsDrawn() || !tile->GetWidget()->IsActive() ||
      !tile->IsMouseHovered() || !frame || !frame->IsActive()) {
    return Close();
  }
  if (calendar_) {
    auto panel = CalendarPanel(
        result, dark_,
        base::BindRepeating(&SidebarPreviewPopover::RunAction,
                            weak_factory_.GetWeakPtr(), Action::kOpen));
    if (!panel) {
      return Close();
    }
    const int height = panel->height();
    return ShowPanel(std::move(panel), height);
  }
  const auto* rows = result.GetIfList();
  if (!rows || rows->empty() || rows->size() > 5) {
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
    const auto bind = [this, index](Action action) {
      return base::BindRepeating(&SidebarPreviewPopover::RunAction,
                                 weak_factory_.GetWeakPtr(), action, index,
                                 GURL());
    };
    auto* message = panel->AddChildView(std::make_unique<MessageButton>(
        bind(Action::kOpen), bind(Action::kReply), bind(Action::kDelete), *row,
        dark_));
    message->SetID(index + 1);
    message->SetBounds(5, y, kWidth - 10, kRowHeight);
    y += kRowHeight;
  }
  ShowPanel(std::move(panel), y);
}

void SidebarPreviewPopover::ShowPanel(std::unique_ptr<views::View> panel,
                                      int y) {
  auto* tile = tile_.view();
  panel
      ->AddChildView(std::make_unique<ComposeButton>(
          base::BindRepeating(&SidebarPreviewPopover::RunAction,
                              weak_factory_.GetWeakPtr(), Action::kOpen,
                              kCompose, GURL()),
          calendar_))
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
  params.activatable = views::Widget::InitParams::Activatable::kYes;
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
  params.name = calendar_ ? "MyarcCalendarPreview" : "MyarcGmailPreview";
  widget_ = std::make_unique<views::Widget>(std::move(params));
  widget_->SetContentsView(std::move(panel));
  // Move the native window so the glass and shadow travel with the content.
  widget_->SetVisibilityChangedAnimationsEnabled(false);
  bounds_ = bounds;
  resting_x_ = bounds.x();
  const bool instant = gfx::Animation::PrefersReducedMotion();
  bounds_.Offset(instant ? 0 : -6, 0);
  opacity_ = instant ? 1 : 0;
  widget_->SetBounds(bounds_);
  widget_->SetOpacity(opacity_);
  ApplyWidgetGlass(*widget_, GlassMaterial::kPopover, kRadius, dark_);
  widget_->ShowInactive();
  if (!instant) {
    Transition(true);
  }
  pointer_.Start(FROM_HERE, base::Milliseconds(45), this,
                 &SidebarPreviewPopover::CheckPointer);
}

void SidebarPreviewPopover::CheckPointer() {
  auto* tile = tile_.view();
  auto* frame = document_.AsRenderFrameHostIfValid();
  if (!tile || !tile->IsDrawn() || !frame || !frame->IsActive() ||
      !widget_->IsVisible() ||
      (!tile->GetWidget()->IsActive() && !widget_->IsActive())) {
    return Close();
  }
  const auto point = display::Screen::Get()->GetCursorScreenPoint();
  if ((widget_->IsActive() && widget_->GetFocusManager()->GetFocusedView()) ||
      tile->GetBoundsInScreen().Contains(point) ||
      widget_->GetWindowBoundsInScreen().Contains(point)) {
    delay_.Stop();
    if (exiting_) {
      Transition(true);
    }
  } else if (!exiting_ && !delay_.IsRunning()) {
    delay_.Start(FROM_HERE, base::Milliseconds(180),
                 base::BindOnce(&SidebarPreviewPopover::Transition,
                                weak_factory_.GetWeakPtr(), false));
  }
}

void SidebarPreviewPopover::OnEvent(const ui::Event& event) {
  if (event.IsKeyEvent() && event.AsKeyEvent()->key_code() != ui::VKEY_ESCAPE) {
    // ShowInactive keeps hover from taking focus. Tab opts into the popup.
    if (widget_ && !widget_->IsActive() &&
        event.AsKeyEvent()->key_code() == ui::VKEY_TAB &&
        !event.AsKeyEvent()->IsControlDown() &&
        !event.AsKeyEvent()->IsAltDown() &&
        !event.AsKeyEvent()->IsCommandDown()) {
      widget_->Activate();
      widget_->GetContentsView()->children().front()->RequestFocus();
    }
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

void SidebarPreviewPopover::RunAction(Action action, int index, GURL join) {
  auto* tile = tile_.view();
  auto* adapter = tile && tile->GetWidget()
                      ? BrowserWorkspaceAdapter::ForWindow(
                            tile->GetWidget()->GetNativeWindow())
                      : nullptr;
  const auto document = document_;
  const auto item = item_;
  auto* frame = document.AsRenderFrameHostIfValid();
  if (!frame || frame != PreviewFrame(adapter, item)) {
    return Close();
  }
  if (join.is_valid()) {
    Close();
    adapter->OpenInCurrentSpace(join);
    return;
  }
  const bool calendar = calendar_;
  const auto call = (calendar ? u"globalThis.myarcOpenCalendarEvent?.("
                              : u"globalThis.myarcOpenGmailRow?.(") +
                    base::NumberToString16(index);
  if (action == Action::kDelete) {
    frame->ExecuteJavaScriptInIsolatedWorld(
        call + u", 'delete')",
        base::BindOnce(&SidebarPreviewPopover::OnDeleted,
                       weak_factory_.GetWeakPtr(), index),
        ISOLATED_WORLD_ID_CHROME_INTERNAL);
    return;
  }
  Close();
  if (!adapter->ActivateItem(item).ok) {
    return;
  }
  frame = document.AsRenderFrameHostIfValid();
  if (!frame || !frame->IsActive()) {
    return;
  }
  frame->ExecuteJavaScriptInIsolatedWorld(
      index == kCompose
          ? (calendar ? kCreateEvent : kComposeScript)
          : call + (action == Action::kReply ? u", 'reply')" : u")"),
      base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void SidebarPreviewPopover::OnDeleted(int index, base::Value result) {
  if (!result.is_bool() || !result.GetBool()) {
    return;
  }
  auto* panel = widget_->GetContentsView();
  auto* row = panel->GetViewByID(index + 1);
  if (!row) {
    return;
  }
  const int y = row->y();
  panel->RemoveChildViewT(row);
  if (panel->children().size() == 1) {  // Only Compose remains.
    return Close();
  }
  for (views::View* child : panel->children()) {
    if (child->y() > y) {
      child->SetY(child->y() - kRowHeight);
    }
  }
  bounds_.set_height(bounds_.height() - kRowHeight);
  widget_->SetBounds(bounds_);
}

void SidebarPreviewPopover::Transition(bool show) {
  slide_.Reset();
  exiting_ = !show;
  start_opacity_ = opacity_;
  start_x_ = bounds_.x();
  slide_.SetTweenType(show ? gfx::Tween::FAST_OUT_SLOW_IN
                           : gfx::Tween::FAST_OUT_LINEAR_IN);
  slide_.SetSlideDuration(gfx::Animation::PrefersReducedMotion()
                              ? base::TimeDelta()
                              : base::Milliseconds(show ? 150 : 110));
  slide_.Show();
}

void SidebarPreviewPopover::AnimationProgressed(const gfx::Animation* animation) {
  const int x =
      animation->CurrentValueBetween(start_x_, resting_x_ - (exiting_ ? 4 : 0));
  if (bounds_.x() != x) {
    bounds_.set_x(x);
    widget_->SetBounds(bounds_);
  }
  opacity_ = static_cast<float>(
      animation->CurrentValueBetween(start_opacity_, exiting_ ? 0.0 : 1.0));
  widget_->SetOpacity(opacity_);
}

void SidebarPreviewPopover::AnimationEnded(const gfx::Animation* animation) {
  if (exiting_) {
    Reset();
  }
}

void SidebarPreviewPopover::Close() {
  StopTracking();
  if (widget_ && !exiting_) {
    Transition(false);
  }
}

void SidebarPreviewPopover::StopTracking() {
  weak_factory_.InvalidateWeakPtrs();
  delay_.Stop();
  pointer_.Stop();
  monitor_.reset();
  tile_.SetView(nullptr);
  document_ = {};
}

void SidebarPreviewPopover::Reset() {
  StopTracking();
  slide_.Reset();
  exiting_ = false;
  widget_.reset();
}

}  // namespace myarc
