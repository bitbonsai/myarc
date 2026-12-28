#include "myarc/gmail_preview_popover.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "build/build_config.h"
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
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/event_monitor.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace myarc {
namespace {

constexpr int kWidth = 280;
constexpr int kRowHeight = 76;
constexpr int kMaxInboxHeight = 296;
constexpr int kMaxMessages = 20;
constexpr int kRadius = 15;
constexpr int kCompose = -1;
constexpr int kScrollId = 1000;
constexpr int kComposeId = 1001;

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
  const messages = candidates.slice(0, 20).map(({row, index, sender, subject}) => {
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

constexpr char16_t kReadHey[] =
    uR"JS((() => {
  const clean = value => (value || '').slice(0, 160)
    .replace(/[\x00-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069]/g, ' ')
    .replace(/\s*•\s*and\s+/g, ' • ')
    .replace(/\s+/g, ' ').trim()
  const shown = node => node.checkVisibility({visibilityProperty: true})
  const visible = (row, rect = row.getBoundingClientRect?.()) =>
    shown(row) && (!rect || (rect.height > 0 && rect.width > 0))
  const bodies = [...document.querySelectorAll('.posting__body')]
  const found = bodies.length
    ? bodies
    : [...document.querySelectorAll('article.posting, [data-posting-id]')]
  const rows = found.length ? found
    : [...document.querySelectorAll('a[href*="/topics/"]')]
        .map(link => link.closest('.posting__body, article, li, tr, div') || link)
  const seen = new Set()
  const seenIds = new Set()
  const refs = new Map()
  const messages = []
  for (let index = 0; index < rows.length && messages.length < 20 && index < 60; ++index) {
    const row = rows[index]
    if (!row || seen.has(row) || !visible(row)) continue
    seen.add(row)
    const link = row.matches('a[href]')
      ? row
      : row.querySelector('a.posting__link, a.permalink, a[href*="/topics/"], a[href]')
    const avatar = row.querySelector('.posting__avatar img[alt]')
    const sender = clean(
      row.querySelector('.posting__sender, .posting__author, .posting__from, [data-sender], .avatar__name')?.textContent ||
      avatar?.getAttribute('alt'))
    const subject = clean(
      row.querySelector('.posting__title, .posting__headline, .posting__subject, h2, h3')?.textContent ||
      link?.textContent)
    if (!sender && !subject) continue
    const snippet = clean(
      row.querySelector('.posting__summary, .posting__excerpt, .posting__snippet, p')?.textContent)
    const time = clean(row.querySelector('time, .posting__time, .posting__date')?.textContent)
    const unread = !!row.querySelector('.posting__status--unseen, .posting--unseen, [data-unseen="true"]') ||
      row.classList.contains('posting--unseen') ||
      row.matches('[data-unseen="true"], .unseen') ||
      !!row.closest?.('.posting--unseen, [data-unseen="true"]')
    const id = row.getAttribute('data-posting-id') || link?.getAttribute('href') || row.id || subject
    if (seenIds.has(id)) continue
    seenIds.add(id)
    refs.set(index, {node: new WeakRef(row), link: link ? new WeakRef(link) : null, id})
    messages.push({index, sender: sender || 'HEY', subject, snippet, time, unread})
  }
  globalThis.myarcOpenHeyRow = index => {
    const ref = refs.get(index)
    const row = ref?.node.deref()
    if (!row?.isConnected || !visible(row)) return false
    const link = ref.link?.deref()
    const target = link?.isConnected ? link : row
    const id = row.getAttribute('data-posting-id') || link?.getAttribute('href') || row.id ||
      clean(row.querySelector('.posting__title, .posting__headline, .posting__subject, h2, h3')?.textContent || link?.textContent)
    if (!ref.id || id !== ref.id) return false
    target.click()
    return true
  }
  return messages
})())JS";

constexpr char16_t kHeyCompose[] =
    uR"JS((() => {
  const compose = document.querySelector('a[href="/messages/new"], a[href*="/messages/new"], [data-hotkey="c"]')
  if (compose) compose.click()
  else location.assign('/messages/new')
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
                bool dark,
                bool has_actions)
      : Button(std::move(callback)),
        has_actions_(has_actions),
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

  void StartDelete(base::RepeatingClosure on_step, base::OnceClosure on_done) {
    if (deleting_) {
      return;
    }
    deleting_ = true;
    SetEnabled(false);
    reply_->SetVisible(false);
    trash_->SetVisible(false);
    if (gfx::Animation::PrefersReducedMotion()) {
      std::move(on_done).Run();
      return;
    }
    on_delete_step_ = std::move(on_step);
    on_delete_done_ = std::move(on_done);
    delete_anim_.SetTweenType(gfx::Tween::LINEAR);
    delete_anim_.SetSlideDuration(base::Milliseconds(290));
    delete_anim_.Show();
  }

  void AnimationProgressed(const gfx::Animation* animation) override {
    if (animation != &delete_anim_) {
      Button::AnimationProgressed(animation);
      return;
    }
    delete_t_ = static_cast<float>(animation->GetCurrentValue());
    int h = kRowHeight;
    if (delete_t_ < 0.45f) {
      const float p = static_cast<float>(gfx::Tween::CalculateValue(
          gfx::Tween::FAST_OUT_SLOW_IN, delete_t_ / 0.45f));
      h = std::max(8, static_cast<int>(kRowHeight - (kRowHeight - 8) * p));
    } else if (delete_t_ < 0.80f) {
      h = 8;
    } else {
      const float p = static_cast<float>(gfx::Tween::CalculateValue(
          gfx::Tween::FAST_OUT_LINEAR_IN, (delete_t_ - 0.80f) / 0.20f));
      h = std::max(0, static_cast<int>(8 * (1.0f - p)));
    }
    SetSize(gfx::Size(width(), h));
    SchedulePaint();
    if (on_delete_step_) {
      on_delete_step_.Run();
    }
  }

  void AnimationEnded(const gfx::Animation* animation) override {
    if (animation != &delete_anim_) {
      Button::AnimationEnded(animation);
      return;
    }
    if (on_delete_done_) {
      std::move(on_delete_done_).Run();
    }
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
    if (deleting_) {
      PaintDeleteFrame(canvas);
      return;
    }
    PaintMessage(canvas, 255);
  }

 private:
  void PaintMessage(gfx::Canvas* canvas, uint8_t alpha) {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    if (!deleting_ && (reply_->GetVisible() ||
                       (!has_actions_ && (GetState() == STATE_HOVERED ||
                                          GetState() == STATE_PRESSED)))) {
      flags.setColor(SkColorSetA(ink_, 22));
      canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), 10, flags);
    }
    if (unread_) {
      flags.setColor(SkColorSetA(SkColorSetRGB(0xE5, 0x48, 0x4D), alpha));
      canvas->DrawCircle(gfx::Point(8, 15), 3, flags);
    }
    constexpr int left = 16;
    const int w = width() - left - 12;
    const auto primary = SkColorSetA(ink_, alpha);
    const auto muted = SkColorSetA(ink_, static_cast<uint8_t>(alpha * 160 / 255));
    canvas->DrawStringRectWithFlags(sender_, Font(13, gfx::Font::Weight::BOLD),
                                    primary, gfx::Rect(left, 6, w - 72, 17),
                                    gfx::Canvas::TEXT_ALIGN_LEFT);
    if (deleting_ || !reply_->GetVisible()) {
      canvas->DrawStringRectWithFlags(
          time_, Font(12, gfx::Font::Weight::NORMAL), muted,
          gfx::Rect(left + w - 70, 6, 70, 17), gfx::Canvas::TEXT_ALIGN_RIGHT);
    }
    canvas->DrawStringRectWithFlags(
        subject_, Font(13, gfx::Font::Weight::MEDIUM), primary,
        gfx::Rect(left, 23, w, 17), gfx::Canvas::TEXT_ALIGN_LEFT);
    canvas->DrawStringRectWithFlags(
        snippet_, Font(12, gfx::Font::Weight::NORMAL), muted,
        gfx::Rect(left, 40, w, 30),
        gfx::Canvas::TEXT_ALIGN_LEFT | gfx::Canvas::MULTI_LINE);
  }

  void PaintDeleteFrame(gfx::Canvas* canvas) {
    const float cy = height() * 0.5f;
    const float cx = width() * 0.5f;
    const float max_w = std::max(4.0f, static_cast<float>(width() - 20));
    cc::PaintFlags flags;
    flags.setAntiAlias(true);

    if (delete_t_ < 0.45f) {
      // Phase 1: vertical squash into a glowing horizontal scanline.
      const float p = static_cast<float>(gfx::Tween::CalculateValue(
          gfx::Tween::FAST_OUT_SLOW_IN, delete_t_ / 0.45f));
      const float scale_y = std::max(0.03f, 1.0f - p);
      const auto content_alpha =
          static_cast<uint8_t>(std::clamp(1.0f - p * 1.15f, 0.0f, 1.0f) * 255);
      if (content_alpha > 0) {
        canvas->Save();
        canvas->Translate(gfx::Vector2d(0, height() / 2));
        canvas->Scale(1.0f, scale_y);
        canvas->Translate(gfx::Vector2d(0, -kRowHeight / 2));
        PaintMessage(canvas, content_alpha);
        canvas->Restore();
      }
      const auto line_alpha = static_cast<uint8_t>(std::clamp(p * 1.2f, 0.0f, 1.0f) * 235);
      flags.setColor(SkColorSetA(ink_, static_cast<uint8_t>(line_alpha * 0.25f)));
      canvas->DrawRoundRect(gfx::RectF(cx - max_w * 0.5f, cy - 3.0f, max_w, 6.0f),
                            3.0f, flags);
      flags.setColor(SkColorSetA(ink_, line_alpha));
      canvas->DrawRoundRect(gfx::RectF(cx - max_w * 0.5f, cy - 1.0f, max_w, 2.0f),
                            1.0f, flags);
    } else if (delete_t_ < 0.80f) {
      // Phase 2: horizontal scanline collapses symmetrically to a center dot.
      const float p = static_cast<float>(gfx::Tween::CalculateValue(
          gfx::Tween::FAST_OUT_SLOW_IN, (delete_t_ - 0.45f) / 0.35f));
      const float w = 4.0f + (max_w - 4.0f) * (1.0f - p);
      const float h = 2.0f + 2.0f * p;
      flags.setColor(SkColorSetA(ink_, 70));
      canvas->DrawRoundRect(
          gfx::RectF(cx - w * 0.5f - 2.0f, cy - h * 0.5f - 2.0f, w + 4.0f, h + 4.0f),
          (h + 4.0f) * 0.5f, flags);
      flags.setColor(SkColorSetA(ink_, 250));
      canvas->DrawRoundRect(gfx::RectF(cx - w * 0.5f, cy - h * 0.5f, w, h),
                            h * 0.5f, flags);
    } else {
      // Phase 3: center dot blinks out as the final gap closes.
      const float p = static_cast<float>(gfx::Tween::CalculateValue(
          gfx::Tween::FAST_OUT_LINEAR_IN, (delete_t_ - 0.80f) / 0.20f));
      const float r = 2.5f * (1.0f - p);
      const auto a = static_cast<uint8_t>((1.0f - p) * 250);
      if (r > 0.2f && a > 0) {
        flags.setColor(SkColorSetA(ink_, a));
        canvas->DrawCircle(gfx::PointF(cx, cy), r, flags);
      }
    }
  }

  void UpdateActions() {
    if (deleting_) {
      return;
    }
    const bool show =
        has_actions_ &&
        (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED ||
         (GetFocusManager() && Contains(GetFocusManager()->GetFocusedView())));
    reply_->SetVisible(show);
    trash_->SetVisible(show);
    SchedulePaint();
  }

  raw_ptr<RowActionButton> reply_;
  raw_ptr<RowActionButton> trash_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_observation_{this};
  gfx::SlideAnimation delete_anim_{this};
  bool deleting_ = false;
  float delete_t_ = 0.0f;
  base::RepeatingClosure on_delete_step_;
  base::OnceClosure on_delete_done_;
  const bool has_actions_;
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

