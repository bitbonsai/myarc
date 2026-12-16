#include "myarc/calendar_preview_popover.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "cc/paint/paint_flags.h"
#include "myarc/glass_mac.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "url/gurl.h"

namespace myarc {

const char16_t kReadCalendar[] =
    uR"JS((() => {
  const now = new Date()
  const minute = now.getHours() * 60 + now.getMinutes()
  const first = Math.min(now.getHours(), 18) * 60
  const pad = n => String(n).padStart(2, '0')
  const iso = `${now.getFullYear()}-${pad(now.getMonth() + 1)}-${pad(now.getDate())}`
  const key = String((now.getFullYear() << 9) | (now.getMonth() << 5) | now.getDate())
  const date = now.toLocaleDateString('en-US', {month: 'long', day: 'numeric'})
  const today = new RegExp(`\\b(?:today|${iso}|${date}(?:,? ${now.getFullYear()}|(?!,? \\d{4})))\\b`, 'i')
  const clean = s => (s || '').slice(0, 512)
    .replace(/[\x00-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069]/g, ' ').trim()
  const attr = (node, name) => clean(node.getAttribute(name))
  const content = node => {
    if (!node) return ''
    const walker = document.createTreeWalker(node, NodeFilter.SHOW_ALL)
    let text = ''
    for (let i = 0; i < 80 && text.length < 512; ++i) {
      const part = walker.nextNode()
      if (!part) break
      if (part.nodeType === 3) text += ' ' + part.substringData(0, 512)
    }
    return clean(text)
  }
  const isToday = (chip, label) => {
    const day = chip.closest('[data-date], [data-datekey], [aria-current="date"], [data-today="true"]')
    if (day) {
      const d = attr(day, 'data-date')
      if (d) return d === iso || d === iso.replaceAll('-', '')
      const k = attr(day, 'data-datekey')
      return !k || k === key
    }
    const column = chip.closest('[role="gridcell"], [role="row"], [role="columnheader"]')
    return today.test(label) || (column && today.test(attr(column, 'aria-label')))
  }
  const range = /\b(\d{1,2})(?::(\d\d))?\s*(am|pm)?\s*(?:[-–—]|to)\s*(\d{1,2})(?::(\d\d))?\s*(am|pm)?\b/i
  const minutes = (h, m = '0', period) => {
    if (+m > 59 || (period ? +h < 1 || +h > 12 : +h > 23)) return NaN
    return (period ? +h % 12 + (/pm/i.test(period) ? 12 : 0) : +h) * 60 + +m
  }
  const clock = n => `${pad(Math.floor(n / 60))}:${pad(n % 60)}`
  const meeting = text => {
    const raw = text.match(/https:\/\/[^\s<>"']+/i)?.[0].replace(/[.,;)]+$/, '')
    if (!raw || raw.length > 120) return ''
    try {
      const url = new URL(raw)
      return !url.username && !url.password && !url.port && url.href.length <= 120 &&
        /^(meet\.google\.com|(?:[\w-]+\.)*zoom\.us|teams\.(microsoft|live)\.com)$/.test(url.hostname) ? url.href : ''
    } catch { return '' }
  }
  const selector = '[data-eventid], [data-eventchip], div[role="button"]'
  const shown = chip => chip.checkVisibility({visibilityProperty: true})
  const identity = chip => [attr(chip, 'data-eventid'), attr(chip, 'data-eventchip'),
    attr(chip, 'aria-label'), content(chip)].join('\n')
  const events = []
  const refs = []
  const nodes = document.getElementsByTagName('*')
  let candidates = 0
  for (let i = 0; i < 20000 && candidates < 500 && events.length < 8; ++i) {
    const chip = nodes[i]
    if (!chip) break
    if (!chip.matches(selector)) continue
    ++candidates
    const label = attr(chip, 'aria-label')
    if (!isToday(chip, label) || !shown(chip)) continue
    const body = content(chip)
    const description = label.replace(today, '')
    const text = range.test(description) ? description : body.replace(today, '')
    const match = text.match(range)
    if (!match) continue
    const [span, h, m, am, eh, em, pm] = match
    if (!m && !am && !em && !pm) continue
    let start = minutes(h, m, am || pm)
    let end = minutes(eh, em, pm || am)
    if (end === 0 && start > 0) end = 1440
    if (!am && pm && start > end && start >= 720) start -= 720
    if (!(start < end && end > first && start < first + 360)) continue
    const title = (content(chip.querySelector('[data-event-title]')) ||
      text.replace(span, '').replace(/https:\/\/\S+/gi, '')
        .replace(/^[\s,.-]+|[\s,.-]+$/g, '') || 'Event').slice(0, 120)
    const id = attr(chip, 'data-eventid')
    if (refs.some(ref => (id && ref.id === id) || ref.node.deref()?.contains(chip))) continue
    const link = chip.querySelector('a[href*="meet.google.com/"], a[href*="zoom.us/"], a[href*="teams.microsoft.com/"], a[href*="teams.live.com/"]')
    const join = (link && meeting(attr(link, 'href'))) || meeting(label) || meeting(body)
    const color = getComputedStyle(chip).backgroundColor.match(/^rgb\((\d+), (\d+), (\d+)\)$/)
    const accent = color ? (+color[1] << 16) | (+color[2] << 8) | +color[3] : 0x6699ee
    const index = refs.length
    refs.push({node: new WeakRef(chip), id, signature: identity(chip)})
    events.push({index, title, start, end, time: `${clock(start)} – ${clock(end)}`, join, accent})
  }
  globalThis.myarcOpenCalendarEvent = index => {
    const ref = refs[index]
    const chip = ref?.node.deref()
    if (!chip?.isConnected || !shown(chip) || !chip.matches(selector) ||
        !isToday(chip, attr(chip, 'aria-label')) || identity(chip) !== ref.signature) return false
    chip.click()
    return true
  }
  return {minute, events: events.sort((a, b) => a.start - b.start)}
})())JS";

