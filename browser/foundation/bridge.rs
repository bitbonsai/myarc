chromium::import! {
    "//myarc:boosts";
    "//myarc:control";
    "//myarc:feeds";
    "//myarc:import";
    "//myarc:workspace";
}

use std::collections::VecDeque;
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};

pub struct Workspace(workspace::Workspace);
pub struct BoostStore(boosts::BoostStore);
pub struct FeedStore(feeds::FeedStore);

// A parsed Arc export, one part per Arc profile. The Markdown export and a
// sidebar file with one profile have a single part, the main profile's.
pub struct ArcExport {
    parts: Vec<ArcPart>,
    error: String,
    // Read from Arc's sidebar file rather than its Markdown export.
    sidebar: bool,
    dia: bool,
}

// One Arc profile's part of an export, plus one browser-canonicalized URL per
// entry once `set_arc_export_canonical_urls` ran (`None` for a rejected URL),
// and what `apply_arc_import` did with it.
struct ArcPart {
    arc: import::arc_sidebar::ProfileReport,
    canonical: Vec<Option<String>>,
    applied: Option<import::arc_workspace::Preview>,
}

impl ArcPart {
    fn new(arc: import::arc_sidebar::ProfileReport) -> Self {
        Self {
            arc,
            canonical: Vec::new(),
            applied: None,
        }
    }

    // The main profile's part of a Markdown export or an unreadable file.
    fn main(report: import::arc_markdown::Report) -> Self {
        Self::new(import::arc_sidebar::ProfileReport {
            profile: import::arc_sidebar::ArcProfile::Main,
            name: None,
            report,
        })
    }
}

// One request or hello from a control client, or none once the host has
// stopped. A hello waits in `approval` for the user's answer. An interaction
// command also carries its checked action and, once the
// browser began it, the snapshot references it took. `profile` is the tag of
// the Profile it runs in, which its tab handles carry. A Space command that
// changed the workspace waits in `answered` until the change is saved.
//
// Chromium builds Rust with panic=abort, so a panic here would end the
// browser and catch_unwind can't stop it. Request handling therefore never
// unwraps, indexes or slices on request or page data.
pub struct ControlReply {
    pending: Option<control::ipc::Pending>,
    approval: Option<control::ipc::Approval>,
    action: Option<control::actions::PageAction>,
    // The rest of a page.batch's actions, oldest first. The browser takes
    // them one at a time, using the same reply.
    batch: Option<VecDeque<control::actions::PageAction>>,
    text: Option<control::text::TextQuery>,
    taken: Option<control::snapshot::Taken>,
    profile: String,
    answered: Option<(control::ipc::Pending, control::Response)>,
}

// All records own their buffers. Calls are synchronous on the browser UI sequence;
// only exported records, never Workspace or native runtime IDs, cross to storage.
#[cxx::bridge(namespace = "myarc::foundation")]
mod ffi {
    struct TitleBadgeResult {
        dot: bool,
        count: u32,
        label: String,
    }

    struct RenameResult {
        ok: bool,
        name: String,
        error: String,
    }

    struct MutationResult {
        ok: bool,
        id: u64,
        error: String,
    }

    struct TidyTodayResult {
        ok: bool,
        error: String,
        tabs_grouped: usize,
        folders_created: usize,
        folders_reused: usize,
    }

    // What prepare_folder_sync worked out, for commit_folder_sync. `local` is
    // the merged workspace file to install first, empty when the mirror adds
    // nothing. `observed` is what the mirror held, empty when missing.
    struct FolderSyncPlan {
        ok: bool,
        summary: String,
        error: String,
        local: Vec<u8>,
        mirror: Vec<u8>,
        observed: Vec<u8>,
        base: Vec<u8>,
    }

    // Not `written` with no error: the mirror changed meanwhile, so sync again.
    struct FolderSyncCommit {
        written: bool,
        error: String,
    }

    // The sync ID to use, or why none could be picked.
    struct FolderSyncLink {
        id: String,
        error: String,
    }

    // A Space on this device, for the routing rules that name one.
    struct SyncSpaceRef {
        profile_dir: String,
        profile_name: String,
        space_id: u64,
        space_name: String,
    }

    // Whose settings file: the app's when `sync_id` is empty, else that
    // Profile's. `base_dir` keeps the last sync, outside the synced folder.
    struct SettingsSyncTarget {
        folder: String,
        base_dir: String,
        sync_id: String,
        profile_name: String,
    }

    // `local` is a JSON object of the settings to change here, empty when none.
    struct SettingsSyncPlan {
        ok: bool,
        error: String,
        local: String,
        mirror: Vec<u8>,
        observed: Vec<u8>,
    }

    struct FeedRenderResult {
        ok: bool,
        title: String,
        html: String,
    }

    // A subscribed feed's fetch: its unread count, and each item's ID with
    // its link (empty when it has none), so a click can mark the item read.
    // `read_ids` are the items read so far, for the viewer to dim, and
    // `unread_only` is whether it lists only the unread ones.
    struct FeedFetchRecord {
        ok: bool,
        unread: u32,
        item_ids: Vec<String>,
        item_links: Vec<String>,
        read_ids: Vec<String>,
        unread_only: bool,
    }

    // A post in a feed's Live Folder.
    struct FeedLiveEntry {
        id: String,
        title: String,
        link: String,
        unread: bool,
    }

    // Sidebar rows selected together, top to bottom, and the row a
    // Shift-click range starts from (0 for none).
    struct RowSelection {
        items: Vec<u64>,
        anchor: u64,
    }

    enum UnreadBadgeMode {
        Count,
        Dot,
        Off,
    }

    enum PlacementKind {
        Temporary,
        Pin,
        Favorite,
    }

    // Where a link click from a sidebar item's page opens (BC-005).
    enum PeekRoute {
        Peek,
        CurrentTab,
        NewTab,
    }

    // What the user did on an open Peek.
    enum PeekTrigger {
        ExpandButton,
        CommandO,
        SplitButton,
        CloseButton,
        CommandW,
        Escape,
        OutsideClick,
    }

    // OpenInTab turns the Peek page into a Today tab of the current Space;
    // OpenInSplit puts it in a split beside a Today copy of the source page;
    // Close dismisses it and leaves the workspace as it was.
    // The per-site ad blocking switch for a blocker level (see
    // workspace::blocker). Unknown keeps the switch disabled.
    enum BlockerSwitchState {
        Unknown,
        Off,
        On,
    }

    enum PeekActionKind {
        OpenInTab,
        OpenInSplit,
        Close,
    }

    // Where a link that another app opened goes (CONV-01). FocusLittleArc
    // brings the Little Arc at `index` of the list passed in forward.
    enum LittleArcRouteKind {
        NewLittleArc,
        FocusLittleArc,
        NewTab,
    }

    struct LittleArcRoute {
        kind: LittleArcRouteKind,
        index: usize,
    }

    // A main window that "Open in" could move a Little Arc page to.
    struct LittleArcMainWindow {
        same_profile: bool,
        workspace_ready: bool,
    }

    // Air Traffic Control (air_traffic_control.rs) rule matching and targets.
    enum AtcMatchKind {
        Contains,
        StartsWith,
        EndsWith,
        Equals,
    }

    enum AtcTargetKind {
        None,
        LittleArc,
        MostRecentSpace,
        Space,
    }

    struct AtcTarget {
        kind: AtcTargetKind,
        profile_dir: String,
        space_id: u64,
    }

    struct AtcRule {
        match_kind: AtcMatchKind,
        pattern: String,
        target: AtcTarget,
    }

    struct AtcValidSpace {
        profile_dir: String,
        space_id: u64,
    }

    // A welcome event (onboarding.rs). ImportCommitted carries the receipt in
    // `content_hash` and `space_ids`.
    enum OnboardingEventKind {
        StartBrowsing,
        ImportStarted,
        ImportCommitted,
        ImportCancelled,
        ImportFailed,
        RevealDone,
        SkipTour,
        Replay,
        WindowClosed,
    }

    struct OnboardingEvent {
        kind: OnboardingEventKind,
        content_hash: String,
        space_ids: Vec<u64>,
    }

    // What the browser runs after it saved the new record. Show shows the
    // welcome's state, animated or not; Handoff closes a skipped welcome.
    // Imported crossfades the welcome to the theme of the record's
    // `theme_space`, then shows the reveal.
    enum OnboardingEffect {
        None,
        Show,
        OpenImport,
        Handoff,
        Imported,
    }

    // What a welcome transition does about the quick start page
    // (onboarding::QuickStart): Open it as the first Today tab, or Drop it
    // after an import. Both clear the workspace's pending flag.
    enum OnboardingQuickStart {
        Keep,
        Open,
        Drop,
    }

    // A decoded welcome record. `state` is "welcome", "importing", "reveal"
    // or "complete".
    struct OnboardingTour {
        state: String,
        offers_import: bool,
        // The first Space the welcome's import committed, or 0.
        theme_space: u64,
    }

    // The record to save, before running `effect`, and what it decodes to.
    struct OnboardingTransition {
        record: String,
        tour: OnboardingTour,
        effect: OnboardingEffect,
        animate: bool,
    }

    // A command bar action (command_bar.rs). SwitchSpace carries the Space.
    enum CommandActionKind {
        PinTab,
        UnpinTab,
        NewSpace,
        NewFolder,
        ArchiveTab,
        CopyUrl,
        SplitView,
        // Arc's directional splits: the new pane goes above, left, right or
        // below the current page.
        SplitTop,
        SplitLeft,
        SplitRight,
        SplitBottom,
        SwitchSpace,
        ResetTab,
        ReplacePinnedUrl,
        ClearCookies,
        ClearCache,
        TogglePinsCollapsed,
        ExpandSplit,
        // Move the selected tab into the Space's Favorites.
        FavoriteTab,
        // Rename the selected Pin or Favorite.
        RenameTab,
        // A browser command, named by the offer's `command`.
        Run,
    }

    // The browser command a Run offer names (command_bar::Command); None for
    // the other kinds.
    enum CommandRun {
        None,
        NextSpace,
        PreviousSpace,
        DuplicateTab,
        ReopenTab,
        Reload,
        Back,
        Forward,
        Find,
        Print,
        SavePage,
        ZoomIn,
        ZoomOut,
        ZoomReset,
        DevTools,
        ToggleSidebar,
        ToggleToolbar,
        FullScreen,
        NewWindow,
        NewPrivateWindow,
        LittleArc,
        MinimizeWindow,
        CloseWindow,
        History,
        Downloads,
        Extensions,
        Settings,
        SiteSearchSettings,
        OpenLibrary,
        ViewArchive,
        ViewMedia,
        ViewBoosts,
        StayOnTop,
        CopyUrlMarkdown,
        CopyUrlQuote,
        ClearBrowsingData,
        ReadingMode,
        RemoveSplitView,
        PasteAndMatchStyle,
        ReleaseNotes,
        SetDefaultBrowser,
        ReportBug,
        MuteTab,
        CollapseAllFolders,
        ExpandAllFolders,
        EditBoost,
        ToggleBoosts,
        AdBlocking,
        CaptureScreenshot,
        ClearArchive,
        ClearToday,
        CloseDuplicateTabs,
        RevealTab,
        EditSpaceTheme,
        RenameSpace,
        ManageSpaces,
        SidebarLeft,
        SidebarRight,
        KeyboardShortcuts,
        OpenTaskManager,
        PrivacyPolicy,
        ExportPins,
        DarkMode,
        LightMode,
        Quit,
    }

    // What the window's selected row is when the bar opens.
    enum CommandSelected {
        Nothing,
        Today,
        Pin,
        Favorite,
    }

    struct CommandBarContext {
        selected: CommandSelected,
        has_page: bool,
        in_split: bool,
        navigated_away: bool,
        pins_collapsed: bool,
        dark: bool,
        current_space: u64,
    }

    // A Space of the window's Profile, in footer order.
    struct CommandBarSpace {
        id: u64,
        name: String,
    }

    struct CommandOffer {
        kind: CommandActionKind,
        space: u64,
        command: CommandRun,
        title: String,
        // The keys the action answers to, such as "⇧⌘V" on the Mac or
        // "Ctrl+Shift+V" elsewhere, or empty.
        shortcut: String,
        // The text plainly names this action, so web search suggestions
        // stay out of the list, as in Arc.
        strong: bool,
    }

    struct SiteSearchEntryRecord {
        name: String,
        shortcut: String,
        url_template: String,
        color_rgb: u32,
    }

    // Where a dragged sidebar row lands.
    enum DropTargetKind {
        // The ungrouped Pins.
        Pins,
        Folder,
        Today,
    }

    enum SpaceIconKind {
        // The default glyph; `icon` is empty.
        Unset,
        // `icon` is one emoji.
        Emoji,
        // `icon` names a bundled icon, such as `book-open`.
        Named,
    }

    // A Space's sidebar colour. `set` false is the default tint, with zero
    // `color`, `opacity`, `color_2`, `grain` and `angle`.
    #[derive(PartialEq)]
    struct SpaceThemeRecord {
        set: bool,
        // 0xRRGGBB.
        color: u32,
        // 0 to 100 percent.
        opacity: u8,
        // The gradient's second stop when set, else a flat theme.
        color_2_set: bool,
        // 0xRRGGBB.
        color_2: u32,
        // Monochrome noise grain, 0 to 100 percent.
        grain: u8,
        // Direction of the gradient, in degrees, under one full turn.
        angle_set: bool,
        angle: u16,
    }

    #[derive(PartialEq)]
    struct SpaceRecord {
        id: u64,
        profile_id: u64,
        name: String,
        icon_kind: SpaceIconKind,
        icon: String,
        theme: SpaceThemeRecord,
        // The Profile's agent Space, where external agents open tabs. At most
        // one Space carries it.
        agent: bool,
    }

    #[derive(PartialEq)]
    struct ItemRecord {
        id: u64,
        placement: PlacementKind,
        owner_id: u64,
        has_url: bool,
        canonical_url: String,
        // Last known page title of a saved item; empty when unknown.
        title: String,
        // The user's name for a saved item, which shows instead of its title;
        // empty when it has none.
        name: String,
        // Browser-open clock reading when a temporary item was last seen;
        // zero when not recorded yet.
        last_viewed_secs: u64,
        unread_badge_mode: UnreadBadgeMode,
    }

    // A folder of a Space's Pins. `items` are Pins of `space_id` in folder
    // order; `parent_id` is 0 for top-level folders, and `depth` is its
    // nesting depth (0 = top-level).
    #[derive(PartialEq)]
    struct FolderRecord {
        id: u64,
        space_id: u64,
        parent_id: u64,
        depth: u32,
        name: String,
        open: bool,
        items: Vec<u64>,
    }

    // Two Today tabs of one Space shown side by side; `left` is the left
    // pane.
    #[derive(PartialEq)]
    struct SplitRecord {
        left: u64,
        right: u64,
    }

    struct WindowRecord {
        id: u64,
        space_id: u64,
        // Zero means no selection; core IDs are always nonzero.
        selected_item_id: u64,
    }

    struct ArchivedTabRecord {
        id: u64,
        space_id: u64,
        url: String,
        title: String,
        archived_secs: u64,
    }

    struct AutoArchiveResult {
        // Temporary items to close now; closing archives them.
        due: Vec<u64>,
        // The clock or a last-viewed time changed, so the snapshot needs
        // saving.
        changed: bool,
    }

    struct StateSnapshot {
        version: u32,
        profile_id: u64,
        next_space_id: u64,
        next_item_id: u64,
        next_window_id: u64,
        spaces: Vec<SpaceRecord>,
        items: Vec<ItemRecord>,
        windows: Vec<WindowRecord>,
        // Oldest first, as stored.
        archived: Vec<ArchivedTabRecord>,
        // Auto Archive's browser-open clock in seconds; zero before its first
        // pass.
        open_secs: u64,
        // "Archive tabs after" in seconds. Restore reads anything but the
        // four choices as the 12-hour default.
        archive_interval_secs: u64,
        // Folders in display order within each Space. Restore drops a bad
        // folder or entry rather than failing; its Pins show ungrouped.
        folders: Vec<FolderRecord>,
        next_folder_id: u64,
        // Restore drops a bad split rather than failing; its tabs show as
        // normal rows.
        splits: Vec<SplitRecord>,
        // A fresh workspace whose welcome tour hasn't ended yet; the end may
        // open the quick start page once. Old files read false.
        quick_start_pending: bool,
    }

    // SidebarView::SetModel compares models to skip unchanged rebuilds.
    #[derive(PartialEq)]
    struct SidebarResult {
        ok: bool,
        error: String,
        window_id: u64,
        current_space: SpaceRecord,
        selected_item_id: u64,
        spaces: Vec<SpaceRecord>,
        favorites: Vec<ItemRecord>,
        pins: Vec<ItemRecord>,
        temporary: Vec<ItemRecord>,
        // Every Space's Pins in workspace order; `owner_id` is the Space.
        space_pins: Vec<ItemRecord>,
        // The current Space's folders in order. Their Pins are in `pins` too;
        // the rest of `pins` is ungrouped.
        folders: Vec<FolderRecord>,
        // The current Space's splits. Their items are in `temporary` too; the
        // sidebar draws each as one row where its left tab sits. A feed's
        // split pairs a Pin of the RSS folder, in `pins`, with its article,
        // and the sidebar draws that one in the folder, at the feed's spot.
        splits: Vec<SplitRecord>,
        // Rows in the order the sidebar shows them, which next and previous
        // tab step through. A closed folder's Pins are left out, except the
        // selected one, and every Pin but the selected one while Pins are
        // collapsed.
        row_order: Vec<u64>,
        // Today tabs New Split's pane may take, dormant ones included, in
        // sidebar order: this Space's Today tabs in no split.
        split_candidates: Vec<u64>,
        // Collapse Pinned Tabs is on in this window: the sidebar shows only
        // the selected Pin.
        pins_collapsed: bool,
    }

    struct BridgeLimits {
        version: u32,
        spaces: usize,
        items: usize,
        windows: usize,
        archived_tabs: usize,
        name_bytes: usize,
        icon_bytes: usize,
        url_bytes: usize,
        title_bytes: usize,
        folders: usize,
        splits: usize,
    }

    // What the browser does for a control request once the core checked it.
    enum TabActionKind {
        // Answered already; nothing to run.
        Answered,
        List,
        Open,
        Activate,
        Close,
        Navigate,
        Back,
        Forward,
        Reload,
        // page.snapshot: answer with answer_snapshot_request.
        Snapshot,
        // page.text: answer with answer_text_request.
        Text,
        // page.screenshot: answer with answer_screenshot_request.
        Screenshot,
        // page.wait: wait for loading to finish and answer with answer_tab_request.
        Wait,
        // page.click, page.fill, page.select, page.press or page.scroll: begin
        // with begin_page_action and answer with answer_action_request.
        Act,
        // page.batch: begin each action with begin_batch_action and answer
        // once, with answer_action_request for the last snapshot or
        // answer_quiet_action when the batch is quiet.
        Batch,
        // page.eval: evaluate JavaScript in the tab's isolated world and
        // answer with answer_eval_request.
        Eval,
        // page.console: read captured console entries and answer with
        // answer_console_request.
        Console,
        // page.network: read captured network request metadata and answer with
        // answer_network_request.
        Network,
        // page.dialog: accept or dismiss the page's open dialog and answer
        // with answer_tab_request, carrying the tab as it was before.
        Dialog,
        // page.viewport: override or reset the tab's emulated viewport and
        // answer with answer_viewport_request.
        Viewport,
    }

    // A tab outside the agent Space explicitly shared by the user for this
    // browser session only.
    struct SharedTabRecord {
        item: u64,
        profile_dir: String,
        space: String,
    }

    // Every item is a tab in the agent Space, or a user-shared tab when
    // `shared` is true (with `profile_dir` naming its Profile directory).
    // `url` is set for Open and Navigate, `space` for Open, `timeout_ms` for
    // Wait, `items` and `shared_items` for List, `quiet` for Batch and
    // `script` for Eval.
    struct ControlPlan {
        // The workspace changed, so the caller saves and notifies.
        changed: bool,
        // space.show_agent was answered: the caller then brings the Agent
        // Profile's window forward with its sidebar showing.
        show_agent: bool,
        action: TabActionKind,
        item: u64,
        space: u64,
        timeout_ms: u64,
        url: String,
        items: Vec<u64>,
        // Answer a page.batch with the state alone, without a snapshot.
        quiet: bool,
        // JavaScript source for page.eval.
        script: String,
        // Level filter for page.console ("error", "warn", "all").
        console_level: String,
        // Entry limit for page.console and page.network.
        diagnostic_limit: usize,
        // Clear buffer after reading for page.console / page.network.
        diagnostic_clear: bool,
        // Include entries from prior origins for page.console.
        console_keep: bool,
        // Only return failed requests for page.network.
        network_errors_only: bool,
        // Parameters for page.dialog. Without `dialog_has_text` a prompt
        // keeps its own text.
        dialog_accept: bool,
        dialog_has_text: bool,
        dialog_text: String,
        // Parameters for page.viewport.
        viewport_reset: bool,
        viewport_width: u32,
        viewport_height: u32,
        viewport_scale: f64,
        viewport_mobile: bool,
        // True when this action targets a user-shared tab outside the agent Space.
        shared: bool,
        // Owning Profile directory name for a shared tab target.
        profile_dir: String,
        // User-shared tabs to include in tabs.list alongside `items`.
        shared_items: Vec<SharedTabRecord>,
    }

    enum TabStatus {
        Done,
        // The navigation did not commit in time or ended without committing.
        NotCommitted,
        Denied,
        Stale,
        Invalid,
        // page.snapshot ran out of time.
        TimedOut,
    }

    struct TabStateRecord {
        item: u64,
        url: String,
        title: String,
        loading: bool,
        can_go_back: bool,
        can_go_forward: bool,
        shared: bool,
        space: String,
        profile_dir: String,
        // The page's open JavaScript dialog: "alert", "confirm" or "prompt",
        // empty for none. `dialog_blocking` says the page's script waits.
        dialog: String,
        dialog_message: String,
        dialog_default: String,
        dialog_blocking: bool,
    }

    struct ScreenshotRecord {
        item: u64,
        url: String,
        title: String,
        mime_type: String,
        width: u32,
        height: u32,
        data_base64: String,
    }

    struct EvalRecord {
        item: u64,
        url: String,
        title: String,
        ok: bool,
        value_json: String,
        error: String,
    }

    struct ConsoleEntryRecord {
        level: String,
        text: String,
        source: String,
        line: u32,
        timestamp_ms: u64,
    }

    struct ConsoleRecord {
        item: u64,
        url: String,
        title: String,
        entries: Vec<ConsoleEntryRecord>,
        dropped: u64,
        cleared: bool,
    }

    struct NetworkEntryRecord {
        method: String,
        url: String,
        status: i32,
        net_error: i32,
        error_text: String,
        resource_type: String,
        duration_ms: u64,
        timestamp_ms: u64,
    }

    struct NetworkRecord {
        item: u64,
        url: String,
        title: String,
        entries: Vec<NetworkEntryRecord>,
        dropped: u64,
        cleared: bool,
    }

    struct ViewportRecord {
        item: u64,
        url: String,
        title: String,
        reset: bool,
        width: u32,
        height: u32,
        scale: f64,
        mobile: bool,
    }

    // One accessibility node for page.snapshot. `role` is Chromium's role
    // name. `checked` is 0 no, 1 yes, 2 mixed; `expanded` is 0 neither,
    // 1 expanded, 2 collapsed.
    struct AxNodeRecord {
        id: i32,
        role: String,
        name: String,
        value: String,
        url: String,
        children: Vec<i32>,
        level: u32,
        focusable: bool,
        clickable: bool,
        invisible: bool,
        ignored: bool,
        checked: u8,
        expanded: u8,
        disabled: bool,
        selected: bool,
        required: bool,
        is_protected: bool,
        editable: bool,
        read_only: bool,
    }

    enum PageActKind {
        Click,
        Fill,
        Select,
        Press,
        Scroll,
        Hover,
        DoubleClick,
        Focus,
        ScrollIntoView,
        Upload,
    }

    // A key press on a US layout. `key` and `code` are DOM key and code
    // strings, `code` empty for a character without a key of its own;
    // `text` is the keypress character or 0, `key_code` the Windows key code.
    struct KeyRecord {
        key: String,
        code: String,
        text: u16,
        shift: bool,
        key_code: u16,
    }

    // An interaction command the core accepted against the latest snapshot.
    // `node` is the element's DOMNodeId, or 0 for page.press without ref.
    // `text` is set for Fill, `value` for Select, `paths` for Upload and `key`
    // for Press. With
    // `focus_first`, page.press clicks the text field before the key. `quiet`
    // leaves the outline out of the answer, and `last` says this was the
    // last action of a page.batch.
    struct ActionStart {
        ok: bool,
        kind: PageActKind,
        node: i32,
        focus_first: bool,
        text: String,
        value: String,
        paths: Vec<String>,
        key: KeyRecord,
        quiet: bool,
        last: bool,
    }

    struct SelectOptionRecord {
        value: String,
        text: String,
        disabled: bool,
    }

    struct ChoiceResult {
        ok: bool,
        value: String,
    }

    enum ActionStatus {
        // The action ran; the nodes are the snapshot after it.
        Done,
        // The page refused it before acting, such as a hidden element.
        Refused,
        // The tab closed or navigated before the action began.
        Stale,
        // It may or may not have happened.
        Unknown,
        // Nothing ran before the time limit, such as while reading a
        // select's options.
        TimedOut,
        // The page opened a dialog that holds it, so there is no snapshot.
        // The tab's state carries the dialog.
        Dialog,
    }

    struct ActionLimits {
        action_wait_ms: u64,
        settle_cap_ms: u64,
        snapshot_timeout_ms: u64,
        max_select_options: usize,
    }

    // What importing an Arc export would change, or did change. Lists hold at
    // most `arc_import_list_limit()` lines; the counts cover everything.
    struct ArcImportPreview {
        ok: bool,
        error: String,
        // Spaces in the export, with equal names counted once.
        spaces: usize,
        new_spaces: usize,
        new_pins: usize,
        // Profile Favorites the import adds; only Arc's sidebar file has any.
        new_favorites: usize,
        // Entries already pinned in their place, left alone.
        kept_pins: usize,
        // Folders the import creates, one per new group name in a Space.
        new_folders: usize,
        // Folders it adds to that already exist.
        kept_folders: usize,
        // Ungrouped Pins it moves into the folder their group names.
        moved_pins: usize,
        skipped_count: usize,
        // "Line 12: file:///…" for entries that are not imported; Arc's
        // sidebar file has no line numbers, so its entries list only the URL.
        skipped: Vec<String>,
        unrecognized_count: usize,
        // "Line 4, indented: …" for lines the reader did not understand, or
        // "not a link: …" from Arc's sidebar file.
        unrecognized: Vec<String>,
        // After an apply, the part's first Space; otherwise 0.
        first_space: u64,
    }

    // The browsers the unified import picker offers, in its order.
    enum BrowserImportKind {
        Arc,
        Chrome,
        Safari,
        Firefox,
        Brave,
        Zen,
        Dia,
        HtmlBookmarks,
    }

    // One bookmarks source found on this computer: a browser profile's
    // bookmarks file, never followed through a symbolic link.
    struct BrowserImportSource {
        kind: BrowserImportKind,
        // The name the picker shows, such as "Google Chrome".
        name: String,
        // The browser's name for the profile, or empty.
        profile: String,
        // The Space its bookmarks import into.
        space: String,
        path: String,
    }

