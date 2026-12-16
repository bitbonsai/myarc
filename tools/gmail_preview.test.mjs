import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const source = readFileSync(new URL('../browser/foundation/gmail_preview_popover.cc', import.meta.url), 'utf8')
const script = name => source.split(`constexpr char16_t ${name}[]`)[1].split('R"JS(')[1].split(')JS"')[0]

test('preview reads at most twenty visible messages and refuses stale clicks', () => {
  const clicks = []
  const rows = Array.from({ length: 25 }, (_, i) => ({
    id: `row${i}`,
    matches: selector => selector === 'tr.zA',
    checkVisibility: () => i > 0,
    classList: { contains: name => name === 'zE' && i === 1 },
    querySelector: selector => selector === '[data-legacy-thread-id]' ? null : {
      getAttribute: () => 'Sender\n\u202e',
      textContent: selector === '.bog' ? 'x'.repeat(200) : '12:30'
    },
    click: () => clicks.push(i)
  }))
  const context = { document: { getElementsByClassName: () => rows } }
  const messages = runInNewContext(script('kReadInbox'), context)
  assert.equal(messages.length, 20)
  assert.equal(messages[0].index, 1)
  assert.equal(messages[0].sender, 'Sender')
  assert.equal(messages[0].subject.length, 160)
  assert.equal(messages[0].unread, true)
  assert.equal(messages[1].unread, false)
  assert.deepEqual(clicks, [])
  context.myarcOpenGmailRow(1)
  rows[1].id = 'recycled'
  context.myarcOpenGmailRow(1)
  rows.shift()
  context.myarcOpenGmailRow(2)
  assert.deepEqual(clicks, [1])
})

const inbox = (dates = [{}, {}]) => {
  const clicks = []
  const events = []
  const replies = []
  const toolbar = []
  const timers = []
  let now = 0
  const button = name => ({
    click: () => clicks.push(name),
    checkVisibility: () => true,
    closest: () => null,
    getAttribute: () => null,
    dataset: {}
  })
  const rows = dates.map(({ title, label, top, width = 100, height = 20 }, index) => ({
    getBoundingClientRect: () => ({ top: top ?? index, width, height }),
    ...button(`open ${index}`),
    id: `row${index}`,
    matches: selector => selector === 'tr.zA',
    classList: { contains: () => false },
    dispatchEvent: event => events.push(event.type),
    querySelector(selector) {
      if (selector.includes('.xW ')) return { getAttribute: name => name === 'title' ? title : label }
      if (selector === '.bog') return { textContent: 'Subject' }
      if (selector.includes('Delete') && events.includes('mouseover')) return this.trash
      if (selector === '[role="checkbox"]') return this.box
      return null
    },
    trash: button(`delete ${index}`),
    box: {
      checked: false,
      getAttribute() { return String(this.checked) },
      click() {
        clicks.push(`toggle ${index}`)
        this.checked = !this.checked
      }
    }
  }))
  const context = {
    location: { href: '#inbox' },
    performance: { now: () => now },
    setTimeout: (callback, delay) => timers.push(() => {
      now += delay
      callback()
    }),
    MouseEvent: class { constructor(type) { this.type = type } },
    document: {
      getElementsByClassName: () => rows,
      querySelectorAll: selector => {
        if (selector.includes('Reply')) return replies
        if (selector.includes('aria-checked')) return rows.map(row => row.box).filter(box => box.checked)
        if (selector.includes('Delete')) return toolbar
        return []
      }
    }
  }
  const messages = runInNewContext(script('kReadInbox'), context)
  return { messages, act: context.myarcOpenGmailRow, rows, clicks, events, replies, toolbar, timers, button, location: context.location }
}

test('newest visible messages keep original Open, Reply and Delete targets', () => {
  const { messages, act, clicks, rows, replies, timers, button } = inbox([
    { title: '2026-01-01' }, { title: '2026-01-03' }, { title: '2026-01-02' },
    { title: '2026-01-04', top: 50 }, { title: '2026-01-04', top: 10 },
    { title: '2026-01-06', width: 0 }, { label: '2026-01-05' }, { title: '2026-01-07', height: 0 }
  ])
  const indices = Array.from(messages, message => message.index)
  assert.deepEqual(indices, [6, 4, 3, 1, 2, 0])
  assert.equal(act(5), false)
  act(indices[3], 'delete')
  rows.splice(1, 1)
  act(indices[0])
  act(indices[1], 'reply')
  replies.push(button('reply'))
  timers.shift()()
  assert.deepEqual(clicks, ['delete 1', 'open 6', 'open 4', 'reply'])
})

test('unparseable dates fall back to visual order then DOM order', () => {
  const { messages } = inbox([{ top: 20 }, { title: 'unknown', top: 10 }, { top: 10 }])
  assert.deepEqual(Array.from(messages, message => message.index), [1, 2, 0])
})

test('Reply opens only its row, then clicks a newly visible Reply once', () => {
  const { act, clicks, replies, timers, button } = inbox()
  replies.push(button('old'))
  act(1, 'reply')
  timers.shift()()
  assert.deepEqual(clicks, ['open 1'])
  replies.push(button('reply'), { ...button('all'), dataset: { tooltip: 'Reply all' } })
  timers.shift()()
  assert.deepEqual(clicks, ['open 1', 'reply'])
  assert.equal(timers.length, 0)
})

