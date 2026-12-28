//! Actions typed in the command bar, as in Arc. Typing an action's name, or a
//! word it goes by, offers it above the page results; a leading "/" lists only
//! actions. Each action runs a command the menus already run, so this module
//! only decides which actions to offer and in what order. It holds no state
//! and never touches live pages.

use crate::SpaceId;

/// The most query characters matched; longer text matches nothing.
pub const MAX_QUERY_CHARS: usize = 256;

/// The fewest characters that offer an action without the "/" prefix, so a
/// single typed letter keeps the bar for pages.
pub const MIN_TYPED_CHARS: usize = 2;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    PinTab,
    UnpinTab,
    NewSpace,
    /// Arc's New Folder…: a folder in the current Space, named on creation.
    NewFolder,
    ArchiveTab,
    CopyUrl,
    /// Move the selected tab into the Space's Favorites.
    FavoriteTab,
    /// Rename a Pin or Favorite, asking for the name.
    RenameTab,
    SplitView,
    /// Arc's directional splits: the new pane goes above, left, right or
    /// below the selected page.
    SplitTop,
    SplitLeft,
    SplitRight,
    SplitBottom,
    /// Shows another Space of this Profile.
    SwitchSpace(SpaceId),
    /// Back to the selected Pin's or Favorite's saved URL (BC-003).
    ResetTab,
    ReplacePinnedUrl,
    /// Arc's View menu: clear the current site's cookies, or its cache, and
    /// reload the page.
    ClearCookies,
    ClearCache,
    /// Collapse Pinned Tabs, or Expand Pinned Tabs while they are collapsed.
    TogglePinsCollapsed,
    /// Expand Current Split: the focused pane takes most of the window.
    ExpandSplit,
    /// A command a menu item or shortcut already runs, by its Arc name.
    Run(Command),
}

/// Browser commands the bar offers under Arc's names. The window runs each
/// as its menu item or shortcut does, and leaves out any it has disabled.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Command {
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
    /// Opens Settings > Search to manage Site Search shortcuts.
    SiteSearchSettings,
    /// The Library: Spaces, media, downloads, Boosts and the archive.
    OpenLibrary,
    ViewArchive,
    ViewMedia,
    ViewBoosts,
    StayOnTop,
    CopyUrlMarkdown,
    CopyUrlQuote,
    ClearBrowsingData,
    ReadingMode,
    /// Arc's Separate All Tabs: end the split and keep both tabs.
    RemoveSplitView,
    PasteAndMatchStyle,
    ReleaseNotes,
    SetDefaultBrowser,
    /// myarc.dev's issue tracker, for bugs and feedback.
    ReportBug,
    MuteTab,
    CollapseAllFolders,
    ExpandAllFolders,
    /// The Boost editor for the page's site, on its Boost or a new one.
    EditBoost,
    /// Turns every Boost in the Profile off, or back on.
    ToggleBoosts,
    /// The ad blocker's switch for the page's site.
    AdBlocking,
    /// Copies a picture of the page.
    CaptureScreenshot,
    /// Empties the archive, after asking.
    ClearArchive,
    /// Archives the Space's Today tabs.
    ClearToday,
    CloseDuplicateTabs,
    /// Shows the current tab's row, opening its folder.
    RevealTab,
    EditSpaceTheme,
    RenameSpace,
    ManageSpaces,
    /// The window offers only the side the sidebar is not on.
    SidebarLeft,
    SidebarRight,
    /// Opens myarc.dev's list of shortcuts.
    KeyboardShortcuts,
    OpenTaskManager,
    /// Opens myarc.dev's page on what myArc keeps and sends.
    PrivacyPolicy,
    /// Export Pins and Favorites…: saves them as a bookmarks file other
    /// browsers import.
    ExportPins,
    /// Listed as Switch to Light Mode while the window is dark.
    DarkMode,
    LightMode,
    Quit,
}

