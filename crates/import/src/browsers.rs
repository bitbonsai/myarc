//! Registry of browser bookmark sources: display names, standard macOS and
//! Linux data directories, profile hints, and the parser for each kind.
//!
//! Filesystem probing takes the base directory and platform as arguments, so
//! callers pass the user's home, while tests pass a synthetic directory.
//! Nothing here opens tabs, reads credentials, or follows symlinks.

use std::fs;
use std::io::Read;
use std::path::{Component, Path, PathBuf};

use crate::arc_markdown::Report;
use crate::{firefox, netscape_bookmarks, safari};

/// Largest `profiles.ini` read while probing Firefox/Zen profiles, in bytes.
pub const MAX_PROFILES_INI_BYTES: usize = 256 * 1024;

/// Platform whose standard data directory layout applies.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Platform {
    MacOs,
    Linux,
}

impl Platform {
    /// The platform this build runs on. Other targets use the Linux layout.
    pub const fn current() -> Self {
        if cfg!(target_os = "macos") {
            Self::MacOs
        } else {
            Self::Linux
        }
    }
}

/// Browsers myArc can import bookmarks from.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum BrowserKind {
    Arc,
    Chrome,
    Brave,
    Dia,
    Safari,
    Firefox,
    Zen,
    HtmlBookmarks,
}

impl BrowserKind {
    /// Every browser source, in display order.
    pub const ALL: &'static [Self] = &[
        Self::Arc,
        Self::Chrome,
        Self::Brave,
        Self::Dia,
        Self::Safari,
        Self::Firefox,
        Self::Zen,
        Self::HtmlBookmarks,
    ];

    /// Name shown in import UI.
    pub const fn display_name(self) -> &'static str {
        match self {
            Self::Arc => "Arc",
            Self::Chrome => "Google Chrome",
            Self::Brave => "Brave",
            Self::Dia => "Dia",
            Self::Safari => "Safari",
            Self::Firefox => "Firefox",
            Self::Zen => "Zen",
            Self::HtmlBookmarks => "Bookmarks HTML",
        }
    }

    /// Standard data directories relative to the user's home (or test base).
    /// Empty when the browser has no standard location on that platform.
    pub const fn data_directories(self, platform: Platform) -> &'static [&'static str] {
        match (self, platform) {
            (Self::Arc, Platform::MacOs) => &["Library/Application Support/Arc"],
            (Self::Arc, Platform::Linux) => &[".config/Arc"],
            (Self::Chrome, Platform::MacOs) => &["Library/Application Support/Google/Chrome"],
            (Self::Chrome, Platform::Linux) => &[".config/google-chrome"],
            (Self::Brave, Platform::MacOs) => {
                &["Library/Application Support/BraveSoftware/Brave-Browser"]
            }
            (Self::Brave, Platform::Linux) => &[".config/BraveSoftware/Brave-Browser"],
            (Self::Dia, Platform::MacOs) => &["Library/Application Support/Dia/User Data"],
            (Self::Dia, Platform::Linux) => &[".config/Dia"],
            (Self::Safari, Platform::MacOs) => &["Library/Safari"],
            (Self::Safari, Platform::Linux) => &[],
            (Self::Firefox, Platform::MacOs) => &["Library/Application Support/Firefox"],
            (Self::Firefox, Platform::Linux) => &[".mozilla/firefox"],
            (Self::Zen, Platform::MacOs) => &["Library/Application Support/zen"],
            (Self::Zen, Platform::Linux) => &[".zen", ".config/zen"],
            (Self::HtmlBookmarks, _) => &[],
        }
    }

    /// Finds existing profiles or bookmark files under `base_dir`.
    pub fn profile_hints(self, base_dir: &Path, platform: Platform) -> Vec<BrowserProfileHint> {
        profile_hints(self, base_dir, platform)
    }

    /// Parses `input` with the source's bounded parser.
    pub fn parse_bookmarks(
        self,
        input: &[u8],
        space_name: Option<&str>,
    ) -> Result<Report, BrowserError> {
        parse_bookmarks(self, input, space_name)
    }
}