    // What an export holds, for the picker's summary line. Favorites count
    // Profile Favorites; pins count every other entry, folders every folder.
    struct ArcExportSummary {
        profiles: usize,
        spaces: usize,
        favorites: usize,
        pins: usize,
        folders: usize,
        error: String,
    }

    // One Arc profile in an export. The main profile, always first, imports
    // into the Profile running the import and has both names empty.
    struct DiaProfileEntry {
        directory: String,
        name: String,
    }

    struct ArcImportProfile {
        // The name Arc shows for the profile, such as "Work", read from
        // Arc's Local State, else its directory name, such as "Profile 1".
        arc_name: String,
        // The myArc Profile it imports into, found or created by this name:
        // Arc's name, else "Arc Profile 1".
        myarc_name: String,
        // The name imports gave the Profile before Arc's names were read,
        // such as "Arc Profile 1", when it differs from `myarc_name`. A
        // re-import goes into a Profile by that name when none has
        // `myarc_name`. Empty otherwise.
        old_myarc_name: String,
    }

    // Shown once an import has committed.
    struct ArcImportReport {
        // "Links left out, not web pages: 2" for each kind of entry the
        // applied parts left out or changed.
        lines: Vec<String>,
        // What Arc's export never carries.
        note: String,
    }

    enum BoostColorMode {
        None,
        Invert,
        Palette,
    }

    enum BoostFontPreset {
        Default,
        SystemSans,
        SystemSerif,
        SystemMono,
        Rounded,
        Geometric,
        Humanist,
        Grotesk,
        Didone,
        SlabSerif,
        ClassicSerif,
        Typewriter,
        Handwritten,
        Condensed,
        Wide,
        Comic,
    }

    enum BoostTextTransform {
        None,
        Uppercase,
        Lowercase,
        Capitalize,
    }

    struct BoostPaletteRecord {
        set: bool,
        background: u32,
        text: u32,
        accent: u32,
        contrast: u8,
        brightness: u8,
        saturation: u8,
        tint_strength: u8,
    }

    struct BoostAppearanceRecord {
        color_mode: BoostColorMode,
        palette: BoostPaletteRecord,
        font: BoostFontPreset,
        text_scale_pct: u16,
        text_transform: BoostTextTransform,
    }

    struct BoostRecord {
        id: u64,
        name: String,
        origins: Vec<String>,
        display_host: String,
        include_subdomains: bool,
        apply_to_subframes: bool,
        enabled: bool,
        version: u32,
        updated_secs: u64,
        appearance: BoostAppearanceRecord,
        hidden_selectors: Vec<String>,
        custom_css: String,
        can_undo: bool,
        has_inert_script: bool,
    }

    struct BoostCssFinding {
        line: usize,
        reason: String,
    }

    struct BoostLoadResult {
        ok: bool,
        damaged: bool,
        error: String,
    }

    struct BoostLimits {
        version: u32,
        max_boosts: usize,
        max_name_bytes: usize,
        max_origins_per_boost: usize,
        max_origin_bytes: usize,
        max_hidden_selectors: usize,
        max_selector_bytes: usize,
        max_custom_css_bytes: usize,
        max_revisions: usize,
        max_file_bytes: usize,
    }

