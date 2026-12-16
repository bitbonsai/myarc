import Foundation
import WebKit

public enum PreviewKind: String, Equatable, Sendable {
    case gmail
    case calendar
    case hey

    public static func detect(for url: URL?) -> PreviewKind? {
        guard let url, url.scheme?.lowercased() == "https",
            let host = url.host?.lowercased()
        else { return nil }
        switch host {
        case "mail.google.com": return .gmail
        case "calendar.google.com": return .calendar
        case "app.hey.com": return .hey
        default: return nil
        }
    }
}

public enum PreviewScripts {
    /// Isolated from `.page` so page scripts cannot observe or spoof the row handlers.
    @MainActor public static let previewWorld = WKContentWorld.world(name: "myarc.preview")

    static let readInbox = #"""
    (() => {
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
    })()
    """#

    static let composeGmail = #"""
    (() => {
      const compose = document.querySelector('[gh="cm"]')
      if (compose) compose.click()
      else location.hash = 'inbox?compose=new'
    })()
    """#

    static let readHey = #"""
    (() => {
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
    })()
    """#

    static let composeHey = #"""
    (() => {
      const compose = document.querySelector('a[href="/messages/new"], a[href*="/messages/new"], [data-hotkey="c"]')
      if (compose) compose.click()
      else location.assign('/messages/new')
    })()
    """#

    static let readCalendar = #"""
    (() => {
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
    })()
    """#

    static let createCalendarEvent = #"""
    (() => {
      const create = document.querySelector('[aria-label="Create"]')
      if (create) create.click()
      else location.assign('https://calendar.google.com/calendar/u/0/r/eventedit')
    })()
    """#

    static let heyUnreadCount =
        "document.querySelectorAll('.posting__body .posting__status--unseen').length"

    static func invocation(_ expression: String) -> String {
        "return \(expression)"
    }
}
