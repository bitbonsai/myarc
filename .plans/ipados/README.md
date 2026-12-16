# myArc for iPadOS — Alpha Implementation Plan

Native SwiftUI + UIKit + `WKWebView` browser for iPadOS 17+ sharing myArc's existing pure-Rust crates (`crates/workspace`, `crates/feeds`, `crates/boosts`, `crates/import`) compiled to an iOS/Simulator XCFramework, with zero-account iCloud Drive sync.

## Architecture Overview

```text
┌───────────────────────────────────────────────────────────────────────────┐
│  apple/ipados/MyArcIPad.xcodeproj (thin iPadOS 17+ App + Test Host)       │
├───────────────────────────────────────────────────────────────────────────┤
│  apple/ipados/MyArcKit (local Swift Package — zero .pbxproj churn)        │
│                                                                           │
│  ┌─────────────────────┐  ┌──────────────────────┐  ┌──────────────────┐  │
│  │   MyArcFeatures     │  │    MyArcWebEngine    │  │   MyArcStorage   │  │
│  │  Sidebar, Favorites │  │  WKWebView pool per  │  │ Profile registry │  │
│  │  Pins/Folders/Today │  │  Profile, Peek, RSS, │  │ WKWebsiteData-   │  │
│  │  Spaces, Themes,    │  │  WKContentWorld      │  │ Store(forId:),   │  │
│  │  Split View, Peek,  │  │  previews (Gmail/    │  │ iCloud Drive     │  │
│  │  Command Bar, Keys, │  │  Calendar/HEY), CSS  │  │ NSFileCoordinator│  │
│  │  Boosts, Library    │  │  Boosts, Ad Blocker  │  │ + NSMetadataQuery│  │
│  └──────────┬──────────┘  └──────────┬───────────┘  └────────┬─────────┘  │
│             └────────────────────────┼───────────────────────┘            │
│                                      ▼                                    │
│  ┌──────────────────────────────────────────────────────────────────────┐ │
│  │  MyArcCoreFFI (Swift typed DTOs + Sendable engines over C-ABI)       │ │
│  └───────────────────────────────────┬──────────────────────────────────┘ │
├──────────────────────────────────────┼────────────────────────────────────┤
│  MyArcCore.xcframework (aarch64-apple-ios + aarch64-apple-ios-sim)        │
│  ┌───────────────────────────────────▼──────────────────────────────────┐ │
│  │  crates/ipados-ffi (minimal C-ABI + catch_unwind, JSON-over-C-ABI)   │ │
│  └──┬───────────────────┬──────────────────┬──────────────────┬─────────┘ │
│     ▼                   ▼                  ▼                  ▼           │
│  crates/workspace    crates/feeds      crates/boosts     crates/import    │
│  (+ src/merge.rs)    (+ src/merge.rs)  (pure Rust std)   (serde_json)     │
└───────────────────────────────────────────────────────────────────────────┘
```

### Key Architectural Decisions (Grounded in the Repo)

1. **Monorepo-first (no separate repository):**
   - All iPadOS code lives directly in this monorepo (`apple/ipados/` + `crates/ipados-ffi/` + `tools/build_ipados_xcframework.sh`), sharing the root [Cargo.toml](../../Cargo.toml) workspace, Rust checks, design tokens, and `myarc-workspace-v1.json` compatibility directly with macOS and Linux. Do NOT split iPadOS into a separate repo.
2. **Pure-Rust core reuse with zero C-library cross-compilation pain:**
   - [crates/workspace/Cargo.toml](../../crates/workspace/Cargo.toml), [crates/feeds/Cargo.toml](../../crates/feeds/Cargo.toml), and [crates/boosts/Cargo.toml](../../crates/boosts/Cargo.toml) have **zero runtime dependencies** (pure Rust std, `#![forbid(unsafe_code)]`), and [crates/import/Cargo.toml](../../crates/import/Cargo.toml) depends only on `myarc-workspace` and `serde_json`.
   - All four compile cleanly to `aarch64-apple-ios` and `aarch64-apple-ios-sim`.
3. **Minimal C-ABI (`crates/ipados-ffi`) instead of UniFFI:**
   - `uniffi-bindgen` is not required, binary size stays small, and no proc-macro/codegen skew can occur.
   - Core crates keep `#![forbid(unsafe_code)]`; all `unsafe` lives strictly in `crates/ipados-ffi/src/ffi.rs`, guarded by `std::panic::catch_unwind` on every `extern "C"` entry point.
   - Complex snapshots/DTOs cross as bounded UTF-8 JSON (`MyArcResult { char *data; char *error; }`, freed via `myarc_result_free`), decoded on Swift side into `Sendable`, `Equatable`, `Codable` structs in `MyArcCoreFFI`.