    extern "Rust" {
        type Workspace;
        fn new_workspace() -> Box<Workspace>;
        fn current_name(workspace: &Workspace) -> String;
        fn rename_space(workspace: &mut Workspace, id: u64, name: &str) -> RenameResult;
        fn bridge_limits() -> BridgeLimits;
        // The workspace file (crates/workspace/src/store.rs). Each returns an
        // error, or an empty string on success. Writing replaces the file at
        // `path` atomically and keeps the one before as the backup; it is
        // fast enough for the UI thread and survives a process kill once it
        // returns. Syncing flushes the file and its directory to the disk and
        // is slow, so it runs off the UI thread.
        fn write_workspace_file(path: &str, bytes: &[u8]) -> String;
        fn sync_workspace_file(path: &str) -> String;
        // Where write_workspace_file keeps the generation before the current.
        fn workspace_backup_path(path: &str) -> String;
        // Moves a file that failed to decode out of the way and returns where
        // it went, or an empty string when it could not.
        fn set_aside_workspace_file(path: &str) -> String;
        // Folder Sync (crates/workspace/src/sync_folder.rs). The folder used
        // until the user picks one, empty where there is no default.
        fn default_sync_folder() -> String;
        // The folder to use when the user picks `path`.
        fn normalize_sync_folder(path: &str) -> String;
        // Why `folder` can't be synced with; empty when it can.
        fn check_sync_folder(folder: &str) -> String;
        // Picks the Profile's sync ID (crates/workspace/src/settings_sync.rs).
        // Blocks.
        fn link_sync_profile(
            folder: &str,
            current: &str,
            fresh: &str,
            profile_name: &str,
            taken: &Vec<String>,
            relink: bool,
        ) -> FolderSyncLink;
        // The two phases of a workspace sync for the Profile whose mirror is
        // `sync_id` (crates/workspace/src/icloud_mirror.rs). Prepare only
        // reads; commit once the plan's `local` is saved. Both block: run them
        // off the UI thread.
        fn prepare_folder_sync(
            profile_dir: &str,
            folder: &str,
            sync_id: &str,
            default_profile: bool,
        ) -> FolderSyncPlan;
        fn commit_folder_sync(
            profile_dir: &str,
            folder: &str,
            sync_id: &str,
            plan: &FolderSyncPlan,
        ) -> FolderSyncCommit;
        // Whether workspace mirror `mirror` is or was merged from `ancestor`.
        fn mirror_descends_from(mirror: &[u8], ancestor: &[u8]) -> bool;
        // `mirror`'s workspace as a mirror that descends from both; empty when
        // `mirror` can't be read.
        fn absorb_mirror(mirror: &[u8], other: &[u8]) -> Vec<u8>;
        // The workspace file that makes this device's workspace `local` hold
        // what `mirror` does and nothing else, keeping its windows and the IDs
        // of the rows both have, so open tabs stay with them. Spaces get the
        // IDs they have in `mirror`. Empty when either can't be read.
        fn adopt_mirror(local: &[u8], mirror: &[u8]) -> Vec<u8>;
        // The two phases for settings. `local` is this device's settings as JSON;
        // for commit, as they are once the plan's changes are applied.
        fn prepare_settings_sync(
            target: &SettingsSyncTarget,
            local: &str,
            spaces: &Vec<SyncSpaceRef>,
        ) -> SettingsSyncPlan;
        fn commit_settings_sync(
            target: &SettingsSyncTarget,
            local: &str,
            spaces: &Vec<SyncSpaceRef>,
            plan: &SettingsSyncPlan,
        ) -> FolderSyncCommit;
        // Call after loading an older workspace from its backup, so the next
        // sync deletes nothing.
        fn forget_sync_base(profile_dir: &str);
        fn create_space(workspace: &mut Workspace, name: &str) -> MutationResult;
        // Create a Space panel: like create_space, with an icon unless
        // `icon_kind` is Unset, in which case `icon` must be empty, and a
        // theme when `theme.set`.
        fn create_styled_space(
            workspace: &mut Workspace,
            name: &str,
            icon_kind: SpaceIconKind,
            icon: &str,
            theme: SpaceThemeRecord,
        ) -> MutationResult;
        // Like create_styled_space, for a new Space in a fresh Profile: it
        // takes the place of an untouched default Space, keeping its ID.
        fn create_first_space(
            workspace: &mut Workspace,
            name: &str,
            icon_kind: SpaceIconKind,
            icon: &str,
            theme: SpaceThemeRecord,
        ) -> MutationResult;
        // The agent Space's ID, creating it named "Agent" with the "bot" icon
        // when the Profile has none. Never changes a window's Space.
        fn ensure_agent_space(workspace: &mut Workspace) -> MutationResult;
        // The same for the dedicated Agent Profile's workspace, whose untouched
        // default Space becomes the agent Space.
        fn ensure_agent_workspace(workspace: &mut Workspace) -> MutationResult;
        // Clears a user Profile's agent mark, keeping the Space and its tabs.
        // `id` is 1 when anything changed, else 0.
        fn release_agent_spaces(workspace: &mut Workspace) -> MutationResult;
        // Unset restores the default glyph. `id` is 1 when the icon changed,
        // else 0.
        fn set_space_icon(
            workspace: &mut Workspace,
            space_id: u64,
            icon_kind: SpaceIconKind,
            icon: &str,
        ) -> MutationResult;
        // Unset `theme` restores the default tint. `id` is 1 when the theme
        // changed, else 0.
        fn set_space_theme(
            workspace: &mut Workspace,
            space_id: u64,
            theme: SpaceThemeRecord,
        ) -> MutationResult;
        fn create_window(workspace: &mut Workspace, space_id: u64) -> MutationResult;
        fn close_window(workspace: &mut Workspace, window_id: u64) -> MutationResult;
        fn select_space(workspace: &mut Workspace, window_id: u64, space_id: u64)
        -> MutationResult;
        fn add_temporary_item(workspace: &mut Workspace, space_id: u64) -> MutationResult;
        fn select_item(workspace: &mut Workspace, window_id: u64, item_id: u64) -> MutationResult;
        fn live_tab_closed(workspace: &mut Workspace, item_id: u64) -> MutationResult;
        // Like live_tab_closed, and archives a temporary item. `id` is 1 when
        // archived, else 0. Never call it for off-the-record Profiles or when
        // the Profile saves no history.
        fn archive_closed_tab(
            workspace: &mut Workspace,
            item_id: u64,
            url: &str,
            title: &str,
            now_secs: u64,
        ) -> MutationResult;
        // Archives a standalone URL (such as an auto-archived Little Arc)
        // under `space_id` (or 0). `id` is 1 when archived, else 0.
        fn archive_standalone_url(
            workspace: &mut Workspace,
            space_id: u64,
            url: &str,
            title: &str,
            now_secs: u64,
        ) -> MutationResult;
        // Unexpired entries, newest first.
        fn archived_tabs(workspace: &Workspace, now_secs: u64) -> Vec<ArchivedTabRecord>;
        fn remove_archived_tab(workspace: &mut Workspace, id: u64) -> MutationResult;
        // One Auto Archive pass, `elapsed_secs` of monotonic time after the
        // previous one (zero for the first of a launch): advances the
        // browser-open clock, records views of `viewed` (visible tabs),
        // selected and new temporary items, then names the idle ones among
        // `closable` (items whose pages can close and archive) that are due.
        // `media` lists items playing or capturing media.
        fn auto_archive(
            workspace: &mut Workspace,
            viewed: &[u64],
            closable: &[u64],
            media: &[u64],
            elapsed_secs: u64,
        ) -> AutoArchiveResult;
        // "Archive tabs after" in seconds: 12 hours, 24 hours, 7 days or 30
        // days.
        fn archive_interval_secs(workspace: &Workspace) -> u64;
        // True for a fresh workspace until its welcome tour ends.
        fn quick_start_pending(workspace: &Workspace) -> bool;
        // True while the Profile's only Space is an empty default one.
        fn workspace_unused(workspace: &Workspace) -> bool;
        fn clear_quick_start(workspace: &mut Workspace);
        // Seeds the `myArc Basics` starter folder in `space_id` (falling back
        // to the first Space when 0 or unknown) and clears `quick_start_pending`.
        // `id` is 1 when seeded, 0 when already cleared.
        fn seed_quick_start_basics(workspace: &mut Workspace, space_id: u64) -> MutationResult;
        // Rejects any other value.
        fn set_archive_interval(workspace: &mut Workspace, secs: u64) -> MutationResult;
        // Clear Archive: drops every entry; `id` is how many went.
        fn clear_archived_tabs(workspace: &mut Workspace) -> MutationResult;
        // Drops expired entries; `id` is how many went.
        fn prune_archived_tabs(workspace: &mut Workspace, now_secs: u64) -> MutationResult;
        // History deletion: drops entries whose URL is in `urls`, and with
        // `has_range` those archived in begin..=end seconds. `id` is how many
        // went.
        fn forget_archived_tabs(
            workspace: &mut Workspace,
            urls: Vec<String>,
            has_range: bool,
            begin_secs: u64,
            end_secs: u64,
        ) -> MutationResult;
        fn set_placement(
            workspace: &mut Workspace,
            item_id: u64,
            placement: PlacementKind,
            owner_id: u64,
            has_url: bool,
            canonical_url: &str,
        ) -> MutationResult;
        fn remove_saved_item(workspace: &mut Workspace, item_id: u64) -> MutationResult;
        // Saved items only. Navigation never calls this implicitly.
        fn set_canonical_url(workspace: &mut Workspace, item_id: u64, url: &str) -> MutationResult;
        // Saved items only. `id` is 1 when the stored title changed, else 0.
        fn set_title(workspace: &mut Workspace, item_id: u64, title: &str) -> MutationResult;
        // Saved items only. An empty name clears it. `id` is 1 when the
        // stored name changed, else 0.
        fn set_item_unread_badge_mode(
            workspace: &mut Workspace,
            item_id: u64,
            mode: UnreadBadgeMode,
        ) -> MutationResult;
        fn rename_item(workspace: &mut Workspace, item_id: u64, name: &str) -> MutationResult;
        // Drops a Pin or Today tab of the window's Space on `target`: zero
        // `folder_id` unless it is a folder, zero `before` for the end. With
        // `has_url`, pinning a Today tab saves `page_url`, its live page.
        // Nothing changes on failure.
        fn drop_item(
            workspace: &mut Workspace,
            window_id: u64,
            item_id: u64,
            target: DropTargetKind,
            folder_id: u64,
            before: u64,
            has_url: bool,
            page_url: &str,
        ) -> MutationResult;
        // Creates a Pin (including a bookmarklet) at `target` (Pins or Folder)
        // in the window's Space. Returns the new item ID in `id`.
        fn add_pin_url(
            workspace: &mut Workspace,
            window_id: u64,
            target: DropTargetKind,
            folder_id: u64,
            before: u64,
            url: &str,
            title: &str,
        ) -> MutationResult;
        // Temporary items only: the page a dormant row reopens. `id` is 1 when
        // the stored URL or title changed, else 0.
        fn set_temporary_page(
            workspace: &mut Workspace,
            item_id: u64,
            url: &str,
            title: &str,
        ) -> MutationResult;
        // A dormant temporary row of `space_id` remembering `url` (ignoring
        // the fragment) and not in `live`; zero when none.
        fn dormant_temporary_item(
            workspace: &Workspace,
            space_id: u64,
            url: &str,
            live: &[u64],
        ) -> u64;
        // Saved items only. `id` is 1 when current_url differs from the saved URL, else 0.
        fn differs_from_canonical(
            workspace: &Workspace,
            item_id: u64,
            current_url: &str,
        ) -> MutationResult;
        // `id` is the Space that windows showing the deleted one now show. The caller
        // confirms first and closes live pages of the deleted Space's items. With
        // `archive`, its pages go to Archived Tabs at `now_secs` first.
        fn delete_space(
            workspace: &mut Workspace,
            space_id: u64,
            archive: bool,
            now_secs: u64,
        ) -> MutationResult;
        fn reveal_item(workspace: &mut Workspace, window_id: u64, item_id: u64) -> MutationResult;
        // Selects the item now when the window shows its Space, else when the
        // window next selects that Space.
        fn select_item_in_its_space(
            workspace: &mut Workspace,
            window_id: u64,
            item_id: u64,
        ) -> MutationResult;
        // Zero destination means no live page; zero before means append.
        fn unsave_item(workspace: &mut Workspace, item_id: u64, live_space: u64) -> MutationResult;
        fn move_item_before(workspace: &mut Workspace, item_id: u64, before: u64)
        -> MutationResult;
        // Zero before means move to the end.
        fn move_space_before(
            workspace: &mut Workspace,
            space_id: u64,
            before: u64,
        ) -> MutationResult;
        fn reconcile_live_items(workspace: &mut Workspace, live: &[u64]) -> MutationResult;
        // A new open folder after the Space's others; `id` is the folder.
        fn create_folder(workspace: &mut Workspace, space_id: u64, name: &str) -> MutationResult;
        // A new open folder inside `parent_id` (0 = top-level); `id` is the folder.
        fn create_folder_in(
            workspace: &mut Workspace,
            space_id: u64,
            parent_id: u64,
            name: &str,
        ) -> MutationResult;
        // Creates a new open folder named after `source_space_id` inside
        // `target_space_id` and copies all of the source Space's Pins (loose
        // and folder items) into it; `id` is the new folder.
        fn export_space_into_folder(
            workspace: &mut Workspace,
            source_space_id: u64,
            target_space_id: u64,
        ) -> MutationResult;
        fn rename_folder(workspace: &mut Workspace, folder_id: u64, name: &str) -> MutationResult;
        // `id` is 1 when the state changed, else 0.
        fn set_folder_open(workspace: &mut Workspace, folder_id: u64, open: bool)
        -> MutationResult;
        // Zero before means the end of the Space's folders.
        fn move_folder_before(
            workspace: &mut Workspace,
            folder_id: u64,
            before: u64,
        ) -> MutationResult;
        // Moves `folder_id` under `parent_id` (0 = top-level), before `before`
        // (0 = end of siblings).
        fn move_folder(
            workspace: &mut Workspace,
            folder_id: u64,
            parent_id: u64,
            before: u64,
        ) -> MutationResult;
        // Zero folder takes the Pin out of its folder; zero before appends.
        fn move_pin_to_folder(
            workspace: &mut Workspace,
            item_id: u64,
            folder_id: u64,
            before: u64,
        ) -> MutationResult;
        // Deletes the folder and its Pins. With `archive`, each Pin goes to
        // Archived Tabs at `now_secs`; never for off-the-record Profiles or
        // when the Profile saves no history. `id` is how many were archived.
        // The caller confirms first and closes the Pins' live pages.
        fn delete_folder(
            workspace: &mut Workspace,
            folder_id: u64,
            archive: bool,
            now_secs: u64,
        ) -> MutationResult;
        // Arc's multi-selection New Folder with Items: a new open folder in
        // `space_id` holding `item_ids` in order. `page_urls` pairs with
        // `item_ids`; a Today tab needs its live page's URL to become a Pin,
        // and an empty one means none. `id` is the folder. An error changes
        // nothing.
        fn new_folder_with_items(
            workspace: &mut Workspace,
            space_id: u64,
            name: &str,
            item_ids: &[u64],
            page_urls: Vec<String>,
        ) -> MutationResult;
        // Files `item_ids` into `folder_id` in order, pinning Today tabs as
        // `new_folder_with_items` does. An error changes nothing.
        fn move_items_to_folder(
            workspace: &mut Workspace,
            folder_id: u64,
            item_ids: &[u64],
            page_urls: Vec<String>,
        ) -> MutationResult;
        // Groups Today tabs in `space_id` sharing a topic or site (2+ per
        // group) into top-level folders, reusing matching folder names.
        fn tidy_today_tabs(
            workspace: &mut Workspace,
            space_id: u64,
            item_ids: &[u64],
            page_urls: Vec<String>,
        ) -> TidyTodayResult;
        fn move_items_to_placement(
            workspace: &mut Workspace,
            kind: PlacementKind,
            owner_id: u64,
            index: usize,
            item_ids: &[u64],
            page_urls: Vec<String>,
        ) -> MutationResult;
        fn move_items_to_folder_at(
            workspace: &mut Workspace,
            folder_id: u64,
            index: usize,
            item_ids: &[u64],
            page_urls: Vec<String>,
        ) -> MutationResult;
        // Moves Today tabs and Pins into `space_id` of the same Profile in one
        // step. An error changes nothing.
        fn move_items_to_space(
            workspace: &mut Workspace,
            space_id: u64,
            item_ids: &[u64],
        ) -> MutationResult;
        // Shows two Today tabs of one Space side by side. `id` is 1 when the
        // split changed, else 0.
        fn create_split(workspace: &mut Workspace, left: u64, right: u64) -> MutationResult;
        // Ends the split holding the item, keeping both tabs. `id` is the
        // other pane, or 0 when the item was in no split.
        fn separate_split(workspace: &mut Workspace, item_id: u64) -> MutationResult;
        // Undo close: puts a reopened tab back into its split with
        // `partner`, on the left when `left`. `id` is 1 when the split came
        // back, 0 when it no longer can.
        fn reopen_split(
            workspace: &mut Workspace,
            item_id: u64,
            partner: u64,
            left: bool,
        ) -> MutationResult;
        // Swaps the panes of the split holding the item. `id` is the other
        // pane, or 0 when the item was in no split.
        fn swap_split(workspace: &mut Workspace, item_id: u64) -> MutationResult;
        // Collapse Pinned Tabs, or expand them, in one window. Runtime only.
        fn set_pins_collapsed(
            workspace: &mut Workspace,
            window_id: u64,
            collapsed: bool,
        ) -> MutationResult;
        fn sidebar_snapshot(workspace: &Workspace, window_id: u64) -> SidebarResult;
        fn export_snapshot(workspace: &Workspace) -> StateSnapshot;
        fn restore_snapshot(workspace: &mut Workspace, snapshot: StateSnapshot) -> MutationResult;

        // Browser control (MA-011). The host serves the control endpoint on
        // a thread of its own; a background thread takes each request with
        // next_control_request and the UI thread answers it.
        type ControlReply;
        // UI thread: allows one start and returns its epoch, or 0 while a
        // host is already serving. A later stop or enable makes that epoch
        // stale.
        fn enable_control_host() -> u64;
        // Background thread: binds the endpoint in $MYARC_CONTROL_DIR or the
        // default directory and starts serving. Each client's hello waits
        // for decide_control_hello before its requests come. Empty on success
        // or when `epoch` is stale, else the reason it could not start.
        fn start_control_host(epoch: u64) -> String;
        // Background thread: blocks until a request or a hello arrives. The
        // reply holds neither once the host stopped or `epoch` is stale.
        fn next_control_request(epoch: u64) -> Box<ControlReply>;
        fn has_control_request(reply: &ControlReply) -> bool;
        // False when the client already got timeout or cancelled, or its
        // hello was refused; drop it.
        fn control_request_live(reply: &ControlReply) -> bool;
        // True when `reply` holds a hello rather than a request.
        fn is_control_hello(reply: &ControlReply) -> bool;
        // The hello's client name and version, untrusted and at most 64
        // bytes each. Show them through control_client_label.
        fn control_hello_name(reply: &ControlReply) -> String;
        fn control_hello_version(reply: &ControlReply) -> String;
        // UI thread: welcomes the hello's client, or refuses it with
        // "denied: the user declined".
        fn decide_control_hello(reply: &mut ControlReply, allow: bool);
        // Milliseconds a hello waits for decide_control_hello before the
        // client gets "denied: waiting for approval timed out".
        fn control_approval_timeout_ms() -> u64;
        // Untrusted client text as the browser may show it: invisible and
        // control characters dropped, at most 40 characters.
        fn control_client_label(text: &str) -> String;
        // The approved client connected now or within the last 30 seconds,
        // the latest one if several; empty when none or no host serves.
        fn active_control_client() -> String;
        // Disconnects the client called `name`, answering its waiting
        // request with cancelled.
        fn revoke_control_client(name: &str);
        // UI thread: runs the request against `workspace` as seen from
        // `window_id`, in the Profile whose directory is `profile`, such as
        // "Default" or "Profile 1". A Space command is answered at once and leaves `reply`
        // empty, unless it changed the workspace: then the answer waits for
        // send_control_answer, which the caller runs once the change is saved,
        // so a client never hears of a change a crash can lose. A tab command that passed its checks keeps the request in
        // `reply` and names the action; the caller runs it and answers with
        // answer_tab_request, now or later.
        fn answer_control_request(
            reply: &mut ControlReply,
            workspace: &mut Workspace,
            window_id: u64,
            profile: &str,
            shared: &[SharedTabRecord],
        ) -> ControlPlan;
        // Sends the answer answer_control_request kept, if any.
        fn send_control_answer(reply: &mut ControlReply);
        // Answers a tab command kept by answer_control_request. `tabs` holds
        // the tab afterwards, or each live tab for List.
        fn answer_tab_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            tabs: Vec<TabStateRecord>,
        );
        // Milliseconds to wait for a navigation to commit.
        fn control_navigation_wait_ms() -> u64;
        // Answers page.snapshot. With Done, formats the accessibility tree
        // `nodes` under `root` for `tab`, whose main document the browser
        // numbered `document`, and keeps its references for later commands.
        // `source_truncated` says Chromium stopped at the node limit.
        fn answer_snapshot_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            tab: TabStateRecord,
            document: u64,
            root: i32,
            focus: i32,
            source_truncated: bool,
            nodes: Vec<AxNodeRecord>,
        );
        // Answers page.screenshot with an encoded PNG or JPEG payload.
        fn answer_screenshot_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            shot: ScreenshotRecord,
        );
        // Answers page.eval with a JSON-serialized return value or error.
        fn answer_eval_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            result: EvalRecord,
        );
        // Answers page.console with captured console entries. Returns whether
        // the answer fit a frame and the client still waited for it; only then
        // may the caller clear what it sent.
        fn answer_console_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            result: ConsoleRecord,
        ) -> bool;
        // Answers page.network with captured network request metadata. Returns
        // the same as answer_console_request.
        fn answer_network_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            result: NetworkRecord,
        ) -> bool;
        // Answers page.viewport after applying or resetting the emulated viewport.
        fn answer_viewport_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            result: ViewportRecord,
        );
        // Milliseconds to wait for page.eval before answering timeout.
        fn control_eval_timeout_ms() -> u64;
        // Maximum JSON-serialized return payload length for page.eval.
        fn control_eval_max_result_bytes() -> usize;
        // Answers page.text with the tree page.snapshot formats, as the text
        // the request's offset and limit window, of the page or of one node.
        fn answer_text_request(
            reply: &mut ControlReply,
            status: TabStatus,
            reason: &str,
            tab: TabStateRecord,
            document: u64,
            root: i32,
            source_truncated: bool,
            nodes: Vec<AxNodeRecord>,
        );
        // Milliseconds to wait for a snapshot before answering timeout.
        fn control_snapshot_timeout_ms() -> u64;
        // Checks an Act request against the latest snapshot of `document`,
        // the tab's main document now, and takes its references. When `ok`
        // is false the request is answered already.
        fn begin_page_action(reply: &mut ControlReply, document: u64) -> ActionStart;
        // The next action of a page.batch, prepared against the same
        // snapshot. Answers the request itself when it can't begin.
        fn begin_batch_action(reply: &mut ControlReply, document: u64) -> ActionStart;
        // page.select: the value of the option the request names among the
        // select's `options`. When `ok` is false the request is answered.
        fn choose_select_option(
            reply: &mut ControlReply,
            options: Vec<SelectOptionRecord>,
        ) -> ChoiceResult;
        // Answers an Act request begun with begin_page_action. With Done,
        // formats the snapshot taken after the action like
        // answer_snapshot_request does.
        fn answer_action_request(
            reply: &mut ControlReply,
            status: ActionStatus,
            reason: &str,
            tab: TabStateRecord,
            navigated: bool,
            settled: bool,
            document: u64,
            root: i32,
            focus: i32,
            source_truncated: bool,
            nodes: Vec<AxNodeRecord>,
        );
        // Answers a quiet interaction command begun with begin_page_action,
        // or the end of a quiet page.batch: the tab and whether it
        // navigated, with no snapshot.
        fn answer_quiet_action(
            reply: &mut ControlReply,
            status: ActionStatus,
            reason: &str,
            tab: TabStateRecord,
            navigated: bool,
        );
        fn control_action_limits() -> ActionLimits;
        // Most accessibility nodes to ask each frame for.
        fn control_snapshot_max_nodes() -> usize;
        // Answers denied without running the request, or refuses a hello
        // with denied and `reason`.
        fn refuse_control_request(reply: &mut ControlReply, reason: &str);
        // Answers a command that needs the page while the blocking dialog in
        // `tab` holds it, naming the dialog.
        fn refuse_for_dialog(reply: &mut ControlReply, tab: TabStateRecord);
        // UI thread: stops serving and removes the endpoint before returning.
        fn stop_control_host();
        // Background thread: makes the control directory if needed and
        // returns the path of the empty file a client leaves there when it
        // finds no endpoint. Empty when the directory isn't private.
        fn control_hint_path() -> String;
        // Background thread: removes that file. False when there was none.
        fn take_control_hint() -> bool;

        // The href of the best non-SVG `<link rel="icon">` in the head of
        // untrusted `html`, unresolved, or empty. Reads at most
        // `site_icon_scan_bytes()` bytes.
        fn declared_site_icon(html: &[u8]) -> String;
        fn site_icon_scan_bytes() -> usize;
        // Row label for a saved URL whose page has no title yet: host plus
        // path, without scheme, `www.` or trailing slash.
        fn url_label(url: &str) -> String;
        fn clean_url_for_copy(url: &str) -> String;
        fn parse_title_badge(title: &str) -> TitleBadgeResult;
        // Whether a canonical URL host is a local development server:
        // localhost, *.localhost, *.local, 127.0.0.0/8, [::1] or 0.0.0.0.
        fn is_local_dev_host(host: &str) -> bool;
        // Where a link from a `source` item's page on site `from_site` to
        // `to_site` opens. Sites are registrable domains (or the host when
        // there is none); empty means unknown and never Peeks. `new_tab` is
        // an explicit Cmd-click.
        fn route_peek_navigation(
            source: PlacementKind,
            from_scheme: &str,
            from_site: &str,
            to_scheme: &str,
            to_site: &str,
            new_tab: bool,
            peek_enabled: bool,
        ) -> PeekRoute;
        fn peek_action(trigger: PeekTrigger) -> PeekActionKind;
        // How far a sidebar drag at `pointer_y` scrolls rows shown from 0 to
        // `height` per tick: negative up, 0 in the middle.
        fn drag_autoscroll_step(pointer_y: i32, height: i32) -> i32;
        // What the blocker switch shows for a host at blocker `level`.
        fn blocker_switch_state(level: i32) -> BlockerSwitchState;
        // The blocker level to set when the switch goes `on`, given the
        // Profile's default level.
        fn blocker_switch_level(on: bool, default_level: i32) -> i32;
        // Expand Current Split: the first pane's share after expanding pane
        // `focused` (0 or 1) of a split at `ratio`.
        fn expand_split_ratio(ratio: f64, focused: usize) -> f64;
        // The actions the command bar offers for `query`, closest first.
        // A leading "/" lists every action that applies.
        fn command_bar_offers(
            query: &str,
            context: &CommandBarContext,
            spaces: &[CommandBarSpace],
        ) -> Vec<CommandOffer>;
        // The nine stock Site Search shortcuts.
        fn site_search_defaults() -> Vec<SiteSearchEntryRecord>;
        // Validates a Site Search entry. Empty string means valid.
        fn site_search_validate(name: &str, shortcut: &str, url_template: &str) -> String;
        // Returns the index in `entries` matching `query` before Tab, ranked
        // by `history_hosts` (most relevant first), or -1 if none matches.
        fn site_search_match(
            query: &str,
            entries: &[SiteSearchEntryRecord],
            history_hosts: &[String],
        ) -> i64;
        // Expands `%s` in `url_template` with percent-encoded `query`, or
        // returns an empty string on invalid input.
        fn site_search_build_url(url_template: &str, query: &str) -> String;
        // True when `input` is an explicit http://, https://, or chrome:// URL.
        fn is_explicit_navigation_url(input: &str) -> bool;
        // Where a link another app opened goes. `url` is the canonical spec
        // and `open_little_arcs` what each Little Arc shows, most recently
        // used first.
        fn route_link_from_other_app(
            little_arc_enabled: bool,
            scheme: &str,
            url: &str,
            open_little_arcs: Vec<String>,
        ) -> LittleArcRoute;
        // The index in `windows`, most recently used first, of the main
        // window "Open in" moves a Little Arc page to, or -1 for none.
        fn little_arc_move_target(windows: &[LittleArcMainWindow]) -> i64;
        // Whether an idle Little Arc window should be auto-archived now.
        fn should_archive_little_arc(
            last_active_secs: u64,
            now_secs: u64,
            archive_after_secs: u64,
            is_focused: bool,
            is_audible: bool,
        ) -> bool;
        // Evaluates Air Traffic Control rules for an external link and
        // validates any Space target against `valid_spaces`.
        fn evaluate_air_traffic_control(
            scheme: &str,
            url: &str,
            rules: &[AtcRule],
            default_target: &AtcTarget,
            valid_spaces: &[AtcValidSpace],
        ) -> AtcTarget;
        // The welcome once a Profile's workspace loaded. `record` is the
        // saved pref, read only when `has_record`; `first_run` means the load
        // found no workspace file and no backup.
        fn onboarding_on_load(
            has_record: bool,
            record: &str,
            first_run: bool,
        ) -> OnboardingTransition;
        // The welcome after `event`, from the saved `record`.
        fn onboarding_event(record: &str, event: &OnboardingEvent) -> OnboardingTransition;
        // The saved `record` decoded. An unreadable one reads as complete.
        fn onboarding_decode(record: &str) -> OnboardingTour;
        // The quick start rule for a transition from record `before` to
        // record `after`, with the workspace's `pending` flag.
        fn onboarding_quick_start(before: &str, after: &str, pending: bool)
        -> OnboardingQuickStart;

        type ArcExport;
        // Largest export accepted, in bytes.
        fn arc_export_max_bytes() -> usize;
        fn arc_import_list_limit() -> usize;
        // Parses untrusted bytes. Never fails; a file it can't read carries an
        // error that previews report.
        fn parse_arc_export(bytes: &[u8]) -> Box<ArcExport>;
        // Dia uses the same canonical URLs, report and idempotent workspace map.
        fn dia_bookmarks_max_bytes() -> usize;
        fn dia_local_state_max_bytes() -> usize;
        fn dia_profile_directory(local_state: &[u8]) -> String;
        fn dia_profiles(local_state: &[u8]) -> Vec<DiaProfileEntry>;
        fn new_dia_export() -> Box<ArcExport>;
        fn add_dia_profile_bookmarks(
            dia: &mut ArcExport,
            directory: &str,
            name: &str,
            bytes: &[u8],
            has_file: bool,
        ) -> bool;
        fn parse_dia_live_profiles(bytes: &[u8]) -> Box<ArcExport>;
        fn merge_dia_profile_bookmarks(
            dia: &mut ArcExport,
            profile_name: &str,
            bytes: &[u8],
        ) -> bool;
        fn parse_dia_bookmarks(bytes: &[u8]) -> Box<ArcExport>;
        // Every bookmarks source under `home` for the picker's browsers, Arc
        // and Dia included, in picker order. Only probes the file system; may
        // block.
        fn browser_import_sources(home: &str) -> Vec<BrowserImportSource>;
        // `kind`'s data directories under `home` on this platform that exist
        // as real directories, such as Dia's `User Data`. May block.
        fn browser_import_data_dirs(home: &str, kind: BrowserImportKind) -> Vec<String>;
        // Largest bookmarks file accepted for `kind`, in bytes.
        fn browser_import_max_bytes(kind: BrowserImportKind) -> usize;
        // An empty export that Chrome, Safari, Firefox, Brave, Zen or HTML
        // bookmarks fill, all into the Profile running the import.
        fn new_browser_export() -> Box<ArcExport>;
        // Parses one source's untrusted bytes into the export's Space
        // `space`. False, with the export's error set, when they don't parse.
        fn add_browser_bookmarks(
            arc: &mut ArcExport,
            kind: BrowserImportKind,
            space: &str,
            bytes: &[u8],
        ) -> bool;
        fn arc_export_summary(arc: &ArcExport) -> ArcExportSummary;
        fn preview_dia_import(workspace: &Workspace, dia: &ArcExport) -> ArcImportPreview;
        fn apply_dia_import(workspace: &mut Workspace, dia: &mut ArcExport) -> ArcImportPreview;
        // Largest sidebar file accepted, in bytes.
        fn arc_sidebar_max_bytes() -> usize;
        // Largest Arc `Local State` file read for profile names, in bytes.
        fn arc_local_state_max_bytes() -> usize;
        // The same for Arc's sidebar file, StorableSidebar.json. `local_state`
        // is Arc's `User Data/Local State`, or empty; it names the Arc
        // profiles, and anything unreadable in it is ignored.
        fn parse_arc_sidebar(bytes: &[u8], local_state: &[u8]) -> Box<ArcExport>;
        // Every entry's URL as written, for the browser to canonicalize.
        fn arc_export_urls(arc: &ArcExport) -> Vec<String>;
        // One URL per `arc_export_urls` entry, canonicalized; empty rejects it.
        fn set_arc_export_canonical_urls(arc: &mut ArcExport, urls: Vec<String>);
        // The export's Arc profiles; `part` below indexes this list.
        fn arc_export_profiles(arc: &ArcExport) -> Vec<ArcImportProfile>;
        // What `apply_arc_import` would do now, without changing anything.
        fn preview_arc_import(
            workspace: &Workspace,
            arc: &ArcExport,
            part: usize,
        ) -> ArcImportPreview;
        // Adds the part's Spaces and Pins that are missing, all or nothing.
        // `new_profile` marks a Profile made for this import, whose empty
        // default Space gives way to the first imported one.
        fn apply_arc_import(
            workspace: &mut Workspace,
            arc: &mut ArcExport,
            part: usize,
            new_profile: bool,
        ) -> ArcImportPreview;
        // Everything the applied parts left out or changed.
        fn arc_import_report(arc: &ArcExport) -> ArcImportReport;
        // Export Pins and Favorites…: collects each Profile's workspace, in
        // display order, then writes them all as a Netscape bookmarks file
        // (import::bookmarks_html). Building it touches no live workspace, so
        // it runs on any sequence.
        type BookmarksExport;
        fn new_bookmarks_export() -> Box<BookmarksExport>;
        // Adds Profile `name`; false when `snapshot` doesn't restore, and then
        // the Profile is left out.
        fn add_bookmarks_profile(
            bookmarks: &mut BookmarksExport,
            name: &str,
            snapshot: StateSnapshot,
        ) -> bool;
        fn bookmarks_export_html(bookmarks: &BookmarksExport) -> String;
        // The save panel's default file name.
        fn bookmarks_html_file_name() -> String;
        // Export Space…: writes a single Space's Pins and folders as Netscape
        // bookmarks HTML, or portable JSON when `as_json` is true. Empty string
        // if `snapshot` fails to restore or `space_id` does not exist.
        fn export_space_bookmarks(snapshot: StateSnapshot, space_id: u64, as_json: bool) -> String;
        // Safe default file name for exporting one Space as HTML.
        fn space_export_file_name(space_name: &str) -> String;

        // Export Data…: collects each Profile's workspace, Boosts, and feeds
        // JSON, then writes them as one versioned backup file.
        type BackupExport;
        fn new_backup_export() -> Box<BackupExport>;
        fn add_backup_profile(
            backup: &mut BackupExport,
            name: &str,
            workspace_json: &str,
            boosts_json: &str,
            feeds_json: &str,
        ) -> bool;
        fn backup_export_json(backup: &BackupExport, exported_at_unix_secs: u64) -> String;
        fn backup_export_file_name() -> String;

        // Arc's Ctrl+Tab over one window's most recently shown items (BC-008)
        // and MRU selection when a tab closes.
        type RecentTabs;
        fn new_recent_tabs() -> Box<RecentTabs>;
        // The window showed `item`. Ends a cycle in progress.
        fn touch_recent_tab(recent: &mut RecentTabs, item: u64);
        // Forgets `item` when its page closes in this window.
        fn remove_recent_tab(recent: &mut RecentTabs, item: u64);
        // The newest id in `recent` that also appears in `candidates`, or 0.
        fn latest_recent_tab(recent: &RecentTabs, candidates: &[u64]) -> u64;
        // Steps `step` places through the five most recent of `shown`, newest
        // first, and returns the target, or 0 when there is none. Ids missing
        // from `shown` stay in the list for when their Space is shown again.
        fn cycle_recent_tab(recent: &mut RecentTabs, shown: &[u64], step: i32) -> u64;
        // Up to five most recent ids in `shown`, newest first, for the visual
        // Ctrl+Tab switcher overlay.
        fn recent_tabs_in(recent: &RecentTabs, shown: &[u64]) -> Vec<u64>;
        // Cancels a cycle in progress without mutating the MRU order.
        fn reset_recent_tab_cycle(recent: &mut RecentTabs);

        // The sidebar rows selected with Cmd-click and Shift-click in one
        // window, kept by the sidebar between calls. `order` is the rows
        // shown, top to bottom; `active` the row on screen, or 0; `anchor`
        // the row a range starts from, or 0. See workspace::selection.
        // Cmd-click toggles `clicked`; Shift-click (`range`) selects from the
        // anchor to it.
        fn click_row_selection(
            order: &[u64],
            selected: &[u64],
            anchor: u64,
            active: u64,
            clicked: u64,
            range: bool,
        ) -> RowSelection;
        // Drops rows missing from `order`, after the rows rebuilt.
        fn retain_row_selection(order: &[u64], selected: &[u64], anchor: u64) -> RowSelection;
        // The rows a command from `row`'s menu applies to.
        fn row_selection_menu_targets(selected: &[u64], row: u64) -> Vec<u64>;

        // The one closed Peek a window can bring back with Cmd+Shift+T
        // (BC-005). See workspace::peek::PeekReopen.
        type PeekReopen;
        fn new_peek_reopen() -> Box<PeekReopen>;
        // A Peek over `item` in `space` ended; `by_user` with the trigger the
        // user pressed, otherwise something else ended it.
        fn peek_closed(
            reopen: &mut PeekReopen,
            by_user: bool,
            trigger: PeekTrigger,
            space: u64,
            item: u64,
        );
        // A tab closed, or the Peek moved, after the last close.
        fn forget_closed_peek(reopen: &mut PeekReopen);
        fn can_reopen_peek(reopen: &PeekReopen) -> bool;
        // Cmd+Shift+T over `item` in `space`: true reopens the Peek, false
        // restores a tab. Uses the closed Peek up either way.
        fn take_closed_peek(reopen: &mut PeekReopen, space: u64, item: u64) -> bool;

        // Profile-scoped Boosts store (crates/boosts). Pure CSS, bounded,
        // no panics across FFI.
        type BoostStore;
        fn boosts_limits() -> BoostLimits;
        fn new_boost_store() -> Box<BoostStore>;
        fn boosts_encode_json(store: &BoostStore) -> String;
        fn boosts_restore_json(store: &mut BoostStore, bytes: &[u8]) -> BoostLoadResult;
        fn boosts_global_enabled(store: &BoostStore) -> bool;
        fn boosts_set_global_enabled(store: &mut BoostStore, enabled: bool) -> bool;
        fn boosts_list(store: &BoostStore, query: &str) -> Vec<BoostRecord>;
        fn boosts_get(store: &BoostStore, id: u64) -> Vec<BoostRecord>;
        fn boosts_matching(
            store: &BoostStore,
            page_origin: &str,
            is_subframe: bool,
        ) -> Vec<BoostRecord>;
        fn boosts_create(
            store: &mut BoostStore,
            name: &str,
            origins: Vec<String>,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_rename(
            store: &mut BoostStore,
            id: u64,
            name: &str,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_set_enabled(
            store: &mut BoostStore,
            id: u64,
            enabled: bool,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_set_scope(
            store: &mut BoostStore,
            id: u64,
            origins: Vec<String>,
            include_subdomains: bool,
            apply_to_subframes: bool,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_set_appearance(
            store: &mut BoostStore,
            id: u64,
            appearance: BoostAppearanceRecord,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_add_hidden_selector(
            store: &mut BoostStore,
            id: u64,
            selector: &str,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_remove_hidden_selector(
            store: &mut BoostStore,
            id: u64,
            selector: &str,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_clear_hidden_selectors(
            store: &mut BoostStore,
            id: u64,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_set_custom_css(
            store: &mut BoostStore,
            id: u64,
            custom_css: &str,
            now_secs: u64,
        ) -> MutationResult;
        fn boosts_reset(store: &mut BoostStore, id: u64, now_secs: u64) -> MutationResult;
        fn boosts_undo(store: &mut BoostStore, id: u64, now_secs: u64) -> MutationResult;
        fn boosts_delete(store: &mut BoostStore, id: u64) -> MutationResult;
        fn boosts_compile_for_origin(
            store: &BoostStore,
            page_origin: &str,
            is_subframe: bool,
        ) -> String;
        fn boosts_compile_preview(
            appearance: BoostAppearanceRecord,
            hidden_selectors: Vec<String>,
            custom_css: &str,
        ) -> String;
        fn boosts_inspect_css(css: &str) -> Vec<BoostCssFinding>;
        fn boosts_normalize_origin(raw: &str) -> String;

        type FeedStore;
        fn feed_max_bytes() -> usize;
        // Most bytes of a feed title, such as one a page declares.
        fn feed_max_title_bytes() -> usize;
        fn render_feed_viewer(
            content_type: &str,
            url: &str,
            body: &[u8],
            show_subscribe: bool,
            is_subscribed: bool,
            read_ids: &Vec<String>,
            unread_only: bool,
            command_token: &str,
            refuse_cookie_banners: bool,
        ) -> FeedRenderResult;
        fn feed_store_new() -> Box<FeedStore>;
        fn feed_store_load_json(store: &mut FeedStore, bytes: &[u8]) -> bool;
        fn feed_store_save_json(store: &FeedStore) -> String;
        fn feed_store_is_subscribed(store: &FeedStore, feed_url: &str) -> bool;
        fn feed_store_subscribe(
            store: &mut FeedStore,
            feed_url: &str,
            title: &str,
            site_url: &str,
            space_id: u64,
            now_secs: u64,
        ) -> MutationResult;
        fn feed_store_unsubscribe_url(store: &mut FeedStore, feed_url: &str) -> bool;
        fn feed_store_unread_count(store: &FeedStore, feed_url: &str) -> u32;
        fn feed_store_feed_urls(store: &FeedStore) -> Vec<String>;
        fn feed_store_record_fetch(
            store: &mut FeedStore,
            feed_url: &str,
            body: &[u8],
            now_secs: u64,
        ) -> FeedFetchRecord;
        fn feed_store_mark_item_read(store: &mut FeedStore, feed_url: &str, item_id: &str) -> bool;
        fn feed_store_mark_item_unread(
            store: &mut FeedStore,
            feed_url: &str,
            item_id: &str,
        ) -> bool;
        fn feed_store_mark_all_read_url(store: &mut FeedStore, feed_url: &str) -> bool;
        // The subscription's own spelling of `feed_url`, or empty without one.
        fn feed_store_subscription_url(store: &FeedStore, feed_url: &str) -> String;
        fn feed_store_is_expanded(store: &FeedStore, feed_url: &str) -> bool;
        fn feed_store_set_expanded(store: &mut FeedStore, feed_url: &str, expanded: bool) -> bool;
        fn feed_store_is_item_read(store: &FeedStore, feed_url: &str, item_id: &str) -> bool;
        // The latest posts of a fetched `body`, for the feed's Live Folder.
        fn feed_store_live_entries(
            store: &FeedStore,
            feed_url: &str,
            body: &[u8],
        ) -> Vec<FeedLiveEntry>;
        fn feed_store_set_unread_only(
            store: &mut FeedStore,
            feed_url: &str,
            unread_only: bool,
        ) -> bool;
    }
}

pub fn arc_export_max_bytes() -> usize {
    import::arc_markdown::MAX_INPUT_BYTES
}

const ARC_IMPORT_LIST_LIMIT: usize = 50;

pub fn arc_import_list_limit() -> usize {
    ARC_IMPORT_LIST_LIMIT
}

pub fn parse_arc_export(bytes: &[u8]) -> Box<ArcExport> {
    let (report, error) = match import::arc_markdown::parse(bytes) {
        Ok(report) => (report, String::new()),
        Err(error) => (Default::default(), error.to_string()),
    };
    Box::new(ArcExport {
        parts: vec![ArcPart::main(report)],
        error,
        sidebar: false,
        dia: false,
    })
}

pub fn arc_sidebar_max_bytes() -> usize {
    import::arc_sidebar::MAX_INPUT_BYTES
}

pub fn arc_local_state_max_bytes() -> usize {
    import::arc_sidebar::MAX_LOCAL_STATE_BYTES
}

pub fn parse_arc_sidebar(bytes: &[u8], local_state: &[u8]) -> Box<ArcExport> {
    let (parts, error) = match import::arc_sidebar::parse_profiles(bytes) {
        Ok(mut profiles) => {
            let names = import::arc_sidebar::profile_names(local_state);
            import::arc_sidebar::name_profiles(&mut profiles, &names);
            (
                profiles.into_iter().map(ArcPart::new).collect(),
                String::new(),
            )
        }
        Err(error) => (vec![ArcPart::main(Default::default())], error.to_string()),
    };
    Box::new(ArcExport {
        parts,
        error,
        sidebar: true,
        dia: false,
    })
}

pub fn dia_bookmarks_max_bytes() -> usize {
    import::dia::MAX_INPUT_BYTES
}

pub fn dia_local_state_max_bytes() -> usize {
    import::dia::MAX_LOCAL_STATE_BYTES
}

pub fn dia_profile_directory(local_state: &[u8]) -> String {
    let directory = import::dia::last_used(local_state)
        .unwrap_or_else(|| import::dia::DEFAULT_PROFILE.to_owned());
    // A profile is one directory, never a path supplied by Local State.
    if !import::dia::is_safe_directory(&directory) {
        return String::new();
    }
    directory
}

pub fn dia_profiles(local_state: &[u8]) -> Vec<ffi::DiaProfileEntry> {
    let names = import::dia::profile_names(local_state);
    let dirs = import::dia::profile_directories(local_state);
    if dirs.is_empty() {
        return vec![ffi::DiaProfileEntry {
            directory: import::dia::DEFAULT_PROFILE.to_owned(),
            name: String::new(),
        }];
    }
    dirs.into_iter()
        .map(|directory| {
            let name = names.get(&directory).cloned().unwrap_or_default();
            ffi::DiaProfileEntry { directory, name }
        })
        .collect()
}

pub fn new_dia_export() -> Box<ArcExport> {
    Box::new(ArcExport {
        parts: Vec::new(),
        error: String::new(),
        sidebar: false,
        dia: true,
    })
}

pub fn parse_dia_live_profiles(bytes: &[u8]) -> Box<ArcExport> {
    let (parts, error) = match import::dia::parse_live_profiles(bytes) {
        Ok(profiles) if !profiles.is_empty() => (
            profiles.into_iter().map(ArcPart::new).collect(),
            String::new(),
        ),
        Ok(_) => (
            vec![ArcPart::main(Default::default())],
            "Dia reported no profiles.".to_owned(),
        ),
        Err(error) => (vec![ArcPart::main(Default::default())], error.to_string()),
    };
    Box::new(ArcExport {
        parts,
        error,
        sidebar: false,
        dia: true,
    })
}

pub fn merge_dia_profile_bookmarks(
    export: &mut ArcExport,
    profile_name: &str,
    bytes: &[u8],
) -> bool {
    if !export.dia || profile_name.trim().is_empty() {
        return false;
    }
    let needle = profile_name.trim();
    let Some(part) = export.parts.iter_mut().find(|part| {
        part.arc
            .name
            .as_deref()
            .is_some_and(|name| name.eq_ignore_ascii_case(needle))
    }) else {
        return false;
    };
    let Ok(mut report) = import::dia::parse_bookmarks(bytes, Some("Dia Bookmarks")) else {
        return false;
    };
    part.arc.report.spaces.append(&mut report.spaces);
    part.arc
        .report
        .unrecognized
        .append(&mut report.unrecognized);
    for (kind, count) in report.omitted {
        *part.arc.report.omitted.entry(kind).or_default() += count;
    }
    true
}

pub fn add_dia_profile_bookmarks(
    export: &mut ArcExport,
    directory: &str,
    name: &str,
    bytes: &[u8],
    has_file: bool,
) -> bool {
    if !export.dia {
        return false;
    }
    let profile = if export.parts.is_empty() {
        import::arc_sidebar::ArcProfile::Main
    } else {
        import::arc_sidebar::ArcProfile::Custom(directory.to_owned())
    };
    let profile_name = (!name.trim().is_empty()).then(|| name.trim().to_owned());
    let (report, ok) = if !has_file {
        (Default::default(), true)
    } else {
        match import::dia::parse_bookmarks(bytes, Some("Dia Bookmarks")) {
            Ok(report) => (report, true),
            Err(error) => {
                if export.error.is_empty() {
                    export.error = error.to_string();
                }
                (Default::default(), false)
            }
        }
    };
    export
        .parts
        .push(ArcPart::new(import::arc_sidebar::ProfileReport {
            profile,
            name: profile_name,
            report,
        }));
    ok
}

pub fn parse_dia_bookmarks(bytes: &[u8]) -> Box<ArcExport> {
    let (report, error) = match import::dia::parse_bookmarks(bytes, Some("Dia Bookmarks")) {
        Ok(report) => (report, String::new()),
        Err(error) => (Default::default(), error.to_string()),
    };
    Box::new(ArcExport {
        parts: vec![ArcPart::main(report)],
        error,
        sidebar: false,
        dia: true,
    })
}

// Most entries read from one Firefox or Zen `bookmarkbackups` directory.
const MAX_BACKUP_ENTRIES: usize = 4096;

fn is_real_file(path: &std::path::Path) -> bool {
    std::fs::symlink_metadata(path).is_ok_and(|metadata| metadata.file_type().is_file())
}

fn import_browser_kind(kind: ffi::BrowserImportKind) -> Option<import::browsers::BrowserKind> {
    use import::browsers::BrowserKind;
    Some(match kind {
        ffi::BrowserImportKind::Arc => BrowserKind::Arc,
        ffi::BrowserImportKind::Chrome => BrowserKind::Chrome,
        ffi::BrowserImportKind::Safari => BrowserKind::Safari,
        ffi::BrowserImportKind::Firefox => BrowserKind::Firefox,
        ffi::BrowserImportKind::Brave => BrowserKind::Brave,
        ffi::BrowserImportKind::Zen => BrowserKind::Zen,
        ffi::BrowserImportKind::Dia => BrowserKind::Dia,
        ffi::BrowserImportKind::HtmlBookmarks => BrowserKind::HtmlBookmarks,
        _ => return None,
    })
}

fn browser_import_name(kind: ffi::BrowserImportKind) -> &'static str {
    match kind {
        ffi::BrowserImportKind::Arc => "Arc",
        ffi::BrowserImportKind::Chrome => "Google Chrome",
        ffi::BrowserImportKind::Safari => "Safari",
        ffi::BrowserImportKind::Firefox => "Firefox",
        ffi::BrowserImportKind::Brave => "Brave",
        ffi::BrowserImportKind::Zen => "Zen Browser",
        ffi::BrowserImportKind::Dia => "Dia",
        _ => "HTML Bookmarks",
    }
}

// The Space a source imports into: the browser's short name, plus the
// profile's when the browser has several.
fn browser_import_space(kind: ffi::BrowserImportKind, profile: Option<&str>) -> String {
    let short = match kind {
        ffi::BrowserImportKind::Chrome => "Chrome",
        ffi::BrowserImportKind::Zen => "Zen",
        _ => browser_import_name(kind),
    };
    match profile {
        Some(profile) if !profile.is_empty() => format!("{short} {profile}"),
        _ => short.to_owned(),
    }
}

// The newest Firefox or Zen bookmarks backup in `profile`; their names start
// with the date, so the greatest name is the newest.
fn newest_bookmark_backup(profile: &std::path::Path) -> Option<std::path::PathBuf> {
    let directory = profile.join("bookmarkbackups");
    if !std::fs::symlink_metadata(&directory).is_ok_and(|m| m.file_type().is_dir()) {
        return None;
    }
    std::fs::read_dir(&directory)
        .ok()?
        .take(MAX_BACKUP_ENTRIES)
        .filter_map(Result::ok)
        .filter_map(|entry| entry.file_name().into_string().ok())
        .filter(|name| name.ends_with(".jsonlz4") || name.ends_with(".json"))
        .filter(|name| is_real_file(&directory.join(name)))
        .max()
        .map(|name| directory.join(name))
}

pub fn browser_import_sources(home: &str) -> Vec<ffi::BrowserImportSource> {
    use import::browsers::{HintTarget, Platform};
    let base = std::path::Path::new(home);
    let mut sources = Vec::new();
    if home.is_empty() {
        return sources;
    }
    for kind in [
        ffi::BrowserImportKind::Arc,
        ffi::BrowserImportKind::Chrome,
        ffi::BrowserImportKind::Safari,
        ffi::BrowserImportKind::Firefox,
        ffi::BrowserImportKind::Brave,
        ffi::BrowserImportKind::Zen,
        ffi::BrowserImportKind::Dia,
    ] {
        let Some(browser) = import_browser_kind(kind) else {
            continue;
        };
        let found: Vec<_> = browser
            .profile_hints(base, Platform::current())
            .into_iter()
            .filter_map(|hint| {
                let path = hint.path(base);
                let file = match (hint.target, kind) {
                    (HintTarget::BookmarksFile, _) => Some(path),
                    (_, ffi::BrowserImportKind::Firefox | ffi::BrowserImportKind::Zen) => {
                        newest_bookmark_backup(&path)
                    }
                    _ => Some(path.join("Bookmarks")),
                }?;
                if !is_real_file(&file) {
                    return None;
                }
                // Firefox names a profile by its directory, "x1y2.default".
                let label = hint.label.unwrap_or_default();
                let label = match kind {
                    ffi::BrowserImportKind::Firefox | ffi::BrowserImportKind::Zen => label
                        .split_once('.')
                        .map(|(_, name)| name.to_owned())
                        .unwrap_or(label),
                    _ => label,
                };
                Some((label, file.to_string_lossy().into_owned()))
            })
            .collect();
        let several = found.len() > 1;
        for (profile, path) in found {
            sources.push(ffi::BrowserImportSource {
                kind,
                name: browser_import_name(kind).to_owned(),
                space: browser_import_space(kind, several.then_some(profile.as_str())),
                profile,
                path,
            });
        }
    }
    sources
}

pub fn browser_import_data_dirs(home: &str, kind: ffi::BrowserImportKind) -> Vec<String> {
    let Some(browser) = import_browser_kind(kind) else {
        return Vec::new();
    };
    if home.is_empty() {
        return Vec::new();
    }
    let base = std::path::Path::new(home);
    browser
        .data_directories(import::browsers::Platform::current())
        .iter()
        .map(|directory| base.join(directory))
        .filter(|path| std::fs::symlink_metadata(path).is_ok_and(|m| m.file_type().is_dir()))
        .map(|path| path.to_string_lossy().into_owned())
        .collect()
}

pub fn browser_import_max_bytes(kind: ffi::BrowserImportKind) -> usize {
    match kind {
        ffi::BrowserImportKind::Arc => import::arc_sidebar::MAX_INPUT_BYTES,
        ffi::BrowserImportKind::Chrome
        | ffi::BrowserImportKind::Brave
        | ffi::BrowserImportKind::Dia => import::dia::MAX_INPUT_BYTES,
        ffi::BrowserImportKind::Safari => import::safari::MAX_INPUT_BYTES,
        ffi::BrowserImportKind::Firefox | ffi::BrowserImportKind::Zen => {
            import::firefox::MAX_INPUT_BYTES
        }
        _ => import::netscape_bookmarks::MAX_INPUT_BYTES,
    }
}

pub fn new_browser_export() -> Box<ArcExport> {
    Box::new(ArcExport {
        parts: Vec::new(),
        error: String::new(),
        sidebar: false,
        dia: false,
    })
}

pub fn add_browser_bookmarks(
    export: &mut ArcExport,
    kind: ffi::BrowserImportKind,
    space: &str,
    bytes: &[u8],
) -> bool {
    let parsed = match import_browser_kind(kind) {
        Some(import::browsers::BrowserKind::Arc) | None => {
            Err("Arc imports through its own sidebar file.".to_owned())
        }
        Some(browser) => {
            let space = (!space.trim().is_empty()).then_some(space);
            browser
                .parse_bookmarks(bytes, space)
                .map_err(|error| error.to_string())
        }
    };
    let mut report = match parsed {
        Ok(report) => report,
        Err(error) => {
            if export.error.is_empty() {
                export.error = error;
            }
            return false;
        }
    };
    // Every source goes into the Profile running the import: one part.
    let Some(part) = export.parts.first_mut() else {
        export.parts.push(ArcPart::main(report));
        return true;
    };
    let main = &mut part.arc.report;
    main.spaces.append(&mut report.spaces);
    main.favorites.append(&mut report.favorites);
    main.unrecognized.append(&mut report.unrecognized);
    for (kind, count) in report.omitted {
        *main.omitted.entry(kind).or_default() += count;
    }
    true
}

fn count_groups(groups: &[import::arc_markdown::Group], summary: &mut ffi::ArcExportSummary) {
    for group in groups {
        if group.favorites {
            summary.favorites += group.entries.len();
        } else {
            summary.folders += 1;
            summary.pins += group.entries.len();
        }
        count_groups(&group.children, summary);
    }
}

pub fn arc_export_summary(export: &ArcExport) -> ffi::ArcExportSummary {
    let mut summary = ffi::ArcExportSummary {
        profiles: export.parts.len(),
        spaces: 0,
        favorites: 0,
        pins: 0,
        folders: 0,
        error: export.error.clone(),
    };
    for part in &export.parts {
        let report = &part.arc.report;
        summary.favorites += report.favorites.len();
        summary.spaces += report.spaces.len();
        for space in &report.spaces {
            summary.pins += space.pins.len();
            count_groups(&space.groups, &mut summary);
        }
    }
    summary
}

pub fn preview_dia_import(workspace: &Workspace, export: &ArcExport) -> ffi::ArcImportPreview {
    if !export.dia {
        return arc_import_failure("This is not a Dia bookmarks file.");
    }
    preview_arc_import(workspace, export, 0)
}

pub fn apply_dia_import(
    workspace: &mut Workspace,
    export: &mut ArcExport,
) -> ffi::ArcImportPreview {
    if !export.dia {
        return arc_import_failure("This is not a Dia bookmarks file.");
    }
    apply_arc_import(workspace, export, 0, false)
}

pub fn arc_export_urls(export: &ArcExport) -> Vec<String> {
    export
        .parts
        .iter()
        .flat_map(|part| import::arc_workspace::entry_urls(&part.arc.report))
        .map(str::to_owned)
        .collect()
}

pub fn set_arc_export_canonical_urls(export: &mut ArcExport, urls: Vec<String>) {
    let mut urls = urls.into_iter().map(|url| (!url.is_empty()).then_some(url));
    // Each part takes its share in order. A short list leaves later parts
    // short too, which their preview reports as a mismatch.
    for part in &mut export.parts {
        part.canonical = urls.by_ref().take(part.arc.report.entry_count()).collect();
    }
}

pub fn arc_export_profiles(export: &ArcExport) -> Vec<ffi::ArcImportProfile> {
    let mut used_names = std::collections::HashSet::new();
    export
        .parts
        .iter()
        .map(|part| {
            let myarc_name = if export.dia {
                match &part.arc.profile {
                    import::arc_sidebar::ArcProfile::Main => String::new(),
                    import::arc_sidebar::ArcProfile::Custom(directory) => {
                        let base = part
                            .arc
                            .name
                            .clone()
                            .unwrap_or_else(|| format!("Dia {directory}"));
                        if used_names.insert(base.clone()) {
                            base
                        } else {
                            let unique = format!("{base} ({directory})");
                            used_names.insert(unique.clone());
                            unique
                        }
                    }
                }
            } else {
                part.arc.myarc_name().unwrap_or_default()
            };
            let old_name = if export.dia {
                String::new()
            } else {
                part.arc.profile.myarc_name().unwrap_or_default()
            };
            ffi::ArcImportProfile {
                arc_name: part
                    .arc
                    .arc_label()
                    .or(part.arc.name.as_deref())
                    .unwrap_or_default()
                    .to_owned(),
                old_myarc_name: if old_name == myarc_name {
                    String::new()
                } else {
                    old_name
                },
                myarc_name,
            }
        })
        .collect()
}

pub struct BookmarksExport(Vec<(String, workspace::WorkspaceSnapshot)>);

pub fn new_bookmarks_export() -> Box<BookmarksExport> {
    Box::new(BookmarksExport(Vec::new()))
}

pub fn add_bookmarks_profile(
    bookmarks: &mut BookmarksExport,
    name: &str,
    snapshot: ffi::StateSnapshot,
) -> bool {
    let mut restored = Workspace(workspace::Workspace::default());
    if !restore_snapshot(&mut restored, snapshot).ok {
        return false;
    }
    bookmarks.0.push((name.to_owned(), restored.0.snapshot()));
    true
}

pub fn bookmarks_export_html(bookmarks: &BookmarksExport) -> String {
    let profiles: Vec<(&str, &workspace::WorkspaceSnapshot)> = bookmarks
        .0
        .iter()
        .map(|(name, snapshot)| (name.as_str(), snapshot))
        .collect();
    import::bookmarks_html::write_profiles(&profiles)
}

pub fn bookmarks_html_file_name() -> String {
    import::bookmarks_html::DEFAULT_FILE_NAME.to_owned()
}

pub fn export_space_bookmarks(
    snapshot: ffi::StateSnapshot,
    space_id: u64,
    as_json: bool,
) -> String {
    let mut restored = Workspace(workspace::Workspace::default());
    if !restore_snapshot(&mut restored, snapshot).ok {
        return String::new();
    }
    let snap = restored.0.snapshot();
    if as_json {
        import::bookmarks_html::write_space_json(&snap, space_id).unwrap_or_default()
    } else {
        import::bookmarks_html::write_space(&snap, space_id).unwrap_or_default()
    }
}

pub fn space_export_file_name(space_name: &str) -> String {
    import::bookmarks_html::space_file_name(space_name, "html")
}

pub struct BackupExport(import::backup_export::BackupExport);

pub fn new_backup_export() -> Box<BackupExport> {
    Box::new(BackupExport(import::backup_export::BackupExport::new()))
}

pub fn add_backup_profile(
    backup: &mut BackupExport,
    name: &str,
    workspace_json: &str,
    boosts_json: &str,
    feeds_json: &str,
) -> bool {
    backup
        .0
        .add_profile(name, workspace_json, boosts_json, feeds_json)
}

pub fn backup_export_json(backup: &BackupExport, exported_at_unix_secs: u64) -> String {
    backup.0.encode(exported_at_unix_secs).unwrap_or_default()
}

pub fn backup_export_file_name() -> String {
    import::backup_export::DEFAULT_FILE_NAME.to_owned()
}

pub fn preview_arc_import(
    workspace: &Workspace,
    export: &ArcExport,
    part: usize,
) -> ffi::ArcImportPreview {
    let Some(chosen) = export.parts.get(part) else {
        return arc_import_failure("No such part of the export.");
    };
    arc_import_result(
        export,
        part,
        import::arc_workspace::preview(&chosen.arc.report, &chosen.canonical, &workspace.0),
    )
}

pub fn apply_arc_import(
    workspace: &mut Workspace,
    export: &mut ArcExport,
    part: usize,
    new_profile: bool,
) -> ffi::ArcImportPreview {
    let Some(chosen) = export.parts.get(part) else {
        return arc_import_failure("No such part of the export.");
    };
    let apply = if new_profile {
        import::arc_workspace::apply_to_new_profile
    } else {
        import::arc_workspace::apply
    };
    let result = apply(&chosen.arc.report, &chosen.canonical, &mut workspace.0);
    let first = result
        .as_ref()
        .ok()
        .and_then(|plan| plan.spaces.first())
        .and_then(|first| {
            first.existing.or_else(|| {
                let state = workspace.0.snapshot();
                state
                    .spaces
                    .iter()
                    .rev()
                    .find(|space| space.name == first.name && !space.agent)
                    .map(|space| space.id)
            })
        });
    let applied = result.as_ref().ok().cloned();
    let mut preview = arc_import_result(export, part, result);
    preview.first_space = first.unwrap_or(0);
    if preview.ok {
        export.parts[part].applied = applied;
    }
    preview
}

pub fn arc_import_report(export: &ArcExport) -> ffi::ArcImportReport {
    let mut counts = std::collections::BTreeMap::new();
    for part in &export.parts {
        let Some(plan) = &part.applied else { continue };
        for line in import::arc_report::lines(&part.arc.report, &part.canonical, plan) {
            *counts.entry(line.kind).or_insert(0) += line.count;
        }
    }
    ffi::ArcImportReport {
        lines: counts
            .into_iter()
            .map(|(kind, count)| import::arc_report::Line { kind, count }.text())
            .collect(),
        note: if export.dia {
            ""
        } else if export.sidebar {
            import::arc_report::NOT_FROM_SIDEBAR
        } else {
            import::arc_report::NOT_IN_EXPORT
        }
        .to_owned(),
    }
}

pub struct RecentTabs(workspace::tab_ops::RecentTabs);

pub fn new_recent_tabs() -> Box<RecentTabs> {
    Box::new(RecentTabs(workspace::tab_ops::RecentTabs::new()))
}

pub fn touch_recent_tab(recent: &mut RecentTabs, item: u64) {
    recent.0.touch(item);
}

pub fn remove_recent_tab(recent: &mut RecentTabs, item: u64) {
    recent.0.remove(item);
}

pub fn latest_recent_tab(recent: &RecentTabs, candidates: &[u64]) -> u64 {
    recent
        .0
        .latest_matching(|id| candidates.contains(&id))
        .unwrap_or(0)
}

pub fn cycle_recent_tab(recent: &mut RecentTabs, shown: &[u64], step: i32) -> u64 {
    recent
        .0
        .cycle_within(step, |id| shown.contains(&id))
        .unwrap_or(0)
}

pub fn recent_tabs_in(recent: &RecentTabs, shown: &[u64]) -> Vec<u64> {
    recent.0.recent_within(|id| shown.contains(&id))
}

pub fn reset_recent_tab_cycle(recent: &mut RecentTabs) {
    recent.0.reset_cycle();
}

fn row_selection(order: &[u64], selected: &[u64], anchor: u64) -> workspace::selection::Selection {
    let mut selection =
        workspace::selection::Selection::from_parts(selected, (anchor != 0).then_some(anchor));
    selection.retain(order);
    selection
}

fn row_selection_result(selection: &workspace::selection::Selection) -> ffi::RowSelection {
    ffi::RowSelection {
        items: selection.items().to_vec(),
        anchor: selection.anchor().unwrap_or(0),
    }
}

pub fn click_row_selection(
    order: &[u64],
    selected: &[u64],
    anchor: u64,
    active: u64,
    clicked: u64,
    range: bool,
) -> ffi::RowSelection {
    let mut selection = row_selection(order, selected, anchor);
    let active = (active != 0).then_some(active);
    if range {
        selection.extend(order, active, clicked);
    } else {
        selection.toggle(order, active, clicked);
    }
    row_selection_result(&selection)
}

pub fn retain_row_selection(order: &[u64], selected: &[u64], anchor: u64) -> ffi::RowSelection {
    row_selection_result(&row_selection(order, selected, anchor))
}

pub fn row_selection_menu_targets(selected: &[u64], row: u64) -> Vec<u64> {
    workspace::selection::Selection::from_parts(selected, None).menu_targets(row)
}

fn arc_import_failure(error: &str) -> ffi::ArcImportPreview {
    arc_import_result(
        &ArcExport {
            parts: Vec::new(),
            error: error.to_owned(),
            sidebar: false,
            dia: false,
        },
        0,
        Ok(Default::default()),
    )
}

// "Line 12" for a listed entry of the Markdown export. Arc's sidebar file has
// no line numbers and its entries carry line 0, so they get none.
fn arc_import_line(export: &ArcExport, line: usize) -> Option<String> {
    (!export.sidebar && line != 0).then(|| format!("Line {line}"))
}

fn arc_import_result(
    export: &ArcExport,
    part: usize,
    result: Result<import::arc_workspace::Preview, import::arc_workspace::ImportError>,
) -> ffi::ArcImportPreview {
    let unrecognized: &[import::arc_markdown::Unrecognized] = export
        .parts
        .get(part)
        .map_or(&[], |part| &part.arc.report.unrecognized);
    let mut preview = ffi::ArcImportPreview {
        ok: false,
        error: export.error.clone(),
        spaces: 0,
        new_spaces: 0,
        new_pins: 0,
        new_favorites: 0,
        kept_pins: 0,
        new_folders: 0,
        kept_folders: 0,
        moved_pins: 0,
        skipped_count: 0,
        skipped: Vec::new(),
        unrecognized_count: unrecognized.len(),
        first_space: 0,
        unrecognized: unrecognized
            .iter()
            .take(ARC_IMPORT_LIST_LIMIT)
            .map(|line| {
                let text = format!("{}: {}", line.reason.label(), line.excerpt);
                match arc_import_line(export, line.line) {
                    Some(number) => format!("{number}, {text}"),
                    None => text,
                }
            })
            .collect(),
    };
    if !export.error.is_empty() {
        return preview;
    }
    match result {
        Ok(plan) => {
            preview.ok = true;
            preview.spaces = plan.spaces.len();
            preview.new_spaces = plan.new_space_count();
            preview.new_pins = plan.new_pin_count();
            preview.new_favorites = plan.new_favorite_count();
            preview.kept_pins = plan.kept_pin_count();
            preview.new_folders = plan.new_folder_count();
            preview.kept_folders = plan.kept_folder_count();
            preview.moved_pins = plan.moved_pin_count();
            preview.skipped_count = plan.skipped.len();
            preview.skipped = plan
                .skipped
                .iter()
                .take(ARC_IMPORT_LIST_LIMIT)
                .map(|entry| match arc_import_line(export, entry.line) {
                    Some(number) => format!("{number}: {}", entry.url),
                    None => entry.url.clone(),
                })
                .collect();
        }
        Err(error) => preview.error = error.to_string(),
    }
    preview
}

pub fn declared_site_icon(html: &[u8]) -> String {
    workspace::site_icon::declared_icon(html).unwrap_or_default()
}

pub fn site_icon_scan_bytes() -> usize {
    workspace::site_icon::MAX_SCAN_BYTES
}

pub fn parse_title_badge(title: &str) -> ffi::TitleBadgeResult {
    use workspace::title_badge::{self, TitleBadge};

    let badge = title_badge::parse_title_badge(title);
    let count = match badge {
        TitleBadge::Count(n) => n,
        _ => 0,
    };
    ffi::TitleBadgeResult {
        dot: badge == TitleBadge::Dot,
        count,
        label: title_badge::format_badge_count(count),
    }
}

pub fn url_label(url: &str) -> String {
    workspace::url_label::url_label(url)
}

pub fn clean_url_for_copy(url: &str) -> String {
    workspace::url_clean::clean_url_for_copy(url)
}

pub fn is_local_dev_host(host: &str) -> bool {
    workspace::local_dev::is_local_dev_host(host)
}

pub fn route_peek_navigation(
    source: ffi::PlacementKind,
    from_scheme: &str,
    from_site: &str,
    to_scheme: &str,
    to_site: &str,
    new_tab: bool,
    peek_enabled: bool,
) -> ffi::PeekRoute {
    use workspace::peek::{
        ClickModifier, Disposition, NavigationRequest, PeekSettings, SiteRef, SourceKind,
    };
    let source = match source {
        ffi::PlacementKind::Pin => SourceKind::Pinned,
        ffi::PlacementKind::Favorite => SourceKind::Favorite,
        _ => SourceKind::Temporary,
    };
    let request = NavigationRequest {
        source,
        from: SiteRef {
            scheme: from_scheme,
            site: from_site,
        },
        to: SiteRef {
            scheme: to_scheme,
            site: to_site,
        },
        modifier: if new_tab {
            ClickModifier::NewTab
        } else {
            ClickModifier::None
        },
    };
    match workspace::peek::route_navigation(
        &request,
        &PeekSettings {
            peek_enabled,
            shift_click_enabled: true,
        },
    ) {
        Disposition::Peek => ffi::PeekRoute::Peek,
        Disposition::CurrentTab => ffi::PeekRoute::CurrentTab,
        Disposition::NewTab => ffi::PeekRoute::NewTab,
    }
}

fn peek_trigger(trigger: ffi::PeekTrigger) -> workspace::peek::PeekTrigger {
    use workspace::peek::PeekTrigger;
    match trigger {
        ffi::PeekTrigger::ExpandButton => PeekTrigger::ExpandButton,
        ffi::PeekTrigger::CommandO => PeekTrigger::CommandO,
        ffi::PeekTrigger::SplitButton => PeekTrigger::SplitButton,
        ffi::PeekTrigger::CloseButton => PeekTrigger::CloseButton,
        ffi::PeekTrigger::CommandW => PeekTrigger::CommandW,
        ffi::PeekTrigger::OutsideClick => PeekTrigger::OutsideClick,
        // Escape, and any value C++ should never send, closes.
        _ => PeekTrigger::Escape,
    }
}

pub fn peek_action(trigger: ffi::PeekTrigger) -> ffi::PeekActionKind {
    use workspace::peek::PeekAction;
    match workspace::peek::peek_action(peek_trigger(trigger)) {
        PeekAction::OpenInTab => ffi::PeekActionKind::OpenInTab,
        PeekAction::OpenInSplit => ffi::PeekActionKind::OpenInSplit,
        PeekAction::Close => ffi::PeekActionKind::Close,
    }
}

pub struct PeekReopen(workspace::peek::PeekReopen);

pub fn new_peek_reopen() -> Box<PeekReopen> {
    Box::new(PeekReopen(workspace::peek::PeekReopen::new()))
}

pub fn peek_closed(
    reopen: &mut PeekReopen,
    by_user: bool,
    trigger: ffi::PeekTrigger,
    space: u64,
    item: u64,
) {
    reopen
        .0
        .closed(by_user.then(|| peek_trigger(trigger)), space, item);
}

pub fn forget_closed_peek(reopen: &mut PeekReopen) {
    reopen.0.forget();
}

pub fn can_reopen_peek(reopen: &PeekReopen) -> bool {
    reopen.0.can_reopen()
}

pub fn take_closed_peek(reopen: &mut PeekReopen, space: u64, item: u64) -> bool {
    reopen.0.take(space, item)
}

pub fn route_link_from_other_app(
    little_arc_enabled: bool,
    scheme: &str,
    url: &str,
    open_little_arcs: Vec<String>,
) -> ffi::LittleArcRoute {
    use workspace::little_arc::{ExternalLinkRoute, route_external_link};
    let open: Vec<&str> = open_little_arcs.iter().map(String::as_str).collect();
    match route_external_link(little_arc_enabled, scheme, url, &open) {
        ExternalLinkRoute::NewLittleArc => ffi::LittleArcRoute {
            kind: ffi::LittleArcRouteKind::NewLittleArc,
            index: 0,
        },
        ExternalLinkRoute::FocusLittleArc(index) => ffi::LittleArcRoute {
            kind: ffi::LittleArcRouteKind::FocusLittleArc,
            index,
        },
        ExternalLinkRoute::NewTab => ffi::LittleArcRoute {
            kind: ffi::LittleArcRouteKind::NewTab,
            index: 0,
        },
    }
}

pub fn should_archive_little_arc(
    last_active_secs: u64,
    now_secs: u64,
    archive_after_secs: u64,
    is_focused: bool,
    is_audible: bool,
) -> bool {
    workspace::little_arc::should_archive_little_arc(
        last_active_secs,
        now_secs,
        archive_after_secs,
        is_focused,
        is_audible,
    )
}

fn atc_match_kind(kind: ffi::AtcMatchKind) -> workspace::air_traffic_control::MatchKind {
    use workspace::air_traffic_control::MatchKind;
    match kind {
        ffi::AtcMatchKind::StartsWith => MatchKind::StartsWith,
        ffi::AtcMatchKind::EndsWith => MatchKind::EndsWith,
        ffi::AtcMatchKind::Equals => MatchKind::Equals,
        _ => MatchKind::Contains,
    }
}

fn atc_target_from_ffi(target: &ffi::AtcTarget) -> workspace::air_traffic_control::RouteTarget {
    use workspace::air_traffic_control::RouteTarget;
    match target.kind {
        ffi::AtcTargetKind::MostRecentSpace => RouteTarget::MostRecentSpace,
        ffi::AtcTargetKind::Space => RouteTarget::Space {
            profile_dir: target.profile_dir.clone(),
            space_id: target.space_id,
        },
        _ => RouteTarget::LittleArc,
    }
}

fn atc_target_to_ffi(target: workspace::air_traffic_control::RouteTarget) -> ffi::AtcTarget {
    use workspace::air_traffic_control::RouteTarget;
    match target {
        RouteTarget::LittleArc => ffi::AtcTarget {
            kind: ffi::AtcTargetKind::LittleArc,
            profile_dir: String::new(),
            space_id: 0,
        },
        RouteTarget::MostRecentSpace => ffi::AtcTarget {
            kind: ffi::AtcTargetKind::MostRecentSpace,
            profile_dir: String::new(),
            space_id: 0,
        },
        RouteTarget::Space {
            profile_dir,
            space_id,
        } => ffi::AtcTarget {
            kind: ffi::AtcTargetKind::Space,
            profile_dir,
            space_id,
        },
    }
}

pub fn evaluate_air_traffic_control(
    scheme: &str,
    url: &str,
    rules: &[ffi::AtcRule],
    default_target: &ffi::AtcTarget,
    valid_spaces: &[ffi::AtcValidSpace],
) -> ffi::AtcTarget {
    use workspace::air_traffic_control::{RouteRule, evaluate_route, resolve_target};
    let core_rules: Vec<RouteRule> = rules
        .iter()
        .map(|rule| RouteRule {
            match_kind: atc_match_kind(rule.match_kind),
            pattern: rule.pattern.clone(),
            target: atc_target_from_ffi(&rule.target),
        })
        .collect();
    let core_default = atc_target_from_ffi(default_target);
    let Some(matched) = evaluate_route(scheme, url, &core_rules, &core_default) else {
        return ffi::AtcTarget {
            kind: ffi::AtcTargetKind::None,
            profile_dir: String::new(),
            space_id: 0,
        };
    };
    let valid: Vec<(&str, u64)> = valid_spaces
        .iter()
        .map(|s| (s.profile_dir.as_str(), s.space_id))
        .collect();
    atc_target_to_ffi(resolve_target(&matched, &valid))
}

fn onboarding_tour(record: &workspace::onboarding::TourRecord) -> ffi::OnboardingTour {
    ffi::OnboardingTour {
        state: workspace::onboarding::state_name(record.state).to_owned(),
        offers_import: record.offers_import(),
        theme_space: record.theme_space().unwrap_or(0),
    }
}

fn onboarding_transition(
    transition: workspace::onboarding::Transition,
) -> ffi::OnboardingTransition {
    use workspace::onboarding::{TourEffect, encode};
    let (effect, animate) = match transition.effect {
        TourEffect::None => (ffi::OnboardingEffect::None, false),
        TourEffect::Show { animate } => (ffi::OnboardingEffect::Show, animate),
        TourEffect::OpenImport => (ffi::OnboardingEffect::OpenImport, false),
        TourEffect::Handoff => (ffi::OnboardingEffect::Handoff, true),
        TourEffect::Imported => (ffi::OnboardingEffect::Imported, true),
    };
    ffi::OnboardingTransition {
        record: encode(&transition.record),
        tour: onboarding_tour(&transition.record),
        effect,
        animate,
    }
}

pub fn onboarding_on_load(
    has_record: bool,
    record: &str,
    first_run: bool,
) -> ffi::OnboardingTransition {
    onboarding_transition(workspace::onboarding::on_load(
        has_record.then_some(record),
        first_run,
    ))
}

pub fn onboarding_event(record: &str, event: &ffi::OnboardingEvent) -> ffi::OnboardingTransition {
    use workspace::onboarding::{ImportReceipt, TourEvent, apply, decode};
    let event = match event.kind {
        ffi::OnboardingEventKind::StartBrowsing => TourEvent::StartBrowsing,
        ffi::OnboardingEventKind::ImportStarted => TourEvent::ImportStarted,
        ffi::OnboardingEventKind::ImportCommitted => TourEvent::ImportCommitted(ImportReceipt {
            content_hash: event.content_hash.clone(),
            space_ids: event.space_ids.clone(),
        }),
        ffi::OnboardingEventKind::ImportCancelled => TourEvent::ImportCancelled,
        ffi::OnboardingEventKind::ImportFailed => TourEvent::ImportFailed,
        ffi::OnboardingEventKind::RevealDone => TourEvent::RevealDone,
        ffi::OnboardingEventKind::SkipTour => TourEvent::SkipTour,
        ffi::OnboardingEventKind::Replay => TourEvent::Replay,
        // WindowClosed, and any value C++ should never send, changes at most
        // an open import back to the welcome.
        _ => TourEvent::WindowClosed,
    };
    onboarding_transition(apply(&decode(record), event))
}

pub fn onboarding_decode(record: &str) -> ffi::OnboardingTour {
    onboarding_tour(&workspace::onboarding::decode(record))
}

pub fn onboarding_quick_start(
    before: &str,
    after: &str,
    pending: bool,
) -> ffi::OnboardingQuickStart {
    use workspace::onboarding::{QuickStart, decode, quick_start};
    match quick_start(&decode(before), &decode(after), pending) {
        QuickStart::Keep => ffi::OnboardingQuickStart::Keep,
        QuickStart::Open => ffi::OnboardingQuickStart::Open,
        QuickStart::Drop => ffi::OnboardingQuickStart::Drop,
    }
}

pub fn little_arc_move_target(windows: &[ffi::LittleArcMainWindow]) -> i64 {
    let windows: Vec<workspace::little_arc::MainWindow> = windows
        .iter()
        .map(|window| workspace::little_arc::MainWindow {
            same_profile: window.same_profile,
            workspace_ready: window.workspace_ready,
        })
        .collect();
    workspace::little_arc::move_target(&windows)
        .and_then(|index| i64::try_from(index).ok())
        .unwrap_or(-1)
}

pub fn new_workspace() -> Box<Workspace> {
    Box::new(Workspace(workspace::Workspace::default()))
}

pub fn current_name(workspace: &Workspace) -> String {
    workspace.0.space_name().to_owned()
}

pub fn rename_space(workspace: &mut Workspace, id: u64, name: &str) -> ffi::RenameResult {
    let result = workspace.0.rename_space(id, name);
    ffi::RenameResult {
        ok: result.is_ok(),
        name: workspace.0.space_name_of(id).unwrap_or_default().to_owned(),
        error: result
            .err()
            .map(|error| error.to_string())
            .unwrap_or_default(),
    }
}

pub fn write_workspace_file(path: &str, bytes: &[u8]) -> String {
    workspace::store::write(std::path::Path::new(path), bytes)
        .err()
        .map_or_else(String::new, |error| error.to_string())
}

pub fn sync_workspace_file(path: &str) -> String {
    workspace::store::sync(std::path::Path::new(path))
        .err()
        .map_or_else(String::new, |error| error.to_string())
}

pub fn workspace_backup_path(path: &str) -> String {
    workspace::store::backup_path(std::path::Path::new(path))
        .to_string_lossy()
        .into_owned()
}

pub fn set_aside_workspace_file(path: &str) -> String {
    workspace::store::set_aside(std::path::Path::new(path))
        .map(|aside| aside.to_string_lossy().into_owned())
        .unwrap_or_default()
}

pub fn default_sync_folder() -> String {
    workspace::sync_folder::default_folder()
        .and_then(|folder| folder.into_os_string().into_string().ok())
        .unwrap_or_default()
}

pub fn normalize_sync_folder(path: &str) -> String {
    workspace::sync_folder::normalize(std::path::Path::new(path))
        .to_string_lossy()
        .into_owned()
}

pub fn check_sync_folder(folder: &str) -> String {
    workspace::sync_folder::check(std::path::Path::new(folder))
        .err()
        .map(|error| error.to_string())
        .unwrap_or_default()
}

pub fn link_sync_profile(
    folder: &str,
    current: &str,
    fresh: &str,
    profile_name: &str,
    taken: &Vec<String>,
    relink: bool,
) -> ffi::FolderSyncLink {
    let folder = std::path::Path::new(folder);
    match workspace::settings_sync::link_profile(
        folder,
        current,
        fresh,
        profile_name,
        taken,
        relink,
    ) {
        Ok(id) => ffi::FolderSyncLink {
            id,
            error: String::new(),
        },
        Err(error) => ffi::FolderSyncLink {
            id: String::new(),
            error: error.to_string(),
        },
    }
}

pub fn prepare_folder_sync(
    profile_dir: &str,
    folder: &str,
    sync_id: &str,
    default_profile: bool,
) -> ffi::FolderSyncPlan {
    let result = workspace::icloud_mirror::prepare(
        std::path::Path::new(profile_dir),
        std::path::Path::new(folder),
        sync_id,
        default_profile,
    );
    match result {
        Ok(plan) => {
            let summary = match (plan.local.is_some(), plan.mirror != plan.observed) {
                (false, false) => "Up to date",
                (false, true) => "Saved to the sync folder",
                (true, false) => "Loaded changes from the sync folder",
                (true, true) => "Merged changes from both sides",
            };
            ffi::FolderSyncPlan {
                ok: true,
                summary: String::from(summary),
                error: String::new(),
                local: plan.local.unwrap_or_default(),
                mirror: plan.mirror,
                observed: plan.observed,
                base: plan.base,
            }
        }
        Err(error) => ffi::FolderSyncPlan {
            ok: false,
            summary: String::new(),
            error: error.to_string(),
            local: Vec::new(),
            mirror: Vec::new(),
            observed: Vec::new(),
            base: Vec::new(),
        },
    }
}

fn sync_commit(
    result: Result<bool, workspace::icloud_mirror::MirrorSyncError>,
) -> ffi::FolderSyncCommit {
    ffi::FolderSyncCommit {
        written: matches!(result, Ok(true)),
        error: result
            .err()
            .map(|error| error.to_string())
            .unwrap_or_default(),
    }
}

pub fn commit_folder_sync(
    profile_dir: &str,
    folder: &str,
    sync_id: &str,
    plan: &ffi::FolderSyncPlan,
) -> ffi::FolderSyncCommit {
    let plan = workspace::icloud_mirror::SyncPlan {
        local: None, // Installed by now.
        mirror: plan.mirror.clone(),
        observed: plan.observed.clone(),
        base: plan.base.clone(),
    };
    sync_commit(workspace::icloud_mirror::commit(
        std::path::Path::new(profile_dir),
        std::path::Path::new(folder),
        sync_id,
        &plan,
    ))
}

pub fn mirror_descends_from(mirror: &[u8], ancestor: &[u8]) -> bool {
    workspace::icloud_mirror::descends_from(mirror, ancestor)
}

pub fn absorb_mirror(mirror: &[u8], other: &[u8]) -> Vec<u8> {
    workspace::icloud_mirror::absorb(mirror, other).unwrap_or_default()
}

pub fn adopt_mirror(local: &[u8], mirror: &[u8]) -> Vec<u8> {
    adopt(local, mirror).unwrap_or_default()
}

fn adopt(local: &[u8], mirror: &[u8]) -> Option<Vec<u8>> {
    use workspace::json_codec::{decode_workspace_json, encode_workspace_json};
    let local = decode_workspace_json(local).ok()?;
    let mut mirror = decode_workspace_json(mirror).ok()?;
    // Another device's windows and clock mean nothing here.
    mirror.windows.clear();
    let mirror = workspace::Workspace::from_snapshot(mirror).ok()?.snapshot();
    let mut adopted = workspace::merge::align(&local, &mirror).ok()?;
    adopted.windows = local.windows;
    // Aligning gives a Space new here a fresh ID when another one has its own.
    // That one goes, so every Space keeps the ID it has on the main device. Both
    // lists are in the same order. Rows keep the aligned IDs, for open tabs.
    let mut spaces = std::collections::BTreeMap::new();
    for (space, theirs) in adopted.spaces.iter_mut().zip(&mirror.spaces) {
        spaces.insert(space.id, theirs.id);
        space.id = theirs.id;
    }
    for (item, theirs) in adopted.items.iter_mut().zip(&mirror.items) {
        item.placement = theirs.placement;
    }
    for (folder, theirs) in adopted.folders.iter_mut().zip(&mirror.folders) {
        folder.space_id = theirs.space_id;
    }
    for (tab, theirs) in adopted.archived.iter_mut().zip(&mirror.archived) {
        tab.space_id = theirs.space_id;
    }
    adopted.next_space_id = mirror.next_space_id;
    let first_space = adopted.spaces.first()?.id;
    adopted.next_window_id = local.next_window_id;
    adopted.open_secs = local.open_secs;
    adopted.quick_start_pending = false;
    for item in &mut adopted.items {
        item.last_viewed_secs = 0;
    }
    for window in &mut adopted.windows {
        if let Some(space) = spaces.get(&window.space_id) {
            window.space_id = *space;
        } else {
            window.space_id = first_space;
            window.selected_item_id = None;
        }
        if let Some(selected) = window.selected_item_id
            && !adopted.items.iter().any(|item| item.id == selected)
        {
            window.selected_item_id = None;
        }
    }
    if workspace::Workspace::from_snapshot(adopted.clone()).is_err() {
        // A selected row may have moved to another Space.
        for window in &mut adopted.windows {
            window.selected_item_id = None;
        }
    }
    let loaded = workspace::Workspace::from_snapshot(adopted).ok()?;
    Some(encode_workspace_json(&loaded.snapshot()).into_bytes())
}

fn settings_scope(target: &ffi::SettingsSyncTarget) -> workspace::settings_sync::Scope<'_> {
    if target.sync_id.is_empty() {
        workspace::settings_sync::Scope::App
    } else {
        workspace::settings_sync::Scope::Profile {
            sync_id: &target.sync_id,
            name: &target.profile_name,
        }
    }
}

fn sync_spaces(spaces: &[ffi::SyncSpaceRef]) -> Vec<workspace::settings_sync::SpaceRef> {
    spaces
        .iter()
        .map(|space| workspace::settings_sync::SpaceRef {
            profile_dir: space.profile_dir.clone(),
            profile_name: space.profile_name.clone(),
            space_id: space.space_id,
            space_name: space.space_name.clone(),
        })
        .collect()
}

pub fn prepare_settings_sync(
    target: &ffi::SettingsSyncTarget,
    local: &str,
    spaces: &Vec<ffi::SyncSpaceRef>,
) -> ffi::SettingsSyncPlan {
    let result = workspace::settings_sync::prepare(
        settings_scope(target),
        std::path::Path::new(&target.folder),
        std::path::Path::new(&target.base_dir),
        local,
        &sync_spaces(spaces),
    );
    match result {
        Ok(plan) => ffi::SettingsSyncPlan {
            ok: true,
            error: String::new(),
            local: plan.local.unwrap_or_default(),
            mirror: plan.mirror,
            observed: plan.observed,
        },
        Err(error) => ffi::SettingsSyncPlan {
            ok: false,
            error: error.to_string(),
            local: String::new(),
            mirror: Vec::new(),
            observed: Vec::new(),
        },
    }
}

pub fn commit_settings_sync(
    target: &ffi::SettingsSyncTarget,
    local: &str,
    spaces: &Vec<ffi::SyncSpaceRef>,
    plan: &ffi::SettingsSyncPlan,
) -> ffi::FolderSyncCommit {
    let plan = workspace::settings_sync::SettingsPlan {
        local: None, // Applied by now.
        mirror: plan.mirror.clone(),
        observed: plan.observed.clone(),
    };
    sync_commit(workspace::settings_sync::commit(
        settings_scope(target),
        std::path::Path::new(&target.folder),
        std::path::Path::new(&target.base_dir),
        local,
        &sync_spaces(spaces),
        &plan,
    ))
}

pub fn forget_sync_base(profile_dir: &str) {
    workspace::icloud_mirror::forget_base(std::path::Path::new(profile_dir));
}

pub fn bridge_limits() -> ffi::BridgeLimits {
    ffi::BridgeLimits {
        version: workspace::SNAPSHOT_VERSION,
        spaces: workspace::MAX_SPACES,
        items: workspace::MAX_ITEMS,
        windows: workspace::MAX_WINDOWS,
        archived_tabs: workspace::MAX_ARCHIVED_TABS,
        name_bytes: workspace::MAX_SPACE_NAME_BYTES,
        icon_bytes: workspace::MAX_SPACE_ICON_BYTES,
        url_bytes: workspace::MAX_URL_BYTES,
        title_bytes: workspace::MAX_TITLE_BYTES,
        folders: workspace::MAX_FOLDERS,
        splits: workspace::MAX_SPLITS,
    }
}

pub fn expand_split_ratio(ratio: f64, focused: usize) -> f64 {
    workspace::split::expand_ratio(ratio, focused)
}

pub fn set_pins_collapsed(
    workspace: &mut Workspace,
    window_id: u64,
    collapsed: bool,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .set_pins_collapsed(window_id, collapsed)
            .map(|()| window_id),
    )
}

pub fn blocker_switch_state(level: i32) -> ffi::BlockerSwitchState {
    use workspace::blocker::SwitchState;
    match workspace::blocker::switch_state(level) {
        SwitchState::Unknown => ffi::BlockerSwitchState::Unknown,
        SwitchState::Off => ffi::BlockerSwitchState::Off,
        SwitchState::On => ffi::BlockerSwitchState::On,
    }
}

pub fn blocker_switch_level(on: bool, default_level: i32) -> i32 {
    workspace::blocker::level_for(on, default_level)
}

pub fn drag_autoscroll_step(pointer_y: i32, height: i32) -> i32 {
    workspace::drag::autoscroll_step(pointer_y, height)
}

pub fn command_bar_offers(
    query: &str,
    context: &ffi::CommandBarContext,
    spaces: &[ffi::CommandBarSpace],
) -> Vec<ffi::CommandOffer> {
    use workspace::command_bar::{Action, Command, Context, Selected};
    let selected = match context.selected {
        ffi::CommandSelected::Today => Selected::Today,
        ffi::CommandSelected::Pin => Selected::Pin,
        ffi::CommandSelected::Favorite => Selected::Favorite,
        _ => Selected::Nothing,
    };
    let context_rule = Context {
        selected,
        has_page: context.has_page,
        in_split: context.in_split,
        navigated_away: context.navigated_away,
        pins_collapsed: context.pins_collapsed,
        dark: context.dark,
    };
    let names: Vec<(u64, &str)> = spaces
        .iter()
        .map(|space| (space.id, space.name.as_str()))
        .collect();
    workspace::command_bar::offers(query, &context_rule, &names, context.current_space)
        .into_iter()
        .map(|offer| {
            let mut command = ffi::CommandRun::None;
            let (kind, space) = match offer.action {
                Action::PinTab => (ffi::CommandActionKind::PinTab, 0),
                Action::UnpinTab => (ffi::CommandActionKind::UnpinTab, 0),
                Action::NewSpace => (ffi::CommandActionKind::NewSpace, 0),
                Action::NewFolder => (ffi::CommandActionKind::NewFolder, 0),
                Action::ArchiveTab => (ffi::CommandActionKind::ArchiveTab, 0),
                Action::CopyUrl => (ffi::CommandActionKind::CopyUrl, 0),
                Action::SplitView => (ffi::CommandActionKind::SplitView, 0),
                Action::SplitTop => (ffi::CommandActionKind::SplitTop, 0),
                Action::SplitLeft => (ffi::CommandActionKind::SplitLeft, 0),
                Action::SplitRight => (ffi::CommandActionKind::SplitRight, 0),
                Action::SplitBottom => (ffi::CommandActionKind::SplitBottom, 0),
                Action::SwitchSpace(id) => (ffi::CommandActionKind::SwitchSpace, id),
                Action::ResetTab => (ffi::CommandActionKind::ResetTab, 0),
                Action::ReplacePinnedUrl => (ffi::CommandActionKind::ReplacePinnedUrl, 0),
                Action::ClearCookies => (ffi::CommandActionKind::ClearCookies, 0),
                Action::ClearCache => (ffi::CommandActionKind::ClearCache, 0),
                Action::TogglePinsCollapsed => (ffi::CommandActionKind::TogglePinsCollapsed, 0),
                Action::ExpandSplit => (ffi::CommandActionKind::ExpandSplit, 0),
                Action::FavoriteTab => (ffi::CommandActionKind::FavoriteTab, 0),
                Action::RenameTab => (ffi::CommandActionKind::RenameTab, 0),
                Action::Run(run) => {
                    command = match run {
                        Command::NextSpace => ffi::CommandRun::NextSpace,
                        Command::PreviousSpace => ffi::CommandRun::PreviousSpace,
                        Command::DuplicateTab => ffi::CommandRun::DuplicateTab,
                        Command::ReopenTab => ffi::CommandRun::ReopenTab,
                        Command::Reload => ffi::CommandRun::Reload,
                        Command::Back => ffi::CommandRun::Back,
                        Command::Forward => ffi::CommandRun::Forward,
                        Command::Find => ffi::CommandRun::Find,
                        Command::Print => ffi::CommandRun::Print,
                        Command::SavePage => ffi::CommandRun::SavePage,
                        Command::ZoomIn => ffi::CommandRun::ZoomIn,
                        Command::ZoomOut => ffi::CommandRun::ZoomOut,
                        Command::ZoomReset => ffi::CommandRun::ZoomReset,
                        Command::DevTools => ffi::CommandRun::DevTools,
                        Command::ToggleSidebar => ffi::CommandRun::ToggleSidebar,
                        Command::ToggleToolbar => ffi::CommandRun::ToggleToolbar,
                        Command::FullScreen => ffi::CommandRun::FullScreen,
                        Command::NewWindow => ffi::CommandRun::NewWindow,
                        Command::NewPrivateWindow => ffi::CommandRun::NewPrivateWindow,
                        Command::LittleArc => ffi::CommandRun::LittleArc,
                        Command::MinimizeWindow => ffi::CommandRun::MinimizeWindow,
                        Command::CloseWindow => ffi::CommandRun::CloseWindow,
                        Command::History => ffi::CommandRun::History,
                        Command::Downloads => ffi::CommandRun::Downloads,
                        Command::Extensions => ffi::CommandRun::Extensions,
                        Command::Settings => ffi::CommandRun::Settings,
                        Command::SiteSearchSettings => ffi::CommandRun::SiteSearchSettings,
                        Command::OpenLibrary => ffi::CommandRun::OpenLibrary,
                        Command::ViewArchive => ffi::CommandRun::ViewArchive,
                        Command::ViewMedia => ffi::CommandRun::ViewMedia,
                        Command::ViewBoosts => ffi::CommandRun::ViewBoosts,
                        Command::StayOnTop => ffi::CommandRun::StayOnTop,
                        Command::CopyUrlMarkdown => ffi::CommandRun::CopyUrlMarkdown,
                        Command::CopyUrlQuote => ffi::CommandRun::CopyUrlQuote,
                        Command::ClearBrowsingData => ffi::CommandRun::ClearBrowsingData,
                        Command::ReadingMode => ffi::CommandRun::ReadingMode,
                        Command::RemoveSplitView => ffi::CommandRun::RemoveSplitView,
                        Command::PasteAndMatchStyle => ffi::CommandRun::PasteAndMatchStyle,
                        Command::ReleaseNotes => ffi::CommandRun::ReleaseNotes,
                        Command::SetDefaultBrowser => ffi::CommandRun::SetDefaultBrowser,
                        Command::ReportBug => ffi::CommandRun::ReportBug,
                        Command::MuteTab => ffi::CommandRun::MuteTab,
                        Command::CollapseAllFolders => ffi::CommandRun::CollapseAllFolders,
                        Command::ExpandAllFolders => ffi::CommandRun::ExpandAllFolders,
                        Command::EditBoost => ffi::CommandRun::EditBoost,
                        Command::ToggleBoosts => ffi::CommandRun::ToggleBoosts,
                        Command::AdBlocking => ffi::CommandRun::AdBlocking,
                        Command::CaptureScreenshot => ffi::CommandRun::CaptureScreenshot,
                        Command::ClearArchive => ffi::CommandRun::ClearArchive,
                        Command::ClearToday => ffi::CommandRun::ClearToday,
                        Command::CloseDuplicateTabs => ffi::CommandRun::CloseDuplicateTabs,
                        Command::RevealTab => ffi::CommandRun::RevealTab,
                        Command::EditSpaceTheme => ffi::CommandRun::EditSpaceTheme,
                        Command::RenameSpace => ffi::CommandRun::RenameSpace,
                        Command::ManageSpaces => ffi::CommandRun::ManageSpaces,
                        Command::SidebarLeft => ffi::CommandRun::SidebarLeft,
                        Command::SidebarRight => ffi::CommandRun::SidebarRight,
                        Command::KeyboardShortcuts => ffi::CommandRun::KeyboardShortcuts,
                        Command::OpenTaskManager => ffi::CommandRun::OpenTaskManager,
                        Command::PrivacyPolicy => ffi::CommandRun::PrivacyPolicy,
                        Command::ExportPins => ffi::CommandRun::ExportPins,
                        Command::DarkMode => ffi::CommandRun::DarkMode,
                        Command::LightMode => ffi::CommandRun::LightMode,
                        Command::Quit => ffi::CommandRun::Quit,
                    };
                    (ffi::CommandActionKind::Run, 0)
                }
            };
            ffi::CommandOffer {
                kind,
                space,
                command,
                title: offer.title,
                shortcut: workspace::command_bar::shortcut_label(offer.shortcut),
                strong: offer.strong,
            }
        })
        .collect()
}

pub fn site_search_defaults() -> Vec<ffi::SiteSearchEntryRecord> {
    workspace::site_search::stock_entries()
        .into_iter()
        .map(|entry| ffi::SiteSearchEntryRecord {
            name: entry.name,
            shortcut: entry.shortcut,
            url_template: entry.url_template,
            color_rgb: entry.color_rgb,
        })
        .collect()
}

pub fn site_search_validate(name: &str, shortcut: &str, url_template: &str) -> String {
    match workspace::site_search::validate_entry(name, shortcut, url_template) {
        Ok(()) => String::new(),
        Err(message) => message.to_string(),
    }
}

pub fn site_search_match(
    query: &str,
    entries: &[ffi::SiteSearchEntryRecord],
    history_hosts: &[String],
) -> i64 {
    let owned: Vec<workspace::site_search::SiteSearchEntry> = entries
        .iter()
        .map(|entry| workspace::site_search::SiteSearchEntry {
            name: entry.name.clone(),
            shortcut: entry.shortcut.clone(),
            url_template: entry.url_template.clone(),
            color_rgb: entry.color_rgb,
        })
        .collect();
    let hosts: Vec<&str> = history_hosts.iter().map(String::as_str).collect();
    match workspace::site_search::match_site(query, &owned, &hosts) {
        Some(index) => i64::try_from(index).unwrap_or(-1),
        None => -1,
    }
}

pub fn site_search_build_url(url_template: &str, query: &str) -> String {
    workspace::site_search::build_search_url(url_template, query).unwrap_or_default()
}

pub fn is_explicit_navigation_url(input: &str) -> bool {
    workspace::site_search::is_explicit_url(input)
}

fn outcome<E: std::fmt::Display>(result: Result<u64, E>) -> ffi::MutationResult {
    match result {
        Ok(id) => ffi::MutationResult {
            ok: true,
            id,
            error: String::new(),
        },
        Err(error) => ffi::MutationResult {
            ok: false,
            id: 0,
            error: error.to_string(),
        },
    }
}

fn reject(message: &str) -> ffi::MutationResult {
    outcome(Err::<u64, _>(message))
}

pub fn create_space(workspace: &mut Workspace, name: &str) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .create_space(workspace::DEFAULT_PROFILE_ID, name),
    )
}

fn space_icon(
    kind: ffi::SpaceIconKind,
    icon: &str,
) -> Result<Option<workspace::SpaceIcon>, &'static str> {
    match kind {
        ffi::SpaceIconKind::Unset if icon.is_empty() => Ok(None),
        ffi::SpaceIconKind::Unset => Err("Icon supplied without an icon kind"),
        ffi::SpaceIconKind::Emoji => Ok(Some(workspace::SpaceIcon::Emoji(icon.to_owned()))),
        ffi::SpaceIconKind::Named => Ok(Some(workspace::SpaceIcon::Named(icon.to_owned()))),
        _ => Err("Unknown Space icon kind"),
    }
}