/// What a profile hint points at.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum HintTarget {
    /// A profile directory holding the browser's bookmark file.
    Directory,
    /// A bookmark file directly.
    BookmarksFile,
}

/// One existing bookmark source found under the base directory.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct BrowserProfileHint {
    pub browser: BrowserKind,
    /// Path relative to the base directory passed to [`profile_hints`].
    pub relative_path: PathBuf,
    /// Browser profile directory name, when the source is in one.
    pub profile: Option<String>,
    /// Human label for the profile, such as its Local State name.
    pub label: Option<String>,
    pub target: HintTarget,
}

impl BrowserProfileHint {
    /// Absolute or caller-relative path under `base_dir`.
    pub fn path(&self, base_dir: &Path) -> PathBuf {
        base_dir.join(&self.relative_path)
    }
}

/// Finds existing profiles or bookmark files for `browser` under `base_dir`.
/// Chrome, Brave and Dia names come from their bounded `Local State` file;
/// Firefox and Zen profiles come from `profiles.ini`.
pub fn profile_hints(
    browser: BrowserKind,
    base_dir: &Path,
    platform: Platform,
) -> Vec<BrowserProfileHint> {
    let mut hints = Vec::new();
    match browser {
        BrowserKind::HtmlBookmarks => return hints,
        BrowserKind::Arc => {
            for data_dir in browser.data_directories(platform) {
                let relative = Path::new(data_dir).join("StorableSidebar.json");
                if is_real_file(&base_dir.join(&relative)) {
                    hints.push(BrowserProfileHint {
                        browser,
                        relative_path: relative,
                        profile: None,
                        label: None,
                        target: HintTarget::BookmarksFile,
                    });
                }
            }
        }
        BrowserKind::Safari => {
            for data_dir in browser.data_directories(platform) {
                let relative = Path::new(data_dir).join("Bookmarks.plist");
                if is_real_file(&base_dir.join(&relative)) {
                    hints.push(BrowserProfileHint {
                        browser,
                        relative_path: relative,
                        profile: None,
                        label: None,
                        target: HintTarget::BookmarksFile,
                    });
                }
            }
        }
        BrowserKind::Chrome | BrowserKind::Brave | BrowserKind::Dia => {
            for data_dir in browser.data_directories(platform) {
                let data_path = base_dir.join(data_dir);
                if !is_real_dir(&data_path) {
                    continue;
                }
                #[cfg(feature = "dia")]
                let (directories, names) = match read_regular_file(
                    &data_path.join("Local State"),
                    // The workspace limit is conservative and shared with dia.
                    dia_max_local_state(),
                ) {
                    Some(bytes) => (
                        crate::dia::profile_directories(&bytes),
                        crate::dia::profile_names(&bytes),
                    ),
                    None => (
                        Vec::<String>::new(),
                        std::collections::BTreeMap::<String, String>::new(),
                    ),
                };
                #[cfg(not(feature = "dia"))]
                let (directories, names) = (
                    Vec::<String>::new(),
                    std::collections::BTreeMap::<String, String>::new(),
                );
                let directories =
                    if directories.is_empty() && is_real_dir(&data_path.join("Default")) {
                        vec![String::from("Default")]
                    } else {
                        directories
                    };
                for directory in directories {
                    if !is_safe_profile(&directory) || !is_real_dir(&data_path.join(&directory)) {
                        continue;
                    }
                    let label = names
                        .get(&directory)
                        .cloned()
                        .unwrap_or_else(|| directory.clone());
                    hints.push(BrowserProfileHint {
                        browser,
                        relative_path: Path::new(data_dir).join(&directory),
                        profile: Some(directory),
                        label: Some(label),
                        target: HintTarget::Directory,
                    });
                }
            }
        }
        BrowserKind::Firefox | BrowserKind::Zen => {
            for data_dir in browser.data_directories(platform) {
                let data_path = base_dir.join(data_dir);
                if !is_real_dir(&data_path) {
                    continue;
                }
                let Some(ini) =
                    read_regular_file(&data_path.join("profiles.ini"), MAX_PROFILES_INI_BYTES)
                else {
                    continue;
                };
                let text = String::from_utf8_lossy(&ini);
                for profile in profile_paths(&text) {
                    if !is_safe_relative_path(&profile) {
                        continue;
                    }
                    if !is_real_dir(&data_path.join(&profile)) {
                        continue;
                    }
                    let relative = Path::new(data_dir).join(&profile);
                    hints.push(BrowserProfileHint {
                        browser,
                        relative_path: relative,
                        profile: Some(profile.clone()),
                        label: Some(profile),
                        target: HintTarget::Directory,
                    });
                }
            }
        }
    }
    hints
}

