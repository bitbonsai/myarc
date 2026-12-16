#!/usr/bin/env bash
# Wrap a one-shot agent or build command inside a Rex tab with OSC 7501
# Program Status updates, stdin EOF protection, log teeing, and optional
# SESSIONS.md TOC logging.
#
# Usage:
#   tools/rex_task.sh <name> <harness> <model> <session_hint> <msg> <log> -- <cmd...>
#
# Optional env:
#   REX_APP  Program Status app name (default: myarc)
#   REX_TOC  Path to a SESSIONS.md table to append a row on completion
set -uo pipefail

if [ "$#" -lt 7 ]; then
  echo "usage: $0 <name> <harness> <model> <session_hint> <msg> <log> -- <cmd...>" >&2
  exit 2
fi

NAME="$1"
HARNESS="$2"
MODEL="$3"
SESSION_HINT="$4"
MSG="$5"
LOG="$6"
shift 6
[ "${1:-}" = "--" ] && shift

APP="${REX_APP:-myarc}"
TOC="${REX_TOC:-}"
START_TS=$(date +%s)
STAMP=$(date "+%Y-%m-%d %H:%M")

mkdir -p "$(dirname "$LOG")"

emit_status() {
  local b64
  b64=$(printf '%s' "$2" | base64 | tr -d '\n')
  printf '\033]7501;state=%s:app=%s:msg=%s\033\\' "$1" "$APP" "$b64"
}

emit_status working "$MSG"
"$@" < /dev/null 2>&1 | tee "$LOG"
rc=${PIPESTATUS[0]}

DUR=$(($(date +%s) - START_TS))
SESSION_ID="$SESSION_HINT"
case "$HARNESS" in
  agy)
    PARSED=$(grep -E '^\{.*"conversation_id"' "$LOG" 2>/dev/null | tail -n 1 | jq -r '.conversation_id // empty' 2>/dev/null || true)
    [ -n "$PARSED" ] && SESSION_ID="\`$PARSED\`"
    ;;
  claude)
    PARSED=$(grep -E '^\{.*"session_id"' "$LOG" 2>/dev/null | tail -n 1 | jq -r '.session_id // empty' 2>/dev/null || true)
    [ -n "$PARSED" ] && SESSION_ID="\`$PARSED\`"
    ;;
esac

if [ -n "$TOC" ]; then
  mkdir -p "$(dirname "$TOC")"
  if [ ! -f "$TOC" ]; then
    printf '| Time | Task | Harness | Model | Session | Dir | Block | Duration | Exit |\n| --- | --- | --- | --- | --- | --- | --- | --- | --- |\n' > "$TOC"
  fi
  echo "| $STAMP | $NAME | $HARNESS | $MODEL | $SESSION_ID | $(basename "$PWD") | \`${REX_BLOCK:-unknown}\` | ${DUR}s | $rc |" >> "$TOC"
fi

if [ "$rc" -eq 0 ]; then
  emit_status done "$NAME finished (${DUR}s)"
else
  emit_status failed "$NAME exited $rc (${DUR}s)"
fi
exit "$rc"
