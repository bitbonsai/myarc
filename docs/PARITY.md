# Behavioral parity register

Updated: 2026-12-02. myArc is in macOS Apple silicon beta (`v2026.11.30.5`). All required alpha items in [ALPHA.md](ALPHA.md) are closed; measured release gates live in [SCORECARD.md](SCORECARD.md) and open blockers in [GAPS.md](GAPS.md). This is a scope and evidence register, not a claim of full Arc parity. Each implementation needs commands, behavioral checks, and end-to-end evidence. Screenshots alone cannot prove behavior.

Legend: `DOC` = public documentation/index evidence; `BRIEF` = project requirement; `UNKNOWN` = needs source/sample/observation. Historical docs may be stale; see [research](RESEARCH.md).

| ID | Behavior to specify | Priority | Reference basis | Evidence still needed |
| --- | --- | --- | --- | --- |
| UX-01 | Animated welcome, workspace reveal, handoff to the quick start page | P0 | BRIEF; original [storyboard](ONBOARDING.md); [web study](../design/onboarding/README.md) with state/focus checks and recordings | Native integration/recordings, screen-reader review, frame traces and user tasks |
| WS-01 | Several Spaces can share a Profile; Profiles isolate data | P0 | DOC: Profiles; `tools/check_profile_isolation.sh` passes for cookies, storage, IndexedDB, service workers, history, command bar results and extensions across a window swap and a relaunch | Spaces sharing one Profile's data, import mappings |
| WS-02 | Switch, reorder, rename, remove and restore Spaces | P0 | DOC: Spaces index; details UNKNOWN | Commands, deletion safeguards, keyboard behavior |
| TAB-01 | Profile favorites and Space pins/folders retain order/names | P0 | DOC: organization index; details UNKNOWN | Canonical pinned URL, reset, close, move, cross-Space behavior |
| TAB-02 | Temporary tabs, archive eligibility, timing and restoration | P0 | DOC: organization index; details UNKNOWN | Time model, active/media/form exclusions, recovery guarantees |
| CMD-01 | URL/search/tab/action command bar | P0 | BRIEF; details UNKNOWN | Keyboard navigation, input cases, active-Profile scoping |
| IMP-01 | Arc export preview and transaction; re-import/rollback | P0 | BRIEF; format UNKNOWN | Versioned adapters, synthetic corpus, interruption evidence |
| EXT-01 | Extension install/use/restart/update/remove | P0 | Chromium requirement; compatibility UNKNOWN; pinned icons show in the URL pill on hover and open their popups | Supported platform matrix and real store route |
| PRV-01 | Ad and tracker blocking enabled by default | P0 | BRIEF; R18 documents Arc bundling uBlock Origin, not current-build behavior | Fresh-Profile first-load blocking, synthetic blocked/allowed requests, a per-site off switch and restore, and a second Profile pass `tools/check_blocker.sh` with bundled uBlock Origin Lite; filter updates, update failures, an exception list and site recovery remain open |
| CORE-01 | Permissions, downloads, history, private browsing, DevTools | P0 | Inherit platform; integration UNKNOWN | Native integration smoke tests and private-data non-persistence |
| REL-01 | Crash recovery, versioned export, secure updates | P0 | BRIEF; project release standard | Fault injection and signed-update rehearsal |
| AUTO-01 | CLI and MCP for scoped tab/Space and real-page control | P0 | BRIEF; [control contract](CONTROL-PROTOCOL.md); CLI + MCP + Claude Code journey passed on `2026.11.22.2`, dedicated Agent Profile and `hover`/`dblclick`/`focus`/`scroll_into_view` shipped in `v2026.11.30.1` | Broader third-party MCP client matrix and remaining workspace/session commands |
| FIND-01 | Find in page floats at the page's top right as one pill, never over the sidebar | P1 | Private Arc screenshot: a dark pill about 370 pt wide, 12 pt from the page's top and right edges, with a magnifier, "Find in page…" and a close button | Native placement next to the sidebar, with it hidden and in Split View, in light and dark |
| VIEW-01 | Peek and two-pane Split View | P1; Split View required for [alpha](ALPHA.md) | DOC: Split View index; details UNKNOWN | Navigation/focus, reopen, drag, dismiss, persistence |
| BST-01 | Appearance/CSS/hiding Boosts | P1 | DOC: Boosts index; BRIEF | Scope, reversibility, SPA/iframe rules, unsafe input checks |
| BST-02 | JavaScript Boosts and safe sharing | P2 | DOC: disable/release notes; BRIEF | Threat review, disabled imports, revocation |
| AI-01 | Off/local/user-key/hosted provider choices | P2 | BRIEF | Scope UI, secret handling, provider failure isolation |
| CONV-01 | Air Traffic Control, Little Arc, rich customization | Later; Little Arc required for [alpha](ALPHA.md) | DOC: organization/release-note index | User value and exact behavior before scheduling |
| NO-01 | Easels | Excluded | BRIEF | Report omissions only |

