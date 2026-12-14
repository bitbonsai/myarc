#!/bin/bash
# Extension compatibility matrix check (1.0 release gate) on macOS:
# Verifies install, use (content script + service worker / tracker block),
# restart persistence, update check, and removal across 4 named extensions:
#   1. Bundled uBlock Origin Lite (aefnaoagnnooajnoebfnnnpdngplgemc)
#   2. Bitwarden Password Manager (nngceckbapebfimnlniiiahkandclblb)
#   3. React Developer Tools      (fmkadmapgofadopljbjfkapdkoienihi)
#   4. Dark Reader                (eimadpbcbfnmbkopoojfekhnkhdbieeh)
# Runs in background launches of a disposable profile; a watcher kills the
# test browser if it ever becomes the frontmost app. Needs network for CWS.
# Usage: tools/check_extension_matrix.sh [outdir]   env: APP=<myArc.app>
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="${APP:-$HOME/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app}"
UPDATE_URL=https://clients2.google.com/service/update2/crx

UBOL=aefnaoagnnooajnoebfnnnpdngplgemc
BITWARDEN=nngceckbapebfimnlniiiahkandclblb
REACT_DEVTOOLS=fmkadmapgofadopljbjfkapdkoienihi
DARK_READER=eimadpbcbfnmbkopoojfekhnkhdbieeh

if [ "${1:-}" != --inner ]; then
  OUT="${1:-$ROOT/research-private/captures/extension-matrix-$(date -u +%Y%m%dT%H%M%SZ)}"
  mkdir -p "$OUT"
  OUT="$(cd "$OUT" && pwd)"
  /usr/bin/lockf -k /tmp/myarc-build.lock "$0" --inner "$OUT"
  echo "$OUT"
  exit 0
fi

OUT=$2
BIN="$APP/Contents/MacOS/$(/usr/libexec/PlistBuddy -c "Print :CFBundleExecutable" "$APP/Contents/Info.plist")"
[ -x "$BIN" ] || { echo "app binary missing: $BIN" >&2; exit 1; }
VERSION=$(/usr/libexec/PlistBuddy -c "Print :MyarcVersion" "$APP/Contents/Info.plist" 2>/dev/null || echo unknown)
HELPER=(node "$ROOT/tools/check_extension_store.mjs")

