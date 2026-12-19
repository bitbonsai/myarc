---
name: docs-sync
description: Spin up a dedicated Rex worker tab using a fast, low-cost model to audit and update all user docs in site/docs-src/ against recent releases, reviewing information architecture and applying diataxis, clarity, and unslop before publishing. Trigger on every release or whenever docs drift behind shipped features.
---

# Syncing myArc Docs (`docs-sync`)

Keep `myarc.dev/docs/` accurate after every release without burning coordinator context or expensive model quota.

## 1. Spawn the interactive Rex worker tab

Launch an **interactive** Rex worker tab (no `-p` flag) using `pi` with `opencode-go/deepseek-v4.1-flash` (`--thinking high`) and `-e tools/pi-rex-status.ts` so the user can watch every tool call live and steer mid-turn, while Rex Lua (`tools/wait_turn.lua`) wakes the coordinator automatically when the turn finishes:

```sh
PROMPT_FILE="$(mktemp /tmp/docs-sync-prompt.XXXXXX.md)"
cat > "$PROMPT_FILE" <<'EOF'
<paste the Worker Brief below, filling in SINCE_TAG>
EOF

BLOCK_ID="$(rex window new "↪ docs-sync" \
  --cwd /Users/mwolff/bit/myarc \
  --shell /bin/zsh --interactive --focus=false --keep-open --json -- \
  env MYARC_TASK=docs-sync pi -e tools/pi-rex-status.ts \
  --provider opencode-go --model deepseek-v4.1-flash --thinking high \
  "$(cat "$PROMPT_FILE")" | jq -r '.block_ids[0]')"

WATCH_BLOCK="$BLOCK_ID" rex do -s "$REX_BLOCK" tools/wait_turn.lua
```

Wait for `tools/wait_turn.lua` to print its JSON completion line (never poll). If follow-up fixes are needed, start `WATCH_BLOCK="$BLOCK_ID" rex do -s "$REX_BLOCK" --arg followup=true tools/wait_turn.lua`, wait for `ready` on stderr, and send follow-up instructions to the warm interactive tab with `rex send`. Never auto-close a tab the user is focused on (`rex window list --json` first).

## 2. Worker brief (5-step procedure)

Give the worker this exact checklist:

1. **Build the shipped-reality checklist:**
   - Read `site/changelog.md` (all entries since `SINCE_TAG`, default last 10 releases), `site/release.json`, and `README.md`.
   - List every shipped feature, platform status, import source, shortcut, and setting change (e.g., Dia import, Arc `StorableSidebar.json`, Chrome/Safari/Firefox import, iCloud Drive Sync on macOS, iPadOS TestFlight status, Windows in progress, Agent Control: `Share with Agent`, opt-in `myarc eval`, `--myarc-auto-approve-control`, embedded `myarc skill`, Linux Widevine opt-in, Mini Player, auto-PiP, Favorite unread badges & hover previews, Ctrl+Tab switcher, optional top toolbar, custom shortcuts with website priority, Slirc `#myarc-issues` / `#myarc-general`).
2. **Review Information Architecture (IA):**
   - Inspect `site/docs.py` (`AREAS`, `REDIRECTS`) and `ls site/docs-src/`.
   - Flag any overcrowded page, confusing area label, duplicated guidance, or missing doc page. If renaming/splitting a page, add a redirect entry in `site/docs.py` (`REDIRECTS`).
3. **Audit every page in `site/docs-src/`:**
   - Read every `site/docs-src/*/index.md`.
   - Fix stale claims, missing features, wrong UI paths (wrap UI paths like `` `Settings > General` `` in backticks), outdated platform notes, and broken or outdated cross-links (e.g., `/docs/cli-and-mcp/` → `/docs/agents/`, bug reports → `#myarc-issues` on Slirc).
   - Pay special attention to comparison pages (`myarc-vs-dia`, `myarc-vs-zen`, `arc-browser-alternative`, `arc-alternative-linux`) — they drift fastest when new features ship.
4. **Apply `diataxis`, `clarity`, and `unslop` before saving:**
   - Read `/Users/mwolff/.agents/skills/diataxis/SKILL.md`, `/Users/mwolff/.agents/skills/clarity/SKILL.md`, and `/Users/mwolff/.gemini/config/skills/unslop/SKILL.md`.
   - Keep each page faithful to its Diátaxis mode (Tutorial, How-to, Reference, or Explanation).
   - Remove em dashes, marketing puffery, filler, and vague hedging. Prefer concrete mechanisms, exact UI paths, and short sentences.
5. **Verify before finishing:**
   - Run:
     ```sh
     .venv/bin/python site/build.py
     .venv/bin/python -m unittest discover -s site -p '*_test.py'
     node --test site/gallery.test.mjs
     .venv/bin/python site/check.py
     .venv/bin/python site/check_seo.py
     python3 tools/check_docs.py
     ```
   - Do **not** commit or publish from the worker unless explicitly instructed; leave a clean diff and print a concise summary of (a) IA findings, (b) every file changed and why, and (c) check results.

## 3. Coordinator review & deploy

When `rex wait` returns `exit_code == 0`:
1. Inspect `git diff` across `site/docs-src/` (verify no invented claims, no em dashes, accurate facts).
2. Commit as `bitbonsai <44185+bitbonsai@users.noreply.github.com>` (no AI attribution lines), push `origin main`, and run `.venv/bin/python site/publish.py`.
3. Close the finished `docs-sync` tab once idle (only if not focused by the user).