/// Each command's title, whether it needs a page, and the other words it
/// answers to, in the order "/" lists them after the window's actions.
const COMMANDS: &[(Command, &str, bool, &[&str])] = &[
    (Command::PrivacyPolicy, "Privacy Policy", false, &["data"]),
    (
        Command::Settings,
        "Search Settings",
        false,
        &["open", "preferences", "options"],
    ),
    (
        Command::DarkMode,
        "Switch to Dark Mode",
        false,
        &["appearance", "theme"],
    ),
    (
        Command::SiteSearchSettings,
        "Site Search Settings",
        false,
        &["custom search", "shortcuts"],
    ),
    (Command::NextSpace, "Select Next Space", false, &[]),
    (Command::PreviousSpace, "Select Previous Space", false, &[]),
    (Command::DuplicateTab, "Duplicate Current Tab", true, &[]),
    (
        Command::ReopenTab,
        "Reopen Last Closed Tab",
        false,
        &["restore", "undo"],
    ),
    (Command::Reload, "Reload Page", true, &["refresh"]),
    (Command::Back, "Go Back in History", true, &[]),
    (Command::Forward, "Go Forward in History", true, &[]),
    (Command::Find, "Find…", true, &["search"]),
    (Command::Print, "Print…", true, &[]),
    (Command::SavePage, "Save Page As…", true, &["download"]),
    (Command::ZoomIn, "Zoom In", true, &["bigger"]),
    (Command::ZoomOut, "Zoom Out", true, &["smaller"]),
    (Command::ZoomReset, "Zoom to Actual Size", true, &["100"]),
    (
        Command::DevTools,
        "Developer Tools",
        true,
        &["inspect", "console", "devtools"],
    ),
    (
        Command::ToggleToolbar,
        "Toggle Toolbar",
        false,
        &["hide", "show"],
    ),
    (
        Command::ToggleSidebar,
        "Toggle Sidebar",
        false,
        &["hide", "show"],
    ),
    (
        Command::FullScreen,
        "Enter Full Screen",
        false,
        &["fullscreen"],
    ),
    (Command::NewWindow, "New Window", false, &[]),
    (
        Command::NewPrivateWindow,
        "New Private Window",
        false,
        &["incognito"],
    ),
    (Command::LittleArc, "New Little Arc", false, &["window"]),
    (Command::MinimizeWindow, "Minimize Window", false, &[]),
    (Command::CloseWindow, "Close Window", false, &[]),
    (Command::History, "View History", false, &[]),
    (Command::Downloads, "Downloads", false, &[]),
    (
        Command::Extensions,
        "Manage Extensions…",
        false,
        &["add-ons", "plugins"],
    ),
    (
        Command::ExportPins,
        "Export Pins and Favorites…",
        false,
        &["bookmarks", "backup", "save"],
    ),
    (
        Command::EditBoost,
        "Edit Boost for This Site",
        true,
        &["new boost", "style", "css", "customize", "zap"],
    ),
    (
        Command::ToggleBoosts,
        "Toggle All Boosts",
        false,
        &["disable boosts", "enable boosts"],
    ),
    (
        Command::AdBlocking,
        "Ad Blocking for This Site",
        true,
        &["adblock", "ublock", "blocker", "shield"],
    ),
    (
        Command::CaptureScreenshot,
        "Capture Screenshot",
        true,
        &["snap", "copy screenshot"],
    ),
    (
        Command::OpenLibrary,
        "Open Library",
        false,
        &["spaces", "media", "downloads", "boosts", "archive"],
    ),
    (
        Command::ViewArchive,
        "View Archive…",
        false,
        &["archived", "closed", "tabs"],
    ),
    (
        Command::ViewMedia,
        "View Media",
        false,
        &["screenshots", "downloads", "images"],
    ),
    (
        Command::ViewBoosts,
        "View Boosts",
        false,
        &["styles", "css", "customize"],
    ),
    (
        Command::StayOnTop,
        "Stay on Top",
        false,
        &["float", "pin window"],
    ),
    (
        Command::CopyUrlMarkdown,
        "Copy URL as Markdown",
        true,
        &["link", "md"],
    ),
    (
        Command::CopyUrlQuote,
        "Copy URL as Quote",
        true,
        &["link", "cite"],
    ),
    (
        Command::ClearBrowsingData,
        "Clear Browsing Data…",
        false,
        &["history", "cookies", "cache", "privacy"],
    ),
    (
        Command::ReadingMode,
        "Reading Mode",
        true,
        &["reader", "article"],
    ),
    (
        Command::RemoveSplitView,
        "Remove Split View",
        true,
        &["separate", "unsplit", "close split"],
    ),
    (
        Command::PasteAndMatchStyle,
        "Paste and Match Style",
        true,
        &["plain", "text", "clipboard"],
    ),
    (
        Command::ReleaseNotes,
        "Release Notes",
        false,
        &["changelog", "updates", "whats new"],
    ),
    (
        Command::SetDefaultBrowser,
        "Set as Default Browser",
        false,
        &["default"],
    ),
    (
        Command::ReportBug,
        "Report Bug or Feedback",
        false,
        &["issue", "github", "feedback"],
    ),
    (
        Command::MuteTab,
        "Mute Tab",
        true,
        &["audio", "sound", "silence"],
    ),
    (
        Command::CollapseAllFolders,
        "Collapse All Folders",
        false,
        &["folders"],
    ),
    (
        Command::ExpandAllFolders,
        "Expand All Folders",
        false,
        &["open folders"],
    ),
    (
        Command::ClearArchive,
        "Clear Archive…",
        false,
        &["empty archive"],
    ),
    (Command::ClearToday, "Clear Today Tabs", false, &[]),
    (
        Command::CloseDuplicateTabs,
        "Close Duplicate Tabs",
        false,
        &["dedupe"],
    ),
    (
        Command::RevealTab,
        "Reveal Tab in Sidebar",
        true,
        &["locate"],
    ),
    (
        Command::EditSpaceTheme,
        "Edit Space Theme…",
        false,
        &["color", "gradient"],
    ),
    (Command::RenameSpace, "Rename Space…", false, &[]),
    (Command::ManageSpaces, "Manage Spaces…", false, &["reorder"]),
    (
        Command::SidebarLeft,
        "Sidebar on Left",
        false,
        &["move", "layout"],
    ),
    (
        Command::SidebarRight,
        "Sidebar on Right",
        false,
        &["move", "layout"],
    ),
    (
        Command::KeyboardShortcuts,
        "Keyboard Shortcuts",
        false,
        &["keys", "help"],
    ),
    (
        Command::OpenTaskManager,
        "Open Task Manager",
        false,
        &["processes", "cpu", "memory"],
    ),
    (Command::Quit, "Quit myArc", false, &["exit"]),
];

/// What the selected row is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Selected {
    /// No row, or an empty page.
    Nothing,
    Today,
    Pin,
    Favorite,
}

/// The window's state when the bar opens, which decides which actions apply.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Context {
    pub selected: Selected,
    /// The selected row has a live page in this window.
    pub has_page: bool,
    /// The selected page sits in a split.
    pub in_split: bool,
    /// The selected Pin's or Favorite's page left its saved URL.
    pub navigated_away: bool,
    /// The window's Pins are collapsed.
    pub pins_collapsed: bool,
    /// The window shows dark, so the bar offers Switch to Light Mode.
    pub dark: bool,
}