fn space_theme(theme: &ffi::SpaceThemeRecord) -> Option<workspace::SpaceTheme> {
    theme.set.then_some(workspace::SpaceTheme {
        color: theme.color,
        opacity: theme.opacity,
    })
}

// The gradient's second stop, its grain and its angle, checked before a
// mutation so a bad value never leaves a Space half themed.
fn space_theme_extras(
    theme: &ffi::SpaceThemeRecord,
) -> Result<(Option<u32>, u8, Option<u16>), &'static str> {
    if !theme.set {
        return Ok((None, 0, None));
    }
    if theme.color_2_set && theme.color_2 > 0xFF_FFFF {
        return Err("Invalid Space theme gradient colour");
    }
    if theme.grain > workspace::MAX_SPACE_THEME_GRAIN {
        return Err("Invalid Space theme grain");
    }
    if theme.angle_set && theme.angle >= workspace::MAX_SPACE_THEME_ANGLE {
        return Err("Invalid Space theme angle");
    }
    Ok((
        theme.color_2_set.then_some(theme.color_2),
        theme.grain,
        theme.angle_set.then_some(theme.angle),
    ))
}

// Adds the gradient, grain and angle to a freshly created Space. The extras
// were checked already, so the set cannot fail.
fn apply_theme_extras(
    workspace: &mut Workspace,
    id: u64,
    theme: &ffi::SpaceThemeRecord,
    color_2: Option<u32>,
    grain: u8,
    angle: Option<u16>,
) {
    if color_2.is_some() || grain > 0 || angle.is_some() {
        let _ = workspace
            .0
            .set_space_theme_extended(id, space_theme(theme), color_2, grain, angle);
    }
}