#[cfg(feature = "dia")]
fn dia_max_local_state() -> usize {
    crate::dia::MAX_LOCAL_STATE_BYTES
}

/// Parses bookmarks bytes with the parser for `browser`.
pub fn parse_bookmarks(
    browser: BrowserKind,
    input: &[u8],
    space_name: Option<&str>,
) -> Result<Report, BrowserError> {
    match browser {
        BrowserKind::Arc => {
            #[cfg(feature = "arc-sidebar")]
            {
                crate::arc_sidebar::parse(input).map_err(BrowserError::Arc)
            }
            #[cfg(not(feature = "arc-sidebar"))]
            {
                Err(BrowserError::Unsupported {
                    browser,
                    reason: "Arc sidebar support is disabled in this build",
                })
            }
        }
        BrowserKind::Chrome | BrowserKind::Brave | BrowserKind::Dia => {
            #[cfg(feature = "dia")]
            {
                crate::dia::parse_bookmarks(input, space_name).map_err(BrowserError::Dia)
            }
            #[cfg(not(feature = "dia"))]
            {
                Err(BrowserError::Unsupported {
                    browser,
                    reason: "Chromium-family bookmark support is disabled in this build",
                })
            }
        }
        BrowserKind::Safari => {
            safari::parse_bookmarks(input, space_name).map_err(BrowserError::Safari)
        }
        BrowserKind::Firefox | BrowserKind::Zen => {
            firefox::parse_bookmarks(input, space_name).map_err(BrowserError::Firefox)
        }
        BrowserKind::HtmlBookmarks => {
            netscape_bookmarks::parse(input, space_name).map_err(BrowserError::Netscape)
        }
    }
}

#[derive(Debug)]
pub enum BrowserError {
    Unsupported {
        browser: BrowserKind,
        reason: &'static str,
    },
    #[cfg(feature = "arc-sidebar")]
    Arc(crate::arc_sidebar::SidebarError),
    #[cfg(feature = "dia")]
    Dia(crate::dia::DiaError),
    Safari(safari::SafariError),
    Firefox(firefox::FirefoxError),
    Netscape(netscape_bookmarks::NetscapeError),
}

impl std::fmt::Display for BrowserError {
    fn fmt(&self, formatter: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Unsupported { browser, reason } => {
                write!(formatter, "{}: {reason}", browser.display_name())
            }
            #[cfg(feature = "arc-sidebar")]
            Self::Arc(error) => error.fmt(formatter),
            #[cfg(feature = "dia")]
            Self::Dia(error) => error.fmt(formatter),
            Self::Safari(error) => error.fmt(formatter),
            Self::Firefox(error) => error.fmt(formatter),
            Self::Netscape(error) => error.fmt(formatter),
        }
    }
}

impl std::error::Error for BrowserError {}

fn is_real_file(path: &Path) -> bool {
    fs::symlink_metadata(path).is_ok_and(|metadata| metadata.file_type().is_file())
}