/// One offered action and the title its row shows.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Offer {
    pub action: Action,
    pub title: String,
    /// The macOS keys the action answers to, as its row shows them, or ""
    /// when it has no binding: "⌘D", "⇧⌘V", "⌃⇧=".
    pub shortcut: &'static str,
    /// The text plainly names this action: its whole title, or the start of
    /// it in two or more words. Arc then shows the action without web search
    /// suggestions.
    pub strong: bool,
}

struct Entry {
    action: Action,
    title: String,
    /// Other words the action answers to, beyond its title's.
    aliases: &'static [&'static str],
}

/// The actions that apply in `context`, in the order "/" lists them. Spaces
/// are `(id, name)` in footer order; the current one is left out.
fn entries(context: &Context, spaces: &[(SpaceId, &str)], current: SpaceId) -> Vec<Entry> {
    let page = context.has_page && context.selected != Selected::Nothing;
    let saved = matches!(context.selected, Selected::Pin | Selected::Favorite);
    let mut entries = Vec::new();
    let mut add = |on: bool, action, title: &str, aliases| {
        if on {
            entries.push(Entry {
                action,
                title: title.to_owned(),
                aliases,
            });
        }
    };
    add(
        page && context.selected == Selected::Today,
        Action::PinTab,
        "Pin Tab",
        &["save"],
    );
    add(
        context.selected == Selected::Pin,
        Action::UnpinTab,
        "Unpin Tab",
        &["pin", "remove"],
    );
    add(
        saved && context.navigated_away,
        Action::ResetTab,
        "Reset Tab",
        &["back", "pinned", "url", "saved"],
    );
    add(
        saved && context.navigated_away,
        Action::ReplacePinnedUrl,
        "Replace Pinned URL with Current",
        &["update", "save"],
    );
    add(page, Action::ArchiveTab, "Archive Tab", &["close", "tab"]);
    add(page, Action::CopyUrl, "Copy URL", &["link", "address"]);
    add(
        page && context.selected != Selected::Favorite,
        Action::FavoriteTab,
        "Favorite Tab",
        &["favorites", "top"],
    );
    add(
        saved && context.has_page,
        Action::RenameTab,
        "Rename Current Tab…",
        &["title", "edit"],
    );
    add(
        page && context.selected == Selected::Today && !context.in_split,
        Action::SplitView,
        "Add Split View",
        &["split"],
    );
    let new_split = page && context.selected == Selected::Today && !context.in_split;
    add(
        new_split,
        Action::SplitTop,
        "Add Top Split",
        &["above", "horizontal"],
    );
    add(
        new_split,
        Action::SplitLeft,
        "Add Left Split",
        &["vertical"],
    );
    add(
        new_split,
        Action::SplitRight,
        "Add Right Split",
        &["vertical"],
    );
    add(
        new_split,
        Action::SplitBottom,
        "Add Bottom Split",
        &["below", "horizontal"],
    );
    add(
        page && context.in_split,
        Action::ExpandSplit,
        "Expand Current Split",
        &["maximize", "focus"],
    );
    add(
        page,
        Action::ClearCookies,
        "Clear Cookies and Refresh",
        &["site", "data", "reload"],
    );
    add(
        page,
        Action::ClearCache,
        "Clear Cache and Refresh",
        &["site", "reload"],
    );
    if context.pins_collapsed {
        add(
            true,
            Action::TogglePinsCollapsed,
            "Expand Pinned Tabs",
            &["show", "pins"],
        );
    } else {
        add(
            true,
            Action::TogglePinsCollapsed,
            "Collapse Pinned Tabs",
            &["hide", "pins"],
        );
    }
    add(true, Action::NewSpace, "New Space", &["create", "add"]);
    add(true, Action::NewFolder, "New Folder…", &["create", "add"]);
    for &(id, name) in spaces {
        add(
            id != current,
            Action::SwitchSpace(id),
            &format!("Switch to {name}"),
            &["space", "go"],
        );
    }
    for &(command, title, needs_page, aliases) in COMMANDS {
        // Dark Mode's row offers the other appearance.
        let (command, title) = match command {
            Command::DarkMode if context.dark => (Command::LightMode, "Switch to Light Mode"),
            _ => (command, title),
        };
        // Remove Split View only applies to a page in a split.
        let applies = match command {
            Command::RemoveSplitView => page && context.in_split,
            _ => !needs_page || page,
        };
        add(applies, Action::Run(command), title, aliases);
    }
    entries
}

/// Lowercase words, split on anything that is not a letter or digit.
fn words(text: &str) -> Vec<String> {
    text.split(|c: char| !c.is_alphanumeric())
        .filter(|word| !word.is_empty())
        .map(str::to_lowercase)
        .collect()
}

/// Title words that match an action only weakly, ranking it below every
/// other match: Export Pins and Favorites… answers to "pin", but below the
/// actions that pin, unpin or collapse.
fn weak_words(action: Action) -> &'static [&'static str] {
    match action {
        Action::Run(Command::ExportPins) => &["pins"],
        _ => &[],
    }
}

/// Title words ignored outside "/" listing mode so typing the app's name
/// (e.g. "myarc" to visit myarc.dev) does not offer Quit myArc as row 0.
fn ignored_typed_words(action: Action) -> &'static [&'static str] {
    match action {
        Action::Run(Command::Quit) => &["myarc"],
        _ => &[],
    }
}

