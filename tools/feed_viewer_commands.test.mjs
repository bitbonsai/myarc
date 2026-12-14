import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const source = readFileSync(new URL('../crates/feeds/src/render.rs', import.meta.url), 'utf8')
const script = source.split('const VIEWER_JS: &str = r#"')[1].split('"#;')[0]

// Run the actual inline script with no Clipboard API, as in an opaque origin.
// This checks command wiring, not browser origin enforcement (bridge_check
// checks Chromium's parsed sandbox flags).
const viewer = ({ reduceMotion = true } = {}) => {
  const commands = []
  let reloads = 0
  const docHandlers = new Map()
  const timers = []
  const elements = new Map()
  for (const id of [
    'copy-url',
    'subscribe-btn',
    'toggle-cookies',
    'unread-toggle',
    'back-row',
    'back-to-page',
    'feed-updated-banner',
    'feed-updated-btn',
  ]) {
    const handlers = new Map()
    const attributes = new Map()
    const classes = new Set()
    const el = {
      hidden: id === 'feed-updated-banner',
      dataset: {},
      textContent: id,
      reflows: 0,
      classList: {
        add: (name) => classes.add(name),
        remove: (name) => classes.delete(name),
        contains: (name) => classes.has(name),
        toggle: (name, force) => {
          if (force === undefined) {
            if (classes.has(name)) classes.delete(name)
            else classes.add(name)
          } else if (force) {
            classes.add(name)
          } else {
            classes.delete(name)
          }
        },
      },
      getBoundingClientRect: () => {
        el.reflows += 1
        return { height: 0 }
      },
      addEventListener: (event, callback) => handlers.set(event, callback),
      removeEventListener: (event, callback) => {
        if (handlers.get(event) === callback) handlers.delete(event)
      },
      dispatch: (event, payload) => {
        const handler = handlers.get(event)
        if (handler) handler(payload)
      },
      getAttribute: (name) => attributes.get(name),
      setAttribute: (name, value) => attributes.set(name, value),
      querySelector: () => null,
      click: () => handlers.get('click')(),
    }
    elements.set(id, el)
  }
  const shell = { dataset: { token: 'test-token', subscribed: 'false' } }
  const location = {
    protocol: 'https:',
    pathname: '/feed',
    search: '?lang=en',
    href: 'https://example.test/feed?lang=en',
    replace: (url) => commands.push(url),
    reload: () => { reloads += 1 },
    set hash(fragment) { commands.push(fragment) },
  }
  const history = { length: 2, replaceState: () => {} }
  runInNewContext(script, {
    document: {
      documentElement: { dataset: {} },
      addEventListener: (event, callback) => docHandlers.set(event, callback),
      getElementById: (id) => elements.get(id) || null,
      querySelector: (selector) => selector === '.shell' ? shell : null,
      querySelectorAll: () => [],
    },
    window: { location, history, addEventListener: () => {} },
    history,
    navigator: {},
    matchMedia: () => ({ matches: reduceMotion }),
    setTimeout: (callback) => {
      const id = timers.length
      timers.push({ callback, cleared: false })
      return id
    },
    clearTimeout: (id) => {
      if (timers[id]) timers[id].cleared = true
    },
  })
  return {
    commands,
    elements,
    dispatchDoc: (event) => {
      const handler = docHandlers.get(event)
      if (handler) handler()
    },
    getReloads: () => reloads,
    flushTimers: () => {
      for (const t of timers) {
        if (!t.cleared) t.callback()
      }
    },
  }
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

test('feed-updated pill transitions in on update and exits before reload', () => {
  const { elements, dispatchDoc, getReloads } = viewer({ reduceMotion: false })
  const banner = elements.get('feed-updated-banner')
  const btn = elements.get('feed-updated-btn')

  assert.equal(banner.hidden, true)
  assert.equal(banner.classList.contains('is-visible'), false)

  dispatchDoc('myarc-feed-updated')
  assert.equal(banner.hidden, false)
  assert.equal(banner.reflows, 1)
  assert.equal(banner.classList.contains('is-visible'), true)

  btn.click()
  assert.equal(banner.classList.contains('is-visible'), false)
  assert.equal(banner.hidden, false)
  assert.equal(getReloads(), 0)

  banner.dispatch('transitionend', { target: banner, propertyName: 'grid-template-rows' })
  assert.equal(banner.hidden, true)
  assert.equal(getReloads(), 1)
})

test('feed-updated pill skips exit delay when reduced motion is enabled', () => {
  const { elements, dispatchDoc, getReloads } = viewer({ reduceMotion: true })
  const banner = elements.get('feed-updated-banner')
  const btn = elements.get('feed-updated-btn')

  dispatchDoc('myarc-feed-updated')
  assert.equal(banner.hidden, false)
  assert.equal(banner.reflows, 0)
  assert.equal(banner.classList.contains('is-visible'), true)

  btn.click()
  assert.equal(banner.hidden, true)
  assert.equal(getReloads(), 1)
})