pub fn create_styled_space(
    workspace: &mut Workspace,
    name: &str,
    icon_kind: ffi::SpaceIconKind,
    icon: &str,
    theme: ffi::SpaceThemeRecord,
) -> ffi::MutationResult {
    let (icon, (color_2, grain, angle)) =
        match (space_icon(icon_kind, icon), space_theme_extras(&theme)) {
            (Ok(icon), Ok(extras)) => (icon, extras),
            (Err(error), _) | (_, Err(error)) => return reject(error),
        };
    outcome(
        workspace
            .0
            .create_styled_space(
                workspace::DEFAULT_PROFILE_ID,
                name,
                icon,
                space_theme(&theme),
            )
            .map(|id| {
                apply_theme_extras(workspace, id, &theme, color_2, grain, angle);
                id
            }),
    )
}

pub fn create_first_space(
    workspace: &mut Workspace,
    name: &str,
    icon_kind: ffi::SpaceIconKind,
    icon: &str,
    theme: ffi::SpaceThemeRecord,
) -> ffi::MutationResult {
    let (icon, (color_2, grain, angle)) =
        match (space_icon(icon_kind, icon), space_theme_extras(&theme)) {
            (Ok(icon), Ok(extras)) => (icon, extras),
            (Err(error), _) | (_, Err(error)) => return reject(error),
        };
    outcome(
        workspace
            .0
            .create_first_space(
                workspace::DEFAULT_PROFILE_ID,
                name,
                icon,
                space_theme(&theme),
            )
            .map(|id| {
                apply_theme_extras(workspace, id, &theme, color_2, grain, angle);
                id
            }),
    )
}