fn is_real_dir(path: &Path) -> bool {
    fs::symlink_metadata(path).is_ok_and(|metadata| metadata.file_type().is_dir())
}

fn read_regular_file(path: &Path, max: usize) -> Option<Vec<u8>> {
    let metadata = fs::symlink_metadata(path).ok()?;
    if !metadata.file_type().is_file() {
        return None;
    }
    let file = fs::File::open(path).ok()?;
    let limit = u64::try_from(max).ok()?.checked_add(1)?;
    let mut bytes = Vec::new();
    file.take(limit).read_to_end(&mut bytes).ok()?;
    (bytes.len() <= max).then_some(bytes)
}

fn is_safe_profile(name: &str) -> bool {
    !name.is_empty() && name != "." && name != ".." && !name.contains(['/', '\\', '\0'])
}

fn is_safe_relative_path(path: &str) -> bool {
    if path.is_empty() || path.contains('\0') || path.contains('\\') {
        return false;
    }
    let path = Path::new(path);
    if path.is_absolute() {
        return false;
    }
    let mut components = path.components();
    let mut any = false;
    for component in components.by_ref() {
        if !matches!(component, Component::Normal(_)) {
            return false;
        }
        any = true;
    }
    any
}

/// Reads `Path=` entries from `profiles.ini`, keeping their order and
/// skipping duplicates.
fn profile_paths(text: &str) -> Vec<String> {
    let mut paths = Vec::new();
    for line in text.lines() {
        let line = line.trim();
        if line.starts_with('[') || line.starts_with(';') || line.starts_with('#') {
            continue;
        }
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        if !key.trim().eq_ignore_ascii_case("Path") {
            continue;
        }
        let value = value.trim();
        if !value.is_empty() && !paths.iter().any(|path| path == value) {
            paths.push(value.to_owned());
        }
    }
    paths
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, Ordering};

    static NEXT_TEMP: AtomicU64 = AtomicU64::new(0);

    struct TempDir(PathBuf);

    impl TempDir {
        fn new() -> Self {
            let id = NEXT_TEMP.fetch_add(1, Ordering::Relaxed);
            let path = std::env::temp_dir()
                .join(format!("myarc-import-browsers-{}-{id}", std::process::id()));
            let _ = fs::remove_dir_all(&path);
            fs::create_dir_all(&path).unwrap();
            Self(path)
        }

        fn write(&self, relative: &str, bytes: &[u8]) {
            let path = self.0.join(relative);
            if let Some(parent) = path.parent() {
                fs::create_dir_all(parent).unwrap();
            }
            fs::write(path, bytes).unwrap();
        }

        fn mkdir(&self, relative: &str) {
            fs::create_dir_all(self.0.join(relative)).unwrap();
        }
    }

    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn registry_has_display_names_and_platform_paths() {
        assert_eq!(BrowserKind::ALL.len(), 8);
        // Dia keeps Chromium's layout under `User Data`, like Local State.
        assert_eq!(
            BrowserKind::Dia.data_directories(Platform::MacOs),
            &["Library/Application Support/Dia/User Data"]
        );
        assert_eq!(BrowserKind::Safari.display_name(), "Safari");
        assert_eq!(BrowserKind::Firefox.display_name(), "Firefox");
        assert_eq!(
            BrowserKind::Chrome.data_directories(Platform::MacOs),
            ["Library/Application Support/Google/Chrome"]
        );
        assert_eq!(
            BrowserKind::Chrome.data_directories(Platform::Linux),
            [".config/google-chrome"]
        );
        assert_eq!(
            BrowserKind::Firefox.data_directories(Platform::Linux),
            [".mozilla/firefox"]
        );
        assert!(
            BrowserKind::Safari
                .data_directories(Platform::Linux)
                .is_empty()
        );
        assert!(
            BrowserKind::HtmlBookmarks
                .data_directories(Platform::MacOs)
                .is_empty()
        );
    }

    #[test]
    fn probes_synthetic_profiles_without_the_real_home() {
        let temp = TempDir::new();
        temp.write(
            "Library/Application Support/Google/Chrome/Local State",
            br#"{"profile":{"info_cache":{"Default":{"name":"Personal"},"Profile 1":{"name":"Work"}},"profiles_order":["Default","Profile 1","../escape"]}}"#,
        );
        temp.mkdir("Library/Application Support/Google/Chrome/Default");
        temp.mkdir("Library/Application Support/Google/Chrome/Profile 1");
        temp.write(
            "Library/Application Support/Arc/StorableSidebar.json",
            b"{}",
        );
        temp.write("Library/Safari/Bookmarks.plist", b"x");
        temp.write(
            "Library/Application Support/Firefox/profiles.ini",
            b"[Profile0]\nName=default\nPath=Profiles/abc.default-release\n\n[Profile1]\nPath=../outside\n",
        );
        temp.mkdir("Library/Application Support/Firefox/Profiles/abc.default-release");
        temp.write(
            "Library/Application Support/zen/profiles.ini",
            b"[Profile0]\nPath=zen.default\n",
        );
        temp.mkdir("Library/Application Support/zen/zen.default");
        temp.write(
            "Library/Application Support/Dia/User Data/Local State",
            br#"{"profile":{"info_cache":{"Default":{"name":"Dia Home"}}}}"#,
        );
        temp.mkdir("Library/Application Support/Dia/User Data/Default");

        let chrome = BrowserKind::Chrome.profile_hints(&temp.0, Platform::MacOs);
        assert_eq!(chrome.len(), 2);
        assert_eq!(chrome[0].profile.as_deref(), Some("Default"));
        assert_eq!(chrome[0].label.as_deref(), Some("Personal"));
        assert_eq!(chrome[1].profile.as_deref(), Some("Profile 1"));
        assert_eq!(chrome[1].label.as_deref(), Some("Work"));
        assert_eq!(chrome[0].target, HintTarget::Directory);
        assert!(chrome[0].path(&temp.0).is_dir());

        let dia = BrowserKind::Dia.profile_hints(&temp.0, Platform::MacOs);
        assert_eq!(dia.len(), 1);
        assert_eq!(
            dia[0].relative_path,
            Path::new("Library/Application Support/Dia/User Data/Default")
        );
        assert_eq!(dia[0].label.as_deref(), Some("Dia Home"));

        let arc = BrowserKind::Arc.profile_hints(&temp.0, Platform::MacOs);
        assert_eq!(arc.len(), 1);
        assert_eq!(arc[0].target, HintTarget::BookmarksFile);
        assert!(arc[0].path(&temp.0).is_file());

        let safari = BrowserKind::Safari.profile_hints(&temp.0, Platform::MacOs);
        assert_eq!(safari.len(), 1);
        assert_eq!(safari[0].target, HintTarget::BookmarksFile);

        let firefox = BrowserKind::Firefox.profile_hints(&temp.0, Platform::MacOs);
        assert_eq!(firefox.len(), 1, "unsafe ../ profile must be skipped");
        assert_eq!(
            firefox[0].profile.as_deref(),
            Some("Profiles/abc.default-release")
        );

        let zen = BrowserKind::Zen.profile_hints(&temp.0, Platform::MacOs);
        assert_eq!(zen.len(), 1);
        assert_eq!(zen[0].profile.as_deref(), Some("zen.default"));

        assert!(
            BrowserKind::HtmlBookmarks
                .profile_hints(&temp.0, Platform::MacOs)
                .is_empty()
        );
        assert!(
            BrowserKind::Chrome
                .profile_hints(&temp.0, Platform::Linux)
                .is_empty()
        );
    }

    #[test]
    fn probes_linux_paths_from_a_synthetic_base() {
        let temp = TempDir::new();
        temp.write(
            ".config/google-chrome/Local State",
            br#"{"profile":{"info_cache":{"Default":{"name":"Personal"}}}}"#,
        );
        temp.mkdir(".config/google-chrome/Default");
        temp.write(
            ".mozilla/firefox/profiles.ini",
            b"[Profile0]\nPath=xyz.default\n",
        );
        temp.mkdir(".mozilla/firefox/xyz.default");
        temp.write(".zen/profiles.ini", b"[Profile0]\nPath=zen.default\n");
        temp.mkdir(".zen/zen.default");

        let chrome = BrowserKind::Chrome.profile_hints(&temp.0, Platform::Linux);
        assert_eq!(chrome.len(), 1);
        assert_eq!(
            chrome[0].relative_path,
            Path::new(".config/google-chrome/Default")
        );
        assert_eq!(
            BrowserKind::Firefox
                .profile_hints(&temp.0, Platform::Linux)
                .len(),
            1
        );
        assert_eq!(
            BrowserKind::Zen.profile_hints(&temp.0, Platform::Linux)[0].relative_path,
            Path::new(".zen/zen.default")
        );
    }

    #[test]
    fn bounded_file_read_rejects_files_over_limit() {
        let temp = TempDir::new();
        temp.write("bounded.bin", b"123456789");
        let path = temp.0.join("bounded.bin");
        assert_eq!(
            read_regular_file(&path, 9).as_deref(),
            Some(&b"123456789"[..])
        );
        assert!(read_regular_file(&path, 8).is_none());
    }

    #[test]
    fn dispatches_each_source_to_its_parser() {
        let safari = include_bytes!(concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../../tests/fixtures/safari/Bookmarks.xml"
        ));
        let firefox = include_bytes!(concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../../tests/fixtures/firefox/bookmarks.json"
        ));
        let html = b"<!DOCTYPE NETSCAPE-Bookmark-file-1><DL><p>\
            <DT><A HREF=\"https://example.test/html\">HTML</A></DL><p>";
        let report = parse_bookmarks(BrowserKind::Safari, safari, Some("Safari")).unwrap();
        assert_eq!(report.spaces[0].label, "Safari");
        assert_eq!(report.favorites.len(), 1);
        let report = parse_bookmarks(BrowserKind::Firefox, firefox, Some("Firefox")).unwrap();
        assert_eq!(report.spaces[0].label, "Firefox");
        assert_eq!(report.favorites.len(), 1);
        let report = parse_bookmarks(BrowserKind::Zen, firefox, Some("Zen")).unwrap();
        assert_eq!(report.spaces[0].label, "Zen");
        let report = parse_bookmarks(BrowserKind::HtmlBookmarks, html, Some("HTML")).unwrap();
        assert_eq!(report.spaces[0].label, "HTML");
        assert_eq!(
            report.entries().next().unwrap().url,
            "https://example.test/html"
        );
        assert!(matches!(
            parse_bookmarks(BrowserKind::Safari, b"not plist", None),
            Err(BrowserError::Safari(_))
        ));
    }

    #[cfg(all(feature = "arc-sidebar", feature = "dia"))]
    #[test]
    fn dispatches_arc_and_chromium_family_parsers() {
        let arc = include_bytes!(concat!(
            env!("CARGO_MANIFEST_DIR"),
            "/../../tests/fixtures/arc-sidebar/StorableSidebar.json"
        ));
        let report = parse_bookmarks(BrowserKind::Arc, arc, None).unwrap();
        assert!(!report.spaces.is_empty() || !report.favorites.is_empty());
        let dia = br#"{"roots":{"bookmark_bar":{"children":[
            {"type":"url","name":"Leaf","url":"https://example.test/dia"}
        ]}}}"#;
        for browser in [BrowserKind::Chrome, BrowserKind::Brave, BrowserKind::Dia] {
            let report = parse_bookmarks(browser, dia, Some("Chromium")).unwrap();
            assert_eq!(report.spaces[0].label, "Chromium");
            assert_eq!(report.entries().next().unwrap().title, "Leaf");
        }
    }
}