4. **Real multi-Profile isolation while keeping `myarc-workspace-v1.json` 100% wire-compatible with desktop:**
   - In [crates/workspace/src/lib.rs](../../crates/workspace/src/lib.rs), one `Workspace` instance owns one Profile's Spaces, Favorites, Pins, Folders, Splits, Today tabs, and Archive (`profile_id == DEFAULT_PROFILE_ID == 1`), matching desktop [docs/ARCHITECTURE.md](../../docs/ARCHITECTURE.md).
   - On iPadOS, a lightweight `profiles-v1.json` manifest maps each Profile to a stable `UUID` (passed directly to iPadOS 17+ `WKWebsiteDataStore(forIdentifier:)` for real cookie/storage/login isolation). The default Profile stores `myarc-workspace-v1.json`, `feeds-v1.json`, and `boosts-v1.json` directly at the container/root (`Documents/myarc-workspace-v1.json`) for zero-migration Files.app & macOS compatibility; additional Profiles live under `profiles/<uuid>/`.
   - Multiple Spaces inside a Profile share that Profile's `WKWebsiteDataStore` and Favorites; switching to a Space in another Profile swaps the active Profile handles and `WKWebView` pool.
5. **Zero-account iCloud Drive sync with deterministic 3-way Rust merge:**
   - Uses the user's own iCloud Drive container (`iCloud.dev.myarc.browser` / `NSFileCoordinator` + `NSFilePresenter` + `NSMetadataQuery` + `NSFileVersion` conflict resolution). Zero account, zero server.
   - Each device keeps a local-only `last-synced-base.json` in `Application Support` (never synced). When local and remote versions diverge, `crates/workspace/src/merge.rs` and `crates/feeds/src/merge.rs` perform a deterministic 3-way merge (with 2-way union fallback on first sync), remapping colliding `u64` IDs, preserving local `windows` state, preferring modify over delete, and guaranteeing `Workspace::from_snapshot` validity.
6. **Local Swift Package (`apple/ipados/MyArcKit`) inside a thin Xcode shell:**
   - Adding Swift files inside `MyArcKit/Sources/<Target>/` requires **zero edits to `project.pbxproj`**, enabling clean parallel execution across agents without merge conflicts.
7. **Zero-OAuth Favorite hover previews:**
   - Reuses the exact isolated-world DOM extractors from [gmail_preview_popover.cc](../../browser/foundation/gmail_preview_popover.cc), [calendar_preview_popover.cc](../../browser/foundation/calendar_preview_popover.cc), and [browser_workspace_adapter.cc](../../browser/foundation/browser_workspace_adapter.cc) inside `WKContentWorld.world(name: "myarc.preview")`.
8. **Design token parity:**
   - Mirrors [controls.h](../../browser/foundation/controls.h), [corner_radii.h](../../browser/foundation/corner_radii.h), and [sidebar_tint.cc](../../browser/foundation/sidebar_tint.cc) (brand `#034BF4`, Dusk `#151228` -> `#261229`, gradient angle math, deterministic 128x128 xorshift32 noise grain tile).
9. **Explicit non-goals (WebKit / iPadOS platform boundaries):**
   - No Chrome extensions (iPadOS AutoFill handles password managers).
   - No local CLI / MCP control server.
   - No background Web Push hook.

## Recommended Repository Layout