pub fn ensure_agent_space(workspace: &mut Workspace) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .ensure_agent_space(workspace::DEFAULT_PROFILE_ID),
    )
}

pub fn ensure_agent_workspace(workspace: &mut Workspace) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .ensure_agent_workspace(workspace::DEFAULT_PROFILE_ID),
    )
}

pub fn release_agent_spaces(workspace: &mut Workspace) -> ffi::MutationResult {
    ffi::MutationResult {
        ok: true,
        id: u64::from(workspace.0.release_agent_spaces()),
        error: String::new(),
    }
}

pub fn set_space_theme(
    workspace: &mut Workspace,
    space_id: u64,
    theme: ffi::SpaceThemeRecord,
) -> ffi::MutationResult {
    match space_theme_extras(&theme) {
        Ok((color_2, grain, angle)) => outcome(
            workspace
                .0
                .set_space_theme_extended(space_id, space_theme(&theme), color_2, grain, angle)
                .map(u64::from),
        ),
        Err(error) => reject(error),
    }
}

fn theme_record(
    theme: Option<workspace::SpaceTheme>,
    color_2: Option<u32>,
    grain: u8,
    angle: Option<u16>,
) -> ffi::SpaceThemeRecord {
    match theme {
        Some(theme) => ffi::SpaceThemeRecord {
            set: true,
            color: theme.color,
            opacity: theme.opacity,
            color_2_set: color_2.is_some(),
            color_2: color_2.unwrap_or(0),
            grain,
            angle_set: angle.is_some(),
            angle: angle.unwrap_or(0),
        },
        None => ffi::SpaceThemeRecord {
            set: false,
            color: 0,
            opacity: 0,
            color_2_set: false,
            color_2: 0,
            grain: 0,
            angle_set: false,
            angle: 0,
        },
    }
}

pub fn set_space_icon(
    workspace: &mut Workspace,
    space_id: u64,
    icon_kind: ffi::SpaceIconKind,
    icon: &str,
) -> ffi::MutationResult {
    match space_icon(icon_kind, icon) {
        Ok(icon) => outcome(workspace.0.set_space_icon(space_id, icon).map(u64::from)),
        Err(error) => reject(error),
    }
}

pub fn create_window(workspace: &mut Workspace, space_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.create_window(space_id))
}

pub fn close_window(workspace: &mut Workspace, window_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.close_window(window_id).map(|()| 0))
}

pub fn select_space(
    workspace: &mut Workspace,
    window_id: u64,
    space_id: u64,
) -> ffi::MutationResult {
    outcome(workspace.0.select_space(window_id, space_id).map(|()| 0))
}

pub fn add_temporary_item(workspace: &mut Workspace, space_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.add_temporary_item(space_id))
}

pub fn select_item(workspace: &mut Workspace, window_id: u64, item_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.select_item(window_id, item_id).map(|()| 0))
}

pub fn live_tab_closed(workspace: &mut Workspace, item_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.live_tab_closed(item_id).map(|()| 0))
}

pub fn archive_closed_tab(
    workspace: &mut Workspace,
    item_id: u64,
    url: &str,
    title: &str,
    now_secs: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .archive_closed_tab(item_id, url, title, now_secs)
            .map(u64::from),
    )
}

pub fn archive_standalone_url(
    workspace: &mut Workspace,
    space_id: u64,
    url: &str,
    title: &str,
    now_secs: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .archive_standalone_url(space_id, url, title, now_secs)
            .map(u64::from),
    )
}

fn archived_record(tab: workspace::ArchivedTab) -> ffi::ArchivedTabRecord {
    ffi::ArchivedTabRecord {
        id: tab.id,
        space_id: tab.space_id,
        url: tab.url,
        title: tab.title,
        archived_secs: tab.archived_secs,
    }
}

pub fn archived_tabs(workspace: &Workspace, now_secs: u64) -> Vec<ffi::ArchivedTabRecord> {
    workspace
        .0
        .archived_tabs(now_secs)
        .into_iter()
        .map(archived_record)
        .collect()
}

pub fn remove_archived_tab(workspace: &mut Workspace, id: u64) -> ffi::MutationResult {
    outcome(workspace.0.remove_archived_tab(id).map(|tab| tab.id))
}

pub fn auto_archive(
    workspace: &mut Workspace,
    viewed: &[u64],
    closable: &[u64],
    media: &[u64],
    elapsed_secs: u64,
) -> ffi::AutoArchiveResult {
    let pass = workspace
        .0
        .auto_archive(viewed, closable, media, elapsed_secs);
    ffi::AutoArchiveResult {
        due: pass.due,
        changed: pass.changed,
    }
}

pub fn archive_interval_secs(workspace: &Workspace) -> u64 {
    workspace.0.archive_interval().seconds()
}

pub fn quick_start_pending(workspace: &Workspace) -> bool {
    workspace.0.quick_start_pending()
}

pub fn workspace_unused(workspace: &Workspace) -> bool {
    workspace.0.is_unused()
}

pub fn clear_quick_start(workspace: &mut Workspace) {
    workspace.0.clear_quick_start();
}

pub fn seed_quick_start_basics(workspace: &mut Workspace, space_id: u64) -> ffi::MutationResult {
    match workspace.0.seed_quick_start_basics(space_id) {
        Ok(seeded) => ffi::MutationResult {
            ok: true,
            id: u64::from(seeded),
            error: String::new(),
        },
        Err(err) => reject(&err.to_string()),
    }
}

pub fn set_archive_interval(workspace: &mut Workspace, secs: u64) -> ffi::MutationResult {
    match workspace::archive::ArchiveInterval::from_seconds(secs) {
        Some(interval) => {
            workspace.0.set_archive_interval(interval);
            ffi::MutationResult {
                ok: true,
                id: secs,
                error: String::new(),
            }
        }
        None => reject("Choose 12 hours, 24 hours, 7 days or 30 days"),
    }
}

pub fn clear_archived_tabs(workspace: &mut Workspace) -> ffi::MutationResult {
    count(workspace.0.clear_archived_tabs())
}

fn count(removed: usize) -> ffi::MutationResult {
    ffi::MutationResult {
        ok: true,
        id: u64::try_from(removed).unwrap_or(u64::MAX),
        error: String::new(),
    }
}

pub fn prune_archived_tabs(workspace: &mut Workspace, now_secs: u64) -> ffi::MutationResult {
    count(workspace.0.prune_archived_tabs(now_secs))
}

pub fn forget_archived_tabs(
    workspace: &mut Workspace,
    urls: Vec<String>,
    has_range: bool,
    begin_secs: u64,
    end_secs: u64,
) -> ffi::MutationResult {
    count(
        workspace
            .0
            .forget_archived_tabs(&urls, has_range.then_some(begin_secs..=end_secs)),
    )
}

fn placement(
    kind: ffi::PlacementKind,
    owner_id: u64,
) -> Result<workspace::Placement, &'static str> {
    match kind {
        ffi::PlacementKind::Temporary => Ok(workspace::Placement::Temporary { space_id: owner_id }),
        ffi::PlacementKind::Pin => Ok(workspace::Placement::Pin { space_id: owner_id }),
        ffi::PlacementKind::Favorite => Ok(workspace::Placement::Favorite {
            profile_id: owner_id,
        }),
        _ => Err("Unknown item placement"),
    }
}

pub fn set_placement(
    workspace: &mut Workspace,
    item_id: u64,
    kind: ffi::PlacementKind,
    owner_id: u64,
    has_url: bool,
    canonical_url: &str,
) -> ffi::MutationResult {
    if !has_url && !canonical_url.is_empty() {
        return reject("URL supplied without has_url");
    }
    let placement = match placement(kind, owner_id) {
        Ok(value) => value,
        Err(error) => return reject(error),
    };
    outcome(
        workspace
            .0
            .set_placement(item_id, placement, has_url.then_some(canonical_url))
            .map(|()| 0),
    )
}

pub fn remove_saved_item(workspace: &mut Workspace, item_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.remove_saved_item(item_id).map(|()| 0))
}

pub fn set_canonical_url(
    workspace: &mut Workspace,
    item_id: u64,
    url: &str,
) -> ffi::MutationResult {
    outcome(workspace.0.set_canonical_url(item_id, url).map(|()| 0))
}

pub fn set_title(workspace: &mut Workspace, item_id: u64, title: &str) -> ffi::MutationResult {
    outcome(workspace.0.set_title(item_id, title).map(u64::from))
}

pub fn set_temporary_page(
    workspace: &mut Workspace,
    item_id: u64,
    url: &str,
    title: &str,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .set_temporary_page(item_id, url, title)
            .map(u64::from),
    )
}

pub fn dormant_temporary_item(
    workspace: &Workspace,
    space_id: u64,
    url: &str,
    live: &[u64],
) -> u64 {
    workspace
        .0
        .dormant_temporary_item(space_id, url, live)
        .unwrap_or(0)
}

pub fn differs_from_canonical(
    workspace: &Workspace,
    item_id: u64,
    current_url: &str,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .differs_from_canonical(item_id, current_url)
            .map(u64::from),
    )
}

pub fn delete_space(
    workspace: &mut Workspace,
    space_id: u64,
    archive: bool,
    now_secs: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .delete_space(space_id, archive.then_some(now_secs))
            .map(|deletion| deletion.fallback_space),
    )
}

pub fn reveal_item(workspace: &mut Workspace, window_id: u64, item_id: u64) -> ffi::MutationResult {
    outcome(workspace.0.reveal_item(window_id, item_id).map(|()| 0))
}

pub fn select_item_in_its_space(
    workspace: &mut Workspace,
    window_id: u64,
    item_id: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .select_item_in_its_space(window_id, item_id)
            .map(|()| 0),
    )
}

pub fn unsave_item(
    workspace: &mut Workspace,
    item_id: u64,
    live_space: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .unsave_item(item_id, (live_space != 0).then_some(live_space))
            .map(|()| 0),
    )
}

pub fn move_item_before(
    workspace: &mut Workspace,
    item_id: u64,
    before: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .move_item_before(item_id, (before != 0).then_some(before))
            .map(|()| 0),
    )
}

pub fn move_space_before(
    workspace: &mut Workspace,
    space_id: u64,
    before: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .move_space_before(space_id, (before != 0).then_some(before))
            .map(|()| 0),
    )
}

pub fn reconcile_live_items(workspace: &mut Workspace, live: &[u64]) -> ffi::MutationResult {
    outcome(workspace.0.reconcile_live_items(live).map(|()| 0))
}

pub fn create_folder(workspace: &mut Workspace, space_id: u64, name: &str) -> ffi::MutationResult {
    outcome(workspace.0.create_folder(space_id, name))
}

pub fn create_folder_in(
    workspace: &mut Workspace,
    space_id: u64,
    parent_id: u64,
    name: &str,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .create_folder_in(space_id, (parent_id != 0).then_some(parent_id), name),
    )
}

pub fn export_space_into_folder(
    workspace: &mut Workspace,
    source_space_id: u64,
    target_space_id: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .export_space_into_folder(source_space_id, target_space_id),
    )
}

pub fn rename_folder(workspace: &mut Workspace, folder_id: u64, name: &str) -> ffi::MutationResult {
    outcome(workspace.0.rename_folder(folder_id, name).map(|()| 0))
}

pub fn set_folder_open(
    workspace: &mut Workspace,
    folder_id: u64,
    open: bool,
) -> ffi::MutationResult {
    outcome(workspace.0.set_folder_open(folder_id, open).map(u64::from))
}

pub fn move_folder_before(
    workspace: &mut Workspace,
    folder_id: u64,
    before: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .move_folder_before(folder_id, (before != 0).then_some(before))
            .map(|()| 0),
    )
}

pub fn move_folder(
    workspace: &mut Workspace,
    folder_id: u64,
    parent_id: u64,
    before: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .move_folder(
                folder_id,
                (parent_id != 0).then_some(parent_id),
                (before != 0).then_some(before),
            )
            .map(|()| 0),
    )
}

fn badge_mode(mode: ffi::UnreadBadgeMode) -> workspace::UnreadBadgeMode {
    match mode {
        ffi::UnreadBadgeMode::Dot => workspace::UnreadBadgeMode::Dot,
        ffi::UnreadBadgeMode::Off => workspace::UnreadBadgeMode::Off,
        _ => workspace::UnreadBadgeMode::Count,
    }
}

pub fn set_item_unread_badge_mode(
    workspace: &mut Workspace,
    item_id: u64,
    mode: ffi::UnreadBadgeMode,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .set_item_unread_badge_mode(item_id, badge_mode(mode))
            .map(u64::from),
    )
}

pub fn rename_item(workspace: &mut Workspace, item_id: u64, name: &str) -> ffi::MutationResult {
    outcome(workspace.0.rename_item(item_id, name).map(u64::from))
}

#[allow(clippy::too_many_arguments)]
pub fn drop_item(
    workspace: &mut Workspace,
    window_id: u64,
    item_id: u64,
    target: ffi::DropTargetKind,
    folder_id: u64,
    before: u64,
    has_url: bool,
    page_url: &str,
) -> ffi::MutationResult {
    let before = (before != 0).then_some(before);
    let target = match target {
        ffi::DropTargetKind::Pins => workspace::DropTarget::Pins { before },
        ffi::DropTargetKind::Folder => workspace::DropTarget::Folder {
            folder: folder_id,
            before,
        },
        ffi::DropTargetKind::Today => workspace::DropTarget::Today { before },
        _ => return reject("Unknown drop target"),
    };
    outcome(
        workspace
            .0
            .drop_item(window_id, item_id, target, has_url.then_some(page_url))
            .map(|()| 0),
    )
}

#[allow(clippy::too_many_arguments)]
pub fn add_pin_url(
    workspace: &mut Workspace,
    window_id: u64,
    target: ffi::DropTargetKind,
    folder_id: u64,
    before: u64,
    url: &str,
    title: &str,
) -> ffi::MutationResult {
    let before = (before != 0).then_some(before);
    let target = match target {
        ffi::DropTargetKind::Pins => workspace::DropTarget::Pins { before },
        ffi::DropTargetKind::Folder => workspace::DropTarget::Folder {
            folder: folder_id,
            before,
        },
        ffi::DropTargetKind::Today => workspace::DropTarget::Today { before },
        _ => return reject("Unknown drop target"),
    };
    outcome(workspace.0.add_pin_url(window_id, target, url, title))
}

pub fn move_pin_to_folder(
    workspace: &mut Workspace,
    item_id: u64,
    folder_id: u64,
    before: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .move_pin_to_folder(
                item_id,
                (folder_id != 0).then_some(folder_id),
                (before != 0).then_some(before),
            )
            .map(|()| 0),
    )
}

pub fn delete_folder(
    workspace: &mut Workspace,
    folder_id: u64,
    archive: bool,
    now_secs: u64,
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .delete_folder(folder_id, archive.then_some(now_secs))
            .map(|deletion| deletion.archived as u64),
    )
}

fn item_pages<'a>(
    item_ids: &[u64],
    page_urls: &'a [String],
) -> Option<Vec<workspace::ItemPage<'a>>> {
    (item_ids.len() == page_urls.len()).then(|| {
        item_ids
            .iter()
            .zip(page_urls)
            .map(|(&item_id, url)| workspace::ItemPage {
                item_id,
                page_url: (!url.is_empty()).then_some(url.as_str()),
            })
            .collect()
    })
}

pub fn new_folder_with_items(
    workspace: &mut Workspace,
    space_id: u64,
    name: &str,
    item_ids: &[u64],
    page_urls: Vec<String>,
) -> ffi::MutationResult {
    let Some(items) = item_pages(item_ids, &page_urls) else {
        return reject("Each item needs one page URL entry");
    };
    outcome(workspace.0.new_folder_with_items(space_id, name, &items))
}

pub fn move_items_to_folder(
    workspace: &mut Workspace,
    folder_id: u64,
    item_ids: &[u64],
    page_urls: Vec<String>,
) -> ffi::MutationResult {
    if folder_id == 0 {
        return outcome(workspace.0.remove_items_from_folders(item_ids).map(|()| 0));
    }
    let Some(items) = item_pages(item_ids, &page_urls) else {
        return reject("Each item needs one page URL entry");
    };
    outcome(
        workspace
            .0
            .move_items_to_folder(folder_id, &items)
            .map(|()| 0),
    )
}

pub fn tidy_today_tabs(
    workspace: &mut Workspace,
    space_id: u64,
    item_ids: &[u64],
    page_urls: Vec<String>,
) -> ffi::TidyTodayResult {
    let Some(items) = item_pages(item_ids, &page_urls) else {
        return ffi::TidyTodayResult {
            ok: false,
            error: String::from("Each item needs one page URL entry"),
            tabs_grouped: 0,
            folders_created: 0,
            folders_reused: 0,
        };
    };
    match workspace.0.tidy_today_tabs(space_id, &items) {
        Ok(res) => ffi::TidyTodayResult {
            ok: true,
            error: String::new(),
            tabs_grouped: res.tabs_grouped,
            folders_created: res.folders_created,
            folders_reused: res.folders_reused,
        },
        Err(error) => ffi::TidyTodayResult {
            ok: false,
            error: error.to_string(),
            tabs_grouped: 0,
            folders_created: 0,
            folders_reused: 0,
        },
    }
}

pub fn move_items_to_placement(
    workspace: &mut Workspace,
    kind: ffi::PlacementKind,
    owner_id: u64,
    index: usize,
    item_ids: &[u64],
    page_urls: Vec<String>,
) -> ffi::MutationResult {
    let placement = match placement(kind, owner_id) {
        Ok(value) => value,
        Err(error) => return reject(error),
    };
    let Some(items) = item_pages(item_ids, &page_urls) else {
        return reject("Each item needs one page URL entry");
    };
    outcome(
        workspace
            .0
            .move_items_to_placement(placement, index, &items)
            .map(|()| 0),
    )
}

pub fn move_items_to_folder_at(
    workspace: &mut Workspace,
    folder_id: u64,
    index: usize,
    item_ids: &[u64],
    page_urls: Vec<String>,
) -> ffi::MutationResult {
    let Some(items) = item_pages(item_ids, &page_urls) else {
        return reject("Each item needs one page URL entry");
    };
    outcome(
        workspace
            .0
            .move_items_to_folder_at(folder_id, index, &items)
            .map(|()| 0),
    )
}

pub fn move_items_to_space(
    workspace: &mut Workspace,
    space_id: u64,
    item_ids: &[u64],
) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .move_items_to_space(space_id, item_ids)
            .map(|()| 0),
    )
}

pub fn create_split(workspace: &mut Workspace, left: u64, right: u64) -> ffi::MutationResult {
    outcome(workspace.0.create_split(left, right).map(u64::from))
}

pub fn separate_split(workspace: &mut Workspace, item_id: u64) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .separate_split(item_id)
            .map(|split| split.map_or(0, |split| split.partner(item_id))),
    )
}

pub fn reopen_split(
    workspace: &mut Workspace,
    item_id: u64,
    partner: u64,
    left: bool,
) -> ffi::MutationResult {
    let side = if left {
        workspace::SplitSide::Left
    } else {
        workspace::SplitSide::Right
    };
    outcome(
        workspace
            .0
            .reopen_split(item_id, partner, side)
            .map(u64::from),
    )
}

pub fn swap_split(workspace: &mut Workspace, item_id: u64) -> ffi::MutationResult {
    outcome(
        workspace
            .0
            .swap_split(item_id)
            .map(|split| split.map_or(0, |split| split.partner(item_id))),
    )
}

fn split_record(split: workspace::Split) -> ffi::SplitRecord {
    ffi::SplitRecord {
        left: split.left,
        right: split.right,
    }
}

fn folder_record(folder: workspace::Folder, depth: usize) -> ffi::FolderRecord {
    ffi::FolderRecord {
        id: folder.id,
        space_id: folder.space_id,
        parent_id: folder.parent_id.unwrap_or(0),
        depth: depth as u32,
        name: folder.name,
        open: folder.open,
        items: folder.items,
    }
}

fn space_record(space: workspace::Space) -> ffi::SpaceRecord {
    let (icon_kind, icon) = match space.icon {
        None => (ffi::SpaceIconKind::Unset, String::new()),
        Some(workspace::SpaceIcon::Emoji(text)) => (ffi::SpaceIconKind::Emoji, text),
        Some(workspace::SpaceIcon::Named(name)) => (ffi::SpaceIconKind::Named, name),
    };
    ffi::SpaceRecord {
        id: space.id,
        profile_id: space.profile_id,
        name: space.name,
        icon_kind,
        icon,
        theme: theme_record(
            space.theme,
            space.theme_color_2,
            space.theme_grain,
            space.theme_angle,
        ),
        agent: space.agent,
    }
}

fn item_record(item: workspace::Item) -> ffi::ItemRecord {
    let (placement, owner_id) = match item.placement {
        workspace::Placement::Temporary { space_id } => (ffi::PlacementKind::Temporary, space_id),
        workspace::Placement::Pin { space_id } => (ffi::PlacementKind::Pin, space_id),
        workspace::Placement::Favorite { profile_id } => (ffi::PlacementKind::Favorite, profile_id),
    };
    ffi::ItemRecord {
        unread_badge_mode: match item.unread_badge_mode {
            workspace::UnreadBadgeMode::Count => ffi::UnreadBadgeMode::Count,
            workspace::UnreadBadgeMode::Dot => ffi::UnreadBadgeMode::Dot,
            workspace::UnreadBadgeMode::Off => ffi::UnreadBadgeMode::Off,
        },
        id: item.id,
        placement,
        owner_id,
        has_url: item.canonical_url.is_some(),
        canonical_url: item.canonical_url.unwrap_or_default(),
        title: item.title,
        name: item.name,
        last_viewed_secs: item.last_viewed_secs,
    }
}

pub fn sidebar_snapshot(workspace: &Workspace, window_id: u64) -> ffi::SidebarResult {
    match workspace.0.sidebar_snapshot(window_id) {
        Ok(sidebar) => ffi::SidebarResult {
            row_order: sidebar.row_order(),
            split_candidates: sidebar.split_candidates(),
            pins_collapsed: sidebar.pins_collapsed,
            ok: true,
            error: String::new(),
            window_id: sidebar.window_id,
            current_space: space_record(sidebar.current_space),
            selected_item_id: sidebar.selected_item_id.unwrap_or(0),
            spaces: sidebar.spaces.into_iter().map(space_record).collect(),
            favorites: sidebar.favorites.into_iter().map(item_record).collect(),
            pins: sidebar.pins.into_iter().map(item_record).collect(),
            temporary: sidebar.temporary.into_iter().map(item_record).collect(),
            space_pins: sidebar.space_pins.into_iter().map(item_record).collect(),
            folders: {
                let all = sidebar.folders;
                let depths: Vec<usize> = all
                    .iter()
                    .map(|f| workspace::folder::folder_depth_in(&all, f.id))
                    .collect();
                all.into_iter()
                    .zip(depths)
                    .map(|(f, d)| folder_record(f, d))
                    .collect()
            },
            splits: sidebar.splits.into_iter().map(split_record).collect(),
        },
        Err(error) => ffi::SidebarResult {
            ok: false,
            error: error.to_string(),
            window_id,
            current_space: ffi::SpaceRecord {
                id: 0,
                profile_id: 0,
                name: String::new(),
                icon_kind: ffi::SpaceIconKind::Unset,
                icon: String::new(),
                theme: theme_record(None, None, 0, None),
                agent: false,
            },
            selected_item_id: 0,
            spaces: Vec::new(),
            favorites: Vec::new(),
            pins: Vec::new(),
            temporary: Vec::new(),
            space_pins: Vec::new(),
            folders: Vec::new(),
            splits: Vec::new(),
            row_order: Vec::new(),
            split_candidates: Vec::new(),
            pins_collapsed: false,
        },
    }
}

pub fn export_snapshot(workspace: &Workspace) -> ffi::StateSnapshot {
    let state = workspace.0.snapshot();
    ffi::StateSnapshot {
        version: state.version,
        profile_id: state.profile_id,
        next_space_id: state.next_space_id,
        next_item_id: state.next_item_id,
        next_window_id: state.next_window_id,
        spaces: state.spaces.into_iter().map(space_record).collect(),
        items: state.items.into_iter().map(item_record).collect(),
        windows: state
            .windows
            .into_iter()
            .map(|window| ffi::WindowRecord {
                id: window.id,
                space_id: window.space_id,
                selected_item_id: window.selected_item_id.unwrap_or(0),
            })
            .collect(),
        archived: state.archived.into_iter().map(archived_record).collect(),
        open_secs: state.open_secs,
        archive_interval_secs: state.archive_interval.seconds(),
        folders: {
            let all = state.folders;
            let depths: Vec<usize> = all
                .iter()
                .map(|f| workspace::folder::folder_depth_in(&all, f.id))
                .collect();
            all.into_iter()
                .zip(depths)
                .map(|(f, d)| folder_record(f, d))
                .collect()
        },
        next_folder_id: state.next_folder_id,
        splits: state.splits.into_iter().map(split_record).collect(),
        quick_start_pending: state.quick_start_pending,
    }
}