class InboxList final : public views::View {
  METADATA_HEADER(InboxList, views::View)
 public:
  explicit InboxList(bool dark) : dark_(dark) {}
  void OnPaint(gfx::Canvas* canvas) override {
    const auto line = SkColorSetA(dark_ ? SK_ColorWHITE : SK_ColorBLACK, 26);
    const auto& items = children();
    for (size_t i = 0; i + 1 < items.size(); ++i) {
      if (items[i]->height() > 0) {
        canvas->FillRect(gfx::Rect(18, items[i]->bounds().bottom(),
                                   width() - 36, 1),
                         line);
      }
    }
  }

 private:
  const bool dark_;
};
BEGIN_METADATA(InboxList)
END_METADATA

class InboxPanel final : public views::View {
  METADATA_HEADER(InboxPanel, views::View)
 public:
  explicit InboxPanel(bool dark) : dark_(dark) {}
  void OnPaint(gfx::Canvas* canvas) override {
    PaintGlassSurface(canvas, gfx::RectF(GetLocalBounds()), kRadius,
                      {.dark = dark_, .ambient_glow = false, .rim = true});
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
                                   url.host() == "calendar.google.com" ||
                                   url.host() == "app.hey.com");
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
  const auto host = frame->GetLastCommittedURL().host();
  kind_ = host == "calendar.google.com"
              ? Kind::kCalendar
              : (host == "app.hey.com" ? Kind::kHey : Kind::kGmail);
  document_ = frame->GetWeakDocumentPtr();
  delay_.Start(FROM_HERE, base::Seconds(2), this,
               &SidebarPreviewPopover::Close);
  const char16_t* script = kind_ == Kind::kCalendar
                               ? kReadCalendar
                               : (kind_ == Kind::kHey ? kReadHey : kReadInbox);
  frame->ExecuteJavaScriptInIsolatedWorld(
      script,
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
  if (kind_ == Kind::kCalendar) {
    auto panel = CalendarPanel(
        result, dark_,
        base::BindRepeating(&SidebarPreviewPopover::RunAction,
                            weak_factory_.GetWeakPtr(), Action::kOpen));
    if (!panel) {
      return Close();
    }
    const int height = panel->height();
    return ShowPanel(std::move(panel), height + 44, height + 2);
  }
  const auto* rows = result.GetIfList();
  if (!rows || rows->empty() || rows->size() > kMaxMessages) {
    return Close();
  }
  auto panel = std::make_unique<InboxPanel>(dark_);
  auto list = std::make_unique<InboxList>(dark_);
  int y = 0;
  for (const auto& value : *rows) {
    const auto* row = value.GetIfDict();
    const int index = row ? row->FindInt("index").value_or(-1) : -1;
    if (index < 0 || index >= 60) {
      return Close();
    }
    const auto bind = [this, index](Action action) {
      return base::BindRepeating(&SidebarPreviewPopover::RunAction,
                                 weak_factory_.GetWeakPtr(), action, index,
                                 GURL());
    };
    auto* message = list->AddChildView(std::make_unique<MessageButton>(
        bind(Action::kOpen), bind(Action::kReply), bind(Action::kDelete), *row,
        dark_, kind_ == Kind::kGmail));
    message->SetID(index + 1);
    message->SetBounds(5, y, kWidth - 10, kRowHeight);
    y += kRowHeight;
  }
  const int list_height = y + 12;
  list->SetSize(gfx::Size(kWidth, list_height));
  const int viewport_height = std::min(list_height, kMaxInboxHeight);
  auto* scroll = panel->AddChildView(std::make_unique<views::ScrollView>());
  scroll->SetID(kScrollId);
  scroll->SetBackgroundColor(std::nullopt);
  scroll->SetDrawOverflowIndicator(false);
  scroll->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  scroll->SetVerticalScrollBarMode(views::ScrollView::ScrollBarMode::kEnabled);
  scroll->SetContents(std::move(list));
  scroll->SetBounds(0, 5, kWidth, viewport_height);
  const int total_height = std::max(viewport_height + 10, 96);
  panel->SetSize(gfx::Size(kWidth, total_height));
  ShowPanel(std::move(panel), total_height, total_height - 42);
}

void SidebarPreviewPopover::ShowPanel(std::unique_ptr<views::View> panel,
                                      int total_height,
                                      int compose_y) {
  auto* tile = tile_.view();
  const int width = panel->width() > 0 ? panel->width() : kWidth;
  auto* parent = tile->GetWidget();
#if BUILDFLAG(IS_MAC)
  const gfx::Rect work =
      display::Screen::Get()
          ->GetDisplayNearestWindow(parent->GetNativeWindow())
          .work_area();
#else
  // A Wayland window doesn't know where it is on the monitor: its coordinates
  // start at its own corner. So the preview stays inside the window instead.
  const gfx::Rect work = parent->GetClientAreaBoundsInScreen();
#endif
  // A short window shows fewer messages at once; the rest scroll.
  if (views::View* scroll = panel->GetViewByID(kScrollId);
      scroll && total_height > work.height()) {
    const int cut = std::min(total_height - work.height(),
                             std::max(0, scroll->height() - kRowHeight));
    scroll->SetSize(gfx::Size(scroll->width(), scroll->height() - cut));
    total_height -= cut;
    compose_y -= cut;
    panel->SetSize(gfx::Size(width, total_height));
  }
  auto* compose = panel->AddChildView(std::make_unique<ComposeButton>(
      base::BindRepeating(&SidebarPreviewPopover::RunAction,
                          weak_factory_.GetWeakPtr(), Action::kOpen, kCompose,
                          GURL()),
      kind_ == Kind::kCalendar));
  compose->SetID(kComposeId);
  compose->SetBounds(width - 42, compose_y, 32, 32);
  compose->SetPaintToLayer();
  compose->layer()->SetFillsBoundsOpaquely(false);
  const gfx::Rect anchor = tile->GetBoundsInScreen();
  gfx::Rect bounds(anchor.right() + 5, anchor.y(), width, total_height);
  // Left of the tile when the sidebar is on the right.
  if (bounds.right() > work.right()) {
    bounds.set_x(anchor.x() - 5 - width);
  }
  bounds.AdjustToFit(work);
  const bool covers_tile =
      bounds.x() <= anchor.right() && bounds.right() >= anchor.x();
  if (covers_tile || bounds.height() < total_height) {
    return Close();
  }
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.SetParent(parent);
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.activatable = views::Widget::InitParams::Activatable::kYes;
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
#if BUILDFLAG(IS_LINUX)
  // Drawn inside the browser window, so its glass can blur the page.
  params.use_accelerated_widget_override = false;
#endif
  params.name = kind_ == Kind::kCalendar
                    ? "MyarcCalendarPreview"
                    : (kind_ == Kind::kHey ? "MyarcHeyPreview"
                                           : "MyarcGmailPreview");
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
      auto* contents = widget_->GetContentsView();
      if (auto* scroll = views::AsViewClass<views::ScrollView>(
              contents->GetViewByID(kScrollId));
          scroll && scroll->contents() && !scroll->contents()->children().empty()) {
        scroll->contents()->children().front()->RequestFocus();
      } else if (!contents->children().empty()) {
        contents->children().front()->RequestFocus();
      }
    }
    return;
  }
  if (widget_) {
    const auto point = display::Screen::Get()->GetCursorScreenPoint();
    if ((event.type() == ui::EventType::kMousewheel ||
         event.type() == ui::EventType::kScroll) &&
        widget_->GetWindowBoundsInScreen().Contains(point)) {
      return;
    }
    if (event.type() == ui::EventType::kMousePressed &&
        event.AsMouseEvent()->IsOnlyLeftMouseButton() &&
        widget_->GetWindowBoundsInScreen().Contains(point)) {
      return;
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
  const Kind kind = kind_;
  const std::u16string call =
      (kind == Kind::kCalendar
           ? u"globalThis.myarcOpenCalendarEvent?.("
           : (kind == Kind::kHey ? u"globalThis.myarcOpenHeyRow?.("
                                 : u"globalThis.myarcOpenGmailRow?.(")) +
      base::NumberToString16(index);
  if (action == Action::kDelete && kind == Kind::kGmail) {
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
  const std::u16string script =
      index == kCompose
          ? (kind == Kind::kCalendar
                 ? kCreateEvent
                 : (kind == Kind::kHey ? kHeyCompose : kComposeScript))
          : call + (action == Action::kReply && kind == Kind::kGmail
                        ? u", 'reply')"
                        : u")");
  frame->ExecuteJavaScriptInIsolatedWorld(
      script, base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void SidebarPreviewPopover::OnDeleted(int index, base::Value result) {
  if (!result.is_bool() || !result.GetBool() || !widget_) {
    return;
  }
  auto* panel = widget_->GetContentsView();
  auto* row = views::AsViewClass<MessageButton>(panel->GetViewByID(index + 1));
  if (!row) {
    return;
  }
  row->StartDelete(base::BindRepeating(&SidebarPreviewPopover::RelayoutInbox,
                                       weak_factory_.GetWeakPtr()),
                   base::BindOnce(&SidebarPreviewPopover::FinishDelete,
                                  weak_factory_.GetWeakPtr(), index));
}

void SidebarPreviewPopover::RelayoutInbox() {
  if (!widget_) {
    return;
  }
  auto* panel = widget_->GetContentsView();
  auto* scroll = views::AsViewClass<views::ScrollView>(
      panel->GetViewByID(kScrollId));
  if (!scroll || !scroll->contents()) {
    return;
  }
  auto* list = scroll->contents();
  int y = 0;
  for (views::View* child : list->children()) {
    child->SetY(y);
    y += child->height();
  }
  const int list_height = y + 12;
  list->SetSize(gfx::Size(kWidth, list_height));
  const int viewport_height = std::min(list_height, kMaxInboxHeight);
  const int total_height = std::max(viewport_height + 10, 96);
  scroll->SetBounds(0, 5, kWidth, viewport_height);
  if (auto* compose = panel->GetViewByID(kComposeId)) {
    compose->SetPosition(gfx::Point(kWidth - 42, total_height - 42));
  }
  if (total_height != bounds_.height()) {
    bounds_.set_height(total_height);
    widget_->SetBounds(bounds_);
  }
  list->SchedulePaint();
}

void SidebarPreviewPopover::FinishDelete(int index) {
  if (!widget_) {
    return;
  }
  auto* panel = widget_->GetContentsView();
  auto* row = panel->GetViewByID(index + 1);
  if (!row) {
    return;
  }
  auto* list = row->parent();
  list->RemoveChildViewT(row);
  if (list->children().empty()) {
    return Close();
  }
  RelayoutInbox();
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
