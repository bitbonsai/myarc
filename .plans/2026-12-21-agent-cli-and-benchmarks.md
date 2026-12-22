# Agent CLI/MCP Upgrades & Benchmarks Plan

Created: 2026-12-21
Status: Completed (Packs A, B, C, D implemented & verified on macOS; Linux parity run pending)

## Goal

Close the highest-leverage developer and coding-agent gaps surfaced by comparing `myArc` against `ardia.dev`, while preserving `myArc`'s stricter Agent Space + single-tab Share with Agent security model.

## Explicit Non-Goals

- **No full-profile agent access by default.** Keep the isolated Agent Space + explicit per-tab **Share with Agent** model so an agent never inherits unrelated banking, email, or work cookies. Highlight this as a deliberate security advantage.
- **No OS-wide Computer Use** (driving Finder, Mail, Calendar, etc.). Keep `myarc` focused on browser control.

---

## Part 1: CLI & MCP Upgrades (`myarc` + `browser/foundation`)

Every new capability is added to the shared control protocol (`crates/control-protocol`, `browser/foundation/control_host.cc`, `crates/myarc-cli`), automatically exposing both CLI subcommands and `myarc mcp` tools.

### 1.1 Console log inspection (`myarc console` / `page_console`)
- **Why:** Coding agents debugging web apps need `console.error`, warnings, and uncaught exceptions without injecting `eval` shims.
- **Implementation:**
  - Observe `WebContentsObserver::OnDidAddMessageToConsole` for Agent Space tabs and shared tabs.
  - Keep a bounded per-tab ring buffer (max 200 entries, each message truncated to 2 KiB, cleared on cross-origin navigation unless `--keep`).
  - CLI: `myarc console [--tab <id>] [--level error|warn|all] [--limit N] [--clear] [-o <file>]`.
  - MCP: `page_console`.
- **Acceptance:** Triggering `console.error('boom')` and an uncaught `TypeError` in a test page returns both entries in order with level, text, source URL, and line number; buffer caps cleanly at 200 entries.

### 1.2 Failed network request inspection (`myarc network` / `page_network`)
- **Why:** Agents need to spot 4xx/5xx API responses and failed asset loads during E2E debugging.
- **Implementation:**
  - Track completed/failed loads via `WebContentsObserver::ResourceLoadComplete` and `DidFinishNavigation`.
  - Store only metadata (method, sanitized URL without query secrets or full URL on local dev, status code, net error, resource type, duration ms). Never store request/response bodies or `Authorization`/`Cookie` headers.
  - Ring buffer capped at 200 entries per tab.
  - CLI: `myarc network [--tab <id>] [--errors-only] [--limit N] [--clear] [-o <file>]`.
  - MCP: `page_network`.
- **Acceptance:** Page fetching a 404 and a 500 endpoint reports both entries under `myarc network --errors-only`; no headers or bodies leak.

### 1.3 Viewport emulation (`myarc viewport` / `page_viewport`)
- **Why:** Responsive layout testing without resizing the user's browser window.
- **Implementation:**
  - Apply device/viewport override on the target `WebContents` (bounded width/height, e.g. 320..3840) and reset on `myarc viewport reset` or tab close.
  - CLI: `myarc viewport <WxH> [--scale <dpr>]` / `myarc viewport reset`.
  - MCP: `page_viewport`.
- **Acceptance:** `myarc viewport 390x844` changes `window.innerWidth` to `390` and `myarc screenshot` captures the mobile layout without resizing the host window.

### 1.4 Ephemeral background tabs (`--ephemeral` / `--close`)
- **Why:** One-shot agent lookups and scrapes shouldn't clutter the Agent Space sidebar.
- **Implementation:**
  - Add `--ephemeral` (alias `--close`) to `myarc open` and `myarc batch`: creates a background tab in Agent Space, runs the command/batch, returns the output, and closes the tab in a `finally` cleanup path even on error.
  - MCP: optional `ephemeral: true` parameter on `tab_open` / `page_batch`.
- **Acceptance:** Running `myarc open --ephemeral https://example.com` returns the outline and leaves zero new tabs in `myarc tabs`.

### 1.5 Skill status command (`myarc skill status`)
- **Why:** Complements the existing 1-click GUI install and auto-refresh by letting terminal users verify installed skills and version freshness.
- **Implementation:**
  - Inspect `~/.agents/skills/myarc-browser/SKILL.md` and harness symlinks/paths (`~/.claude/skills/`, `~/.codex/skills/`, etc.) and compare against the embedded skill version hash.
  - CLI: `myarc skill status` (human-readable table + `--json`).
- **Acceptance:** Reports `installed (current)`, `outdated`, or `not installed` per target without modifying any files.

---

## Part 2: Positioning, Benchmarks & Interactive Demo (`myarc.dev`)

### 2.1 Reproducible CLI & MCP token-efficiency benchmark
- **Scope:** 6–8 self-contained local web app tasks (form validation, sortable table, multi-tab comparison, modal flow, console error debugging, responsive layout check) under `tools/bench/`.
- **Comparisons:** `myarc` CLI and `myarc mcp` (with compact accessibility outlines + `MYARC_MAX_INLINE_BYTES` spooling) vs Playwright MCP / Chrome DevTools MCP using the same model and prompts.
- **Metrics:** Pass rate, median billed tokens per pass, median wall-clock seconds, and exact methodology + rerun script.
- **Site integration:** Publish results **directly on the `myarc.dev` landing page (homepage)** (clean, scannable comparison cards/bars) as well as on `/docs/cli/` and a dedicated `/benchmarks/` page, explicitly contrasting `myArc`'s isolated Agent Space + single-tab Share with Agent against full-profile automation.

### 2.2 Browser performance baseline (macOS & Linux)
- **Scope:** Reproducible script measuring:
  - Cold launch → window on screen (ms)
  - New window → first paint (ms)
  - Idle CPU % (1 tab settled, 20 tabs settled)
  - Idle wakeups/s (1 tab, 20 tabs)
- **Site integration:** Surface key verified numbers directly in the **landing page (homepage) benchmarks section** and full methodology/hardware/OS specs + commit SHA on `/benchmarks/`.

### 2.3 Interactive sidebar + Split View demo on `myarc.dev`
- **Scope:** Lightweight, zero-dependency HTML/CSS/JS interactive preview on the homepage letting visitors click between Spaces, collapse/peek the sidebar, and toggle Split View before downloading.
- **Constraints:** Respects `prefers-reduced-motion: reduce`, passes `site/check.py` and `site/check_seo.py`, and keeps `site/index.html` payload lean.

---

## Suggested Execution Order

1. **Pack A (CLI/MCP core):** `myarc console` + `myarc network` + `--ephemeral` + `myarc skill status` (Rust + `browser/foundation`, no upstream Chromium patches expected).
2. **Pack B (Viewport):** `myarc viewport` + `page_viewport` + updated embedded `myarc-browser` skill and `/docs/cli/` + `/docs/mcp/`.
3. **Pack C (Benchmarks):** Build `tools/bench/` harness, run on macOS + Linux, publish the benchmarks section directly on the `myarc.dev` landing page + `/benchmarks/` + `/docs/cli/`.
4. **Pack D (Homepage demo):** Build interactive sidebar + Split View widget for `site/index.template.html`.
