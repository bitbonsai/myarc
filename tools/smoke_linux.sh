#!/bin/bash
# Linux GUI smoke check for a packaged myArc on Hyprland (bb8, Omarchy).
# Launches the app with a throwaway profile, drives its keyboard shortcuts and
# sidebar through Hyprland, quits with Ctrl+Q and checks that Today tabs come
# back, types in Boost > Code, then runs the bundled `myarc` CLI against a local
# test page: open, snapshot, click, eval, dialog, upload and screenshot.
#
# It works in the live session: it switches to its own workspace, moves the
# pointer and uses the clipboard, then puts them back. Unlock the screen first
# and leave keyboard and mouse alone for the two minutes or so it runs. Over SSH it
# finds the running Hyprland by itself.
#
# Usage:
#   tools/smoke_linux.sh [-o|--output <dir>]
# Env:
#   APP=<dir>       unpacked app: chrome, helpers/myarc, myarc (default /opt/myarc)
#   CLI=<binary>    default: $APP/helpers/myarc
#   OUTDIR=<dir>    same as --output (default: a new /tmp/myarc-linux-smoke.*)
#   KEEP=1          keeps the disposable profile and control directory
# Exits 0 when every check passed, 1 when one failed, 2 on wrong usage.
set -uo pipefail

APP="${APP:-/opt/myarc}"
CLI="${CLI:-$APP/helpers/myarc}"
OUTDIR="${OUTDIR:-}"

usage() { sed -n '2,/^# Exits/s/^# \{0,1\}//p' "$0"; }

while [ "$#" -gt 0 ]; do
  case "$1" in
    -o|--output)
      [ -n "${2:-}" ] || { echo "$1 needs a directory" >&2; exit 2; }
      OUTDIR="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done

[ "$(uname -s)" = Linux ] || { echo "smoke_linux.sh runs on Linux only" >&2; exit 2; }

if [ -n "$OUTDIR" ]; then
  mkdir -p "$OUTDIR" || exit 2
  OUTDIR="$(cd "$OUTDIR" && pwd)" || exit 2
else
  OUTDIR="$(mktemp -d /tmp/myarc-linux-smoke.XXXXXX)" || exit 2
fi
SUMMARY="$OUTDIR/summary.txt"
: > "$SUMMARY" || exit 2
echo "output: $OUTDIR"

WORK="$(mktemp -d /tmp/myarc-smoke-work.XXXXXX)" || exit 2
MARKER="$WORK/.myarc-smoke-test-profile"
echo 'Owned synthetic Linux smoke test profile' > "$MARKER"
PROFILE="$WORK/profile"
CONTROL="$WORK/control"
HELPER="$WORK/helper.py"
mkdir -p "$PROFILE" "$CONTROL"
chmod 700 "$CONTROL"

PASSED=0
FAILED=0
APP_PID=""
SERVER_PID=""
MAIN=""
OLD_WORKSPACE=""
OLD_CURSOR=""
OLD_CLIPBOARD=""
CLIPBOARD_TOUCHED=0

pass() { PASSED=$((PASSED + 1)); echo "PASS  $1" | tee -a "$SUMMARY"; }
fail() { FAILED=$((FAILED + 1)); echo "FAIL  $1${2:+: $2}" | tee -a "$SUMMARY"; }
die() { fail "$@"; exit 1; }

# Retries a command every 0.25 s, for at most $1 seconds.
wait_for() {
  local end=$((SECONDS + $1)); shift
  until "$@"; do
    [ "$SECONDS" -lt "$end" ] || return 1
    sleep 0.25
  done
}

# Runs one Hyprland Lua dispatcher; hyprctl reports errors on stdout.
hypr() { [ "$(hyprctl dispatch "$1" 2>&1)" = ok ]; }

dismiss_crash_notice() {
  if command -v omarchy-notification-dismiss > /dev/null; then
    timeout 5 omarchy-notification-dismiss 'Process crashed: chrome' > /dev/null 2>&1
  fi
}

app_alive() { [ -n "$APP_PID" ] && kill -0 "$APP_PID" 2> /dev/null; }
app_gone() { ! app_alive; }