const char16_t kCreateEvent[] =
    uR"JS((() => {
  const create = document.querySelector('[aria-label="Create"]')
  if (create) create.click()
  else location.assign('https://calendar.google.com/calendar/u/0/r/eventedit')
})())JS";

namespace {

constexpr int kHours = 6;
constexpr int kEventHeight = 38;

class EventButton final : public views::Button {
  METADATA_HEADER(EventButton, views::Button)
 public:
  EventButton(PressedCallback callback,
              std::u16string title,
              std::u16string time,
              SkColor ink,
              SkColor accent)
      : Button(std::move(callback)),
        title_(std::move(title)),
        time_(std::move(time)),
        ink_(ink),
        accent_(accent) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    GetViewAccessibility().SetName(title_ + u" " + time_);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SkColorSetA(accent_, GetState() == STATE_NORMAL ? 52 : 90));
    canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), 9, flags);
    const gfx::FontList font;
    canvas->DrawStringRectWithFlags(
        title_, font.DeriveWithWeight(gfx::Font::Weight::MEDIUM), ink_,
        gfx::Rect(8, time_.empty() ? 4 : 1, width() - 16, 18),
        time_.empty() ? gfx::Canvas::TEXT_ALIGN_CENTER
                      : gfx::Canvas::TEXT_ALIGN_LEFT);
    if (!time_.empty()) {
      canvas->DrawStringRectWithFlags(
          time_, font.DeriveWithSizeDelta(-2), SkColorSetA(ink_, 185),
          gfx::Rect(8, 18, width() - 16, 16), gfx::Canvas::TEXT_ALIGN_LEFT);
    }
  }

 private:
  const std::u16string title_, time_;
  const SkColor ink_, accent_;
};
BEGIN_METADATA(EventButton)
END_METADATA

class Timeline final : public views::View {
  METADATA_HEADER(Timeline, views::View)
 public:
  Timeline(bool dark, int minute)
      : dark_(dark), first_(std::min(18, minute / 60)) {
    tick_.Start(FROM_HERE, base::Seconds(10), this, &Timeline::Refresh);
  }

  int AddSlot(int start) {
    const int slot = std::max(0, start / 60 - first_);
    return Top(slot) + 3 + counts_[slot]++ * kEventHeight;
  }