## Command bar actions (CMD-01)

Arc's help pages on the command bar and shortcuts returned 403 on 2026-11-20 and the archived copies couldn't be fetched, so this list comes from a private Arc recording of Actions mode. Tab in the empty bar adds the Actions chip in both browsers.

| Arc action | Status in myArc |
| --- | --- |
| Privacy Policy | Wired: opens myarc.dev's your-data page |
| Search Settings | Wired: opens Settings, without focusing a search field |
| Switch to Dark Mode / Switch to Light Mode | Wired: the row offers the other appearance and sets the browser's color scheme |
| Add Top Split, Add Left Split, Add Right Split, Add Bottom Split | Wired: shipped in `v2026.11.30.1` beside Add Split View (directional splits restore side by side after a restart) |
| Add Extension… | Partial: myArc offers Manage Extensions… |
| New Folder… | Wired: adds a folder to the current Space and opens its rename field |
| Check for Updates… | Not wired: in the app menu of release builds only |
| New Repl, Export Arc Notes, Share Arc | Skipped: Arc-only |
| View Boosts… | Partial: CSS Boosts shipped in `v2026.11.25.2` (Library -> Boosts, View -> New Boost, Site Control Center) |
| View Easels… | Skipped: Easels are out of scope |

myArc's list also has the window actions it already offered, such as Pin Tab and Switch to a Space, and browser commands under Arc-style names: Select Next Space, Select Previous Space, Duplicate Current Tab, Reopen Last Closed Tab, Reload Page, Go Back and Go Forward in History, Find…, Print…, Save Page As…, Zoom In, Zoom Out, Zoom to Actual Size, Developer Tools, Toggle Sidebar, Enter Full Screen, New Window, New Private Window, New Little Arc, Minimize Window, Close Window, View History, Downloads, Manage Extensions… and Quit myArc. It also lists Edit Boost for This Site, Toggle All Boosts, Ad Blocking for This Site, Capture Screenshot, Collapse and Expand All Folders, Clear Archive…, Clear Today Tabs, Close Duplicate Tabs, Reveal Tab in Sidebar, Edit Space Theme…, Rename Space…, Manage Spaces…, Sidebar on Left or Right and Keyboard Shortcuts. A command the window has disabled, such as Go Back with no history, or with nothing to act on, such as Clear Archive… with an empty archive, isn't listed.

## How to measure later

For each feature, track these independently: specified, implemented, exercised by automated checks, verified in an end-to-end journey, and observed in daily use. Report breadth and reliability separately. An implemented button does not establish workflow parity.

Do not publish a weighted overall score until the denominator, weights, evidence links, supported platforms, and unsupported behavior are documented. Report counts of verified journeys and open blockers from [SCORECARD.md](SCORECARD.md) and [GAPS.md](GAPS.md), not an invented percentage.
