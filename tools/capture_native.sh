#!/bin/bash
# Capture the native myArc build window (disposable profile, by-PID cleanup).
# Usage: tools/capture_native.sh [out.png]   env: W=1440 H=900 URL=about:blank SETTLE=3
#   APP=<path to Chromium.app> captures another build, e.g. a checkout copy.
#   URL may list several space-separated URLs; URL=none passes none, so the
#   window opens the way a new window does. KEYS=cmd+t (or PALETTE=1) opens the
#   command palette via --myarc-capture-open-palette and waits KEY_SETTLE (default 2).
#   PALETTE_TEXT="claude plans" pre-fills the palette input to show its results.
#   COPY_URL=1 copies the page URL via --myarc-capture-copy-url and holds the toast.
#   LIBRARY=1 (or downloads/archive) opens the Library via
#   --myarc-capture-open-library, on Spaces unless a section is named. Media
#   and Boosts aren't built, so they open on Spaces too.
#   TOOLTIP=library (or space/create) shows that sidebar footer tooltip via
#   --myarc-capture-footer-tooltip and keeps it up.
#   MENU=1 opens the sidebar's "+" creation menu via
#   --myarc-capture-create-menu and keeps it up.
#   ITEM_MENU=1 opens the first tile's context menu via
#   --myarc-capture-item-menu; seed a Favorite with WORKSPACE.
#   CREATE_SPACE=1 opens the Create a Space panel via
#   --myarc-capture-create-space. CREATE_SPACE=emoji or CREATE_SPACE=icon also
#   opens its icon picker on that tab and keeps it up; CREATE_SPACE=profile
#   opens the Profile menu, CREATE_SPACE=profile-new the Profile name field
#   and CREATE_SPACE=theme the theme popover with pink picked at 60%.
#   SPACE=menu (or footer-menu) opens the current Space's menu from its title
#   (or footer icon) via --myarc-capture-space; SPACE=delete asks to delete the
#   current Space, and SPACE=delete-now deletes it and opens Archived Tabs.
#   SPACE=theme (or icon) holds Edit Theme…'s (or Change Icon…'s) popover open,
#   theme with pink at 60%; theme-save closes it, saving the theme, and
#   icon-save sets the rocket icon. SPACE=theme-other opens the Library, then
#   Edit Theme… of another Space.
#   STACK=1 shows the downloads stack above the Library button via
#   --myarc-capture-downloads-stack and keeps it up. file:// URLs of files
#   Chromium can't show download and seed the stack.
#   WORKSPACE=<file> seeds the profile's myarc-workspace-v1.json, for example
#   with Archived Tabs.
#   LOCAL_STATE=<file> seeds the user-data dir's Local State, for example
#   with other Profiles and their Spaces index.
#   PROFILE_DIR=<dir> uses and keeps that user-data dir, so a later run can
#   relaunch the same profile; it seeds Preferences only the first time.
#   ARGS="--switch …" passes extra command-line switches, for example
#   --proxy-server=127.0.0.1:9 to make every site unreachable.
#   ACTIVATE=<item ID> opens that seeded row once the workspace loads, via
#   --myarc-capture-activate; pair it with URL=none.
#   AGENT_SPACE=1 creates the agent Space via --myarc-test-agent-space, and
#   AGENT_SPACE=select also shows it. Needs a build with myarc_test_hooks, and
#   acts only in the Agent Profile's window, which the first `myarc open`
#   opens.
#   LITTLE_ARC=open opens a Little Arc with Cmd+Opt+N's command via
#   --myarc-capture-little-arc; LITTLE_ARC=move:<ms> instead presses Cmd+O in
#   every open Little Arc <ms> after launch, moving its page into a Space.
#   Pair it with SCRIPT to capture the Little Arc window by its title.
#   SETTINGS=1 (or general/profiles/links/advanced/more/replay) opens the native Settings window via
#   --myarc-capture-open-settings and captures only that window; "more" presses
#   More Settings… and "replay" presses Advanced > Replay welcome tour, and
#   both capture the browser window instead.
#   CONTROL=<dir> passes --myarc-enable-control and serves the control
#   endpoint in <dir> (MYARC_CONTROL_DIR) for myarc. CONTROL_SWITCH=0 sets
#   only the directory, so the Settings switch decides; test-hook builds then
#   take "control-on", "allow", "decline" or "stop" written to <dir>/test-hook.
#   ONBOARDING=<state> seeds the welcome tour record at that state via
#   --myarc-test-onboarding=<state> (welcome, reveal, practice1…3, handoff,
#   complete) and logs each decision; ONBOARDING=1 only logs.
#   ONBOARDING_EVENT=skip_tour (or start_browsing, import) presses that
#   welcome button a second after the sheet shows; back, next or skip_tour
#   presses that coach mark button a second after a coach mark shows, and
#   do does what each card asks (Cmd+D, Ctrl+number, or Create a Space and
#   then Create in its panel).
#   ONBOARDING_IMPORT=<file>
#   makes Import from Arc… read that export instead of asking, and press
#   Import in its preview. ONBOARDING_HOLD=1 keeps the tour at the reveal
#   after the import's crossfade. The welcome's sound is muted with
#   --myarc-test-mute-sound unless SOUND=1. All need myarc_test_hooks.
#   SCREEN_BURST=<seconds> records the whole main display, every app's
#   windows included, from just after launch, as frames in screen-frames/
#   next to the output (tools/bgcapture.swift screen). The welcome's desktop
#   dim covers other apps, so a window burst can't show it. Pair it with
#   ONBOARDING=1 and ARGS=--myarc-test-onboarding-show-delay=<ms> so the
#   burst is running before the intro starts. The frames show the real
#   desktop: keep them out of the repo. BURST=<seconds> records only the
#   browser's largest window the same way, as frames in window-frames/, for
#   Reduce Motion, where the welcome fades in inside a window that a
#   background launch leaves behind other apps.
#   SCRIPT=<file> runs that bash script once the window settles, before the
#   capture, with PID and MYARC_CONTROL_DIR set; it can drive myarc and
#   take its own shots with bgcapture.swift.
#   Every capture downloads into the disposable profile's Downloads folder
#   without asking.
#   The browser launches in the background (open -g) and is captured with
#   ScreenCaptureKit (tools/bgcapture.swift), so it never takes focus.
set -euo pipefail

