# myArc for iPadOS — Alpha Verification Report (`t020`)

- **Date:** 2026-12-16
- **Xcode / SDK:** Xcode 27.2 (Build `27B52`), iPhoneSimulator27.2 SDK (`SWIFT_VERSION = 6.0`, `SWIFT_STRICT_CONCURRENCY = complete`)
- **Simulator:** `iPad Pro 13-inch (M5)` (`AFC5FC81-8DB1-4037-ACB2-583CD629B4DA`, iOS/iPadOS 27.2 Simulator runtime on `macmini`)
- **XCFramework:** `apple/ipados/Frameworks/MyArcCore.xcframework` (no FFI changes in `t020`)

## Verification Commands & Results

| Check | Command | Result |
| --- | --- | --- |
| Rust format | `cargo fmt --all -- --check` | Pass (0 diffs) |
| Rust lint | `cargo clippy --workspace --all-targets --locked -- -D warnings` | Pass (0 warnings) |
| Rust tests | `cargo test --workspace --locked` | **890 passed, 0 failed, 0 ignored** |
| iPadOS unit tests | `xcodebuild test -project apple/ipados/MyArcIPad.xcodeproj -scheme MyArcIPad -destination 'id=AFC5FC81-8DB1-4037-ACB2-583CD629B4DA' -only-testing:MyArcIPadTests` (via `macmini`) | **149 passed, 0 failed** (0 Swift compiler / strict-concurrency warnings) |
| iPadOS E2E UI smoke tests | `xcodebuild test -project apple/ipados/MyArcIPad.xcodeproj -scheme MyArcIPad -destination 'id=AFC5FC81-8DB1-4037-ACB2-583CD629B4DA' -only-testing:MyArcIPadUITests` (via `macmini`) | **6 passed, 0 failed** (0 Swift compiler / strict-concurrency warnings) |
| Docs link check | `python3 tools/check_docs.py` | Pass (all relative links valid) |

### Rust Workspace Breakdown (890 passed)

- `myarc-workspace`: 442 passed (339 unit + 5 `close_selection` + 17 `drag` + 19 `folders` + 14 `multi_select` + 48 `semantics`)
- `myarc-control`: 142 passed (36 unit + 26 `actions` + 20 `control` + 2 `dogfood` + 36 `snapshot` + 14 `tabs` + 8 `text`)
- `myarc-cli`: 113 passed (45 unit + 16 `cli` + 15 `import_cli` + 4 `ipc` + 13 `mcp` + 20 `short`)
- `myarc-import`: 103 passed (33 unit + 16 `arc_markdown` + 4 `arc_report` + 23 `arc_sidebar` + 25 `arc_workspace` + 2 `bookmarks_html`)
- `myarc-feeds`: 54 passed
- `myarc-boosts`: 21 passed
- `myarc-ipados-ffi`: 15 passed

### `MyArcIPadTests` Breakdown (149 passed across 18 suites)

| Suite | Passed | Failed |
| --- | ---: | ---: |
| `BoostsInjectionTests` | 5 | 0 |
| `CodecTests` | 2 | 0 |
| `CommandBarAndShortcutsTests` | 8 | 0 |
| `ContentBlockerTests` | 7 | 0 |
| `FavoritePreviewTests` | 4 | 0 |
| `FavoritesGridTests` | 8 | 0 |
| `FeedsReaderTests` | 8 | 0 |
| `ICloudSyncTests` | 27 | 0 |
| `LibraryAndImportTests` | 7 | 0 |
| `MyArcCoreFFISmokeTests` | 7 | 0 |
| `PeekRoutingTests` | 6 | 0 |
| `ProfileStorageTests` | 13 | 0 |
| `SidebarRowsAndArchiveTests` | 6 | 0 |
| `SidebarShellTests` | 8 | 0 |
| `SpaceAndThemeUITests` | 4 | 0 |
| `SplitViewTests` | 6 | 0 |
| `ThemeTokensTests` | 7 | 0 |
| `WebViewPoolTests` | 16 | 0 |
| **Total** | **149** | **0** |

### `MyArcIPadUITests` Breakdown (6 passed)

All 6 smoke tests in `MyArcIPadSmokeUITests` launch with `--myarc-uitest-clean` (isolated temporary `rootURL` and cleared `myarc.*` `UserDefaults`):

1. `testSidebarCollapseAndExpand` — Pass (verifies initial docked sidebar, collapse via `myarc.sidebar.toggle`, collapsed top bar restore toggle availability, and clean sidebar restore)
2. `testCommandBarOpenTabAndPin` — Pass (opens Command Bar via `myarc.sidebar.newTab`, commits a URL to create a Today tab, closes it, restores via `/reopen` Undo Close, and pins via `/pin tab`)
3. `testCreateSpaceAndSwitchProfile` — Pass (creates `"Work"` Space with custom `"briefcase"` icon via Space `+` menu, switches between `"Everyday"` and `"Work"` verifying header title updates, and creates/switches to a second `"Client"` Profile)
4. `testSplitViewAndPeekLifecycle` — Pass (creates two Today tabs, opens Split View via sidebar context menu, verifies both pane headers render side-by-side in landscape, collapses the sidebar in Split View to verify the collapsed restore toggle sits strictly above and never overlaps `myarc.split.back.left` or `myarc.split.header.left`, restores the sidebar, separates the split, and verifies both tabs survive)
5. `testLibraryAndSettingsNavigation` — Pass (opens Library via `myarc.spaceFooter.library` and navigates Archived Tabs / Spaces / Boosts; opens Settings and verifies General, Profiles & Auto-Archive, iCloud Drive Sync, Privacy & Boosts, and Import & Feeds)
6. `testOrientationAndStageManagerLayout` — Pass (rotates Simulator across `.landscapeLeft`, `.portrait`, and back to `.landscapeLeft`, verifying zero crashes, non-overlapping controls, zero clipping within window bounds, and portrait sidebar collapse/restore)