/// How well `query` names `entry`: 3 when the title starts with it, 2 when
/// each query word starts a word of the title or an alias, 1 when some word
/// only starts one of the action's weak words, else 0.
fn score(entry: &Entry, query: &[String], typed: &str, listing: bool) -> u8 {
    if entry.title.to_lowercase().starts_with(typed) {
        return 3;
    }
    let weak = weak_words(entry.action);
    let ignored = if listing {
        &[][..]
    } else {
        ignored_typed_words(entry.action)
    };
    let mut strong = words(&entry.title);
    strong.retain(|word| !weak.contains(&word.as_str()) && !ignored.contains(&word.as_str()));
    strong.extend(entry.aliases.iter().map(|alias| (*alias).to_owned()));
    let starts = |known: &[&str], word: &str| known.iter().any(|known| known.starts_with(word));
    let strong: Vec<&str> = strong.iter().map(String::as_str).collect();
    let mut value = 2;
    for word in query {
        if starts(&strong, word) {
            continue;
        }
        if !starts(weak, word) {
            return 0;
        }
        value = 1;
    }
    value
}

/// Whether `typed`, lowercase and trimmed, is `title` in full (a closing
/// "…" optional) or its start in at least two words, such as "switch to".
fn names_strongly(title: &str, typed: &str) -> bool {
    let title = title.to_lowercase();
    typed == title.trim_end_matches('…') || (words(typed).len() >= 2 && title.starts_with(typed))
}

/// The actions `query` offers. With a leading "/" every applicable action
/// lists, narrowed by the text after it. Without it, text of at least
/// `MIN_TYPED_CHARS` characters offers the actions it names, the closest first.
/// Ties keep the "/" order. Space names come from the caller, bounded there.
pub fn offers(
    query: &str,
    context: &Context,
    spaces: &[(SpaceId, &str)],
    current: SpaceId,
) -> Vec<Offer> {
    if query.chars().count() > MAX_QUERY_CHARS {
        return Vec::new();
    }
    let trimmed = query.trim_start();
    let (listing, text) = match trimmed.strip_prefix('/') {
        Some(rest) => (true, rest.trim()),
        None => (false, trimmed.trim_end()),
    };
    let typed = text.to_lowercase();
    if !listing && typed.chars().count() < MIN_TYPED_CHARS {
        return Vec::new();
    }
    let query_words = words(&typed);
    if !listing && query_words.is_empty() {
        return Vec::new();
    }
    let mut scored: Vec<(u8, Entry)> = entries(context, spaces, current)
        .into_iter()
        .map(|entry| {
            let value = if query_words.is_empty() {
                1
            } else {
                score(&entry, &query_words, &typed, listing)
            };
            (value, entry)
        })
        .filter(|(value, _)| *value > 0)
        .collect();
    // Stable, so equal scores keep the listing order.
    scored.sort_by_key(|(value, _)| std::cmp::Reverse(*value));
    scored
        .into_iter()
        .map(|(_, entry)| Offer {
            action: entry.action,
            strong: !listing && names_strongly(&entry.title, &typed),
            title: entry.title,
            shortcut: shortcut(entry.action),
        })
        .collect()
}

/// The macOS keys an action has bound, or "" when it has none. The rows show
/// them through `shortcut_label`.
fn shortcut(action: Action) -> &'static str {
    match action {
        Action::PinTab | Action::UnpinTab => "⌘D",
        Action::ArchiveTab => "⌘W",
        Action::CopyUrl => "⇧⌘C",
        Action::SplitView => "⌃⇧=",
        Action::Run(command) => command_shortcut(command),
        _ => "",
    }
}

fn command_shortcut(command: Command) -> &'static str {
    match command {
        Command::PreviousSpace => "⌥⌘←",
        Command::NextSpace => "⌥⌘→",
        Command::ReopenTab => "⇧⌘T",
        Command::Reload => "⌘R",
        Command::Back => "⌘[",
        Command::Forward => "⌘]",
        Command::Find => "⌘F",
        Command::Print => "⌘P",
        Command::ZoomIn => "⌘+",
        Command::ZoomOut => "⌘-",
        Command::ZoomReset => "⌘0",
        Command::DevTools => "⌥⌘I",
        Command::ToggleSidebar => "⌘S",
        Command::ToggleToolbar => "⇧⌘D",
        Command::FullScreen => "⌃⌘F",
        Command::NewWindow => "⌘N",
        Command::NewPrivateWindow => "⇧⌘N",
        Command::LittleArc => "⌥⌘N",
        Command::MinimizeWindow => "⌘M",
        Command::CloseWindow => "⇧⌘W",
        Command::History => "⌘Y",
        Command::Downloads => "⌥⌘L",
        Command::Settings => "⌘,",
        Command::RemoveSplitView => "⌃⇧-",
        Command::PasteAndMatchStyle => "⇧⌘V",
        Command::ClearBrowsingData => "⇧⌘⌫",
        Command::Quit => "⌘Q",
        _ => "",
    }
}

/// A shortcut string such as "⇧⌘V", as an action's row shows it on this
/// platform: the same glyphs on the Mac, and Ctrl, Alt and Shift spelled out
/// elsewhere, in that order.
pub fn shortcut_label(mac: &str) -> String {
    if cfg!(target_os = "macos") {
        mac.to_string()
    } else {
        spelled_out(mac)
    }
}