pub fn restore_snapshot(
    workspace: &mut Workspace,
    snapshot: ffi::StateSnapshot,
) -> ffi::MutationResult {
    if snapshot.spaces.len() > workspace::MAX_SPACES
        || snapshot.items.len() > workspace::MAX_ITEMS
        || snapshot.windows.len() > workspace::MAX_WINDOWS
        || snapshot
            .spaces
            .iter()
            .any(|space| space.name.len() > workspace::MAX_SPACE_NAME_BYTES)
        || snapshot.items.iter().any(|item| {
            item.canonical_url.len() > workspace::MAX_URL_BYTES
                || item.title.len() > workspace::MAX_TITLE_BYTES
                || (!item.has_url && !item.canonical_url.is_empty())
        })
    {
        return reject("Snapshot exceeds bridge bounds or has inconsistent URL presence");
    }
    let mut items = Vec::with_capacity(snapshot.items.len());
    for item in snapshot.items {
        let placement = match placement(item.placement, item.owner_id) {
            Ok(value) => value,
            Err(error) => return reject(error),
        };
        items.push(workspace::Item {
            unread_badge_mode: badge_mode(item.unread_badge_mode),
            id: item.id,
            placement,
            canonical_url: item.has_url.then_some(item.canonical_url),
            title: item.title,
            // The core drops a bad name on restore; this only bounds it.
            name: if item.name.len() <= workspace::MAX_TITLE_BYTES {
                item.name
            } else {
                String::new()
            },
            last_viewed_secs: item.last_viewed_secs,
        });
    }
    outcome(
        workspace
            .0
            .restore(workspace::WorkspaceSnapshot {
                version: snapshot.version,
                profile_id: snapshot.profile_id,
                next_space_id: snapshot.next_space_id,
                next_item_id: snapshot.next_item_id,
                next_window_id: snapshot.next_window_id,
                spaces: snapshot
                    .spaces
                    .into_iter()
                    .map(|space| workspace::Space {
                        id: space.id,
                        profile_id: space.profile_id,
                        // An oversized or malformed icon reads as none, like
                        // any other bad icon on restore.
                        icon: if space.icon.len() > workspace::MAX_SPACE_ICON_BYTES {
                            None
                        } else {
                            space_icon(space.icon_kind, &space.icon).unwrap_or_default()
                        },
                        // The core drops a bad theme on restore.
                        theme: space_theme(&space.theme),
                        // The core drops a bad gradient stop or grain on
                        // restore too.
                        theme_color_2: space.theme.color_2_set.then_some(space.theme.color_2),
                        theme_grain: space.theme.grain,
                        // And a bad angle too.
                        theme_angle: space.theme.angle_set.then_some(space.theme.angle),
                        // The core keeps one mark per Profile on restore.
                        agent: space.agent,
                        name: space.name,
                    })
                    .collect(),
                items,
                windows: snapshot
                    .windows
                    .into_iter()
                    .map(|window| workspace::WindowState {
                        id: window.id,
                        space_id: window.space_id,
                        selected_item_id: (window.selected_item_id != 0)
                            .then_some(window.selected_item_id),
                    })
                    .collect(),
                // An oversized entry is dropped like any other bad one; the
                // workspace keeps the newest entries within its limit.
                archived: snapshot
                    .archived
                    .into_iter()
                    .filter(|tab| {
                        tab.url.len() <= workspace::MAX_URL_BYTES
                            && tab.title.len() <= workspace::MAX_TITLE_BYTES
                    })
                    .map(|tab| workspace::ArchivedTab {
                        id: tab.id,
                        space_id: tab.space_id,
                        url: tab.url,
                        title: tab.title,
                        archived_secs: tab.archived_secs,
                    })
                    .collect(),
                open_secs: snapshot.open_secs,
                archive_interval: workspace::archive::ArchiveInterval::from_seconds(
                    snapshot.archive_interval_secs,
                )
                .unwrap_or_default(),
                // The core drops bad folders and entries on restore.
                folders: snapshot
                    .folders
                    .into_iter()
                    .take(workspace::MAX_FOLDERS)
                    .filter(|folder| {
                        folder.name.len() <= workspace::MAX_FOLDER_NAME_BYTES
                            && folder.items.len() <= workspace::MAX_ITEMS
                    })
                    .map(|folder| workspace::Folder {
                        id: folder.id,
                        space_id: folder.space_id,
                        parent_id: (folder.parent_id != 0).then_some(folder.parent_id),
                        name: folder.name,
                        open: folder.open,
                        items: folder.items,
                    })
                    .collect(),
                next_folder_id: snapshot.next_folder_id,
                // The core drops bad splits on restore.
                splits: snapshot
                    .splits
                    .into_iter()
                    .take(workspace::MAX_SPLITS)
                    .map(|split| workspace::Split {
                        left: split.left,
                        right: split.right,
                    })
                    .collect(),
                quick_start_pending: snapshot.quick_start_pending,
            })
            .map(|()| 0),
    )
}

struct ControlSlot {
    epoch: u64,
    host: Option<Arc<control::ipc::Host>>,
}

static CONTROL: Mutex<ControlSlot> = Mutex::new(ControlSlot {
    epoch: 0,
    host: None,
});

fn control_slot() -> MutexGuard<'static, ControlSlot> {
    CONTROL.lock().unwrap_or_else(PoisonError::into_inner)
}

pub fn enable_control_host() -> u64 {
    let mut slot = control_slot();
    if slot.host.is_some() {
        return 0;
    }
    slot.epoch = slot.epoch.wrapping_add(1).max(1);
    slot.epoch
}

pub fn start_control_host(epoch: u64) -> String {
    let mut slot = control_slot();
    if slot.epoch != epoch || slot.host.is_some() {
        return String::new();
    }
    let Some(dir) = control::ipc::default_dir() else {
        return format!(
            "set HOME or {} to choose the control directory",
            control::ipc::DIR_ENV
        );
    };
    match control::ipc::Host::start_gated(
        &dir,
        control::ipc::REPLY_TIMEOUT,
        control::ipc::APPROVAL_TIMEOUT,
    ) {
        Ok(host) => {
            slot.host = Some(Arc::new(host));
            String::new()
        }
        Err(error) => format!("could not serve in {}: {error}", dir.display()),
    }
}

pub fn next_control_request(epoch: u64) -> Box<ControlReply> {
    let host = {
        let slot = control_slot();
        if slot.epoch == epoch {
            slot.host.clone()
        } else {
            None
        }
    };
    let (pending, approval) = match host.and_then(|host| host.next_incoming()) {
        Some(control::ipc::Incoming::Request(pending)) => (Some(pending), None),
        Some(control::ipc::Incoming::Hello(approval)) => (None, Some(approval)),
        None => (None, None),
    };
    Box::new(ControlReply {
        pending,
        approval,
        action: None,
        batch: None,
        text: None,
        taken: None,
        profile: String::new(),
        answered: None,
    })
}

pub fn has_control_request(reply: &ControlReply) -> bool {
    reply.pending.is_some() || reply.approval.is_some()
}

pub fn control_request_live(reply: &ControlReply) -> bool {
    if let Some(approval) = &reply.approval {
        return !approval.abandoned();
    }
    reply
        .pending
        .as_ref()
        .is_some_and(|pending| !pending.abandoned())
}

pub fn is_control_hello(reply: &ControlReply) -> bool {
    reply.approval.is_some()
}

pub fn control_hello_name(reply: &ControlReply) -> String {
    reply
        .approval
        .as_ref()
        .map(|approval| approval.name().to_owned())
        .unwrap_or_default()
}

pub fn control_hello_version(reply: &ControlReply) -> String {
    reply
        .approval
        .as_ref()
        .map(|approval| approval.version().to_owned())
        .unwrap_or_default()
}

pub fn decide_control_hello(reply: &mut ControlReply, allow: bool) {
    if let Some(approval) = reply.approval.take() {
        approval.decide(allow);
    }
}

pub fn control_approval_timeout_ms() -> u64 {
    u64::try_from(control::ipc::APPROVAL_TIMEOUT.as_millis()).unwrap_or(u64::MAX)
}

pub fn control_client_label(text: &str) -> String {
    control::ipc::client_label(text)
}

fn control_host() -> Option<Arc<control::ipc::Host>> {
    control_slot().host.clone()
}

pub fn active_control_client() -> String {
    control_host()
        .and_then(|host| host.active_client())
        .unwrap_or_default()
}

pub fn revoke_control_client(name: &str) {
    if let Some(host) = control_host() {
        host.revoke(name);
    }
}

pub fn answer_control_request(
    reply: &mut ControlReply,
    workspace: &mut Workspace,
    window_id: u64,
    profile: &str,
    shared: &[ffi::SharedTabRecord],
) -> ffi::ControlPlan {
    use control::TabAction;
    use ffi::TabActionKind as Kind;
    let mut plan = ffi::ControlPlan {
        changed: false,
        show_agent: false,
        action: Kind::Answered,
        item: 0,
        space: 0,
        timeout_ms: 0,
        url: String::new(),
        items: Vec::new(),
        quiet: false,
        script: String::new(),
        console_level: String::new(),
        diagnostic_limit: 0,
        diagnostic_clear: false,
        console_keep: false,
        network_errors_only: false,
        dialog_accept: false,
        dialog_has_text: false,
        dialog_text: String::new(),
        viewport_reset: false,
        viewport_width: 0,
        viewport_height: 0,
        viewport_scale: 0.0,
        viewport_mobile: false,
        shared: false,
        profile_dir: String::new(),
        shared_items: Vec::new(),
    };
    let Some(pending) = reply.pending.take() else {
        return plan;
    };
    // Showing the agent Space is a UI effect the workspace alone can't do.
    let show_agent = pending.request().command == "space.show_agent";
    reply.profile = control::profile_tag(profile);
    let shared_tabs: Vec<control::SharedTab> = shared
        .iter()
        .map(|entry| control::SharedTab {
            item: entry.item,
            profile_tag: control::profile_tag(&entry.profile_dir),
            space: entry.space.clone(),
        })
        .collect();
    let before = workspace.0.snapshot();
    let routed = control::in_profile(&reply.profile, || {
        control::route_with_shared(&mut workspace.0, window_id, pending.request(), &shared_tabs)
    });
    plan.changed = workspace.0.snapshot() != before;
    let (shared_tag, action) = match routed {
        control::Routed::Answered(response) => {
            plan.show_agent =
                show_agent && matches!(&response.outcome, control::Outcome::Success { .. });
            if plan.changed {
                reply.answered = Some((pending, response));
            } else {
                pending.reply(response);
            }
            return plan;
        }
        control::Routed::Tab(action) => (None, action),
        control::Routed::SharedTab {
            profile_tag,
            action,
        } => (Some(profile_tag), action),
    };
    if let Some(tag) = shared_tag {
        let dir = shared
            .iter()
            .find(|entry| control::profile_tag(&entry.profile_dir) == tag)
            .map(|entry| entry.profile_dir.clone())
            .unwrap_or_else(|| profile.to_owned());
        plan.shared = true;
        plan.profile_dir = dir;
        reply.profile = tag;
    }
    reply.pending = Some(pending);
    (plan.action, plan.item) = match action {
        TabAction::List {
            items,
            shared: listed_shared,
        } => {
            plan.items = items;
            plan.shared_items = listed_shared
                .into_iter()
                .map(|entry| {
                    let profile_dir = shared
                        .iter()
                        .find(|raw| {
                            raw.item == entry.item
                                && control::profile_tag(&raw.profile_dir) == entry.profile_tag
                        })
                        .map(|raw| raw.profile_dir.clone())
                        .unwrap_or_else(|| profile.to_owned());
                    ffi::SharedTabRecord {
                        item: entry.item,
                        profile_dir,
                        space: entry.space,
                    }
                })
                .collect();
            (Kind::List, 0)
        }
        TabAction::Open { space_id, url } => {
            (plan.space, plan.url) = (space_id, url);
            (Kind::Open, 0)
        }
        TabAction::Navigate { item, url } => {
            plan.url = url;
            (Kind::Navigate, item)
        }
        TabAction::Activate { item } => (Kind::Activate, item),
        TabAction::Close { item } => (Kind::Close, item),
        TabAction::Back { item } => (Kind::Back, item),
        TabAction::Forward { item } => (Kind::Forward, item),
        TabAction::Reload { item } => (Kind::Reload, item),
        TabAction::Snapshot { item } => (Kind::Snapshot, item),
        TabAction::Text(query) => {
            let item = query.item;
            reply.text = Some(query);
            (Kind::Text, item)
        }
        TabAction::Screenshot { item } => (Kind::Screenshot, item),
        TabAction::Wait { item, timeout_ms } => {
            plan.timeout_ms = timeout_ms;
            (Kind::Wait, item)
        }
        TabAction::Act(action) => {
            let item = action.item;
            reply.action = Some(action);
            (Kind::Act, item)
        }
        TabAction::Batch {
            item,
            actions,
            quiet,
        } => {
            // The browser takes them one at a time with begin_batch_action.
            reply.batch = Some(actions.into());
            plan.quiet = quiet;
            (Kind::Batch, item)
        }
        TabAction::Eval { item, script } => {
            plan.script = script;
            (Kind::Eval, item)
        }
        TabAction::Console {
            item,
            level,
            limit,
            clear,
            keep,
        } => {
            plan.console_level = level;
            plan.diagnostic_limit = limit;
            plan.diagnostic_clear = clear;
            plan.console_keep = keep;
            (Kind::Console, item)
        }
        TabAction::Network {
            item,
            errors_only,
            limit,
            clear,
        } => {
            plan.network_errors_only = errors_only;
            plan.diagnostic_limit = limit;
            plan.diagnostic_clear = clear;
            (Kind::Network, item)
        }
        TabAction::Dialog { item, accept, text } => {
            plan.dialog_accept = accept;
            plan.dialog_has_text = text.is_some();
            plan.dialog_text = text.unwrap_or_default();
            (Kind::Dialog, item)
        }
        TabAction::Viewport {
            item,
            reset,
            width,
            height,
            scale,
            mobile,
        } => {
            plan.viewport_reset = reset;
            plan.viewport_width = width;
            plan.viewport_height = height;
            plan.viewport_scale = scale;
            plan.viewport_mobile = mobile;
            (Kind::Viewport, item)
        }
    };
    plan
}

pub fn send_control_answer(reply: &mut ControlReply) {
    if let Some((pending, response)) = reply.answered.take() {
        pending.reply(response);
    }
}

pub fn answer_tab_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    tabs: Vec<ffi::TabStateRecord>,
) {
    use ffi::TabStatus as Status;
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let tabs: Vec<control::TabState> = tabs.into_iter().map(tab_state).collect();
    let reason = reason.to_owned();
    let result = match status {
        Status::Done => control::TabResult::Done(tabs),
        Status::NotCommitted => control::TabResult::Unknown { reason, tabs },
        other => control::TabResult::Failed(failure(other, reason)),
    };
    let response = control::in_profile(&reply.profile, || {
        control::tab_response(pending.request(), result)
    });
    pending.reply(response);
}

fn tab_state(tab: ffi::TabStateRecord) -> control::TabState {
    use control::dialog::DialogKind;
    let dialog = match tab.dialog.as_str() {
        "alert" => Some(DialogKind::Alert),
        "confirm" => Some(DialogKind::Confirm),
        "prompt" => Some(DialogKind::Prompt),
        _ => None,
    }
    .map(|kind| control::dialog::PageDialog {
        kind,
        message: tab.dialog_message,
        default_text: tab.dialog_default,
        blocking: tab.dialog_blocking,
    });
    let profile_tag = if tab.shared {
        Some(control::profile_tag(&tab.profile_dir))
    } else {
        None
    };
    control::TabState {
        item: tab.item,
        url: tab.url,
        title: tab.title,
        loading: tab.loading,
        can_go_back: tab.can_go_back,
        can_go_forward: tab.can_go_forward,
        shared: tab.shared,
        space: tab.space,
        profile_tag,
        dialog,
    }
}

fn failure(status: ffi::TabStatus, reason: String) -> control::Outcome {
    use ffi::TabStatus as Status;
    match status {
        Status::Denied => control::Outcome::Denied { reason },
        Status::Stale => control::Outcome::Stale { reason },
        Status::TimedOut => control::Outcome::Timeout,
        Status::NotCommitted => control::Outcome::OutcomeUnknown { reason, data: None },
        _ => control::Outcome::Invalid { reason },
    }
}

pub fn control_navigation_wait_ms() -> u64 {
    control::NAVIGATION_WAIT_MS
}

/// References of the latest snapshot of each recent main document.
static SNAPSHOTS: Mutex<control::snapshot::SnapshotStore> =
    Mutex::new(control::snapshot::SnapshotStore::new());

#[allow(clippy::too_many_arguments)]
pub fn answer_snapshot_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    tab: ffi::TabStateRecord,
    document: u64,
    root: i32,
    focus: i32,
    source_truncated: bool,
    nodes: Vec<ffi::AxNodeRecord>,
) {
    use control::snapshot::{SnapshotPage, SnapshotResult};
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let result = if status == ffi::TabStatus::Done {
        let nodes = nodes.into_iter().map(ax_node).collect();
        SnapshotResult::Done(SnapshotPage {
            tab: tab_state(tab),
            document,
            root,
            focus,
            source_truncated,
            nodes,
        })
    } else {
        SnapshotResult::Failed(failure(status, reason.to_owned()))
    };
    let mut store = SNAPSHOTS.lock().unwrap_or_else(PoisonError::into_inner);
    let response = control::in_profile(&reply.profile, || {
        control::snapshot::snapshot_response(pending.request(), result, &mut store)
    });
    drop(store);
    pending.reply(response);
}

pub fn answer_screenshot_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    shot: ffi::ScreenshotRecord,
) {
    use control::{ScreenshotData, ScreenshotResult};
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let result = if status == ffi::TabStatus::Done {
        ScreenshotResult::Done(ScreenshotData {
            item: shot.item,
            url: shot.url,
            title: shot.title,
            mime_type: shot.mime_type,
            width: shot.width,
            height: shot.height,
            data_base64: shot.data_base64,
        })
    } else {
        ScreenshotResult::Failed(failure(status, reason.to_owned()))
    };
    let response = control::in_profile(&reply.profile, || {
        control::screenshot_response(pending.request(), result)
    });
    pending.reply(response);
}

pub fn answer_eval_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    result: ffi::EvalRecord,
) {
    use control::{EvalData, EvalResult};
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let outcome = if status == ffi::TabStatus::Done {
        EvalResult::Done(EvalData {
            item: result.item,
            url: result.url,
            title: result.title,
            ok: result.ok,
            value_json: result.value_json,
            error: result.error,
        })
    } else {
        EvalResult::Failed(failure(status, reason.to_owned()))
    };
    let response = control::in_profile(&reply.profile, || {
        control::eval_response(pending.request(), outcome)
    });
    pending.reply(response);
}

pub fn control_eval_timeout_ms() -> u64 {
    control::EVAL_TIMEOUT_MS
}

pub fn control_eval_max_result_bytes() -> usize {
    control::MAX_EVAL_RESULT_BYTES
}

/// Sends a page.console or page.network answer if it fits one frame. A larger
/// one becomes an error that says how to get a smaller answer. Returns whether
/// the entries went out to a client that still waits.
fn send_diagnostics(pending: control::ipc::Pending, response: control::Response) -> bool {
    let limit = control::ipc::MAX_FRAME_BYTES;
    let size = serde_json::to_vec(&response).map_or(usize::MAX, |body| body.len());
    if size > limit {
        let response = control::answer_outcome(
            pending.request(),
            control::Outcome::Invalid {
                reason: format!(
                    "The entries exceed the {limit}-byte frame limit, and none were cleared; \
                     run it again with a smaller limit"
                ),
            },
        );
        pending.reply(response);
        return false;
    }
    let waiting = !pending.abandoned();
    pending.reply(response);
    waiting
}

pub fn answer_console_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    result: ffi::ConsoleRecord,
) -> bool {
    use control::{ConsoleData, ConsoleEntry, ConsoleResult};
    let Some(pending) = reply.pending.take() else {
        return false;
    };
    let outcome = if status == ffi::TabStatus::Done {
        ConsoleResult::Done(ConsoleData {
            item: result.item,
            url: result.url,
            title: result.title,
            entries: result
                .entries
                .into_iter()
                .map(|entry| ConsoleEntry {
                    level: entry.level,
                    text: entry.text,
                    source: entry.source,
                    line: entry.line,
                    timestamp_ms: entry.timestamp_ms,
                })
                .collect(),
            dropped: result.dropped,
            cleared: result.cleared,
        })
    } else {
        ConsoleResult::Failed(failure(status, reason.to_owned()))
    };
    let response = control::in_profile(&reply.profile, || {
        control::console_response(pending.request(), outcome)
    });
    send_diagnostics(pending, response)
}

pub fn answer_network_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    result: ffi::NetworkRecord,
) -> bool {
    use control::{NetworkData, NetworkEntry, NetworkResult};
    let Some(pending) = reply.pending.take() else {
        return false;
    };
    let outcome = if status == ffi::TabStatus::Done {
        NetworkResult::Done(NetworkData {
            item: result.item,
            url: result.url,
            title: result.title,
            entries: result
                .entries
                .into_iter()
                .map(|entry| NetworkEntry {
                    method: entry.method,
                    url: entry.url,
                    status: entry.status,
                    net_error: entry.net_error,
                    error_text: entry.error_text,
                    resource_type: entry.resource_type,
                    duration_ms: entry.duration_ms,
                    timestamp_ms: entry.timestamp_ms,
                })
                .collect(),
            dropped: result.dropped,
            cleared: result.cleared,
        })
    } else {
        NetworkResult::Failed(failure(status, reason.to_owned()))
    };
    let response = control::in_profile(&reply.profile, || {
        control::network_response(pending.request(), outcome)
    });
    send_diagnostics(pending, response)
}

pub fn answer_viewport_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    result: ffi::ViewportRecord,
) {
    use control::{ViewportData, ViewportResult};
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let outcome = if status == ffi::TabStatus::Done {
        ViewportResult::Done(ViewportData {
            item: result.item,
            url: result.url,
            title: result.title,
            reset: result.reset,
            width: result.width,
            height: result.height,
            scale: result.scale,
            mobile: result.mobile,
        })
    } else {
        ViewportResult::Failed(failure(status, reason.to_owned()))
    };
    let response = control::in_profile(&reply.profile, || {
        control::viewport_response(pending.request(), outcome)
    });
    pending.reply(response);
}

#[allow(clippy::too_many_arguments)]
pub fn answer_text_request(
    reply: &mut ControlReply,
    status: ffi::TabStatus,
    reason: &str,
    tab: ffi::TabStateRecord,
    document: u64,
    root: i32,
    source_truncated: bool,
    nodes: Vec<ffi::AxNodeRecord>,
) {
    use control::snapshot::{SnapshotPage, SnapshotResult};
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let Some(query) = reply.text.take() else {
        let response = control::answer_outcome(
            pending.request(),
            control::Outcome::Invalid {
                reason: String::from("page.text lost its parameters; run it again"),
            },
        );
        pending.reply(response);
        return;
    };
    let result = if status == ffi::TabStatus::Done {
        SnapshotResult::Done(SnapshotPage {
            tab: tab_state(tab),
            document,
            root,
            focus: 0,
            source_truncated,
            nodes: nodes.into_iter().map(ax_node).collect(),
        })
    } else {
        SnapshotResult::Failed(failure(status, reason.to_owned()))
    };
    let store = SNAPSHOTS.lock().unwrap_or_else(PoisonError::into_inner);
    let response = control::in_profile(&reply.profile, || {
        control::text::text_response(pending.request(), &query, result, &store)
    });
    drop(store);
    pending.reply(response);
}

fn ax_node(node: ffi::AxNodeRecord) -> control::snapshot::AxNode {
    use control::snapshot::{AxNode, Checked};
    AxNode {
        id: node.id,
        role: node.role,
        name: node.name,
        value: node.value,
        url: node.url,
        children: node.children,
        level: node.level,
        focusable: node.focusable,
        clickable: node.clickable,
        invisible: node.invisible,
        ignored: node.ignored,
        checked: match node.checked {
            1 => Checked::Yes,
            2 => Checked::Mixed,
            _ => Checked::No,
        },
        expanded: match node.expanded {
            1 => Some(true),
            2 => Some(false),
            _ => None,
        },
        disabled: node.disabled,
        selected: node.selected,
        required: node.required,
        protected: node.is_protected,
        editable: node.editable,
        read_only: node.read_only,
    }
}

fn key_record(key: control::actions::KeySpec) -> ffi::KeyRecord {
    ffi::KeyRecord {
        key: key.key,
        code: key.code,
        text: key.text,
        shift: key.shift,
        key_code: key.key_code,
    }
}

pub fn begin_page_action(reply: &mut ControlReply, document: u64) -> ffi::ActionStart {
    begin_action(reply, document)
}

pub fn begin_batch_action(reply: &mut ControlReply, document: u64) -> ffi::ActionStart {
    let last = match reply.batch.as_ref().map(VecDeque::len) {
        Some(1) => true,
        Some(0) | None => {
            refuse_control_request(reply, "The batch has no actions left; run page.snapshot");
            return ffi::ActionStart {
                ok: false,
                kind: ffi::PageActKind::Click,
                node: 0,
                focus_first: false,
                text: String::new(),
                value: String::new(),
                paths: Vec::new(),
                key: key_record(control::actions::KeySpec::default()),
                quiet: true,
                last: true,
            };
        }
        Some(_) => false,
    };
    let Some(action) = reply.batch.as_mut().and_then(VecDeque::pop_front) else {
        refuse_control_request(reply, "The batch has no actions left; run page.snapshot");
        return ffi::ActionStart {
            ok: false,
            kind: ffi::PageActKind::Click,
            node: 0,
            focus_first: false,
            text: String::new(),
            value: String::new(),
            paths: Vec::new(),
            key: key_record(control::actions::KeySpec::default()),
            quiet: true,
            last: true,
        };
    };
    reply.action = Some(action);
    let mut start = begin_action(reply, document);
    start.last = last;
    start
}

/// Prepares `reply.action` against the latest snapshot of `document` and
/// describes it to the browser. Answers the request itself when the action
/// can't begin. A batch's steps share one reply, so each one starts here.
fn begin_action(reply: &mut ControlReply, document: u64) -> ffi::ActionStart {
    use control::actions::ActKind;
    let mut start = ffi::ActionStart {
        ok: false,
        kind: ffi::PageActKind::Click,
        node: 0,
        focus_first: false,
        text: String::new(),
        value: String::new(),
        paths: Vec::new(),
        key: key_record(control::actions::KeySpec::default()),
        quiet: false,
        last: false,
    };
    if reply.pending.is_none() || reply.action.is_none() {
        refuse_control_request(reply, "No page action to begin");
        return start;
    }
    let (Some(pending), Some(action)) = (reply.pending.as_ref(), reply.action.as_ref()) else {
        return start;
    };
    let mut store = SNAPSHOTS.lock().unwrap_or_else(PoisonError::into_inner);
    match control::actions::prepare(&mut store, document, action) {
        Ok(prepared) => {
            start.ok = true;
            start.node = prepared.node;
            start.focus_first = prepared.focus_first;
            start.quiet = action.quiet;
            reply.taken = Some(prepared.taken);
            start.kind = match &action.kind {
                ActKind::Click => ffi::PageActKind::Click,
                ActKind::DoubleClick => ffi::PageActKind::DoubleClick,
                ActKind::Hover => ffi::PageActKind::Hover,
                ActKind::Focus => ffi::PageActKind::Focus,
                ActKind::ScrollIntoView => ffi::PageActKind::ScrollIntoView,
                ActKind::Fill { text } => {
                    start.text = text.clone();
                    ffi::PageActKind::Fill
                }
                ActKind::Select { value } => {
                    start.value = value.clone();
                    ffi::PageActKind::Select
                }
                ActKind::Press { key } => {
                    start.key = key_record(key.clone());
                    ffi::PageActKind::Press
                }
                ActKind::Scroll { direction } => {
                    start.text = direction.as_str().to_owned();
                    ffi::PageActKind::Scroll
                }
                ActKind::Upload { paths } => {
                    start.paths = paths.clone();
                    ffi::PageActKind::Upload
                }
            };
        }
        Err(outcome) => {
            drop(store);
            let response = control::answer_outcome(pending.request(), outcome);
            if let Some(pending) = reply.pending.take() {
                pending.reply(response);
            }
        }
    }
    start
}