## Integration Seam Audit (`t020`)

- **Deterministic clean UI test launch & foreground lifecycle (`MyArcIPadApp.swift`, `BrowserRootView.swift`):** Added `--myarc-uitest-clean` support using a per-launch temporary `ProfileRegistry(rootURL:)` and reset `myarc.*` `UserDefaults`, wired `scenePhase == .active` to trigger `viewModel.triggerSyncNow()`, `archiveScheduler.runPass()`, and background feed refresh, and gated `BrowserShell.onAppear` feed refresh on `managesAutoArchive` so launch refresh runs once under a single owner.
- **Non-overlapping collapsed sidebar chrome (`BrowserRootView.swift`, `SidebarHeaderView.swift`):** Added a 40pt top chrome bar above the page card / `SplitWebContainerView` whenever `!docked` containing the `sidebar.left` restore button (`myarc.sidebar.toggle`), preserving full expanded page width (`SidebarShellTests.testRootLayout`) while guaranteeing zero overlap with `SplitPaneHeaderView` Back/header controls or web content on touch-only iPads and compact Stage Manager windows.
- **Accessibility identifiers & VoiceOver polish:** Added `myarc.sidebar.toggle`, `myarc.sidebar.newTab`, `myarc.commandBar.input`, `myarc.spaceFooter.add`, `myarc.spaceFooter.library`, `myarc.header.siteControls`, `myarc.header.addressPill`, stable item/space IDs (`myarc.sidebar.tab.<id>`, `myarc.spaceFooter.space.<profileUUID>.<spaceID>`), and Split pane Back/header/separate identifiers; hid decorative favicon monograms from VoiceOver while preserving unread counts and audio/muted state in `SidebarItemRowView`.
- **Compiler & project cleanup:** Resolved the 3 remaining Swift compiler warnings (`ContentBlockerStore.swift:140`, `FavoriteTileView.swift:167`, `SplitViewTests.swift:48`), converted `MyArcIPadUITests` in `project.pbxproj` to a `PBXFileSystemSynchronizedRootGroup` matching `MyArcIPadTests`, and removed the orphaned `A0000000000000000000002A` / `A0000000000000000000002B` entries.

## Alpha Readiness Checklist

- [x] Deterministic 3-way Rust merge for Workspace & FeedStore (`t001`)
- [x] Minimal panic-safe C-ABI FFI crate `crates/ipados-ffi` & XCFramework build (`t002`)
- [x] Thin iPadOS 17+ Xcode project, `MyArcKit` SwiftPM layout & typed `MyArcCoreFFI` (`t003`)
- [x] Design tokens, Space theme tinting, deterministic grain & icon catalog (`t004`)
- [x] Multi-Profile registry with `WKWebsiteDataStore(forIdentifier:)` isolation (`t005`)
- [x] Zero-account iCloud Drive sync coordinator (`NSFileCoordinator` / `NSMetadataQuery` / `NSFileVersion`) (`t006`)
- [x] `WKWebView` pool, tab lifecycle, title badges & Undo Close stack (`t007`)
- [x] Collapsible sidebar, trackpad hover peek, non-overlapping collapsed top bar & page card (`t008`, `t020`)
- [x] Favorites tile grid & live unread badges (`t009`)
- [x] Nested Folders, Space Pins, Today tabs, drag-drop & Auto-Archive scheduler (`t010`)
- [x] Space switcher footer, Profile switcher, Space creation & Theme Picker (`t011`)
- [x] Local `WKContentWorld` Favorite hover previews (Gmail, Google Calendar, HEY) (`t012`)
- [x] Split View side-by-side `WKWebView` container, headers & sidebar row (`t013`)
- [x] Peek sheet & cross-site link navigation router (`t014`)
- [x] Command Bar (`Cmd+T` / `Cmd+L`) & hardware keyboard shortcuts (`t015`)
- [x] Built-in RSS reader (`crates/feeds`), feed discovery & OPML import/export (`t016`)
- [x] CSS Boosts (`WKUserContentController`), Boost editor & Site Controls (`t017`)
- [x] Native `WKContentRuleListStore` ad & tracker blocker (`t018`)
- [x] Arc import (`StorableSidebar.json`), Library (Archive / Spaces / Boosts) & Settings (`t019`)
- [x] iPad Pro 13-inch Simulator E2E UI smoke suite, Stage Manager/orientation audit & Alpha sign-off (`t020`)

## Known Alpha Limitations

- **WebKit / iPadOS platform boundaries (by design, see [README.md](README.md)):** No Chrome extensions (iPadOS AutoFill handles password managers), no local CLI/MCP control server, and no background Web Push hook.
- **iCloud Drive runtime verification:** `ICloudSyncTests` validates 3-way merge, conflict resolution, and `NSFileCoordinator` flows against a local mock container; real signed-in Apple ID iCloud Drive sync requires on-device testing with a signed Apple Developer provisioning profile.
- **On-device hardware testing:** Simulator tests cover layout, orientation, Split View, Command Bar, and `WKWebView` lifecycle; real-device validation on physical iPadOS hardware (Stage Manager freeform resizing, Magic Keyboard trackpad hover, and memory pressure eviction under heavy sites) remains a post-Alpha QA step.