# Two local HTTP fixtures: login page (for content scripts) and blocker page (for uBOL).
LOGIN_PORT=$(/usr/bin/python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
/usr/bin/python3 -m http.server --bind 127.0.0.1 "$LOGIN_PORT" \
  --directory "$ROOT/tests/fixtures/extension-login" 2> "$OUT/login-server.log" &
LOGIN_SERVER=$!
LOGIN_PAGE="http://127.0.0.1:$LOGIN_PORT/index.html"

BLOCKER_PORT=$(/usr/bin/python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
/usr/bin/python3 -m http.server --bind 127.0.0.1 "$BLOCKER_PORT" \
  --directory "$ROOT/tests/fixtures/blocker" 2> "$OUT/blocker-server.log" &
BLOCKER_SERVER=$!
BLOCKER_PAGE="http://127.0.0.1:$BLOCKER_PORT/index.html"

PROFILE=$(mktemp -d /tmp/myarc-ext-matrix.XXXXXX)
touch "$PROFILE/.myarc-m0-test-profile"
mkdir -p "$PROFILE/Default" "$PROFILE/External Extensions"
printf '{"vertical_tabs":{"enabled":true,"collapsed_state":false,"enabled_first_time":true}}\n' \
  > "$PROFILE/Default/Preferences"
printf '{"myarc":{"onboarding":{"tour":"{\\"v\\":2,\\"state\\":\\"complete\\",\\"import\\":null}"}}}\n' \
  > "$PROFILE/Local State"

for ext in "$BITWARDEN" "$REACT_DEVTOOLS" "$DARK_READER"; do
  printf '{"external_update_url":"%s"}\n' "$UPDATE_URL" > "$PROFILE/External Extensions/$ext.json"
done

PID=""
WATCH=""
stop() {
  [ -z "$WATCH" ] || kill "$WATCH" 2>/dev/null || true
  WATCH=""
  if [ -n "$PID" ] && kill -0 "$PID" 2>/dev/null; then
    kill -TERM "$PID" 2>/dev/null || true
    for _ in $(seq 1 50); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
    kill -0 "$PID" 2>/dev/null && kill -KILL "$PID" 2>/dev/null || true
  fi
  PID=""
}
cleanup() {
  stop
  kill "$LOGIN_SERVER" "$BLOCKER_SERVER" 2>/dev/null || true
  wait "$LOGIN_SERVER" "$BLOCKER_SERVER" 2>/dev/null || true
  [ -f "$PROFILE/.myarc-m0-test-profile" ] && rm -rf "$PROFILE"
  true
}
trap cleanup EXIT

note() { echo "$*" | tee -a "$OUT/result.txt"; }
FAILED=0
check() {
  local label=$1; shift
  local line
  if line=$("$@" 2>&1); then
    note "PASS [$label] $line"
  else
    note "FAIL [$label] $line"
    FAILED=1
  fi
}
front_pid() { lsappinfo info -only pid "$(lsappinfo front)" 2>/dev/null | sed -E 's/[^0-9]//g'; }

launch() {
  rm -f "$PROFILE/DevToolsActivePort"
  open -g -n -a "$APP" --args --user-data-dir="$PROFILE" --no-first-run --myarc-skip-onboarding --no-default-browser-check \
    --use-mock-keychain --lang=en-US --remote-debugging-port=0 --enable-logging --log-file="$OUT/chrome.log" --disable-backgrounding-occluded-windows \
    --enable-features=GlassFrame --disable-features=InitialWebUI --myarc-background-launch \
    --myarc-visual-parity --myarc-workspace-sidebar --window-size=1440,900 --window-position=40,60 "$@"
  for _ in $(seq 1 60); do
    for p in $(pgrep -f -- "--user-data-dir=$PROFILE" || true); do
      ps -o command= -p "$p" | grep -q -- '--type=' || { PID=$p; break; }
    done
    [ -n "$PID" ] && break
    sleep 0.25
  done
  [ -n "$PID" ] || { note "FAIL browser did not start"; exit 1; }
  ( while kill -0 "$PID" 2>/dev/null; do
      if [ "$(front_pid)" = "$PID" ]; then
        kill -KILL "$PID"; echo "FAIL test browser became frontmost and was killed" >> "$OUT/result.txt"; exit
      fi
      sleep 0.2
    done ) &
  WATCH=$!
}

quit() {
  "${HELPER[@]}" quit "$PROFILE" >/dev/null 2>&1 || true
  for _ in $(seq 1 100); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
  if kill -0 "$PID" 2>/dev/null; then
    note "FAIL browser still running 20 s after Browser.close"; FAILED=1; stop
  else
    note "quit: browser exited after Browser.close"; PID=""; kill "$WATCH" 2>/dev/null || true; WATCH=""
  fi
}

check_blocker_page() {
  local idx_before idx_after trk_before trk_after url
  url="${BLOCKER_PAGE}?t=$(date +%s%N)"
  idx_before=$(grep -c '/index.html' "$OUT/blocker-server.log" 2>/dev/null || true)
  trk_before=$(grep -c 'cogi-etracker.js' "$OUT/blocker-server.log" 2>/dev/null || true)
  node -e "
    const fs = require('node:fs');
    const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
    (async () => {
      const port = fs.readFileSync('$PROFILE/DevToolsActivePort', 'utf8').split('\n')[0].trim();
      const ver = await (await fetch('http://127.0.0.1:' + port + '/json/version')).json();
      const ws = new WebSocket(ver.webSocketDebuggerUrl);
      await new Promise((r) => ws.onopen = r);
      let id = 0;
      const send = (method, params={}) => new Promise((res, rej) => {
        const cid = ++id;
        const h = (e) => { const m = JSON.parse(e.data); if (m.id === cid) { ws.removeEventListener('message', h); m.error ? rej(m.error) : res(m.result); } };
        ws.addEventListener('message', h);
        ws.send(JSON.stringify({ id: cid, method, params }));
      });
      await send('Target.createTarget', { url: '$url', background: true });
      await sleep(2500);
      ws.close();
    })().catch((e) => { console.error(e); process.exit(1); });
  "
  idx_after=$(grep -c '/index.html' "$OUT/blocker-server.log" 2>/dev/null || true)
  trk_after=$(grep -c 'cogi-etracker.js' "$OUT/blocker-server.log" 2>/dev/null || true)
  if [ "$idx_after" -gt "$idx_before" ] && [ "$trk_after" = "$trk_before" ]; then
    echo "blocked cogi-etracker.js on $BLOCKER_PAGE (page loads: $idx_before -> $idx_after, tracker: $trk_before -> $trk_after)"
    return 0
  else
    echo "blocker failed (page loads: $idx_before -> $idx_after, tracker: $trk_before -> $trk_after)"
    return 1
  fi
}

: > "$OUT/result.txt"
note "app: $APP ($VERSION), CWS: $UPDATE_URL"

# Session 1: install, enable, use
launch "$LOGIN_PAGE"
check "uBOL:info" "${HELPER[@]}" info "$PROFILE" "$UBOL"
check "uBOL:block" check_blocker_page

for pair in "Bitwarden:$BITWARDEN" "ReactDevTools:$REACT_DEVTOOLS" "DarkReader:$DARK_READER"; do
  name=${pair%%:*}
  id=${pair#*:}
  check "$name:install+enable" "${HELPER[@]}" enable "$PROFILE" "$id"
  check "$name:inject" "${HELPER[@]}" inject "$PROFILE" "$id" "$LOGIN_PAGE"
  check "$name:worker" "${HELPER[@]}" worker "$PROFILE" "$id"
done
quit

# Session 2: restart persistence, update check, uninstall
note "--- restart ---"
launch "$LOGIN_PAGE"
check "uBOL:restart-info" "${HELPER[@]}" info "$PROFILE" "$UBOL"
check "uBOL:restart-block" check_blocker_page

for pair in "Bitwarden:$BITWARDEN" "ReactDevTools:$REACT_DEVTOOLS" "DarkReader:$DARK_READER"; do
  name=${pair%%:*}
  id=${pair#*:}
  check "$name:restart-inject" "${HELPER[@]}" inject "$PROFILE" "$id" "$LOGIN_PAGE"
  check "$name:restart-worker" "${HELPER[@]}" worker "$PROFILE" "$id"
  check "$name:update" "${HELPER[@]}" update "$PROFILE" "$id"
  check "$name:uninstall" "${HELPER[@]}" uninstall "$PROFILE" "$id"
done
quit

[ "$FAILED" = 0 ]