BASE="$(cd "$(dirname "$0")/.." && pwd)/research-private/captures"
APP="${APP:-$HOME/.cache/myarc-m0/chromium/src/out/MyarcM0/Chromium.app}"
BIN="$APP/Contents/MacOS/$(/usr/libexec/PlistBuddy -c "Print :CFBundleExecutable" "$APP/Contents/Info.plist" 2>/dev/null || echo Chromium)"
W=${W:-1440}; H=${H:-900}; URL=${URL:-about:blank}; SETTLE=${SETTLE:-5}
KEYS=${KEYS:-}; KEY_SETTLE=${KEY_SETTLE:-2}

if [ "${1:-}" = "--inner" ]; then
  OUT=$2
  [ -x "$BIN" ] || { echo "native binary missing: $BIN" >&2; exit 1; }
  KEEP=${PROFILE_DIR:+1}
  PROFILE=${PROFILE_DIR:-$(mktemp -d "${TMPDIR:-/tmp}/myarc-native.XXXXXX")}
  PID=""
  cleanup() {
    if [ -n "$PID" ] && kill -0 "$PID" 2>/dev/null; then
      kill -TERM "$PID" 2>/dev/null || true
      for _ in $(seq 1 50); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
      kill -0 "$PID" 2>/dev/null && kill -KILL "$PID" 2>/dev/null || true
    fi
    # Only delete a profile carrying our marker, and never a kept one.
    [ -z "$KEEP" ] && [ -f "$PROFILE/.myarc-m0-test-profile" ] && rm -rf "$PROFILE"
    true
  }
  trap cleanup EXIT
  mkdir -p "$PROFILE/Default"
  touch "$PROFILE/.myarc-m0-test-profile"
  [ -f "$PROFILE/Default/Preferences" ] || printf '{"vertical_tabs":{"enabled":true,"collapsed_state":false,"enabled_first_time":true},"download":{"default_directory":"%s","prompt_for_download":false}}\n' "$PROFILE/Downloads" > "$PROFILE/Default/Preferences"
  [ -n "${WORKSPACE:-}" ] && cp "$WORKSPACE" "$PROFILE/Default/myarc-workspace-v1.json"
  [ -n "${LOCAL_STATE:-}" ] && cp "$LOCAL_STATE" "$PROFILE/Local State"
  URLS=()
  [ "$URL" = none ] || read -r -a URLS <<< "$URL"
  EXTRA=()
  { [ -n "$KEYS" ] || [ -n "${PALETTE:-}" ]; } && EXTRA+=(--myarc-capture-open-palette)
  [ -n "${PALETTE_TEXT:-}" ] && EXTRA+=(--myarc-capture-palette-text="$PALETTE_TEXT")
  [ -n "${COPY_URL:-}" ] && EXTRA+=(--myarc-capture-copy-url)
  case "${LIBRARY:-}" in
    "") ;;
    1) EXTRA+=(--myarc-capture-open-library) ;;
    *) EXTRA+=(--myarc-capture-open-library="$LIBRARY") ;;
  esac
  [ -n "${TOOLTIP:-}" ] && EXTRA+=(--myarc-capture-footer-tooltip="$TOOLTIP")
  [ -n "${STACK:-}" ] && EXTRA+=(--myarc-capture-downloads-stack)
  [ -n "${MENU:-}" ] && EXTRA+=(--myarc-capture-create-menu)
  [ -n "${ITEM_MENU:-}" ] && EXTRA+=(--myarc-capture-item-menu)
  [ -n "${SPACE:-}" ] && EXTRA+=(--myarc-capture-space="$SPACE")
  case "${CREATE_SPACE:-}" in
    '') ;;
    emoji | icon | profile | profile-new | theme) EXTRA+=(--myarc-capture-create-space="$CREATE_SPACE") ;;
    *) EXTRA+=(--myarc-capture-create-space) ;;
  esac
  [ -n "${ACTIVATE:-}" ] && EXTRA+=(--myarc-capture-activate="$ACTIVATE")
  [ -n "${LITTLE_ARC:-}" ] && EXTRA+=(--myarc-capture-little-arc="$LITTLE_ARC")
  case "${AGENT_SPACE:-}" in
    '') ;;
    select) EXTRA+=(--myarc-test-agent-space=select) ;;
    *) EXTRA+=(--myarc-test-agent-space) ;;
  esac
  case "${ONBOARDING:-}" in
    '') EXTRA+=(--myarc-skip-onboarding) ;;
    1) EXTRA+=(--myarc-test-onboarding) ;;
    *) EXTRA+=(--myarc-test-onboarding="$ONBOARDING") ;;
  esac
  [ -n "${ONBOARDING_EVENT:-}" ] && EXTRA+=(--myarc-test-onboarding-event="$ONBOARDING_EVENT")
  [ -n "${ONBOARDING_IMPORT:-}" ] && EXTRA+=(--myarc-test-onboarding-import="$ONBOARDING_IMPORT")
  [ -n "${ONBOARDING_HOLD:-}" ] && EXTRA+=(--myarc-test-onboarding-hold)
  # The welcome stays silent unless SOUND=1.
  [ -z "${SOUND:-}" ] && EXTRA+=(--myarc-test-mute-sound)
  [ -n "${ARGS:-}" ] && read -r -a MORE <<< "$ARGS" && EXTRA+=("${MORE[@]}")
  OPEN_ENV=()
  if [ -n "${CONTROL:-}" ]; then
    [ "${CONTROL_SWITCH:-1}" = 0 ] || EXTRA+=(--myarc-enable-control)
    OPEN_ENV=(--env "MYARC_CONTROL_DIR=$CONTROL")
  fi
  SHOT_TITLE=()
  case "${SETTINGS:-}" in
    "") ;;
    more) EXTRA+=(--myarc-capture-open-settings=more); KEY_SETTLE=$((KEY_SETTLE + 2)) ;;
    replay) EXTRA+=(--myarc-capture-open-settings=replay); KEY_SETTLE=$((KEY_SETTLE + 4)) ;;
    profiles) EXTRA+=(--myarc-capture-open-settings=profiles); SHOT_TITLE=(Profiles) ;;
    links) EXTRA+=(--myarc-capture-open-settings=links); SHOT_TITLE=(Links) ;;
    advanced) EXTRA+=(--myarc-capture-open-settings=advanced); SHOT_TITLE=(Advanced) ;;
    *) EXTRA+=(--myarc-capture-open-settings); SHOT_TITLE=(General) ;;
  esac
  case "${UPDATER:-}" in
    "") ;;
    1) EXTRA+=(--myarc-capture-updater-ui); SHOT_TITLE=("Software Update") ;;
    *) EXTRA+=(--myarc-capture-updater-ui="$UPDATER"); SHOT_TITLE=("Software Update") ;;
  esac
  # -g: launch without activating, so the user's frontmost app keeps focus.
  open -g -n ${OPEN_ENV[@]+"${OPEN_ENV[@]}"} -a "$APP" --args --user-data-dir="$PROFILE" --no-first-run --no-default-browser-check --use-mock-keychain \
    --enable-features=GlassFrame --disable-features=InitialWebUI \
    --disable-backgrounding-occluded-windows --myarc-background-launch ${EXTRA[@]+"${EXTRA[@]}"} \
    --myarc-visual-parity --myarc-workspace-sidebar --window-size="$W,$H" --window-position=40,60 ${URLS[@]+"${URLS[@]}"}
  for _ in $(seq 1 60); do
    for p in $(pgrep -f -- "--user-data-dir=$PROFILE" || true); do
      ps -o command= -p "$p" | grep -q -- '--type=' || { PID=$p; break; }
    done
    [ -n "$PID" ] && break
    sleep 0.25
  done
  [ -n "$PID" ] || { echo "native process did not start" >&2; exit 1; }
  BURST_PID=""
  if [ -n "${SCREEN_BURST:-}" ]; then
    swift "$(dirname "$0")/bgcapture.swift" screen "$PID" "$(dirname "$OUT")/screen-frames" "$SCREEN_BURST" \
      > "$(dirname "$OUT")/screen-burst.txt" 2>&1 &
    BURST_PID=$!
  elif [ -n "${BURST:-}" ]; then
    # The window burst needs the window, which shows a moment after launch.
    sleep 1
    swift "$(dirname "$0")/bgcapture.swift" burst "$PID" "$(dirname "$OUT")/window-frames" "$BURST" \
      > "$(dirname "$OUT")/window-burst.txt" 2>&1 &
    BURST_PID=$!
  fi
  sleep "$SETTLE"
  [ -n "${EXTRA[*]-}" ] && sleep "$KEY_SETTLE"
  kill -0 "$PID" 2>/dev/null || { echo "native process exited early" >&2; exit 1; }
  if [ -n "${SCRIPT:-}" ]; then
    PID=$PID MYARC_CONTROL_DIR=${CONTROL:-} bash "$SCRIPT" || echo "script exited $?" >&2
  fi
  [ -z "$BURST_PID" ] || wait "$BURST_PID" || echo "burst exited $?" >&2
  swift "$(dirname "$0")/bgcapture.swift" shot "$PID" "$OUT" ${SHOT_TITLE[@]+"${SHOT_TITLE[@]}"}
  WID=bg; RECT=window
  echo "pid=$PID window=$WID rect=$RECT"
  exit 0
fi

if [ -n "${1:-}" ]; then OUT=$1
else
  DIR="${OUTDIR:-$BASE/$(date -u +%Y%m%dT%H%M%SZ)}"
  mkdir -p "$DIR"; OUT="$DIR/native.png"
fi
mkdir -p "$(dirname "$OUT")"
# Lock held only for launch+capture; waits if a build holds it.
/usr/bin/lockf -k /tmp/myarc-build.lock "$0" --inner "$OUT"
echo "$OUT"