test('Reply stops polling after timeout or navigating away from the thread', () => {
  for (const navigate of [true, false]) {
    const { act, clicks, replies, timers, button, location } = inbox()
    act(0, 'reply')
    location.href = '#inbox/thread'
    timers.shift()()
    if (navigate) {
      location.href = '#inbox/other'
      replies.push(button('wrong'))
    }
    for (let i = 0; i < 21 && timers.length; ++i) timers.shift()()
    assert.equal(timers.length, 0)
    assert.deepEqual(clicks, ['open 0'])
  }
})

test('Delete reveals row actions, never opens the thread and handles shifted rows', () => {
  const { act, rows, events, clicks } = inbox()
  assert.equal(act(0, 'delete'), true)
  assert.deepEqual(events, ['mouseenter', 'mouseover'])
  assert.equal(act(0, 'delete'), false)
  rows.shift()
  assert.equal(act(1, 'delete'), true)
  assert.deepEqual(clicks, ['delete 0', 'delete 1'])
})

test('Delete rechecks identity after Gmail reveals the hover controls', () => {
  const { act, rows, clicks } = inbox()
  rows[0].dispatchEvent = () => { rows[0].id = 'another thread' }
  assert.equal(act(0, 'delete'), false)
  assert.deepEqual(clicks, [])
})

test('toolbar Delete requires exclusive selection and rolls back if unavailable', () => {
  const { act, rows, toolbar, clicks, button } = inbox()
  rows[1].trash = null
  rows[0].box.checked = true
  assert.equal(act(1, 'delete'), false)
  assert.deepEqual(clicks, [])
  rows[0].box.checked = false
  assert.equal(act(1, 'delete'), false)
  assert.equal(rows[1].box.checked, false)
  toolbar.push(button('toolbar delete'))
  assert.equal(act(1, 'delete'), true)
  assert.deepEqual(clicks, ['toggle 1', 'toggle 1', 'toggle 1', 'toolbar delete'])
})

test('Reply and Delete refuse recycled, replaced and hidden rows', () => {
  for (const action of ['reply', 'delete']) {
    const { act, rows, clicks, events, timers } = inbox()
    rows[0].id = 'recycled'
    assert.equal(act(0, action), false)
    rows[1].checkVisibility = () => false
    assert.equal(act(1, action), false)
    rows[1] = { ...rows[1], checkVisibility: () => true }
    assert.equal(act(1, action), false)
    assert.deepEqual([clicks, events, timers], [[], [], []])
  }
})

test('compose prefers the Gmail button and falls back to the inbox hash', () => {
  let clicks = 0
  const location = {}
  const document = { querySelector: selector => selector === '[gh="cm"]' && { click: () => ++clicks } }
  runInNewContext(script('kComposeScript'), { document, location })
  assert.equal(clicks, 1)
  assert.equal(location.hash, undefined)
  document.querySelector = () => null
  runInNewContext(script('kComposeScript'), { document, location })
  assert.equal(location.hash, 'inbox?compose=new')
})

test('HEY preview reads visible postings, opens live links and refuses stale clicks', () => {
  const clicks = []
  const makeRow = (id, unseen) => {
    const link = {
      isConnected: true,
      getAttribute: name => name === 'href' ? `/topics/${id}` : null,
      textContent: `Subject ${id}`,
      click: () => clicks.push(`open ${id}`)
    }
    return {
      id: `posting_${id}`,
      isConnected: true,
      matches: sel => sel.includes('unseen') ? unseen : false,
      checkVisibility: () => true,
      getBoundingClientRect: () => ({ width: 200, height: 48 }),
      classList: { contains: name => name === 'posting--unseen' && unseen },
      getAttribute: name => name === 'data-posting-id' ? String(id) : null,
      querySelector(sel) {
        if (sel.includes('topics')) return link
        if (sel.includes('sender')) return { textContent: `Sender ${id}` }
        if (sel.includes('title')) return { textContent: `Subject ${id}` }
        if (sel.includes('summary')) return { textContent: `Snippet ${id}` }
        if (sel.includes('time')) return { textContent: '10:15' }
        return null
      },
      click: () => clicks.push(`row ${id}`)
    }
  }
  const rows = [makeRow(1, true), makeRow(2, false)]
  const context = {
    document: { querySelectorAll: sel => sel.includes('posting') ? rows : [] }
  }
  const messages = runInNewContext(script('kReadHey'), context)
  assert.equal(messages.length, 2)
  assert.equal(messages[0].sender, 'Sender 1')
  assert.equal(messages[0].unread, true)
  assert.equal(messages[1].unread, false)
  assert.equal(context.myarcOpenHeyRow(0), true)
  rows[1].isConnected = false
  assert.equal(context.myarcOpenHeyRow(1), false)
  assert.deepEqual(clicks, ['open 1'])
})

test('HEY compose prefers the compose link and falls back to /messages/new', () => {
  let clicked = false
  let assigned = ''
  runInNewContext(script('kHeyCompose'), {
    document: { querySelector: () => ({ click: () => { clicked = true } }) },
    location: { assign: url => { assigned = url } }
  })
  assert.equal(clicked, true)
  assert.equal(assigned, '')
  runInNewContext(script('kHeyCompose'), {
    document: { querySelector: () => null },
    location: { assign: url => { assigned = url } }
  })
  assert.equal(assigned, '/messages/new')
})
