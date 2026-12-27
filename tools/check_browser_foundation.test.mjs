// Local fixture/argument checks only. API doubles below prove no native browser behavior.
import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import { spawnSync } from 'node:child_process'
import { checkExtension, checkProfileFiles, extensionName, isolationData, newToken, otherProfileDir,
  parseExtensionLoad, parsePaletteRows, rowsNaming } from './browser_profile_isolation.mjs'
import vm from 'node:vm'
import test from 'node:test'

const root = new URL('../', import.meta.url)
const fixture = new URL('../tests/fixtures/browser/workspace-pin-extension/', import.meta.url)
const manifest = JSON.parse(fs.readFileSync(new URL('manifest.json', fixture), 'utf8'))
const workerSource = fs.readFileSync(new URL('worker.js', fixture), 'utf8')
const script = new vm.Script(workerSource)
const fixtureTab = { id: 7, windowId: 1, url: 'http://127.0.0.1:8766/', pinned: false, incognito: false, active: true }
const loadWorker = (tabs = [fixtureTab], updateError) => {
  const calls = []
  const context = vm.createContext({ chrome: { tabs: {
    query: async query => {
      assert.equal(query.url, fixtureTab.url)
      return tabs
    },
    update: async (id, changes) => {
      calls.push({ id, pinned: changes.pinned, keys: Object.keys(changes) })
      if (updateError) throw updateError
    }
  } } })
  script.runInContext(context, { timeout: 1000 })
  assert.equal(calls.length, 0, 'Loading worker must not mutate any tab')
  return { context, calls }
}

test('fixture has stable public identity and only tabs permission', () => {
  assert.equal(manifest.manifest_version, 3)
  assert.equal(manifest.version, '1.0.0')
  assert.deepEqual(manifest.permissions, ['tabs'])
  assert.deepEqual(manifest.background, { service_worker: 'worker.js' })
  assert.deepEqual(Object.keys(manifest).sort(), ['background', 'key', 'manifest_version', 'name', 'permissions', 'version'])
  assert.equal(createHash('sha256').update(Buffer.from(manifest.key, 'base64')).digest('hex').slice(0, 32)
    .replace(/[0-9a-f]/g, digit => String.fromCharCode(97 + parseInt(digit, 16))), 'faokaoibbnjigecocmhniflfnkpmacle')
})

test('fixture forwards explicit Pin and Unpin to tabs.update, propagating API failure', async () => {
  const { context, calls } = loadWorker()
  await context.myarcWorkspaceFixturePin(7, true)
  await context.myarcWorkspaceFixturePin(7, false)
  assert.deepEqual(calls, [
    { id: 7, pinned: true, keys: ['pinned'] },
    { id: 7, pinned: false, keys: ['pinned'] }
  ])
  const failed = loadWorker([fixtureTab], new Error('API rejected'))
  await assert.rejects(failed.context.myarcWorkspaceFixturePin(7, true), /API rejected/)
})

test('fixture rejects ambiguous, navigated, private, inactive and changed tabs before mutation', async () => {
  for (const tabs of [[], [fixtureTab, fixtureTab],
    [{ ...fixtureTab, url: 'https://example.com/' }],
    [{ ...fixtureTab, pendingUrl: 'http://127.0.0.1:8766/other' }],
    [{ ...fixtureTab, incognito: true }], [{ ...fixtureTab, active: false }],
    [{ ...fixtureTab, id: -1 }], [{ ...fixtureTab, id: 8 }]]) {
    const { context, calls } = loadWorker(tabs)
    await assert.rejects(context.myarcWorkspaceFixturePin(7, true))
    assert.equal(calls.length, 0)
  }
  const { context, calls } = loadWorker()
  for (const [id, pinned] of [['7', true], [-1, true], [NaN, true], [7, 0], [7, 'false']]) {
    await assert.rejects(context.myarcWorkspaceFixturePin(id, pinned), /explicit tab ID and boolean/)
  }
  assert.equal(calls.length, 0)
})

test('CLI preserves existing modes and rejects unsafe arguments before connecting', () => {
  const run = args => spawnSync(process.execPath, ['tools/check_browser_foundation.mjs', ...args], {
    cwd: root, encoding: 'utf8', timeout: 5000, maxBuffer: 65536
  })
  for (const args of [[], ['.', 'not-a-pid', 'workspace-pin'], ['.', '1', 'unknown']]) {
    const result = run(args)
    assert.equal(result.status, 1)
    assert.match(result.stderr, /Usage:.*extension\|restart\|runtime\|workspace-pin/)
  }
  for (const pid of ['0', '9007199254740992']) {
    const result = run(['.', pid, 'workspace-pin'])
    assert.equal(result.status, 1)
    assert.match(result.stderr, /positive safe-integer browser PID/)
  }
  assert.match(run(['.', '1', 'runtime', 'unexpected']).stderr, /Usage:/)
  for (const mode of ['extension', 'restart', 'runtime', 'workspace-pin', 'profile-isolation', 'profile-isolation-restart',
    'profile-isolation-group']) {
    const result = run(['.', '1', mode])
    assert.equal(result.status, 1)
    assert.match(result.stderr, /Expected marked, disposable test profile/)
  }
})

