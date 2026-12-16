import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const source = readFileSync(new URL('../browser/foundation/gmail_preview_popover.cc', import.meta.url), 'utf8')
const script = name => source.split(`constexpr char16_t ${name}[]`)[1].split('R"JS(')[1].split(')JS"')[0]

test('preview reads at most five visible messages and refuses stale clicks', () => {
  const clicks = []
  const rows = Array.from({ length: 10 }, (_, i) => ({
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
  assert.equal(messages.length, 5)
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