fn spelled_out(mac: &str) -> String {
    // Control+Shift zooms the page there, so the split keys hold Alt instead.
    match mac {
        "⌃⇧=" => return "Alt+Shift+=".to_string(),
        "⌃⇧-" => return "Alt+Shift+-".to_string(),
        _ => {}
    }
    let (mut control, mut alt, mut shift) = (false, false, false);
    let mut key = String::new();
    for symbol in mac.chars() {
        match symbol {
            '⌃' => control = true,
            '⌥' => alt = true,
            '⇧' => shift = true,
            // Command answers to Control off the Mac.
            '⌘' => control = true,
            _ => key.push(symbol),
        }
    }
    let mut label = String::new();
    for (held, name) in [(control, "Ctrl"), (alt, "Alt"), (shift, "Shift")] {
        if held {
            label.push_str(name);
            label.push('+');
        }
    }
    label.push_str(&key);
    label
}

#[cfg(test)]
mod tests {
    use super::*;

    const TODAY: Context = Context {
        selected: Selected::Today,
        has_page: true,
        in_split: false,
        navigated_away: false,
        pins_collapsed: false,
        dark: true,
    };
    const SPACES: &[(SpaceId, &str)] = &[(1, "Work"), (2, "Reading"), (3, "Home")];

    fn titles(query: &str, context: &Context) -> Vec<String> {
        offers(query, context, SPACES, 1)
            .into_iter()
            .map(|offer| offer.title)
            .collect()
    }

    #[test]
    fn slash_lists_every_action_that_applies() {
        // The window's actions come first, then the browser commands.
        assert_eq!(
            titles("/", &TODAY)[..19],
            [
                "Pin Tab",
                "Archive Tab",
                "Copy URL",
                "Favorite Tab",
                "Add Split View",
                "Add Top Split",
                "Add Left Split",
                "Add Right Split",
                "Add Bottom Split",
                "Clear Cookies and Refresh",
                "Clear Cache and Refresh",
                "Collapse Pinned Tabs",
                "New Space",
                "New Folder…",
                "Switch to Reading",
                "Switch to Home",
                "Privacy Policy",
                "Search Settings",
                "Switch to Light Mode",
            ]
        );
        // The current Space is not offered.
        assert!(!titles("/", &TODAY).contains(&"Switch to Work".to_owned()));
    }

    #[test]
    fn slash_narrows_by_the_text_after_it() {
        assert_eq!(
            titles("/ sp", &TODAY),
            [
                "Add Split View",
                "Add Top Split",
                "Add Left Split",
                "Add Right Split",
                "Add Bottom Split",
                "New Space",
                "Switch to Reading",
                "Switch to Home",
                "Select Next Space",
                "Select Previous Space",
                "Open Library",
                "Edit Space Theme…",
                "Rename Space…",
                "Manage Spaces…",
            ]
        );
        assert_eq!(
            titles("/copy", &TODAY),
            [
                "Copy URL",
                "Copy URL as Markdown",
                "Copy URL as Quote",
                "Capture Screenshot"
            ]
        );
        assert!(titles("/zzz", &TODAY).is_empty());
    }

    #[test]
    fn typed_names_offer_actions() {
        assert_eq!(
            titles("pin", &TODAY),
            [
                "Pin Tab",
                "Collapse Pinned Tabs",
                "Stay on Top",
                "Export Pins and Favorites…"
            ]
        );
        assert_eq!(titles("new space", &TODAY), ["New Space"]);
        assert_eq!(
            titles("folder", &TODAY),
            ["New Folder…", "Collapse All Folders", "Expand All Folders"]
        );
        assert_eq!(
            offers("new folder", &TODAY, SPACES, 1)[0].action,
            Action::NewFolder
        );
        assert_eq!(
            titles("archive", &TODAY),
            [
                "Archive Tab",
                "Open Library",
                "View Archive…",
                "Clear Archive…"
            ]
        );
        assert_eq!(
            titles("close", &TODAY),
            [
                "Close Window",
                "Close Duplicate Tabs",
                "Archive Tab",
                "Reopen Last Closed Tab",
                "View Archive…"
            ]
        );
        assert_eq!(
            titles("copy url", &TODAY),
            ["Copy URL", "Copy URL as Markdown", "Copy URL as Quote"]
        );
        assert_eq!(
            titles("split", &TODAY),
            [
                "Add Split View",
                "Add Top Split",
                "Add Left Split",
                "Add Right Split",
                "Add Bottom Split",
            ]
        );
        assert_eq!(
            titles("Reading", &TODAY),
            ["Reading Mode", "Switch to Reading"]
        );
        assert_eq!(titles("export", &TODAY), ["Export Pins and Favorites…"]);
        assert_eq!(titles("bookmarks", &TODAY), ["Export Pins and Favorites…"]);
        assert_eq!(titles("  HOME ", &TODAY), ["Switch to Home"]);
    }

    #[test]
    fn directional_splits_follow_split_view() {
        let split = [
            "Add Split View",
            "Add Top Split",
            "Add Left Split",
            "Add Right Split",
            "Add Bottom Split",
        ];
        for query in ["split", "add split"] {
            assert_eq!(titles(query, &TODAY), split, "{query}");
        }
        assert_eq!(titles("top split", &TODAY), ["Add Top Split"][..]);
        assert_eq!(
            titles("left", &TODAY),
            ["Add Left Split", "Sidebar on Left"]
        );
        assert_eq!(
            titles("right", &TODAY),
            ["Add Right Split", "Sidebar on Right"]
        );
        assert_eq!(titles("bottom", &TODAY), ["Add Bottom Split"][..]);
        assert_eq!(
            titles("vertical", &TODAY),
            ["Add Left Split", "Add Right Split"][..]
        );
        assert_eq!(
            titles("horizontal", &TODAY),
            ["Add Top Split", "Add Bottom Split"][..]
        );
        // A split already open offers Expand and Remove, not another pane.
        let in_split = Context {
            in_split: true,
            ..TODAY
        };
        assert_eq!(
            titles("split", &in_split),
            ["Expand Current Split", "Remove Split View"]
        );
        for query in ["add left", "add right", "bottom"] {
            assert!(titles(query, &in_split).is_empty(), "{query}");
        }
        // Favorite Tab answers to "top", as Stay on Top does.
        assert_eq!(
            titles("top", &in_split),
            ["Favorite Tab", "Stay on Top"][..]
        );
    }