```text
crates/
  workspace/src/merge.rs            # Deterministic 3-way WorkspaceSnapshot merge (t001)
  feeds/src/merge.rs                # Deterministic 3-way FeedStore merge (t001)
  ipados-ffi/                       # Minimal C-ABI staticlib crate (t002)
    Cargo.toml
    include/myarc_ipados.h
    include/module.modulemap
    src/{lib.rs, ffi.rs, dto.rs, workspace_ffi.rs, feeds_ffi.rs, boosts_ffi.rs, import_ffi.rs}

tools/
  build_ipados_xcframework.sh       # Builds aarch64-apple-ios + sim XCFramework (t002)

apple/ipados/
  MyArcIPad.xcodeproj/              # Thin iPadOS 17+ app + unit/UI test targets (t003)
  MyArcIPad/                        # App entry point, Info.plist, Entitlements, Assets (t003)
  MyArcIPadTests/                   # XCTest host wrapper (t003, t020)
  MyArcIPadUITests/                 # XCUITest smoke suite (t020)
  Frameworks/MyArcCore.xcframework  # Built artifact (gitignored; generated by script)
  MyArcKit/
    Package.swift                   # Local SwiftPM package with 4 library targets (t003)
    Sources/
      MyArcCoreFFI/                 # Typed Swift DTOs & engines wrapping C-ABI (t003)
      MyArcStorage/                 # Profiles + WKWebsiteDataStore + iCloud sync (t005, t006)
      MyArcWebEngine/               # WKWebView pool, previews, Peek, Feeds, Boosts, Blocker (t007, t012, t014, t016, t017, t018)
      MyArcFeatures/                # SwiftUI/UIKit browser UI & shortcuts (t004, t008-t011, t013-t019)
    Tests/
      MyArcCoreFFITests/
      MyArcStorageTests/
      MyArcWebEngineTests/
      MyArcFeaturesTests/
```

## Dependency DAG & Execution Waves

```text
Wave 1 (Sequential Foundation):
  t001 (Rust 3-way merge)
    └─▶ t002 (crates/ipados-ffi + XCFramework script)
          └─▶ t003 (Xcode project + MyArcKit SwiftPM + MyArcCoreFFI)

Wave 2 (Core Engines — Parallel after t003):
  t004 (Design tokens, sidebar tint, grain, icons)   [parallel]
  t005 (Profile registry + WKWebsiteDataStore)       [parallel]
    ├─▶ t006 (iCloud Drive sync coordinator)         [parallel with t007]
    └─▶ t007 (WKWebView pool + badges + Undo Close)  [parallel with t006]

Wave 3 (Browser Shell & Sidebar — Parallel after Wave 2):
  t008 (Collapsible sidebar, hover peek, page card)  [needs t004, t007]
    ├─▶ t009 (Favorites grid + unread badges)        [parallel]
    ├─▶ t010 (Folders, Pins, Today, drag, archive)   [parallel]
    └─▶ t011 (Space footer, Profiles, Theme Picker)  [parallel; needs t005]

Wave 4 (Power Browsing — Parallel after Wave 3):
  t012 (Gmail/Calendar/HEY WKContentWorld previews)  [needs t007, t009]
  t013 (Split View side-by-side WKWebView)           [needs t007, t008, t010]
  t014 (Peek sheet + cross-site link router)         [needs t007, t008]
  t015 (Command Bar + hardware keyboard shortcuts)   [needs t008, t010, t013]

Wave 5 (Web Capabilities & Migration — Parallel):
  t016 (Built-in RSS reader + discovery + OPML)      [needs t006, t007, t010]
  t017 (CSS Boosts injection + editor + Site Ctrl)   [needs t005, t007, t008]
  t018 (Native WKContentRuleListStore ad blocker)    [needs t005, t007]
  t019 (Arc import, Library Archive/Spaces, Settings)[needs t006, t008, t016, t017, t018]

Wave 6 (Integration & Verification):
  t020 (Simulator E2E XCUITests + Alpha audit)       [needs t011-t019]
```

## Verification Strategy

1. **Rust checks (after any Rust task):**
   ```sh
   cargo fmt --all -- --check
   cargo clippy --workspace --all-targets --locked -- -D warnings
   cargo test --workspace --locked
   ```
2. **XCFramework build (after `t002` or any FFI change):**
   ```sh
   ./tools/build_ipados_xcframework.sh
   ```
3. **iPadOS Simulator build & unit tests (after every Swift task — run on `macmini` so Simulator windows never pop over `m5`):**
   ```sh
   # Sync apple/ipados/ (with Frameworks/MyArcCore.xcframework) to macmini and run on iPad Pro 13-inch (M5) (Xcode 27.2 / iOS 27.2):
   rsync -azL --delete --exclude '.build' --exclude 'DerivedData' --exclude 'xcuserdata' \
     apple/ipados/ macmini:~/myarc-ipados-test/main/apple/ipados/
   ssh macmini "cd ~/myarc-ipados-test/main && xcodebuild test \
     -project apple/ipados/MyArcIPad.xcodeproj \
     -scheme MyArcIPad \
     -destination 'id=AFC5FC81-8DB1-4037-ACB2-583CD629B4DA' \
     -only-testing:MyArcIPadTests"
   ```