# shellcheck disable=SC2329  # Runs from the EXIT trap.
cleanup() {
  local status=$?
  trap - EXIT INT TERM HUP
  if [ -n "$APP_PID" ]; then
    # setsid made the browser the leader of its own process group.
    kill -TERM "$APP_PID" 2> /dev/null
    wait_for 8 app_gone
    kill -KILL -- "-$APP_PID" 2> /dev/null
    # The profile path is unique to this run; this catches detached helpers.
    pkill -KILL -f -- "$PROFILE" 2> /dev/null
    dismiss_crash_notice
  fi
  [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2> /dev/null
  if [ "$CLIPBOARD_TOUCHED" = 1 ]; then
    if [ -n "$OLD_CLIPBOARD" ]; then
      printf '%s' "$OLD_CLIPBOARD" | wl-copy > /dev/null 2>&1
    else
      wl-copy --clear > /dev/null 2>&1
    fi
  fi
  [ -n "$OLD_WORKSPACE" ] && hypr "hl.dsp.focus({ workspace = \"$OLD_WORKSPACE\" })"
  [ -n "$OLD_CURSOR" ] && hypr "hl.dsp.cursor.move({ $OLD_CURSOR })"
  if [ -n "${KEEP:-}" ]; then
    echo "kept $WORK"
  elif [ -f "$MARKER" ]; then
    rm -rf "$WORK"
  fi
  { echo; echo "$PASSED passed, $FAILED failed"; } | tee -a "$SUMMARY"
  echo "output: $OUTDIR"
  [ "$status" -ne 0 ] || [ "$FAILED" -eq 0 ] || status=1
  exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP

cat > "$HELPER" <<'PY'
"""Test page server, version label lookup and screenshot measurements."""
import http.server
import mmap
import re
import sys

# Fills the page, so a screenshot shows where the page starts.
PAGE_COLOR = (18, 184, 134)
TOLERANCE = 24

PAGE = '''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>myArc smoke page</title>
<style>
  html { background: rgb(18, 184, 134) }
  body { margin: 0; padding: 24px; font: 16px sans-serif; width: 320px }
  button, input { display: block; margin: 8px 0 }
</style>
</head>
<body>
<h1>Smoke page ready</h1>
<p id="status">idle</p>
<button id="count">Count clicks</button>
<button id="alert">Open alert</button>
<button id="confirm">Open confirm</button>
<button id="prompt">Open prompt</button>
<input id="file" type="file" aria-label="Smoke upload">
<script>
  const status = document.querySelector('#status')
  const say = text => { status.textContent = text }
  const on = (id, event, run) =>
    document.querySelector(id).addEventListener(event, run)
  let clicks = 0
  on('#count', 'click', () => say(`clicked ${++clicks}`))
  on('#alert', 'click', () => {
    say('waiting')
    alert('Smoke alert')
    say('alert closed')
  })
  on('#confirm', 'click', () => {
    say('waiting')
    say(`confirm gave ${confirm('Smoke confirm')}`)
  })
  on('#prompt', 'click', () => {
    say('waiting')
    say(`prompt gave ${prompt('Smoke prompt', 'default')}`)
  })
  on('#file', 'change', async event => {
    const [file] = event.target.files
    say(`uploaded ${file.name} with ${await file.text()}`)
  })
</script>
</body>
</html>
'''.encode()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        found = self.path.split('?')[0] == '/'
        body = PAGE if found else b''
        self.send_response(200 if found else 404)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def serve(port_file):
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    with open(port_file, 'w') as out:
        out.write(f'{server.server_address[1]}\n')
    server.serve_forever()


def has_label(binary, version):
    """Whether the binary holds `version` as a whole C string."""
    pattern = rb'(?<![0-9.])' + re.escape(version.encode()) + rb'\0'
    with open(binary, 'rb') as file:
        with mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
            return re.search(pattern, data) is not None


def read_ppm(path):
    with open(path, 'rb') as file:
        data = file.read()
    header = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    if not header:
        raise SystemExit(f'{path} is not an 8-bit PPM')
    return int(header[1]), int(header[2]), data[header.end():]


def close(a, b):
    return all(abs(x - y) <= TOLERANCE for x, y in zip(a, b))


def page_origin(path):
    """Left and top edge of the page: the first 20 px run of its color."""
    width, height, data = read_ppm(path)

    def first_run(length, at):
        run = 0
        for i in range(length):
            offset = 3 * at(i)
            run = run + 1 if close(data[offset:offset + 3], PAGE_COLOR) else 0
            if run == 20:
                return i - 19
        return -1

    row = height * 3 // 4
    column = width * 3 // 4
    print(first_run(width, lambda x: row * width + x),
          first_run(height, lambda y: y * width + column))


def changed(before, after, *box):
    """Percent of pixels that differ inside left, top, right, bottom."""
    width, height, old = read_ppm(before)
    if (width, height) != read_ppm(after)[:2]:
        raise SystemExit('the window changed size between screenshots')
    new = read_ppm(after)[2]
    left, top, right, bottom = map(int, box)
    total = differs = 0
    for y in range(max(top, 0), min(bottom, height), 2):
        for x in range(max(left, 0), min(right, width), 2):
            offset = 3 * (y * width + x)
            total += 1
            differs += not close(old[offset:offset + 3], new[offset:offset + 3])
    print(100 * differs // max(total, 1))


def panel(before, after, left):
    """Left, top, right and bottom of what opened over the page.

    Only rows and columns with at least 120 changed pixels count, which leaves
    out tooltips, carets and page text. Prints -1s when nothing did.
    """
    width, height, old = read_ppm(before)
    if (width, height) != read_ppm(after)[:2]:
        raise SystemExit('the window changed size between screenshots')
    new = read_ppm(after)[2]
    rows, columns = {}, {}
    for y in range(0, height, 2):
        for x in range(int(left), width, 2):
            offset = 3 * (y * width + x)
            if not close(old[offset:offset + 3], new[offset:offset + 3]):
                rows[y] = rows.get(y, 0) + 1
                columns[x] = columns.get(x, 0) + 1
    rows = [y for y, count in rows.items() if count >= 60]
    columns = [x for x, count in columns.items() if count >= 60]
    if rows and columns:
        print(min(columns), min(rows), max(columns), max(rows))
    else:
        print(-1, -1, -1, -1)


command, *arguments = sys.argv[1:]
if command == 'serve':
    serve(*arguments)
elif command == 'has-label':
    sys.exit(0 if has_label(*arguments) else 1)
elif command == 'page-origin':
    page_origin(*arguments)
elif command == 'changed':
    changed(*arguments)
elif command == 'panel':
    panel(*arguments)
PY

# --- Versions, before anything opens ---

for tool in hyprctl jq grim wl-copy wl-paste python3 setsid timeout pkill; do
  command -v "$tool" > /dev/null || die 'required tools' "$tool is missing"
done
[ -x "$APP/chrome" ] || die 'app files' "$APP/chrome is missing"
[ -x "$CLI" ] || die 'app files' "$CLI is missing"

# `chrome --version` prints Chromium's version. The myArc release label is a
# string inside the binary, and packages repeat it in README.txt.
CLI_VERSION="$("$CLI" --version | awk 'NR == 1 { print $2 }')"
[ -n "$CLI_VERSION" ] || die 'CLI version matches app' 'the CLI printed no version'
python3 "$HELPER" has-label "$APP/chrome" "$CLI_VERSION" ||
  die 'CLI version matches app' "CLI is $CLI_VERSION, which the app binary does not carry"
if [ -f "$APP/README.txt" ]; then
  PACKAGE_VERSION="$(sed -n '1s/^myArc Linux \([^ ]*\) .*/\1/p' "$APP/README.txt")"
  [ "$PACKAGE_VERSION" = "$CLI_VERSION" ] ||
    die 'CLI version matches app' "CLI is $CLI_VERSION, package is ${PACKAGE_VERSION:-unlabeled}"
fi
pass "CLI version matches app ($CLI_VERSION)"

# --- Session, test page and launch ---

export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
if [ -z "${HYPRLAND_INSTANCE_SIGNATURE:-}" ]; then
  INSTANCE="$(hyprctl instances -j | jq -c 'max_by(.time) // empty')"
  [ -n "$INSTANCE" ] || die 'Hyprland session' 'none is running'
  HYPRLAND_INSTANCE_SIGNATURE="$(jq -r .instance <<< "$INSTANCE")"
  WAYLAND_DISPLAY="$(jq -r .wl_socket <<< "$INSTANCE")"
  export HYPRLAND_INSTANCE_SIGNATURE WAYLAND_DISPLAY
fi
hyprctl version > /dev/null 2>&1 || die 'Hyprland session' 'hyprctl cannot reach it'

python3 "$HELPER" serve "$WORK/port" &
SERVER_PID=$!
wait_for 5 test -s "$WORK/port" || die 'test page server' 'it did not start'
URL="http://127.0.0.1:$(cat "$WORK/port")/"

OLD_WORKSPACE="$(hyprctl activeworkspace -j |
  jq -r 'if .id > 0 then "\(.id)" elif (.name | startswith("special")) then .name else "name:\(.name)" end')"
OLD_CURSOR="$(hyprctl cursorpos -j | jq -r '"x = \(.x), y = \(.y)"')"
hypr 'hl.dsp.focus({ workspace = "name:myarc-smoke" })' ||
  die 'Hyprland session' 'no Lua dispatchers; needs Hyprland with a Lua config'

export MYARC_CONTROL_DIR="$CONTROL"
unset MYARC_CLI_STATE_PATH MYARC_MAX_INLINE_BYTES MYARC_SCRATCH_DIR

# Edit Boost has no default keys. Give it Ctrl+Alt+B (key code 66, modifiers 4
# and 8) the way Settings > Shortcuts saves it.
printf '%s\n' '{"myarc":{"shortcuts":{"overrides":{"edit_boost":{"key":66,"modifiers":12}}}}}' \
  > "$PROFILE/Local State"

# The packaged launcher adds the same three flags; a bare build has none.
LAUNCH=("$APP/myarc")
[ -x "$APP/myarc" ] ||
  LAUNCH=("$APP/chrome" --class=myarc --myarc-visual-parity --myarc-workspace-sidebar)

# Addresses of the app's visible windows.
app_windows() {
  hyprctl clients -j |
    jq -r --argjson pid "$APP_PID" '.[] | select(.pid == $pid and .mapped and (.hidden | not)) | .address'
}
find_main() { MAIN="$(app_windows | head -1)"; [ -n "$MAIN" ] || app_gone; }

# Starts the app on the test profile with these URLs and waits until it is
# ready. Sets APP_PID and MAIN, or START_ERROR when it fails.
START_ERROR=""
start_app() {
  MAIN=""
  # An earlier run's endpoint would look like this one's.
  rm -f "$CONTROL/control.json"
  # The resolver rule keeps the run offline, which also stops the update toast.
  setsid "${LAUNCH[@]}" --user-data-dir="$PROFILE" --ozone-platform=wayland \
    --no-first-run --no-default-browser-check --password-store=basic \
    --myarc-skip-onboarding --myarc-enable-control \
    --myarc-auto-approve-control --myarc-allow-control-eval \
    --host-resolver-rules='MAP * ~NOTFOUND, EXCLUDE 127.0.0.1' \
    --enable-logging=stderr "$@" >> "$OUTDIR/app.log" 2>&1 < /dev/null &
  APP_PID=$!
  wait_for 20 find_main
  if [ -z "$MAIN" ]; then
    START_ERROR='no window appeared; see app.log'
    return 1
  fi
  if ! wait_for 15 test -f "$CONTROL/control.json"; then
    START_ERROR='control.json never appeared; see app.log'
    return 1
  fi
}
: > "$OUTDIR/app.log"
start_app "$URL?tab=1" "$URL?tab=2" || die 'app launches' "$START_ERROR"
pass 'app launches with a clean profile'

# --- Input and screenshots ---

main_active() { [ "$(hyprctl activewindow -j | jq -r '.address // empty')" = "$MAIN" ]; }
focus_main() {
  main_active && return
  hypr "hl.dsp.focus({ window = \"address:$MAIN\" })" && wait_for 3 main_active
}

# Presses a chord in the main window, never in another one. Down and up are
# separate because send_shortcut can leave the key repeating.
press() {
  focus_main || return 1
  hypr "hl.dsp.send_key_state({ mods = \"$1\", key = \"$2\", state = \"down\", window = \"address:$MAIN\" })" || return 1
  sleep 0.05
  hypr "hl.dsp.send_key_state({ mods = \"$1\", key = \"$2\", state = \"up\", window = \"address:$MAIN\" })"
}

# Sets X, Y, W and H to a window's place in layout coordinates.
geometry() {
  read -r X Y W H < <(hyprctl clients -j |
    jq -r --arg a "$1" '.[] | select(.address == $a) | "\(.at[0]) \(.at[1]) \(.size[0]) \(.size[1])"')
}

# Saves the window's area as a PNG for people to look at.
shot() {
  geometry "${2:-$MAIN}"
  grim -g "$X,$Y ${W}x$H" "$OUTDIR/$1.png"
}
# Saves the main window at one pixel per layout unit, for measuring.
measure() {
  geometry "$MAIN"
  grim -s 1 -t ppm -g "$X,$Y ${W}x$H" "$WORK/$1.ppm"
}
# Sets PAGE_LEFT and PAGE_TOP.
page_origin() {
  measure origin &&
    read -r PAGE_LEFT PAGE_TOP < <(python3 "$HELPER" page-origin "$WORK/origin.ppm")
}
sidebar_shown() { page_origin && [ "$PAGE_LEFT" -ge 120 ]; }
sidebar_hidden() { page_origin && [ "$PAGE_LEFT" -ge 0 ] && [ "$PAGE_LEFT" -lt 60 ]; }
# Whether at least $1 percent of a box differs from before.ppm.
box_changed() {
  local percent
  measure after || return 1
  percent="$(python3 "$HELPER" changed "$WORK/before.ppm" "$WORK/after.ppm" "${@:2}")" || return 1
  [ "$percent" -ge "$1" ]
}

# Moves the pointer to a place in the main window.
point_at() {
  focus_main && geometry "$MAIN" &&
    hypr "hl.dsp.cursor.move({ x = $((X + $1)), y = $((Y + $2)) })"
}
click_at() {
  point_at "$1" "$2" || return 1
  sleep 0.3
  hypr 'hl.dsp.send_shortcut({ mods = "", key = "mouse:272" })'
}
# Makes a new main window ready to measure.
prepare_main() {
  focus_main || return 1
  hypr "hl.dsp.window.set_prop({ window = \"address:$MAIN\", prop = \"opaque\", value = \"true\" })"
  geometry "$MAIN"
  # Away from the sidebar, which peeks out under the pointer when hidden.
  point_at $((W / 2)) $((H / 2))
  dismiss_crash_notice
}

prepare_main || die 'main window takes focus' 'is the screen locked?'
wait_for 15 sidebar_shown || die 'test page shows beside the sidebar' "page left edge at ${PAGE_LEFT:-?}"
shot 01-launched

# --- Keyboard shortcuts and sidebar ---

SIDEBAR_WIDTH=$PAGE_LEFT
if press CTRL S && wait_for 4 sidebar_hidden; then
  sleep 0.3
  shot 02-sidebar-hidden
  if press CTRL S && wait_for 4 sidebar_shown; then
    pass 'Ctrl+S hides and shows the sidebar'
  else
    fail 'Ctrl+S hides and shows the sidebar' "it stayed hidden, page left edge at $PAGE_LEFT"
  fi
else
  fail 'Ctrl+S hides and shows the sidebar' "it stayed visible, page left edge at $PAGE_LEFT"
fi

sleep 0.5
page_origin
TOP_BEFORE=$PAGE_TOP
if press 'CTRL SHIFT' B; then
  # Nothing should happen, so give a bar time to slide in.
  sleep 1.5
  page_origin
  shot 03-no-bookmarks-bar
  if [ "$TOP_BEFORE" -ge 0 ] && [ "$PAGE_TOP" = "$TOP_BEFORE" ]; then
    pass 'Ctrl+Shift+B shows no bookmarks bar'
  else
    fail 'Ctrl+Shift+B shows no bookmarks bar' "page top moved from $TOP_BEFORE to $PAGE_TOP"
  fi
else
  fail 'Ctrl+Shift+B shows no bookmarks bar' 'could not press the keys'
fi

# Empty sidebar, below the tabs and above the footer. The menu is about as dark
# as the sidebar and opens above or below the pointer, so look for it where it
# runs over the bright page: 20 to 140 px in, up to 300 px either way.
MENU_X=$((SIDEBAR_WIDTH / 2))
MENU_Y=$((H * 65 / 100))
if point_at "$MENU_X" "$MENU_Y" && sleep 0.5 && measure before &&
  hypr 'hl.dsp.send_shortcut({ mods = "", key = "mouse:273" })' &&
  wait_for 4 box_changed 20 $((SIDEBAR_WIDTH + 20)) $((MENU_Y - 300)) \
    $((SIDEBAR_WIDTH + 140)) $((MENU_Y + 300)); then
  pass 'right-click on the sidebar opens a menu'
else
  fail 'right-click on the sidebar opens a menu' 'no menu showed over the page'
fi
sleep 0.3
shot 04-sidebar-menu
press '' Escape
point_at $((W / 2)) $((H / 2))
sleep 0.5

if wl-paste --list-types 2> /dev/null | grep -q '^text/plain'; then
  OLD_CLIPBOARD="$(timeout 5 wl-paste -n 2> /dev/null)"
fi
CLIPBOARD_TOUCHED=1
printf 'smoke: nothing copied' | wl-copy > /dev/null 2>&1
url_copied() {
  COPIED="$(timeout 5 wl-paste -n 2> /dev/null)"
  [ "$COPIED" = "$URL?tab=1" ] || [ "$COPIED" = "$URL?tab=2" ]
}
COPIED=""
if press 'CTRL SHIFT' C && wait_for 4 url_copied; then
  pass 'Ctrl+Shift+C copies the current URL'
else
  fail 'Ctrl+Shift+C copies the current URL' "clipboard holds \"${COPIED:0:120}\""
fi

SETTINGS=""
find_settings() { SETTINGS="$(app_windows | grep -vxF "$KNOWN" | head -1)"; [ -n "$SETTINGS" ]; }
settings_closed() { ! app_windows | grep -qxF "$SETTINGS"; }
KNOWN="$(app_windows)"
if press CTRL comma && wait_for 6 find_settings; then
  sleep 0.5
  shot 05-settings "$SETTINGS"
  if hyprctl clients -j | jq -e --arg a "$SETTINGS" '.[] | select(.address == $a) | .floating == true' > /dev/null; then
    pass 'Ctrl+, opens Settings as a floating window'
  else
    fail 'Ctrl+, opens Settings as a floating window' 'the window is tiled'
  fi
  hypr "hl.dsp.window.close({ window = \"address:$SETTINGS\" })"
  wait_for 4 settings_closed || fail 'Settings closes' 'the window is still open'
else
  fail 'Ctrl+, opens Settings as a floating window' 'no new window appeared'
fi

focus_main
sleep 0.5
measure before
if press 'CTRL SHIFT' L && wait_for 5 box_changed 5 0 0 "$SIDEBAR_WIDTH" "$H"; then
  pass 'Ctrl+Shift+L opens the Library'
else
  fail 'Ctrl+Shift+L opens the Library' 'the sidebar area did not change'
fi
sleep 0.6
shot 06-library
press '' Escape
sleep 0.6

# URLs of the saved Today tabs (placement 0), one per line. The app saves this
# file on every change. An empty Space keeps a placeholder without a URL, which
# the sidebar doesn't list, so that one is left out.
today_urls() {
  jq -r '.items[] | select(.placement == 0 and .has_url) | .canonical_url' \
    "$PROFILE/Default/myarc-workspace-v1.json" 2> /dev/null
}
# Fails while the file can't be read, instead of counting that as no tabs.
today_count() { local urls; urls="$(today_urls)" && grep -c . <<< "$urls"; }
today_is() { [ "$(today_count)" = "$1" ]; }
if ! wait_for 5 today_is 2; then
  fail 'Ctrl+Shift+K clears the Today tabs' "expected 2 tabs before, found $(today_count)"
elif press 'CTRL SHIFT' K && wait_for 8 today_is 0; then
  pass 'Ctrl+Shift+K clears the Today tabs'
else
  fail 'Ctrl+Shift+K clears the Today tabs' "$(today_count) left"
fi
sleep 0.5
shot 07-today-cleared

# --- Quit and restore ---

today_has() {
  local urls url
  urls="$(today_urls)" || return 1
  for url in "$@"; do grep -qxF -- "$url" <<< "$urls" || return 1; done
}
# Opens a URL the way a person does: Ctrl+T, paste, Enter. An empty Space may
# show the Command Bar already, so Escape closes that first.
open_today_tab() {
  printf '%s' "$1" | wl-copy > /dev/null 2>&1
  press '' Escape
  sleep 0.5
  press CTRL T || return 1
  sleep 0.8
  press CTRL V || return 1
  sleep 0.5
  press '' Return && wait_for 8 today_has "$1"
}

KEEP_A="$URL?tab=keep-a"
KEEP_B="$URL?tab=keep-b"
QUIT_CHECK='Ctrl+Q keeps Today tabs for the next launch'
if ! open_today_tab "$KEEP_A" || ! open_today_tab "$KEEP_B"; then
  fail "$QUIT_CHECK" 'could not open two Today tabs with Ctrl+T'
else
  wait_for 8 sidebar_shown
  shot 08-before-quit
  # The window can go before the key comes up, so only the exit counts.
  press CTRL Q
  if ! wait_for 15 app_gone; then
    fail "$QUIT_CHECK" 'the app is still running'
  else
    SAVED="$(today_count)"
    # No URLs here: whatever shows up was restored.
    start_app || die 'app launches again after Ctrl+Q' "$START_ERROR"
    prepare_main || die 'app launches again after Ctrl+Q' 'its window takes no focus'
    # The page area shows the selected tab only if its page really came back.
    wait_for 15 sidebar_shown
    PAGE_BACK=$?
    # Startup may still drop tabs from the file, so give it time to.
    sleep 2
    shot 09-relaunched
    if ! today_has "$KEEP_A" "$KEEP_B"; then
      fail "$QUIT_CHECK" "$SAVED of 2 saved at quit, $(today_count) after relaunch"
    elif [ "$PAGE_BACK" -ne 0 ]; then
      fail "$QUIT_CHECK" 'both tabs are listed, but the selected page did not load'
    else
      pass "$QUIT_CHECK"
    fi
  fi
fi

# --- Boost > Code ---

# Sets P_LEFT, P_TOP, P_RIGHT and P_BOTTOM to what opened over the page since
# before.ppm, and succeeds when it is $1 to $2 px wide.
panel_is() {
  measure after || return 1
  read -r P_LEFT P_TOP P_RIGHT P_BOTTOM < <(python3 "$HELPER" panel \
    "$WORK/before.ppm" "$WORK/after.ppm" "$PAGE_LEFT")
  [ "${P_LEFT:--1}" -ge 0 ] &&
    [ $((P_RIGHT - P_LEFT)) -ge "$1" ] && [ $((P_RIGHT - P_LEFT)) -le "$2" ]
}
boost_css_saved() {
  app_gone ||
    jq -e 'any(.boosts[]; .custom_css | ascii_downcase == "h")' \
      "$PROFILE/Default/myarc-boosts-v1.json" > /dev/null 2>&1
}

BOOST_CHECK='typing in Boost > Code'
if ! open_today_tab "$URL?tab=boost" || ! wait_for 8 sidebar_shown; then
  fail "$BOOST_CHECK" 'could not open a page to boost'
else
  sleep 0.5
  measure before
  # The card is 272 px wide, and 408 px once Code is open.
  if ! press 'CTRL ALT' B || ! wait_for 6 panel_is 240 310; then
    fail "$BOOST_CHECK" 'the Boost editor did not open'
  else
    # Code is the last button, 38 px high above a 14 px margin. Measure again
    # once the card has faded in.
    sleep 0.5
    panel_is 240 310
    if ! click_at $(((P_LEFT + P_RIGHT) / 2)) $((P_BOTTOM - 33)) ||
      ! wait_for 6 panel_is 370 450; then
      fail "$BOOST_CHECK" 'the Code panel did not open'
    else
      sleep 0.5
      panel_is 370 450
      click_at $(((P_LEFT + P_RIGHT) / 2)) $(((P_TOP + P_BOTTOM) / 2))
      sleep 0.3
      press '' H
      # The editor saves 0.4 s after the last key, which also proves the key
      # got there.
      wait_for 8 boost_css_saved
      SAVED_CSS=$?
      # Highlighting and the live preview may still be running.
      sleep 1
      if app_gone; then
        fail "$BOOST_CHECK" 'the browser crashed; see app.log'
      elif [ "$SAVED_CSS" -ne 0 ]; then
        fail "$BOOST_CHECK" 'the browser stayed up, but the text was never saved'
      else
        pass "$BOOST_CHECK"
      fi
    fi
    if app_alive; then
      shot 10-boost-code
      # The same keys close the card.
      press 'CTRL ALT' B
    fi
  fi
fi
CRASHED=0
if app_gone; then
  # Bring it back, so the CLI checks still say something.
  CRASHED=1
  dismiss_crash_notice
  start_app || die 'app launches again after a crash' "$START_ERROR"
  prepare_main
fi

# --- CLI against the test page ---

OUT=""
# Runs the CLI into OUT and keeps a transcript.
cli() {
  local status
  OUT="$(timeout 30 "$CLI" "$@" 2>&1)"
  status=$?
  printf '$ myarc %s\n%s\n[exit %d]\n\n' "$*" "$OUT" "$status" >> "$OUTDIR/cli.log"
  return "$status"
}
snapshot_has() { cli snapshot && grep -qF -- "$1" <<< "$OUT"; }

# Takes a fresh snapshot and sets REF to the element with this name.
find_ref() {
  REF=""
  cli snapshot || return 1
  REF="$(grep -F -- "$1" <<< "$OUT" | sed -n 's/.*\[ref=\(e[0-9]*\)\].*/\1/p' | head -1)"
  [ -n "$REF" ]
}

# check_dialog <kind> <accept|dismiss> <expected page text> [<prompt text>]
check_dialog() {
  local kind="$1" action="$2" expected="$3" name="myarc dialog $2 answers $1"
  local line="dialog $kind \"Smoke $kind\""
  if ! find_ref "Open $kind"; then
    fail "$name" 'its button has no ref'
    return
  fi
  cli click "@$REF"
  if ! grep -qF -- "$line" <<< "$OUT" && ! wait_for 4 snapshot_has "$line"; then
    fail "$name" 'no dialog was reported'
  elif ! cli dialog "$action" "${@:4}"; then
    fail "$name" "$(head -1 <<< "$OUT")"
  elif ! wait_for 5 snapshot_has "$expected"; then
    fail "$name" "the page never said \"$expected\""
  elif grep -qF -- "$line" <<< "$OUT"; then
    fail "$name" 'the dialog is still open'
  else
    pass "$name"
  fi
}

if cli open "$URL?tab=cli" && grep -qF 'myArc smoke page' <<< "$OUT"; then
  pass 'myarc open'
else
  fail 'myarc open' "$(head -1 <<< "$OUT")"
fi

if wait_for 5 snapshot_has 'Smoke page ready'; then
  pass 'myarc snapshot'
else
  fail 'myarc snapshot' 'the heading is missing'
fi

if find_ref 'Count clicks' && cli click "@$REF" && wait_for 4 snapshot_has 'clicked 1'; then
  pass 'myarc click'
else
  fail 'myarc click' 'the page saw no click'
fi

if cli eval 'document.title' && grep -qF 'myArc smoke page' <<< "$OUT"; then
  pass 'myarc eval'
else
  fail 'myarc eval' "$(head -1 <<< "$OUT")"
fi

check_dialog alert accept 'alert closed'
check_dialog alert dismiss 'alert closed'
check_dialog confirm accept 'confirm gave true'
check_dialog confirm dismiss 'confirm gave false'
check_dialog prompt accept 'prompt gave typed by smoke' 'typed by smoke'
check_dialog prompt dismiss 'prompt gave null'

UPLOAD="$WORK/smoke-upload.txt"
printf 'smoke file content' > "$UPLOAD"
if find_ref 'Smoke upload' && cli upload "@$REF" "$UPLOAD" &&
  wait_for 5 snapshot_has 'uploaded smoke-upload.txt with smoke file content'; then
  pass 'myarc upload'
else
  fail 'myarc upload' 'the page never read the file'
fi

is_image() {
  case "$(od -An -tx1 -N3 "$1" 2> /dev/null | tr -d ' ')" in 89504e|ffd8ff) ;; *) return 1 ;; esac
}
if cli screenshot "$OUTDIR/11-cli-page.png" && is_image "$OUTDIR/11-cli-page.png"; then
  pass 'myarc screenshot'
else
  fail 'myarc screenshot' 'no image was written'
fi

# --- Still healthy ---

if [ "$CRASHED" = 1 ]; then
  fail 'app stays up' 'it crashed during the run; see app.log'
elif ! app_alive; then
  fail 'app stays up' 'it quit during the run; see app.log'
elif grep -qE ':FATAL:|Check failed|Received signal' "$OUTDIR/app.log"; then
  fail 'app stays up' 'app.log has a crash'
else
  pass 'app stays up'
fi
