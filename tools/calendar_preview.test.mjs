import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const source = readFileSync(new URL('../browser/foundation/calendar_preview_popover.cc', import.meta.url), 'utf8')
const script = name => source.split(`char16_t ${name}[]`)[1].split('R"JS(')[1].split(')JS"')[0]
const chip = (label, day = '2026-12-16') => ({
  label, day, visible: true, isConnected: true, clicks: 0,
  matches: selector => selector.includes('[data-eventid]'),
  contains: () => false,
  checkVisibility() { return this.visible },
  closest(selector) {
    if (this.day && selector.includes('[data-date]')) {
      return { getAttribute: name => name === 'data-date' ? this.day : null }
    }
  },
  getAttribute(name) {
    if (name === 'aria-label') return this.label
    if (name === 'data-eventid') return this.id
  },
  querySelector(selector) {
    if (selector.startsWith('a[') && this.link) return { getAttribute: () => this.link }
  },
  click() { ++this.clicks }
})

const read = (nodes, hour = 9) => {
  const context = {
    Date: class extends Date { constructor() { super(2026, 11, 16, hour, 17) } },
    URL,
    getComputedStyle: () => ({ backgroundColor: 'rgb(12, 34, 56)' }),
    NodeFilter: { SHOW_ALL: -1 },
    document: {
      getElementsByTagName: () => nodes,
      createTreeWalker: node => {
        let done = false
        return { nextNode: () => {
          if (done || !node.body) return null
          done = true
          return { nodeType: 3, substringData: (offset, length) => node.body.slice(offset, offset + length) }
        } }
      }
    }
  }
  const result = runInNewContext(script('kReadCalendar'), context)
  return { ...structuredClone(result), open: context.myarcOpenCalendarEvent }
}

test('today’s visible slots sort by time and retain chip identity', () => {
  const later = chip('December 16, 2026, 11:30 to 12pm, Lunch', null)
  const first = chip('2026-12-16, 10:00 – 10:30, Review https://meet.google.com/abc-defg-hij', null)
  const body = chip('')
  body.body = 'Planning 1:15 PM - 2 PM'
  const { minute, events, open } = read([later, first, body])
  assert.equal(minute, 557)
  assert.deepEqual(events[0], {
    index: 1, title: 'Review', start: 600, end: 630, time: '10:00 – 10:30',
    join: 'https://meet.google.com/abc-defg-hij', accent: 0x0c2238
  })
  assert.equal(events[1].time, '11:30 – 12:00')
  assert.equal(events[2].time, '13:15 – 14:00')
  assert.equal(first.clicks, 0)
  assert.equal(open(events[0].index), true)
  assert.equal(first.clicks, 1)
  assert.equal(later.clicks, 0)
})

test('empty day still returns local time, excluding hidden, off-day and out-of-window events', () => {
  const hidden = chip('10am - 11am, hidden')
  hidden.visible = false
  const { minute, events } = read([hidden, chip('10am - 11am', null),
    chip('10am - 11am', '2026-12-17'), chip('8am - 9am'), chip('3pm - 4pm'),
    chip('December 16, 2025, 10am to 11am', null), chip('All day'), chip('10:60 - 11:00')])
  assert.equal(minute, 557)
  assert.deepEqual(events, [])
  assert.deepEqual(read([]).events, [])
})

test('bounds and cleans names, allows only HTTPS meeting hosts without credentials', () => {
  const links = ['https://us02.zoom.us/j/123', 'https://teams.microsoft.com/l/meetup-join/1',
    'https://meet.google.com.evil.test/x', 'https://x@zoom.us/j/123', 'http://zoom.us/j/1',
    `https://meet.google.com/${'a'.repeat(120)}`]
  const rows = Array.from({ length: 12 }, (_, i) => ({
    ...chip(`10am – 11am, A\n\u202e${'x'.repeat(200)}`), link: links[i]
  }))
  const { events } = read(rows)
  assert.equal(events.length, 8)
  assert.equal(events[0].title.length, 120)
  assert.doesNotMatch(events[0].title, /[\n\u202e]/)
  assert.deepEqual(events.map(event => event.join), [...links.slice(0, 2), '', '', '', '', '', ''])
})

test('late window includes a meeting ending at midnight in today’s datekey column', () => {
  const row = chip('11pm to 12am, Late call', null)
  row.closest = () => ({ getAttribute: name => name === 'data-datekey' ? String(2026 * 512 + 11 * 32 + 16) : null })
  const { events } = read([row], 23)
  assert.equal(events[0].time, '23:00 – 24:00')
})

test('refuses disconnected, moved, hidden or recycled event chips', () => {
  for (const change of [{ isConnected: false }, { day: '2026-12-17' }, { visible: false },
    { id: 'other' }, { label: '10am to 11am, Replacement' }]) {
    const row = chip('10am to 11am, Standup')
    row.id = 'original'
    const { open } = read([row])
    Object.assign(row, change)
    assert.equal(open(0), false)
    assert.equal(row.clicks, 0)
  }
})

test('Create prefers Calendar’s button and falls back to event editor', () => {
  const row = chip('Create')
  const document = { querySelector: () => row }
  runInNewContext(script('kCreateEvent'), { document })
  assert.equal(row.clicks, 1)
  document.querySelector = () => null
  let url
  runInNewContext(script('kCreateEvent'), { document, location: { assign: value => { url = value } } })
  assert.equal(url, 'https://calendar.google.com/calendar/u/0/r/eventedit')
})