4. **UI smoke tests (`t020`, on `macmini`):**
   ```sh
   ssh macmini "cd ~/myarc-ipados-test/main && xcodebuild test \
     -project apple/ipados/MyArcIPad.xcodeproj \
     -scheme MyArcIPad \
     -destination 'id=AFC5FC81-8DB1-4037-ACB2-583CD629B4DA' \
     -only-testing:MyArcIPadUITests"
   ```
5. **Doc link check (always):**
   ```sh
   python3 tools/check_docs.py
   ```

## Code Review Workflow

Every completed task is reviewed before committing to `main` (staying in this monorepo):

- **Default code reviewer:** `openai/gpt-6.3-astra` (via `pi`) — used for all standard SwiftUI/UIKit feature tasks, storage/DTO wiring, tests, and cross-reviewing Opus-authored tasks (`t001`, `t002`, `t006`).
- **Specialist reviewer for tricky FFI, WebKit lifecycle, concurrency, and iCloud sync reviews:** `claude-opus-5-5-low` or `claude-opus-5-5-medium` (via `agy`) — recommended when reviewing `t002` (C-ABI / `unsafe` / `catch_unwind`), `t006` (`NSFileCoordinator` / `NSMetadataQuery` / `NSFileVersion`), `t007` (`WKWebView` pool / KVO / memory eviction), `t008` (non-reflow sidebar + pointer hover), `t012` (`WKContentWorld` isolation & untrusted DOM safety), and `t016` (opaque-origin Feed Viewer + tokenized fragment security).

### Reusable Review Commands

Replace `tNNN` with the task ID being reviewed (e.g. `t004`):

**1. Standard review (`openai/gpt-6.3-astra` via `pi`):**
```sh
pi --model openai/gpt-6.3-astra --thinking medium @.plans/ipados/tNNN.md \
  "Review the uncommitted changes (run git status and git diff) against the Agent Prompt and acceptance criteria in this task file. Do NOT modify files unless asked. Check: (1) exact spec compliance and out-of-scope guardrails, (2) zero unsafe in core Rust crates and panic-safe C-ABI memory handling, (3) Swift 6 strict concurrency / @MainActor isolation and retain-cycle safety, (4) Profile WKWebsiteDataStore isolation and untrusted input bounds, (5) test coverage and whether every verification command actually passes. Output: Verdict (APPROVE / REQUEST_CHANGES), Blocking Issues (file:line + concrete fix), Non-Blocking Suggestions, and Verification Check."
```

**2. Deep specialist review for tricky FFI / WebKit / iCloud sync (`claude-opus-5-5-low` or `claude-opus-5-5-medium` via `agy`):**
```sh
agy --model claude-opus-5-5-medium --effort medium -i \
  "Read .plans/ipados/tNNN.md and review the uncommitted changes (git status / git diff) as a strict systems & Apple-platform reviewer. Do NOT edit files. Focus deeply on: (1) FFI pointer/UTF-8/lifetime/catch_unwind soundness and zero unsafe in core crates, (2) WebKit lifecycle, KVO cleanup, WKContentWorld isolation, and per-Profile WKWebsiteDataStore boundaries, (3) NSFileCoordinator / NSFilePresenter / NSFileVersion deadlock, race, and conflict-loss edge cases, (4) 3-way merge determinism and Workspace::from_snapshot invariants, (5) verification commands and missing edge-case tests. Output: Verdict (APPROVE / REQUEST_CHANGES), Blocking Issues (file:line + concrete fix), and Non-Blocking Suggestions."
```
*(Swap `--model claude-opus-5-5-medium --effort medium` to `--model claude-opus-5-5-low --effort low` for lighter follow-up re-reviews after fixes.)*

## Task Summary Table