    #[test]
    fn a_title_prefix_ranks_first() {
        // "sw" starts both Switch titles; "Add Split View" only matches a word.
        assert_eq!(
            titles("sw", &TODAY),
            [
                "Switch to Reading",
                "Switch to Home",
                "Switch to Light Mode"
            ]
        );
        let space = titles("space", &TODAY);
        assert_eq!(space.first().map(String::as_str), Some("New Space"));
        assert!(space.contains(&"Switch to Home".to_owned()));
    }

    #[test]
    fn export_ranks_below_the_pin_actions() {
        let pin = Context {
            selected: Selected::Pin,
            navigated_away: true,
            ..TODAY
        };
        let nothing = Context {
            selected: Selected::Nothing,
            has_page: false,
            ..TODAY
        };
        for context in [TODAY, pin, nothing] {
            for query in ["pin", "pins", "pinned"] {
                let titles = titles(query, &context);
                let export = titles
                    .iter()
                    .position(|title| title == "Export Pins and Favorites…");
                if let Some(export) = export {
                    assert_eq!(export, titles.len() - 1, "{query}: {titles:?}");
                }
            }
        }
        assert_eq!(titles("export", &TODAY), ["Export Pins and Favorites…"]);
        assert_eq!(
            titles("pins export", &TODAY),
            ["Export Pins and Favorites…"]
        );
    }

    #[test]
    fn short_or_unrelated_text_offers_nothing() {
        assert!(titles("p", &TODAY).is_empty());
        assert!(titles("", &TODAY).is_empty());
        assert!(titles("example.com", &TODAY).is_empty());
        assert!(titles("--", &TODAY).is_empty());
        assert!(titles(&"a".repeat(MAX_QUERY_CHARS + 1), &TODAY).is_empty());
        assert!(titles(&format!("/{}", "a".repeat(MAX_QUERY_CHARS)), &TODAY).is_empty());
    }

    #[test]
    fn actions_follow_the_selection() {
        let pin = Context {
            selected: Selected::Pin,
            ..TODAY
        };
        assert_eq!(
            titles("pin", &pin),
            [
                "Unpin Tab",
                "Collapse Pinned Tabs",
                "Stay on Top",
                "Export Pins and Favorites…"
            ]
        );
        assert!(titles("split", &pin).is_empty());
        let favorite = Context {
            selected: Selected::Favorite,
            ..TODAY
        };
        assert!(titles("unpin", &favorite).is_empty());
        assert_eq!(titles("pin tab", &favorite), ["Collapse Pinned Tabs"]);
        let split = Context {
            in_split: true,
            ..TODAY
        };
        assert_eq!(
            titles("split", &split),
            ["Expand Current Split", "Remove Split View"]
        );
        let empty = Context {
            selected: Selected::Nothing,
            has_page: false,
            in_split: false,
            navigated_away: false,
            pins_collapsed: false,
            dark: true,
        };
        assert_eq!(
            titles("/", &empty)[..5],
            [
                "Collapse Pinned Tabs",
                "New Space",
                "New Folder…",
                "Switch to Reading",
                "Switch to Home"
            ]
        );
        // Commands that act on a page wait for one.
        assert!(titles("/reload", &empty).is_empty());
        assert_eq!(titles("/new window", &empty)[0], "New Window");
    }

    #[test]
    fn reset_waits_for_a_saved_page_to_leave_its_url() {
        let pin = Context {
            selected: Selected::Pin,
            ..TODAY
        };
        assert!(titles("reset", &pin).is_empty());
        let away = Context {
            navigated_away: true,
            ..pin
        };
        assert_eq!(titles("reset", &away), ["Reset Tab"]);
        assert_eq!(
            titles("replace", &away),
            ["Replace Pinned URL with Current"]
        );
        let favorite = Context {
            selected: Selected::Favorite,
            ..away
        };
        assert_eq!(titles("reset tab", &favorite), ["Reset Tab"]);
        // A Today tab has no saved URL to go back to.
        let today = Context {
            navigated_away: true,
            ..TODAY
        };
        assert!(titles("reset", &today).is_empty());
    }

    #[test]
    fn page_menu_extras_follow_the_page_and_window() {
        assert_eq!(
            titles("clear", &TODAY),
            [
                "Clear Cookies and Refresh",
                "Clear Cache and Refresh",
                "Clear Browsing Data…",
                "Clear Archive…",
                "Clear Today Tabs"
            ]
        );
        assert_eq!(
            titles("cookies", &TODAY),
            ["Clear Cookies and Refresh", "Clear Browsing Data…"]
        );
        assert_eq!(
            titles("cache", &TODAY),
            ["Clear Cache and Refresh", "Clear Browsing Data…"]
        );
        assert_eq!(
            titles("collapse", &TODAY),
            ["Collapse Pinned Tabs", "Collapse All Folders"]
        );
        let collapsed = Context {
            pins_collapsed: true,
            ..TODAY
        };
        assert_eq!(
            titles("expand", &collapsed),
            ["Expand Pinned Tabs", "Expand All Folders"]
        );
        assert_eq!(titles("collapse", &collapsed), ["Collapse All Folders"]);
        // No split, no Expand Current Split; no page, nothing to clear.
        assert!(titles("expand current", &TODAY).is_empty());
        let blank = Context {
            has_page: false,
            ..TODAY
        };
        assert_eq!(
            titles("clear", &blank),
            ["Clear Browsing Data…", "Clear Archive…", "Clear Today Tabs"]
        );
        let split = Context {
            in_split: true,
            ..TODAY
        };
        assert_eq!(
            titles("expand", &split),
            ["Expand Current Split", "Expand All Folders"]
        );
    }

