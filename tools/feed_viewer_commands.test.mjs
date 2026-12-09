import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const source = readFileSync(new URL('../crates/feeds/src/render.rs', import.meta.url), 'utf8')
const script = source.split('const VIEWER_JS: &str = r#"')[1].split('"#;')[0]

// Run the actual inline script with no Clipboard API, as in an opaque origin.
// This checks command wiring, not browser origin enforcement (bridge_check
// checks Chromium's parsed sandbox flags).
const viewer = () => {
  const commands = []
  const elements = new Map()
  for (const id of ['copy-url', 'subscribe-btn', 'toggle-cookies', 'unread-toggle', 'back-row', 'back-to-page']) {
    const handlers = new Map()
    const attributes = new Map()
    elements.set(id, {
      dataset: {},
      textContent: id,
      classList: { toggle: () => {} },
      addEventListener: (event, callback) => handlers.set(event, callback),
      getAttribute: (name) => attributes.get(name),
      setAttribute: (name, value) => attributes.set(name, value),
      click: () => handlers.get('click')(),
    })
  }
  const shell = { dataset: { token: 'test-token', subscribed: 'false' } }
  const location = {
    protocol: 'https:',
    pathname: '/feed',
    search: '?lang=en',
    href: 'https://example.test/feed?lang=en',
    replace: (url) => commands.push(url),
    set hash(fragment) { commands.push(fragment) },
  }
  const history = { length: 2, replaceState: () => {} }
  runInNewContext(script, {
    document: {
      documentElement: { dataset: {} },
      addEventListener: () => {},
      getElementById: (id) => elements.get(id) || null,
      querySelector: (selector) => selector === '.shell' ? shell : null,
      querySelectorAll: () => [],
    },
    window: { location, history, addEventListener: () => {} },
    history,
    navigator: {},
    matchMedia: () => ({ matches: true }),
    setTimeout: () => {},
  })
  return { commands, elements }
}

test('opaque viewer keeps subscription, read filter, cookie and back commands', () => {
  const { commands, elements } = viewer()
  elements.get('subscribe-btn').click()
  elements.get('subscribe-btn').click()
  elements.get('unread-toggle').click()
  elements.get('toggle-cookies').click()
  elements.get('back-to-page').click()
  assert.deepEqual(commands, [
    '#myarc-test-token-subscribe',
    '#myarc-test-token-unsubscribe',
    '/feed?lang=en#myarc-test-token-only-unread:1',
    '/feed?lang=en#myarc-test-token-refuse-cookies:1',
    '#myarc-test-token-feed-back',
  ])
})

test('opaque viewer copies through native command without Clipboard API', async () => {
  const { commands, elements } = viewer()
  await elements.get('copy-url').click()
  assert.deepEqual(commands, ['/feed?lang=en#myarc-test-token-copy-url'])
  assert.equal(elements.get('copy-url').textContent, 'Copied')
})