test('profile isolation names each side apart and rejects bad tokens', () => {
  const token = newToken()
  assert.match(token, /^iso[0-9a-f]{12}$/)
  const a = isolationData('a', token)
  const b = isolationData('b', token)
  for (const key of ['cookie', 'storageKey', 'database', 'scope']) assert.notEqual(a[key], b[key])
  assert.equal(a.url, `http://127.0.0.1:8766/?myarc-iso=${token}`)
  assert.throws(() => isolationData('c', token), /Unknown side/)
  for (const bad of ['iso', "iso0000000000'0", 'abc123456789012']) assert.throws(() => isolationData('a', bad), /Bad token/)
})

test('profile isolation reads command bar rows and ignores search echoes', () => {
  const log = [
    '[1:2:WARNING:browser_view.cc] myarc-swap test 3 palette:iso0123456789ab in Default',
    '[1:2:WARNING:browser_view.cc] myarc-swap palette 3 rows=search:https://www.google.com/search?q=iso0123456789ab ' +
      'tab:http://127.0.0.1:8766/?myarc-iso=iso0123456789ab page:http://127.0.0.1:8766/ '
  ].join('\n')
  const rows = parsePaletteRows(log, 3)
  assert.deepEqual(rows.map(row => row.kind), ['search', 'tab', 'page'])
  assert.deepEqual(rowsNaming(rows, 'iso0123456789ab'), [rows[1]])
  assert.equal(parsePaletteRows(log, 4), null)
  assert.deepEqual(parsePaletteRows('myarc-swap palette 5 rows=', 5), [])
  assert.throws(() => parsePaletteRows('myarc-swap palette 6 rows=other:x', 6), /Bad palette row kind/)
})

test('profile isolation finds the one other Profile in Local State', () => {
  assert.equal(otherProfileDir({ profile: { info_cache: { Default: {}, 'Profile 1': {} } } }), 'Profile 1')
  assert.throws(() => otherProfileDir({ profile: { info_cache: { Default: {} } } }), /exactly one Profile/)
  assert.throws(() => otherProfileDir({ profile: { info_cache: { Default: {}, 'Profile 1': {}, 'Profile 2': {} } } }), /exactly one/)
  assert.throws(() => otherProfileDir({ profile: { info_cache: { Default: {}, '../x': {} } } }))
})

test('profile isolation file check fails on a shared cookie or a foreign history row', () => {
  const sides = { a: isolationData('a', 'iso00000000000a'), b: isolationData('b', 'iso00000000000b') }
  const dirs = { a: 'Default', b: 'Profile 1' }
  const fake = rows => (file, sql) => rows.find(([dir, needle]) => file.includes(`/${dir}/`) && sql.includes(needle))?.[2] ?? 0
  const clean = [['Default', 'myarc_iso_a', 1], ['Default', sides.a.token, 2], ['Profile 1', 'myarc_iso_b', 1], ['Profile 1', sides.b.token, 1]]
  assert.equal(checkProfileFiles('/p', dirs, sides, fake(clean)).length, 2)
  assert.throws(() => checkProfileFiles('/p', dirs, sides, fake([...clean, ['Profile 1', 'myarc_iso_a', 1]])), /other Profile's cookie/)
  assert.throws(() => checkProfileFiles('/p', dirs, sides, fake([...clean, ['Profile 1', sides.a.token, 1]])), /other Profile's URL/)
  assert.throws(() => checkProfileFiles('/p', dirs, sides, fake(clean.slice(1))), /lacks its own cookie/)
})

test('profile isolation reads the test extension load and checks where it runs', () => {
  const id = 'abcdefghijklmnopabcdefghijklmnop'
  const log = `x myarc-swap extension 7 id=${id}\ny myarc-swap extension 8 error=Manifest is not valid JSON.`
  assert.equal(parseExtensionLoad(log, 7), id)
  assert.equal(parseExtensionLoad(log, 9), null)
  assert.throws(() => parseExtensionLoad(log, 8), /did not load: error=Manifest/)
  const listed = [{ id, name: extensionName, state: 'ENABLED' }]
  assert.deepEqual(checkExtension(listed, id, true, 'A'), { listed: 1, mark: id })
  assert.deepEqual(checkExtension([], null, false, 'B'), { listed: 0, mark: null })
  assert.throws(() => checkExtension([], id, true, 'A'), /lacks the test extension/)
  assert.throws(() => checkExtension([{ ...listed[0], state: 'DISABLED' }], id, true, 'A'), /is DISABLED/)
  assert.throws(() => checkExtension(listed, null, true, 'A'), /content script did not run/)
  assert.throws(() => checkExtension(listed, null, false, 'B'), /shows the other Profile's extension/)
  assert.throws(() => checkExtension([], id, false, 'B'), /content script ran/)
})

test('profile isolation extension fixture only marks fixture pages', () => {
  const dir = new URL('../tests/fixtures/browser/isolation-extension/', import.meta.url)
  const manifest = JSON.parse(fs.readFileSync(new URL('manifest.json', dir), 'utf8'))
  assert.equal(manifest.manifest_version, 3)
  assert.equal(manifest.name, extensionName)
  assert.deepEqual(Object.keys(manifest).sort(), ['content_scripts', 'manifest_version', 'name', 'version'])
  assert.deepEqual(manifest.content_scripts, [{ matches: ['http://127.0.0.1:8766/*'], js: ['content.js'], run_at: 'document_end' }])
  assert.match(fs.readFileSync(new URL('content.js', dir), 'utf8'), /dataset\.myarcIsolationExtension = chrome\.runtime\.id/)
})