    #[test]
    fn browser_commands_go_by_arc_names() {
        assert_eq!(
            titles("privacy", &TODAY),
            ["Privacy Policy", "Clear Browsing Data…"]
        );
        assert_eq!(titles("preferences", &TODAY), ["Search Settings"]);
        assert_eq!(titles("open settings", &TODAY), ["Search Settings"]);
        assert_eq!(titles("reload", &TODAY)[0], "Reload Page");
        assert!(titles("refresh", &TODAY).contains(&"Reload Page".to_owned()));
        assert_eq!(titles("incognito", &TODAY), ["New Private Window"]);
        assert_eq!(titles("zoom", &TODAY).len(), 3);
        let offer = offers("dev", &TODAY, SPACES, 1);
        assert_eq!(offer[0].action, Action::Run(Command::DevTools));
    }

    #[test]
    fn appearance_offers_the_other_mode() {
        assert_eq!(titles("light mode", &TODAY), ["Switch to Light Mode"]);
        assert_eq!(titles("dark", &TODAY), Vec::<String>::new());
        assert_eq!(
            titles("theme", &TODAY),
            ["Switch to Light Mode", "Edit Space Theme…"]
        );
        let light = Context {
            dark: false,
            ..TODAY
        };
        assert_eq!(titles("dark", &light), ["Switch to Dark Mode"]);
        assert_eq!(
            offers("light", &TODAY, SPACES, 1)[0].action,
            Action::Run(Command::LightMode)
        );
    }

    #[test]
    fn actions_mode_lists_from_one_letter() {
        // Actions mode sends "/" before the text, so one letter narrows the
        // list where plain text needs two.
        assert!(titles("z", &TODAY).is_empty());
        assert_eq!(
            titles("/z", &TODAY),
            [
                "Zoom In",
                "Zoom Out",
                "Zoom to Actual Size",
                // Boosts answer to "zap".
                "Edit Boost for This Site"
            ]
        );
    }

    #[test]
    fn switch_carries_the_space_id() {
        let offer = offers("home", &TODAY, SPACES, 1);
        assert_eq!(offer.len(), 1);
        assert_eq!(offer[0].action, Action::SwitchSpace(3));
    }

    #[test]
    fn a_full_title_or_a_two_word_start_is_strong() {
        let strong = |query: &str| -> Vec<String> {
            offers(query, &TODAY, SPACES, 1)
                .into_iter()
                .filter(|offer| offer.strong)
                .map(|offer| offer.title)
                .collect()
        };
        assert_eq!(
            strong("Switch to"),
            [
                "Switch to Reading",
                "Switch to Home",
                "Switch to Light Mode"
            ]
        );
        assert_eq!(strong("switch to light mode "), ["Switch to Light Mode"]);
        assert_eq!(
            strong("copy url"),
            ["Copy URL", "Copy URL as Markdown", "Copy URL as Quote"]
        );
        assert_eq!(strong("new folder"), ["New Folder…"]);
        assert_eq!(strong("New Folder…"), ["New Folder…"]);
        assert_eq!(strong("reload page"), ["Reload Page"]);
    }

    #[test]
    fn a_word_or_a_partial_title_is_not_strong() {
        for query in [
            "sw",
            "switch",
            "space",
            "home",
            "pin",
            "light mode",
            "/switch to",
        ] {
            assert!(
                offers(query, &TODAY, SPACES, 1)
                    .iter()
                    .all(|offer| !offer.strong),
                "{query}"
            );
        }
    }

    #[test]
    fn arc_actions_reach_the_bar() {
        let found = |query: &str, title: &str| {
            offers(query, &TODAY, SPACES, 1)
                .into_iter()
                .any(|offer| offer.title == title)
        };
        for (query, title) in [
            ("task", "Open Task Manager"),
            ("ar", "View Archive…"),
            ("library", "Open Library"),
            ("media", "View Media"),
            ("boosts", "View Boosts"),
            ("stay", "Stay on Top"),
            ("markdown", "Copy URL as Markdown"),
            ("quote", "Copy URL as Quote"),
            ("browsing data", "Clear Browsing Data…"),
            ("reading mode", "Reading Mode"),
            ("match style", "Paste and Match Style"),
            ("release", "Release Notes"),
            ("default browser", "Set as Default Browser"),
            ("bug", "Report Bug or Feedback"),
            ("mute", "Mute Tab"),
            ("folders", "Collapse All Folders"),
        ] {
            assert!(found(query, title), "{query}: {title}");
        }
        assert_eq!(titles("task", &TODAY), ["Open Task Manager"]);
        // A Favorite is already one, so it is not offered as one.
        let favorite = Context {
            selected: Selected::Favorite,
            ..TODAY
        };
        assert!(!titles("favorite", &favorite).contains(&"Favorite Tab".to_owned()));
        assert_eq!(
            titles("rename", &favorite),
            ["Rename Current Tab…", "Rename Space…"]
        );
        // A Today tab has no title to rename.
        assert_eq!(titles("rename", &TODAY), ["Rename Space…"]);
        // No page, nothing to mute.
        let blank = Context {
            has_page: false,
            ..TODAY
        };
        assert!(titles("mute", &blank).is_empty());
    }