  int Top(int slot) const {
    int y = 16;
    for (int i = 0; i < slot; ++i) {
      y += std::max(52, counts_[i] * kEventHeight + 4);
    }
    return y;
  }

  void OnPaint(gfx::Canvas* canvas) override {
    PaintGlassSurface(canvas, gfx::RectF(GetLocalBounds()), 15,
                      {.dark = dark_, .ambient_glow = false, .rim = true});
    const SkColor ink = dark_ ? SK_ColorWHITE : SK_ColorBLACK;
    for (int i = 0; i < kHours; ++i) {
      const int hour = first_ + i;
      const auto label = base::NumberToString16((hour + 11) % 12 + 1) +
                         (hour < 12 ? u" am" : u" pm");
      canvas->DrawStringRectWithFlags(
          label, gfx::FontList().DeriveWithSizeDelta(-2), SkColorSetA(ink, 156),
          gfx::Rect(12, Top(i) - 9, 42, 18), gfx::Canvas::TEXT_ALIGN_LEFT);
      canvas->FillRect(gfx::Rect(54, Top(i), width() - 66, 1),
                       SkColorSetA(ink, 35));
    }
    base::Time::Exploded now;
    base::Time::Now().LocalExplode(&now);
    const int slot = now.hour - first_;
    if (slot >= 0 && slot < kHours) {
      const int y = Top(slot) + (Top(slot + 1) - Top(slot)) * now.minute / 60;
      canvas->FillRect(gfx::Rect(50, y, width() - 62, 1), ink);
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setColor(ink);
      canvas->DrawCircle(gfx::Point(50, y), 3, flags);
    }
  }

 private:
  void Refresh() { SchedulePaint(); }
  const bool dark_;
  const int first_;
  std::array<int, kHours> counts_{};
  base::RepeatingTimer tick_;
};
BEGIN_METADATA(Timeline)
END_METADATA

}  // namespace

std::unique_ptr<views::View> CalendarPanel(
    const base::Value& result,
    bool dark,
    base::RepeatingCallback<void(int, GURL)> select) {
  const auto* data = result.GetIfDict();
  const auto* events = data ? data->FindList("events") : nullptr;
  const int minute = data ? data->FindInt("minute").value_or(-1) : -1;
  if (!events || events->size() > 8 || minute < 0 || minute >= 1440) {
    return nullptr;
  }
  auto panel = std::make_unique<Timeline>(dark, minute);
  const SkColor ink = dark ? SK_ColorWHITE : SK_ColorBLACK;
  for (const auto& value : *events) {
    const auto* row = value.GetIfDict();
    if (!row) {
      return nullptr;
    }
    const int index = row->FindInt("index").value_or(-1);
    const int start = row->FindInt("start").value_or(-1);
    const auto* title = row->FindString("title");
    const auto* time = row->FindString("time");
    if (index < 0 || index >= 8 || start < 0 ||
        start / 60 >= std::min(18, minute / 60) + kHours || !title ||
        title->size() > 480 || !time || time->size() > 32) {
      return nullptr;
    }
    const auto* link = row->FindString("join");
    const GURL url(link && link->size() <= 120 ? *link : "");
    const bool join =
        url.is_valid() && url.SchemeIs("https") && !url.has_username() &&
        !url.has_password() && !url.has_port() &&
        (url.host() == "meet.google.com" || url.DomainIs("zoom.us") ||
         url.host() == "teams.microsoft.com" || url.host() == "teams.live.com");
    const int y = panel->AddSlot(start);
    const SkColor accent = row->FindInt("accent").value_or(0x6699ee);
    panel
        ->AddChildView(std::make_unique<EventButton>(
            base::BindRepeating(select, index, GURL()),
            base::UTF8ToUTF16(*title), base::UTF8ToUTF16(*time), ink, accent))
        ->SetBounds(58, y, join ? 175 : 230, 35);
    if (join) {
      panel
          ->AddChildView(std::make_unique<EventButton>(
              base::BindRepeating(select, index, url), u"Join", u"", ink, ink))
          ->SetBounds(238, y + 4, 50, 26);
    }
  }
  panel->SetSize(gfx::Size(300, panel->Top(kHours)));
  return panel;
}

}  // namespace myarc
