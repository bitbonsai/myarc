#!/bin/bash
# Workspace durability checks for disk-full (ENOSPC) and schema upgrade/versioning.
# Runs against the native myArc Release build in the background (open -g) without
# requiring myarc_test_hooks.
# Usage: tools/check_durability_disk_schema.sh   env: APP=<myArc.app>
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="${APP:-$HOME/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app}"
BIN="$APP/Contents/MacOS/$(/usr/libexec/PlistBuddy -c "Print :CFBundleExecutable" "$APP/Contents/Info.plist" 2>/dev/null || echo myArc)"
FILE=myarc-workspace-v1.json

if [ "${1:-}" = "--inner" ]; then
  [ -x "$BIN" ] || { echo "native binary missing: $BIN" >&2; exit 1; }

  WORK=$(mktemp -d /tmp/myarc-durability-fs.XXXXXX)
  printf 'Owned synthetic durability test profiles\n' > "$WORK/.myarc-m0-test-profile"
  RAM_DEV=""
  RAM_MNT=""
  PID=""
  HTTP_PID=""

  cleanup() {
    if [ -n "$HTTP_PID" ]; then
      kill "$HTTP_PID" 2>/dev/null || true
      wait "$HTTP_PID" 2>/dev/null || true
    fi
    pkill -KILL -f -- "--user-data-dir=$WORK/" 2>/dev/null || true
    if [ -n "$RAM_MNT" ] && mount | grep -q " on $RAM_MNT "; then
      umount -f "$RAM_MNT" 2>/dev/null || true
    fi
    if [ -n "$RAM_DEV" ]; then
      hdiutil detach -force "$RAM_DEV" >/dev/null 2>&1 || true
    fi
    if [ -f "$WORK/.myarc-m0-test-profile" ]; then
      rm -rf "$WORK"
    fi
  }
  trap cleanup EXIT

  # Tiny local HTTP server for deterministic tab URLs.
  PORT=19481
  CDP_PORT=19482
  node -e 'require("http").createServer((req,res)=>{res.setHeader("Content-Type","text/html");res.end("<title>Page "+req.url+"</title><h1>"+req.url+"</h1>")}).listen(19481,"127.0.0.1")' &
  HTTP_PID=$!

  launch() {
    local p=$1; shift
    open -g -n -a "$APP" --args --user-data-dir="$p" \
      --no-first-run --myarc-skip-onboarding --no-default-browser-check --use-mock-keychain \
      --enable-logging --log-file="$p/chrome.log" --vmodule=workspace_service=1 \
      --enable-features=GlassFrame --disable-features=InitialWebUI \
      --disable-backgrounding-occluded-windows --myarc-background-launch \
      --myarc-visual-parity --myarc-workspace-sidebar --window-size=1280,800 --window-position=40,60 "$@"
    PID=""
    for _ in $(seq 1 80); do
      for q in $(pgrep -f -- "--user-data-dir=$p" || true); do
        ps -o command= -p "$q" | grep -q -- '--type=' && continue
        [[ "$(ps -o command= -p "$q")" == "$BIN "* ]] && { PID=$q; break; }
      done
      [ -n "$PID" ] && break
      sleep 0.25
    done
    [ -n "$PID" ] || { echo "native process did not start" >&2; exit 1; }
  }

  wait_exit() {
    for _ in $(seq 1 $(($1 * 10))); do kill -0 "$PID" 2>/dev/null || return 0; sleep 0.1; done
    return 1
  }

  quit_browser() {
    [ -z "$PID" ] && return 0
    kill -TERM "$PID" 2>/dev/null || true
    wait_exit 20 || { kill -KILL "$PID" 2>/dev/null || true; return 1; }
    PID=""
  }

  wait_for_log() {
    local log=$1 pattern=$2 secs=${3:-15}
    for _ in $(seq 1 $((secs * 4))); do
      grep -Eq "$pattern" "$log" 2>/dev/null && return 0
      sleep 0.25
    done
    return 1
  }

  seed_prefs() {
    mkdir -p "$1/Default"
    printf '{"vertical_tabs":{"enabled":true,"collapsed_state":false,"enabled_first_time":true}}\n' > "$1/Default/Preferences"
  }

  RUNS=0
  FAILS=0

  # Case 1: Real ENOSPC on a 32 MiB HFS+ RAM disk during live workspace save + recovery.
  disk_full_case() {
    RAM_MNT="$WORK/ramdisk"
    mkdir -p "$RAM_MNT"
    RAM_DEV=$(hdiutil attach -nomount ram://65536 | awk '{print $1}')
    trap 'quit_browser || true; [ -n "$RAM_MNT" ] && umount -f "$RAM_MNT" 2>/dev/null || true; [ -n "$RAM_DEV" ] && hdiutil detach -force "$RAM_DEV" >/dev/null 2>&1 || true' EXIT
    newfs_hfs -v MyarcFull "$RAM_DEV" >/dev/null
    mount -t hfs "$RAM_DEV" "$RAM_MNT"

    local p="$RAM_MNT/profile"
    seed_prefs "$p"
    cat > "$p/Default/$FILE" <<'JSON'
{"version":1,"profile_id":"1","next_space_id":"3","next_item_id":"3","next_window_id":"2","spaces":[{"id":"1","profile_id":"1","name":"Everyday"},{"id":"2","profile_id":"1","name":"Work"}],"items":[{"id":"1","placement":1,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/pinned","title":"Pinned","name":"Pinned"},{"id":"2","placement":0,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/start","title":"Start"}],"windows":[{"id":"1","space_id":"1","selected_item_id":"2"}]}
JSON

    launch "$p" "--remote-debugging-port=$CDP_PORT" "http://127.0.0.1:$PORT/start"
    wait_for_log "$p/chrome.log" "Workspace saved in" 20 || { echo "initial save missing" >&2; return 1; }
    sleep 1

    local hash_before
    hash_before=$(shasum -a 256 "$p/Default/$FILE" | awk '{print $1}')

    # Fill the RAM disk to 0 free bytes (ENOSPC).
    dd if=/dev/zero of="$RAM_MNT/filler" bs=65536 2>/dev/null || true
    dd if=/dev/zero of="$RAM_MNT/filler2" bs=4096 2>/dev/null || true
    dd if=/dev/zero of="$RAM_MNT/filler3" bs=512 2>/dev/null || true

    # Trigger a workspace mutation (open a new tab) while disk is full.
    curl -sS -X PUT "http://127.0.0.1:$CDP_PORT/json/new?http://127.0.0.1:$PORT/while-full" >/dev/null
    wait_for_log "$p/chrome.log" "Workspace metadata write failed" 15 || {
      echo "expected Workspace metadata write failed on ENOSPC" >&2
      tail -20 "$p/chrome.log" >&2
      return 1
    }

    local hash_during
    hash_during=$(shasum -a 256 "$p/Default/$FILE" | awk '{print $1}')
    [ "$hash_before" = "$hash_during" ] || { echo "workspace file changed during ENOSPC" >&2; return 1; }
    [ ! -e "$p/Default/$FILE.tmp" ] || { echo "leftover .tmp after ENOSPC" >&2; return 1; }

    # Free disk space and trigger another save.
    rm -f "$RAM_MNT/filler" "$RAM_MNT/filler2" "$RAM_MNT/filler3"
    local saves_before
    saves_before=$(grep -c "Workspace saved in" "$p/chrome.log" || true)
    curl -sS -X PUT "http://127.0.0.1:$CDP_PORT/json/new?http://127.0.0.1:$PORT/recovered" >/dev/null
    for _ in $(seq 1 40); do
      local saves_now
      saves_now=$(grep -c "Workspace saved in" "$p/chrome.log" || true)
      [ "$saves_now" -gt "$saves_before" ] && break
      sleep 0.25
    done
    quit_browser

    # Verify recovered file contains both original Pin and recovered tab.
    /usr/bin/python3 - "$p/Default/$FILE" <<'PY'
import json, sys
state = json.load(open(sys.argv[1]))
urls = [item.get("canonical_url", "") for item in state["items"]]
assert any("/pinned" in u for u in urls), f"lost pinned tab: {urls}"
assert any("/recovered" in u for u in urls), f"missing recovered tab: {urls}"
PY

    # Relaunch on the same profile to verify clean load after recovery.
    mv "$p/chrome.log" "$p/chrome-first.log"
    launch "$p" about:blank
    wait_for_log "$p/chrome.log" "Workspace saved in" 20 || { echo "relaunch save missing" >&2; return 1; }
    if grep -Eq "Workspace (metadata is corrupt|metadata write failed|metadata read failed|file .* is damaged)" "$p/chrome.log"; then
      echo "relaunch reported storage error" >&2; return 1
    fi
    quit_browser
    umount "$RAM_MNT"
    hdiutil detach "$RAM_DEV" >/dev/null
    RAM_DEV=""
    RAM_MNT=""
  }

  # Case 2: Minimal older v1 schema (no optional keys) upgrades cleanly.
  minimal_v1_upgrade_case() {
    local p="$WORK/minimal-v1"
    seed_prefs "$p"
    cat > "$p/Default/$FILE" <<'JSON'
{"version":1,"profile_id":"1","next_space_id":"3","next_item_id":"3","next_window_id":"2","spaces":[{"id":"1","profile_id":"1","name":"Alpha"},{"id":"2","profile_id":"1","name":"Beta"}],"items":[{"id":"1","placement":1,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/legacy-pin","title":"Legacy Pin"},{"id":"2","placement":0,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/legacy-tab","title":"Legacy Tab"}],"windows":[{"id":"1","space_id":"1","selected_item_id":"2"}]}
JSON

    launch "$p" "http://127.0.0.1:$PORT/upgraded"
    wait_for_log "$p/chrome.log" "Workspace saved in" 20 || { echo "minimal v1 save missing" >&2; return 1; }
    for _ in $(seq 1 20); do
      grep -q "/upgraded" "$p/Default/$FILE" 2>/dev/null && break
      sleep 0.25
    done
    if grep -Eq "Workspace (metadata is corrupt|metadata write failed|metadata read failed|file .* is damaged)" "$p/chrome.log"; then
      echo "minimal v1 load reported error" >&2; return 1
    fi
    quit_browser

    /usr/bin/python3 - "$p/Default/$FILE" <<'PY'
import json, sys
state = json.load(open(sys.argv[1]))
assert state["version"] == 1
spaces = {s["id"]: s["name"] for s in state["spaces"]}
assert spaces["1"] == "Alpha" and spaces["2"] == "Beta", spaces
urls = [i.get("canonical_url", "") for i in state["items"]]
assert any("/legacy-pin" in u for u in urls), urls
assert any("/upgraded" in u for u in urls), urls
PY
  }

  # Case 3: Forward-compatible additive unknown keys in v1 are ignored cleanly.
  additive_v1_keys_case() {
    local p="$WORK/additive-v1"
    seed_prefs "$p"
    cat > "$p/Default/$FILE" <<'JSON'
{"version":1,"future_root":{"nested":[1,2,3]},"profile_id":"1","next_space_id":"2","next_item_id":"2","next_window_id":"2","spaces":[{"id":"1","profile_id":"1","name":"Future","future_space_flag":true}],"items":[{"id":"1","placement":1,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/future-pin","title":"Future Pin","future_item_tag":"x"}],"windows":[{"id":"1","space_id":"1","selected_item_id":"1"}]}
JSON

    launch "$p" "http://127.0.0.1:$PORT/after-future"
    wait_for_log "$p/chrome.log" "Workspace saved in" 20 || { echo "additive v1 save missing" >&2; return 1; }
    if grep -Eq "Workspace (metadata is corrupt|metadata write failed|metadata read failed|file .* is damaged)" "$p/chrome.log"; then
      echo "additive v1 load reported error" >&2; return 1
    fi
    quit_browser

    /usr/bin/python3 - "$p/Default/$FILE" <<'PY'
import json, sys
state = json.load(open(sys.argv[1]))
assert state["spaces"][0]["name"] == "Future"
urls = [i.get("canonical_url", "") for i in state["items"]]
assert any("/future-pin" in u for u in urls), urls
PY
  }

  # Case 4: Newer unsupported version (version: 2) is refused without replacing or touching the file.
  newer_v2_refused_case() {
    local p="$WORK/newer-v2"
    seed_prefs "$p"
    cat > "$p/Default/$FILE" <<'JSON'
{"version":2,"profile_id":"1","next_space_id":"2","next_item_id":"2","next_window_id":"2","spaces":[{"id":"1","profile_id":"1","name":"FromV2"}],"items":[{"id":"1","placement":1,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/v2-pin","title":"V2 Pin"}],"windows":[{"id":"1","space_id":"1","selected_item_id":"1"}]}
JSON
    cat > "$p/Default/$FILE.bak" <<'JSON'
{"version":1,"profile_id":"1","next_space_id":"2","next_item_id":"2","next_window_id":"2","spaces":[{"id":"1","profile_id":"1","name":"OldBackup"}],"items":[{"id":"1","placement":1,"owner_id":"1","has_url":true,"canonical_url":"http://127.0.0.1:19481/v1-bak","title":"V1 Bak"}],"windows":[{"id":"1","space_id":"1","selected_item_id":"1"}]}
JSON

    local v2_hash bak_hash
    v2_hash=$(shasum -a 256 "$p/Default/$FILE" | awk '{print $1}')
    bak_hash=$(shasum -a 256 "$p/Default/$FILE.bak" | awk '{print $1}')

    launch "$p" about:blank
    sleep 4
    quit_browser

    if grep -q "loaded the last good copy" "$p/chrome.log"; then
      echo "newer v2 erroneously fell back to .bak" >&2; return 1
    fi
    [ ! -e "$p/Default/$FILE.corrupt" ] || { echo "newer v2 was moved to .corrupt" >&2; return 1; }
    [ "$(shasum -a 256 "$p/Default/$FILE" | awk '{print $1}')" = "$v2_hash" ] || {
      echo "newer v2 file was modified" >&2; return 1
    }
    [ "$(shasum -a 256 "$p/Default/$FILE.bak" | awk '{print $1}')" = "$bak_hash" ] || {
      echo "backup file was modified" >&2; return 1
    }
  }

  run_case() {
    local label=$1 status
    shift
    set +e
    ( set -e; "$@" )
    status=$?
    set -e
    RUNS=$((RUNS + 1))
    if [ "$status" = 0 ]; then
      echo "pass  $label"
    else
      FAILS=$((FAILS + 1))
      echo "FAIL  $label"
    fi
  }

  run_case "disk full (ENOSPC) preserves workspace and recovers when space returns" disk_full_case
  run_case "minimal older v1 schema upgrades cleanly" minimal_v1_upgrade_case
  run_case "additive forward-compatible v1 keys ignored cleanly" additive_v1_keys_case
  run_case "newer schema version (v2) refused without replacing or touching files" newer_v2_refused_case

  echo "$RUNS runs, $FAILS failed"
  [ "$FAILS" = 0 ]
  exit
fi

/usr/bin/lockf -k /tmp/myarc-build.lock "$0" --inner