    #[test]
    fn window_commands_answer_to_their_other_names() {
        const BOOST: &str = "Edit Boost for This Site";
        const BLOCKER: &str = "Ad Blocking for This Site";
        assert_eq!(
            titles("boost", &TODAY),
            [BOOST, "Toggle All Boosts", "Open Library", "View Boosts"]
        );
        // The bar shows five typed actions, so Open Library must be in them.
        assert!(titles("li", &TODAY)[..5].contains(&"Open Library".to_owned()));
        assert_eq!(titles("library", &TODAY), ["Open Library"]);
        for (query, title) in [
            ("new boost", BOOST),
            ("style", BOOST),
            ("css", BOOST),
            ("customize", BOOST),
            ("zap", BOOST),
            ("boosts", "Toggle All Boosts"),
            ("disable boosts", "Toggle All Boosts"),
            ("enable boosts", "Toggle All Boosts"),
            ("adblock", BLOCKER),
            ("ublock", BLOCKER),
            ("blocker", BLOCKER),
            ("shield", BLOCKER),
            ("ad blocking", BLOCKER),
            ("screenshot", "Capture Screenshot"),
            ("snap", "Capture Screenshot"),
            ("capture", "Capture Screenshot"),
            ("expand all", "Expand All Folders"),
            ("open folders", "Expand All Folders"),
            ("clear archive", "Clear Archive…"),
            ("empty archive", "Clear Archive…"),
            ("clear today", "Clear Today Tabs"),
            ("duplicate tabs", "Close Duplicate Tabs"),
            ("reveal", "Reveal Tab in Sidebar"),
            ("rename space", "Rename Space…"),
            ("manage spaces", "Manage Spaces…"),
            ("space theme", "Edit Space Theme…"),
            ("move sidebar", "Sidebar on Left"),
            ("keyboard", "Keyboard Shortcuts"),
        ] {
            let found = titles(query, &TODAY);
            assert_eq!(
                found.first().map(String::as_str),
                Some(title),
                "{query}: {found:?}"
            );
        }
        // Those that act on the page wait for one.
        let blank = Context {
            has_page: false,
            ..TODAY
        };
        for title in [
            BOOST,
            BLOCKER,
            "Capture Screenshot",
            "Reveal Tab in Sidebar",
        ] {
            assert!(!titles("/", &blank).contains(&title.to_owned()), "{title}");
        }
        assert!(titles("/", &blank).contains(&"Toggle All Boosts".to_owned()));
    }

    #[test]
    fn shortcut_rows_show_the_real_keys() {
        let keys = |query: &str, title: &str| {
            offers(query, &TODAY, SPACES, 1)
                .into_iter()
                .find(|offer| offer.title == title)
                .map(|offer| offer.shortcut)
        };
        for (query, title, shortcut) in [
            ("pin", "Pin Tab", "⌘D"),
            ("archive", "Archive Tab", "⌘W"),
            ("copy url", "Copy URL", "⇧⌘C"),
            ("split", "Add Split View", "⌃⇧="),
            ("paste", "Paste and Match Style", "⇧⌘V"),
            ("settings", "Search Settings", "⌘,"),
            ("reload", "Reload Page", "⌘R"),
            ("find", "Find…", "⌘F"),
            ("new window", "New Window", "⌘N"),
            ("private", "New Private Window", "⇧⌘N"),
            ("little", "New Little Arc", "⌥⌘N"),
            ("developer", "Developer Tools", "⌥⌘I"),
            ("reopen", "Reopen Last Closed Tab", "⇧⌘T"),
            ("history", "View History", "⌘Y"),
            ("downloads", "Downloads", "⌥⌘L"),
            ("sidebar", "Toggle Sidebar", "⌘S"),
            ("toolbar", "Toggle Toolbar", "⇧⌘D"),
            ("task", "Open Task Manager", ""),
            ("top split", "Add Top Split", ""),
        ] {
            assert_eq!(keys(query, title), Some(shortcut), "{title}");
        }
        // A split already open shows Separate's keys on Remove Split View.
        let split = Context {
            in_split: true,
            ..TODAY
        };
        let remove = offers("remove split", &split, SPACES, 1);
        assert_eq!(remove[0].action, Action::Run(Command::RemoveSplitView));
        assert_eq!(remove[0].shortcut, "⌃⇧-");
    }

    #[test]
    fn shortcut_rows_spell_out_the_keys_off_the_mac() {
        if cfg!(target_os = "macos") {
            assert_eq!(shortcut_label("⇧⌘V"), "⇧⌘V");
            assert_eq!(shortcut_label(""), "");
        }
        for (mac, label) in [
            ("⇧⌘V", "Ctrl+Shift+V"),
            ("⌥⌘←", "Ctrl+Alt+←"),
            ("⌃⇧=", "Alt+Shift+="),
            ("⌃⇧-", "Alt+Shift+-"),
            ("⌃⇧⌫", "Ctrl+Shift+⌫"),
            ("⌘,", "Ctrl+,"),
            ("", ""),
        ] {
            assert_eq!(spelled_out(mac), label, "{mac}");
        }
    }

    #[test]
    fn typing_myarc_does_not_offer_quit() {
        assert!(titles("myarc", &TODAY).is_empty());
        assert_eq!(titles("quit", &TODAY), ["Quit myArc"]);
        assert_eq!(titles("quit myarc", &TODAY), ["Quit myArc"]);
        assert_eq!(titles("exit", &TODAY), ["Quit myArc"]);
        assert_eq!(titles("/myarc", &TODAY), ["Quit myArc"]);
    }
}