pub fn choose_select_option(
    reply: &mut ControlReply,
    options: Vec<ffi::SelectOptionRecord>,
) -> ffi::ChoiceResult {
    use control::actions::{ActKind, SelectOption};
    let wanted = match reply.action.as_ref().map(|action| &action.kind) {
        Some(ActKind::Select { value }) => value.clone(),
        _ => String::new(),
    };
    let options: Vec<SelectOption> = options
        .into_iter()
        .map(|option| SelectOption {
            value: option.value,
            text: option.text,
            disabled: option.disabled,
        })
        .collect();
    match control::actions::choose_option(&options, &wanted) {
        Ok(value) => ffi::ChoiceResult { ok: true, value },
        Err(outcome) => {
            finish_action(reply, control::actions::ActionResult::Refused(outcome));
            ffi::ChoiceResult {
                ok: false,
                value: String::new(),
            }
        }
    }
}

fn finish_action(reply: &mut ControlReply, result: control::actions::ActionResult) {
    reply.action = None;
    reply.batch = None;
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let taken = reply.taken.take().unwrap_or_default();
    let mut store = SNAPSHOTS.lock().unwrap_or_else(PoisonError::into_inner);
    let response = control::in_profile(&reply.profile, || {
        control::actions::action_response(pending.request(), result, taken, &mut store)
    });
    drop(store);
    pending.reply(response);
}

#[allow(clippy::too_many_arguments)]
pub fn answer_action_request(
    reply: &mut ControlReply,
    status: ffi::ActionStatus,
    reason: &str,
    tab: ffi::TabStateRecord,
    navigated: bool,
    settled: bool,
    document: u64,
    root: i32,
    focus: i32,
    source_truncated: bool,
    nodes: Vec<ffi::AxNodeRecord>,
) {
    use control::actions::ActionResult;
    use ffi::ActionStatus as Status;
    let reason = reason.to_owned();
    let result = match status {
        Status::Done => ActionResult::Done {
            page: control::snapshot::SnapshotPage {
                tab: tab_state(tab),
                document,
                root,
                focus,
                source_truncated,
                nodes: nodes.into_iter().map(ax_node).collect(),
            },
            navigated,
            settled,
        },
        Status::Refused => ActionResult::Refused(control::Outcome::Invalid { reason }),
        Status::Stale => ActionResult::Refused(control::Outcome::Stale { reason }),
        Status::TimedOut => ActionResult::Refused(control::Outcome::Timeout),
        Status::Dialog => ActionResult::Dialog {
            tab: tab_state(tab),
            navigated,
            note: reason,
        },
        _ => ActionResult::Unknown {
            reason,
            tab: tab_state(tab),
            navigated,
        },
    };
    finish_action(reply, result);
}

pub fn answer_quiet_action(
    reply: &mut ControlReply,
    status: ffi::ActionStatus,
    reason: &str,
    tab: ffi::TabStateRecord,
    navigated: bool,
) {
    use control::actions::ActionResult;
    use ffi::ActionStatus as Status;
    let reason = reason.to_owned();
    match status {
        Status::Done => {
            // The revision stays the latest one, since a quiet action leaves
            // the snapshot's references in place.
            let revision = reply
                .action
                .as_ref()
                .map(|action| action.revision.clone())
                .unwrap_or_default();
            finish_action(
                reply,
                ActionResult::Quiet {
                    tab: tab_state(tab),
                    revision,
                    navigated,
                },
            );
        }
        other => answer_action_request(
            reply,
            other,
            &reason,
            tab,
            navigated,
            false,
            0,
            0,
            0,
            false,
            Vec::new(),
        ),
    }
}

pub fn control_action_limits() -> ffi::ActionLimits {
    use control::actions as limits;
    ffi::ActionLimits {
        action_wait_ms: limits::ACTION_WAIT_MS,
        settle_cap_ms: limits::SETTLE_CAP_MS,
        snapshot_timeout_ms: limits::ACTION_SNAPSHOT_TIMEOUT_MS,
        max_select_options: limits::MAX_SELECT_OPTIONS,
    }
}

pub fn control_snapshot_timeout_ms() -> u64 {
    control::snapshot::SNAPSHOT_TIMEOUT_MS
}

pub fn control_snapshot_max_nodes() -> usize {
    control::snapshot::MAX_SNAPSHOT_NODES
}

pub fn refuse_for_dialog(reply: &mut ControlReply, tab: ffi::TabStateRecord) {
    let Some(pending) = reply.pending.take() else {
        return;
    };
    let outcome = match tab_state(tab).dialog {
        Some(open) => control::dialog::blocked(&open),
        None => control::Outcome::Invalid {
            reason: String::from("The page's dialog closed; run the command again"),
        },
    };
    let response = control::answer_outcome(pending.request(), outcome);
    pending.reply(response);
}

pub fn refuse_control_request(reply: &mut ControlReply, reason: &str) {
    if let Some((pending, _)) = reply.answered.take() {
        let response = control::deny(pending.request(), reason);
        pending.reply(response);
    }
    if let Some(approval) = reply.approval.take() {
        approval.refuse(reason);
    }
    if let Some(pending) = reply.pending.take() {
        let response = control::deny(pending.request(), reason);
        pending.reply(response);
    }
}

pub fn stop_control_host() {
    let host = {
        let mut slot = control_slot();
        slot.epoch = slot.epoch.wrapping_add(1);
        slot.host.take()
    };
    if let Some(host) = host {
        host.stop();
    }
}

pub fn control_hint_path() -> String {
    control::ipc::default_dir()
        .filter(|dir| control::ipc::ensure_private_dir(dir).is_ok())
        .and_then(|dir| {
            dir.join(control::ipc::HINT_FILE)
                .into_os_string()
                .into_string()
                .ok()
        })
        .unwrap_or_default()
}

pub fn take_control_hint() -> bool {
    control::ipc::default_dir().is_some_and(|dir| control::ipc::take_hint(&dir))
}

fn boost_color_mode_to_ffi(mode: boosts::ColorMode) -> ffi::BoostColorMode {
    match mode {
        boosts::ColorMode::None => ffi::BoostColorMode::None,
        boosts::ColorMode::Invert => ffi::BoostColorMode::Invert,
        boosts::ColorMode::Palette => ffi::BoostColorMode::Palette,
    }
}

fn boost_color_mode_from_ffi(mode: ffi::BoostColorMode) -> boosts::ColorMode {
    match mode {
        ffi::BoostColorMode::Invert => boosts::ColorMode::Invert,
        ffi::BoostColorMode::Palette => boosts::ColorMode::Palette,
        _ => boosts::ColorMode::None,
    }
}

fn boost_font_to_ffi(font: boosts::FontPreset) -> ffi::BoostFontPreset {
    match font {
        boosts::FontPreset::Default => ffi::BoostFontPreset::Default,
        boosts::FontPreset::SystemSans => ffi::BoostFontPreset::SystemSans,
        boosts::FontPreset::SystemSerif => ffi::BoostFontPreset::SystemSerif,
        boosts::FontPreset::SystemMono => ffi::BoostFontPreset::SystemMono,
        boosts::FontPreset::Rounded => ffi::BoostFontPreset::Rounded,
        boosts::FontPreset::Geometric => ffi::BoostFontPreset::Geometric,
        boosts::FontPreset::Humanist => ffi::BoostFontPreset::Humanist,
        boosts::FontPreset::Grotesk => ffi::BoostFontPreset::Grotesk,
        boosts::FontPreset::Didone => ffi::BoostFontPreset::Didone,
        boosts::FontPreset::SlabSerif => ffi::BoostFontPreset::SlabSerif,
        boosts::FontPreset::ClassicSerif => ffi::BoostFontPreset::ClassicSerif,
        boosts::FontPreset::Typewriter => ffi::BoostFontPreset::Typewriter,
        boosts::FontPreset::Handwritten => ffi::BoostFontPreset::Handwritten,
        boosts::FontPreset::Condensed => ffi::BoostFontPreset::Condensed,
        boosts::FontPreset::Wide => ffi::BoostFontPreset::Wide,
        boosts::FontPreset::Comic => ffi::BoostFontPreset::Comic,
    }
}

fn boost_font_from_ffi(font: ffi::BoostFontPreset) -> boosts::FontPreset {
    match font {
        ffi::BoostFontPreset::SystemSans => boosts::FontPreset::SystemSans,
        ffi::BoostFontPreset::SystemSerif => boosts::FontPreset::SystemSerif,
        ffi::BoostFontPreset::SystemMono => boosts::FontPreset::SystemMono,
        ffi::BoostFontPreset::Rounded => boosts::FontPreset::Rounded,
        ffi::BoostFontPreset::Geometric => boosts::FontPreset::Geometric,
        ffi::BoostFontPreset::Humanist => boosts::FontPreset::Humanist,
        ffi::BoostFontPreset::Grotesk => boosts::FontPreset::Grotesk,
        ffi::BoostFontPreset::Didone => boosts::FontPreset::Didone,
        ffi::BoostFontPreset::SlabSerif => boosts::FontPreset::SlabSerif,
        ffi::BoostFontPreset::ClassicSerif => boosts::FontPreset::ClassicSerif,
        ffi::BoostFontPreset::Typewriter => boosts::FontPreset::Typewriter,
        ffi::BoostFontPreset::Handwritten => boosts::FontPreset::Handwritten,
        ffi::BoostFontPreset::Condensed => boosts::FontPreset::Condensed,
        ffi::BoostFontPreset::Wide => boosts::FontPreset::Wide,
        ffi::BoostFontPreset::Comic => boosts::FontPreset::Comic,
        _ => boosts::FontPreset::Default,
    }
}

fn boost_text_transform_to_ffi(tt: boosts::TextTransform) -> ffi::BoostTextTransform {
    match tt {
        boosts::TextTransform::None => ffi::BoostTextTransform::None,
        boosts::TextTransform::Uppercase => ffi::BoostTextTransform::Uppercase,
        boosts::TextTransform::Lowercase => ffi::BoostTextTransform::Lowercase,
        boosts::TextTransform::Capitalize => ffi::BoostTextTransform::Capitalize,
    }
}

fn boost_text_transform_from_ffi(tt: ffi::BoostTextTransform) -> boosts::TextTransform {
    match tt {
        ffi::BoostTextTransform::Uppercase => boosts::TextTransform::Uppercase,
        ffi::BoostTextTransform::Lowercase => boosts::TextTransform::Lowercase,
        ffi::BoostTextTransform::Capitalize => boosts::TextTransform::Capitalize,
        _ => boosts::TextTransform::None,
    }
}

fn boost_appearance_to_ffi(appearance: &boosts::BoostAppearance) -> ffi::BoostAppearanceRecord {
    let palette = match appearance.palette {
        Some(p) => ffi::BoostPaletteRecord {
            set: true,
            background: p.background,
            text: p.text,
            accent: p.accent,
            contrast: p.contrast,
            brightness: p.brightness,
            saturation: p.saturation,
            tint_strength: p.tint_strength,
        },
        None => ffi::BoostPaletteRecord {
            set: false,
            background: 0,
            text: 0,
            accent: 0,
            contrast: 50,
            brightness: 50,
            saturation: 50,
            tint_strength: 50,
        },
    };
    ffi::BoostAppearanceRecord {
        color_mode: boost_color_mode_to_ffi(appearance.color_mode),
        palette,
        font: boost_font_to_ffi(appearance.font),
        text_scale_pct: appearance.text_scale_pct,
        text_transform: boost_text_transform_to_ffi(appearance.text_transform),
    }
}

fn boost_appearance_from_ffi(record: ffi::BoostAppearanceRecord) -> boosts::BoostAppearance {
    let palette = if record.palette.set {
        Some(boosts::BoostPalette {
            background: record.palette.background,
            text: record.palette.text,
            accent: record.palette.accent,
            contrast: record.palette.contrast,
            brightness: record.palette.brightness,
            saturation: record.palette.saturation,
            tint_strength: record.palette.tint_strength,
        })
    } else {
        None
    };
    boosts::BoostAppearance {
        color_mode: boost_color_mode_from_ffi(record.color_mode),
        palette,
        font: boost_font_from_ffi(record.font),
        text_scale_pct: record.text_scale_pct,
        text_transform: boost_text_transform_from_ffi(record.text_transform),
    }
}

fn boost_record_to_ffi(boost: &boosts::Boost) -> ffi::BoostRecord {
    let display_host = boost
        .origins
        .first()
        .and_then(|origin| boosts::display_host(origin))
        .unwrap_or_default();
    let has_inert_script = boost
        .script_payload
        .as_deref()
        .is_some_and(|s| !s.trim().is_empty());
    ffi::BoostRecord {
        id: boost.id,
        name: boost.name.clone(),
        origins: boost.origins.clone(),
        display_host,
        include_subdomains: boost.include_subdomains,
        apply_to_subframes: boost.apply_to_subframes,
        enabled: boost.enabled,
        version: boost.version,
        updated_secs: boost.updated_secs,
        appearance: boost_appearance_to_ffi(&boost.appearance),
        hidden_selectors: boost.hidden_selectors.clone(),
        custom_css: boost.custom_css.clone(),
        can_undo: !boost.revisions.is_empty(),
        has_inert_script,
    }
}

fn boost_bool_mutation(result: Result<bool, boosts::BoostsError>) -> ffi::MutationResult {
    match result {
        Ok(changed) => ffi::MutationResult {
            ok: true,
            id: u64::from(changed),
            error: String::new(),
        },
        Err(error) => ffi::MutationResult {
            ok: false,
            id: 0,
            error: error.to_string(),
        },
    }
}

pub fn boosts_limits() -> ffi::BoostLimits {
    ffi::BoostLimits {
        version: boosts::SNAPSHOT_VERSION,
        max_boosts: boosts::MAX_BOOSTS,
        max_name_bytes: boosts::MAX_NAME_BYTES,
        max_origins_per_boost: boosts::MAX_ORIGINS_PER_BOOST,
        max_origin_bytes: boosts::MAX_ORIGIN_BYTES,
        max_hidden_selectors: boosts::MAX_HIDDEN_SELECTORS,
        max_selector_bytes: boosts::MAX_SELECTOR_BYTES,
        max_custom_css_bytes: boosts::MAX_CUSTOM_CSS_BYTES,
        max_revisions: boosts::MAX_REVISIONS,
        max_file_bytes: boosts::MAX_FILE_BYTES,
    }
}

pub fn new_boost_store() -> Box<BoostStore> {
    Box::new(BoostStore(boosts::BoostStore::new()))
}

pub fn boosts_encode_json(store: &BoostStore) -> String {
    boosts::encode_snapshot(&store.0.snapshot())
}

pub fn boosts_restore_json(store: &mut BoostStore, bytes: &[u8]) -> ffi::BoostLoadResult {
    let snapshot = match boosts::decode_snapshot(bytes) {
        Ok(snapshot) => snapshot,
        Err(boosts::BoostsError::UnsupportedSnapshotVersion(v)) => {
            return ffi::BoostLoadResult {
                ok: false,
                damaged: false,
                error: boosts::BoostsError::UnsupportedSnapshotVersion(v).to_string(),
            };
        }
        Err(error) => {
            return ffi::BoostLoadResult {
                ok: false,
                damaged: true,
                error: error.to_string(),
            };
        }
    };
    match boosts::BoostStore::from_snapshot(snapshot) {
        Ok(restored) => {
            store.0 = restored;
            ffi::BoostLoadResult {
                ok: true,
                damaged: false,
                error: String::new(),
            }
        }
        Err(boosts::BoostsError::UnsupportedSnapshotVersion(v)) => ffi::BoostLoadResult {
            ok: false,
            damaged: false,
            error: boosts::BoostsError::UnsupportedSnapshotVersion(v).to_string(),
        },
        Err(error) => ffi::BoostLoadResult {
            ok: false,
            damaged: true,
            error: error.to_string(),
        },
    }
}

pub fn boosts_global_enabled(store: &BoostStore) -> bool {
    store.0.global_enabled()
}

pub fn boosts_set_global_enabled(store: &mut BoostStore, enabled: bool) -> bool {
    store.0.set_global_enabled(enabled)
}

pub fn boosts_list(store: &BoostStore, query: &str) -> Vec<ffi::BoostRecord> {
    store
        .0
        .search(query)
        .into_iter()
        .map(boost_record_to_ffi)
        .collect()
}

pub fn boosts_get(store: &BoostStore, id: u64) -> Vec<ffi::BoostRecord> {
    store
        .0
        .boost(id)
        .map(boost_record_to_ffi)
        .into_iter()
        .collect()
}

pub fn boosts_matching(
    store: &BoostStore,
    page_origin: &str,
    is_subframe: bool,
) -> Vec<ffi::BoostRecord> {
    store
        .0
        .matching_boosts(page_origin, is_subframe)
        .into_iter()
        .map(boost_record_to_ffi)
        .collect()
}

pub fn boosts_create(
    store: &mut BoostStore,
    name: &str,
    origins: Vec<String>,
    now_secs: u64,
) -> ffi::MutationResult {
    let refs: Vec<&str> = origins.iter().map(String::as_str).collect();
    match store.0.create_boost(name, &refs, now_secs) {
        Ok(id) => ffi::MutationResult {
            ok: true,
            id,
            error: String::new(),
        },
        Err(error) => ffi::MutationResult {
            ok: false,
            id: 0,
            error: error.to_string(),
        },
    }
}

pub fn boosts_rename(
    store: &mut BoostStore,
    id: u64,
    name: &str,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(store.0.rename_boost(id, name, now_secs))
}

pub fn boosts_set_enabled(
    store: &mut BoostStore,
    id: u64,
    enabled: bool,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(store.0.set_enabled(id, enabled, now_secs))
}

pub fn boosts_set_scope(
    store: &mut BoostStore,
    id: u64,
    origins: Vec<String>,
    include_subdomains: bool,
    apply_to_subframes: bool,
    now_secs: u64,
) -> ffi::MutationResult {
    let refs: Vec<&str> = origins.iter().map(String::as_str).collect();
    boost_bool_mutation(store.0.set_scope(
        id,
        &refs,
        include_subdomains,
        apply_to_subframes,
        now_secs,
    ))
}

pub fn boosts_set_appearance(
    store: &mut BoostStore,
    id: u64,
    appearance: ffi::BoostAppearanceRecord,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(
        store
            .0
            .set_appearance(id, boost_appearance_from_ffi(appearance), now_secs),
    )
}

pub fn boosts_add_hidden_selector(
    store: &mut BoostStore,
    id: u64,
    selector: &str,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(store.0.add_hidden_selector(id, selector, now_secs))
}

pub fn boosts_remove_hidden_selector(
    store: &mut BoostStore,
    id: u64,
    selector: &str,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(store.0.remove_hidden_selector(id, selector, now_secs))
}

pub fn boosts_clear_hidden_selectors(
    store: &mut BoostStore,
    id: u64,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(store.0.clear_hidden_selectors(id, now_secs))
}

pub fn boosts_set_custom_css(
    store: &mut BoostStore,
    id: u64,
    custom_css: &str,
    now_secs: u64,
) -> ffi::MutationResult {
    boost_bool_mutation(store.0.set_custom_css(id, custom_css, now_secs))
}

pub fn boosts_reset(store: &mut BoostStore, id: u64, now_secs: u64) -> ffi::MutationResult {
    boost_bool_mutation(store.0.reset_boost(id, now_secs))
}

pub fn boosts_undo(store: &mut BoostStore, id: u64, now_secs: u64) -> ffi::MutationResult {
    boost_bool_mutation(store.0.undo(id, now_secs))
}

pub fn boosts_delete(store: &mut BoostStore, id: u64) -> ffi::MutationResult {
    match store.0.delete_boost(id) {
        Ok(()) => ffi::MutationResult {
            ok: true,
            id: 1,
            error: String::new(),
        },
        Err(error) => ffi::MutationResult {
            ok: false,
            id: 0,
            error: error.to_string(),
        },
    }
}

pub fn boosts_compile_for_origin(
    store: &BoostStore,
    page_origin: &str,
    is_subframe: bool,
) -> String {
    store.0.compile_for_origin(page_origin, is_subframe)
}

pub fn boosts_compile_preview(
    appearance: ffi::BoostAppearanceRecord,
    hidden_selectors: Vec<String>,
    custom_css: &str,
) -> String {
    let preview = boosts::Boost {
        id: 0,
        name: String::new(),
        origins: Vec::new(),
        include_subdomains: false,
        apply_to_subframes: false,
        enabled: true,
        version: 1,
        updated_secs: 0,
        appearance: boost_appearance_from_ffi(appearance),
        hidden_selectors,
        custom_css: custom_css.to_owned(),
        script_payload: None,
        revisions: Vec::new(),
    };
    boosts::compile_boost_css(&preview)
}

pub fn boosts_inspect_css(css: &str) -> Vec<ffi::BoostCssFinding> {
    boosts::inspect_css(css)
        .into_iter()
        .map(|f| ffi::BoostCssFinding {
            line: f.line,
            reason: f.reason.to_string(),
        })
        .collect()
}

pub fn boosts_normalize_origin(raw: &str) -> String {
    boosts::normalize_origin(raw).unwrap_or_default()
}

pub fn feed_max_bytes() -> usize {
    feeds::MAX_FEED_BYTES
}

pub fn feed_max_title_bytes() -> usize {
    feeds::MAX_TITLE_BYTES
}

pub fn render_feed_viewer(
    content_type: &str,
    url: &str,
    body: &[u8],
    show_subscribe: bool,
    is_subscribed: bool,
    read_ids: &Vec<String>,
    unread_only: bool,
    command_token: &str,
    refuse_cookie_banners: bool,
) -> ffi::FeedRenderResult {
    let prefix_len = body.len().min(4096);
    if feeds::looks_like_feed(content_type, &body[..prefix_len]).is_none() {
        return ffi::FeedRenderResult {
            ok: false,
            title: String::new(),
            html: String::new(),
        };
    }
    let request_url = if url.is_empty() { None } else { Some(url) };
    let Ok(feed) = feeds::parse_feed(body, request_url) else {
        return ffi::FeedRenderResult {
            ok: false,
            title: String::new(),
            html: String::new(),
        };
    };
    let raw_source = String::from_utf8_lossy(body);
    let html = feeds::render_viewer_html(
        &feed,
        &raw_source,
        &feeds::RenderOptions {
            show_subscribe_slot: show_subscribe,
            is_subscribed,
            read_ids: read_ids.clone(),
            unread_only,
            command_token: command_token.to_owned(),
            refuse_cookie_banners,
        },
    );
    ffi::FeedRenderResult {
        ok: true,
        title: feed.title,
        html,
    }
}

pub fn feed_store_new() -> Box<FeedStore> {
    Box::new(FeedStore(feeds::FeedStore::new()))
}

pub fn feed_store_load_json(store: &mut FeedStore, bytes: &[u8]) -> bool {
    match feeds::FeedStore::decode_snapshot(bytes) {
        Ok(loaded) => {
            store.0 = loaded;
            true
        }
        Err(_) => false,
    }
}

pub fn feed_store_save_json(store: &FeedStore) -> String {
    store.0.encode_snapshot()
}

pub fn feed_store_is_subscribed(store: &FeedStore, feed_url: &str) -> bool {
    store.0.is_subscribed(feed_url)
}

pub fn feed_store_subscribe(
    store: &mut FeedStore,
    feed_url: &str,
    title: &str,
    site_url: &str,
    space_id: u64,
    now_secs: u64,
) -> ffi::MutationResult {
    let site = if site_url.is_empty() {
        None
    } else {
        Some(site_url)
    };
    match store.0.subscribe(feed_url, title, site, space_id, now_secs) {
        Ok(id) => ffi::MutationResult {
            ok: true,
            id,
            error: String::new(),
        },
        Err(error) => ffi::MutationResult {
            ok: false,
            id: 0,
            error: error.to_string(),
        },
    }
}

pub fn feed_store_unsubscribe_url(store: &mut FeedStore, feed_url: &str) -> bool {
    store.0.unsubscribe_by_url(feed_url)
}

pub fn feed_store_unread_count(store: &FeedStore, feed_url: &str) -> u32 {
    store.0.unread_count_by_url(feed_url)
}

pub fn feed_store_feed_urls(store: &FeedStore) -> Vec<String> {
    store
        .0
        .subscriptions()
        .iter()
        .map(|s| s.feed_url.clone())
        .collect()
}

pub fn feed_store_record_fetch(
    store: &mut FeedStore,
    feed_url: &str,
    body: &[u8],
    now_secs: u64,
) -> ffi::FeedFetchRecord {
    let mut record = ffi::FeedFetchRecord {
        ok: false,
        unread: 0,
        item_ids: Vec::new(),
        item_links: Vec::new(),
        read_ids: Vec::new(),
        unread_only: false,
    };
    let Ok(feed) = feeds::parse_feed(body, Some(feed_url)) else {
        return record;
    };
    let Some(unread) = store.0.record_fetch_by_url(feed_url, &feed, now_secs) else {
        return record;
    };
    record.ok = true;
    record.unread = unread;
    if let Some(sub) = store.0.find_by_url(feed_url) {
        record.read_ids = sub.read_ids.clone();
        record.unread_only = sub.unread_only;
    }
    for item in feed.items.iter().take(feeds::store::MAX_SEEN_IDS_PER_FEED) {
        record.item_ids.push(item.id.clone());
        record
            .item_links
            .push(item.link.clone().unwrap_or_default());
    }
    record
}

pub fn feed_store_mark_item_read(store: &mut FeedStore, feed_url: &str, item_id: &str) -> bool {
    store.0.mark_item_read(feed_url, item_id)
}

pub fn feed_store_mark_item_unread(store: &mut FeedStore, feed_url: &str, item_id: &str) -> bool {
    store.0.mark_item_unread(feed_url, item_id)
}

pub fn feed_store_set_unread_only(
    store: &mut FeedStore,
    feed_url: &str,
    unread_only: bool,
) -> bool {
    store.0.set_unread_only_by_url(feed_url, unread_only)
}

pub fn feed_store_mark_all_read_url(store: &mut FeedStore, feed_url: &str) -> bool {
    store.0.mark_all_read_by_url(feed_url)
}

pub fn feed_store_subscription_url(store: &FeedStore, feed_url: &str) -> String {
    store
        .0
        .find_by_url(feed_url)
        .map(|sub| sub.feed_url.clone())
        .unwrap_or_default()
}

pub fn feed_store_is_expanded(store: &FeedStore, feed_url: &str) -> bool {
    store.0.expanded_by_url(feed_url)
}

pub fn feed_store_set_expanded(store: &mut FeedStore, feed_url: &str, expanded: bool) -> bool {
    store.0.set_expanded_by_url(feed_url, expanded)
}

pub fn feed_store_is_item_read(store: &FeedStore, feed_url: &str, item_id: &str) -> bool {
    store.0.is_item_read(feed_url, item_id)
}

pub fn feed_store_live_entries(
    store: &FeedStore,
    feed_url: &str,
    body: &[u8],
) -> Vec<ffi::FeedLiveEntry> {
    let Ok(feed) = feeds::parse_feed(body, Some(feed_url)) else {
        return Vec::new();
    };
    store
        .0
        .live_entries(feed_url, &feed)
        .into_iter()
        .map(|entry| ffi::FeedLiveEntry {
            id: entry.id,
            title: entry.title,
            link: entry.link,
            unread: entry.unread,
        })
        .collect()
}