| ID | Title | Depends On | Author Model | Effort | Reviewer | Parallelizable |
| --- | --- | --- | --- | --- | --- | --- |
| [t001](t001.md) | Deterministic 3-way merge for Workspace & FeedStore | — | `claude-opus-5-5-medium` (`agy`) | `medium` | `openai/gpt-6.3-astra` (`pi`) | No (Wave 1) |
| [t002](t002.md) | Minimal C-ABI FFI crate (`crates/ipados-ffi`) & XCFramework script | `t001` | `claude-opus-5-5-medium` (`agy`) | `medium` | `openai/gpt-6.3-astra` (`pi`) or `claude-opus-5-5-low` (`agy`) | No (Wave 1) |
| [t003](t003.md) | iPadOS Xcode project, SwiftPM skeleton & `MyArcCoreFFI` wrapper | `t002` | `openai/gpt-6.3-astra` (`pi`) | `medium` | `claude-opus-5-5-low` (`agy`) | No (Wave 1) |
| [t004](t004.md) | Design tokens, Space theme tinting, noise grain & icon catalog | `t003` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 2) |
| [t005](t005.md) | Multi-Profile registry & `WKWebsiteDataStore(forIdentifier:)` isolation | `t003` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `medium` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 2) |
| [t006](t006.md) | iCloud Drive sync coordinator (`NSFileCoordinator` & `NSMetadataQuery`) | `t005` | `claude-opus-5-5-medium` (`agy`) | `medium` | `openai/gpt-6.3-astra` (`pi`) or `claude-opus-5-5-medium` (`agy`) | Yes (Wave 2) |
| [t007](t007.md) | `WKWebView` pool, tab lifecycle, title badges & Undo Close stack | `t005` | `gemini-4-neon-medium` (`agy`) | `medium` | `claude-opus-5-5-medium` (`agy`) | Yes (Wave 2) |
| [t008](t008.md) | Main shell: collapsible sidebar, trackpad hover peek & page card | `t004`, `t007` | `gemini-4-neon-medium` (`agy`) | `medium` | `claude-opus-5-5-low` (`agy`) | No (Wave 3 root) |
| [t009](t009.md) | Favorites tile grid & live unread badges (Count / Dot / Off) | `t004`, `t008` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 3) |
| [t010](t010.md) | Nested Folders, Space Pins, Today tabs, drag-drop & Auto-Archive | `t004`, `t008` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `high` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 3) |
| [t011](t011.md) | Space switcher footer, Profile switcher, Space creation & Theme Picker | `t004`, `t005`, `t008` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 3) |
| [t012](t012.md) | Local `WKContentWorld` hover previews (Gmail, Google Calendar, HEY) | `t007`, `t009` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `high` | `claude-opus-5-5-low` (`agy`) | Yes (Wave 4) |
| [t013](t013.md) | Split View side-by-side `WKWebView` container & sidebar row | `t007`, `t008`, `t010` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `high` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 4) |
| [t014](t014.md) | Peek sheet & cross-site link navigation router | `t007`, `t008` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 4) |
| [t015](t015.md) | Command Bar (`Cmd+T`/`Cmd+L`) & hardware keyboard shortcuts | `t008`, `t010`, `t013` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `high` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 4) |
| [t016](t016.md) | Built-in RSS reader (`crates/feeds`), discovery & OPML import/export | `t006`, `t007`, `t010` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `high` | `claude-opus-5-5-low` (`agy`) | Yes (Wave 5) |
| [t017](t017.md) | CSS Boosts (`WKUserContentController`), Boost editor & Site Controls | `t005`, `t007`, `t008` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 5) |
| [t018](t018.md) | Native content-blocker ad & tracker blocking (`WKContentRuleListStore`) | `t005`, `t007` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 5) |
| [t019](t019.md) | Arc import (`StorableSidebar.json`), Library (Archive/Spaces/Boosts) & Settings | `t006`, `t008`, `t016`, `t017`, `t018` | `opencode-go/deepseek-v4.1-flash` (`pi`) | `low` | `openai/gpt-6.3-astra` (`pi`) | Yes (Wave 5) |
| [t020](t020.md) | iPadOS Simulator E2E UI smoke tests, Stage Manager audit & Alpha sign-off | `t011`–`t019` | `openai/gpt-6.3-astra` (`pi`) | `high` | `claude-opus-5-5-medium` (`agy`) | No (Wave 6) |

**Author split:** 13 tasks on `deepseek-v4.1-flash` (65%), 3 on `claude-opus-5-5-medium` (15%), 2 on `gemini-4-neon-medium` (10%), 2 on `gpt-6.3-astra` (10%).
**Review split:** Default `openai/gpt-6.3-astra` (`pi`); `claude-opus-5-5-low` / `claude-opus-5-5-medium` (`agy`) for tricky FFI, WebKit lifecycle, `WKContentWorld`, Feed Viewer isolation, and iCloud sync reviews (and cross-reviewing `gpt-6.3-astra`-authored tasks).
