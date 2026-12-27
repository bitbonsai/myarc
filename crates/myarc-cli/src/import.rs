#![forbid(unsafe_code)]

//! `myarc import`: brings Spaces, folders, Pins and Favorites from Arc, Dia,
//! a bookmarks file or a myArc Backup into a Profile's workspace file.
//!
//! This is a command-line migration tool, not a browser command: it never
//! opens a tab, fetches a URL or touches the running browser's control
//! endpoint, and it is not part of the MCP tool list. It reads untrusted
//! files through `myarc_import`'s bounded parsers, merges them into the
//! workspace with the same idempotent mapping the browser uses, and writes
//! the workspace file itself. Credentials, cookies and history are never
//! read: only the metadata files named below.
//!
//! A run is a dry run unless `--apply` is given, so the default answers what
//! would change without writing anything. `--apply` and `--undo` refuse to
//! run while the browser holds the user data directory's `SingletonLock`, and
//! hold a lock of their own from reading the workspace to replacing it, so two
//! runs cannot overwrite each other.
//! Saving keeps the workspace from before the last import as
//! `myarc-workspace-v1.json.pre-import.bak`, which `--undo` restores.

use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::ExitCode;

use myarc_import::arc_markdown::{Entry, Group, Report, Scheme, Space};
use myarc_import::arc_workspace::{self, Preview};
use myarc_import::{arc_sidebar, backup_export, dia, netscape_bookmarks};
use myarc_workspace::json_codec::{
    CodecError, FILE_NAME, WorkspaceLock, decode_workspace_json, load_workspace_json,
    read_file_bounded,
};
use myarc_workspace::{MAX_URL_BYTES, Placement, Workspace, WorkspaceSnapshot};
use serde_json::{Value, json};
use url::Url;

/// Exit code for a refused write while the browser is running, the same code
/// the rest of the CLI uses when myArc cannot be reached.
const EXIT_BROWSER_RUNNING: u8 = 3;

pub struct Invocation {
    pub command: Command,
}

pub enum Command {
    Import(Import),
    Undo(Options),
}

pub struct Import {
    pub source: Source,
    pub options: Options,
}

pub enum Source {
    /// Arc's `StorableSidebar.json`; `None` uses the default location.
    Arc { source: Option<PathBuf> },
    /// A Dia `User Data` directory or a single profile's `Bookmarks` file,
    /// optionally naming the target Space.
    Dia {
        source: Option<PathBuf>,
        space: Option<String>,
    },
    /// A Netscape bookmarks HTML file, optionally naming the target Space.
    Bookmarks {
        file: PathBuf,
        space: Option<String>,
    },
    /// A `myArc Backup.json` written by Export.
    Backup { file: PathBuf },
}

#[derive(Default)]
pub struct Options {
    pub profile: Option<PathBuf>,
    pub user_data_dir: Option<PathBuf>,
    pub source_profile: Option<String>,
    pub apply: bool,
    pub json: bool,
    pub allow_bookmarklets: bool,
}

pub fn parse(args: &[String]) -> Result<Invocation, String> {
    let mut from: Option<String> = None;
    let mut source: Option<PathBuf> = None;
    let mut space: Option<String> = None;
    let mut files: Vec<PathBuf> = Vec::new();
    let mut options = Options::default();
    let mut undo = false;
    let mut args = args.iter();
    while let Some(arg) = args.next() {
        let mut value = |flag: &str| {
            args.next()
                .map(|value| value.to_owned())
                .ok_or_else(|| format!("{flag} needs a value"))
        };
        match arg.as_str() {
            "--from" => from = Some(value("--from")?),
            "--source" => source = Some(PathBuf::from(value("--source")?)),
            "--space" => space = Some(value("--space")?),
            "--profile" => options.profile = Some(PathBuf::from(value("--profile")?)),
            "--user-data-dir" => {
                options.user_data_dir = Some(PathBuf::from(value("--user-data-dir")?));
            }
            "--source-profile" => options.source_profile = Some(value("--source-profile")?),
            "--apply" => options.apply = true,
            "--json" => options.json = true,
            "--allow-bookmarklets" => options.allow_bookmarklets = true,
            "--undo" => undo = true,
            flag if flag.starts_with('-') => {
                return Err(format!("unknown option {flag}"));
            }
            other => files.push(PathBuf::from(other)),
        }
    }
    if options.profile.is_some() && options.user_data_dir.is_some() {
        return Err(String::from(
            "use --profile or --user-data-dir, not both: --profile names the Profile folder inside it",
        ));
    }
    if undo {
        if from.is_some() || source.is_some() || space.is_some() || !files.is_empty() {
            return Err(String::from(
                "--undo takes no --from, --source, --space or file",
            ));
        }
        return Ok(Invocation {
            command: Command::Undo(options),
        });
    }
    let from = from.ok_or(String::from(
        "import needs --from arc, bookmarks, dia or backup; myarc --help lists the forms",
    ))?;
    if source.is_some() && !files.is_empty() {
        return Err(String::from(
            "give the file either as --source or as an argument, not both",
        ));
    }
    let file = source.or_else(|| files.pop());
    if !files.is_empty() {
        return Err(String::from("import takes one file"));
    }
    let source = match from.as_str() {
        "arc" => {
            if space.is_some() {
                return Err(String::from(
                    "--space only applies to --from bookmarks or dia",
                ));
            }
            Source::Arc { source: file }
        }
        "bookmarks" => Source::Bookmarks {
            file: file.ok_or(String::from("--from bookmarks needs the HTML file"))?,
            space,
        },
        "dia" => Source::Dia {
            source: file,
            space,
        },
        "backup" => {
            if space.is_some() {
                return Err(String::from(
                    "--space only applies to --from bookmarks or dia",
                ));
            }
            Source::Backup {
                file: file.ok_or(String::from("--from backup needs the backup file"))?,
            }
        }
        other => {
            return Err(format!(
                "unknown import source {other:?}; use arc, bookmarks, dia or backup"
            ));
        }
    };
    Ok(Invocation {
        command: Command::Import(Import { source, options }),
    })
}

pub fn run(invocation: Invocation) -> ExitCode {
    match invocation.command {
        Command::Import(import) => match import.run() {
            Ok(()) => ExitCode::SUCCESS,
            Err(Failure::BrowserRunning(message)) => {
                write_error(&message);
                ExitCode::from(EXIT_BROWSER_RUNNING)
            }
            Err(Failure::Other(message)) => {
                write_error(&message);
                ExitCode::FAILURE
            }
        },
        Command::Undo(options) => match undo(&options) {
            Ok(()) => ExitCode::SUCCESS,
            Err(Failure::BrowserRunning(message)) => {
                write_error(&message);
                ExitCode::from(EXIT_BROWSER_RUNNING)
            }
            Err(Failure::Other(message)) => {
                write_error(&message);
                ExitCode::FAILURE
            }
        },
    }
}

fn write_error(message: &str) {
    use std::io::Write as _;
    let _ = writeln!(std::io::stderr(), "myarc import: {message}");
}

enum Failure {
    BrowserRunning(String),
    Other(String),
}

impl From<String> for Failure {
    fn from(message: String) -> Self {
        Self::Other(message)
    }
}

impl From<CodecError> for Failure {
    fn from(error: CodecError) -> Self {
        Self::Other(error.to_string())
    }
}

/// Paths one import resolves before it reads or writes anything.
struct Target {
    profile: PathBuf,
    workspace_file: PathBuf,
    user_data_dir: PathBuf,
}

fn default_user_data_dir() -> Result<PathBuf, Failure> {
    let home = std::env::var_os("HOME").map(PathBuf::from);
    let xdg = std::env::var_os("XDG_CONFIG_HOME").map(PathBuf::from);
    resolve_user_data_dir(home, xdg, cfg!(target_os = "macos"), &|dir| {
        dir.join("Default").join(FILE_NAME).exists()
    })
}

/// myArc's user data directory on this platform, falling back on Linux to the
/// Chromium directory myArc used before its default path was changed, so an
/// existing install is found without `--user-data-dir`. The fallback applies
/// only while the myArc directory has no workspace file yet.
fn resolve_user_data_dir(
    home: Option<PathBuf>,
    xdg_config_home: Option<PathBuf>,
    macos: bool,
    has_workspace: &dyn Fn(&Path) -> bool,
) -> Result<PathBuf, Failure> {
    let home = home
        .filter(|home| !home.as_os_str().is_empty())
        .ok_or_else(|| Failure::Other(String::from("cannot find HOME; pass --user-data-dir")))?;
    if macos {
        return Ok(home.join("Library/Application Support/myArc"));
    }
    let dir = match xdg_config_home.filter(|dir| !dir.as_os_str().is_empty()) {
        Some(xdg) => xdg.join("myarc"),
        None => home.join(".config/myarc"),
    };
    if has_workspace(&dir) {
        return Ok(dir);
    }
    let legacy = home.join(".config/chromium");
    Ok(if has_workspace(&legacy) { legacy } else { dir })
}

fn target(options: &Options) -> Result<Target, Failure> {
    let user_data_dir = match (&options.user_data_dir, &options.profile) {
        (Some(dir), _) => dir.clone(),
        (None, Some(profile)) => profile
            .parent()
            .map(Path::to_path_buf)
            .unwrap_or_else(|| PathBuf::from(".")),
        (None, None) => default_user_data_dir()?,
    };
    let profile = options
        .profile
        .clone()
        .unwrap_or_else(|| user_data_dir.join("Default"));
    Ok(Target {
        workspace_file: profile.join(FILE_NAME),
        profile,
        user_data_dir,
    })
}

fn default_arc_source() -> Result<PathBuf, Failure> {
    if !cfg!(target_os = "macos") {
        return Err(Failure::Other(String::from(
            "Arc is macOS-only, so there is no default sidebar file; pass --source <StorableSidebar.json>",
        )));
    }
    let home = std::env::var_os("HOME")
        .map(PathBuf::from)
        .ok_or_else(|| Failure::Other(String::from("cannot find HOME")))?;
    Ok(home.join("Library/Application Support/Arc/StorableSidebar.json"))
}

/// Opens `path` once and reads at most `max` bytes without allocating more.
fn read_bounded(path: &Path, max: usize, what: &str) -> Result<Vec<u8>, Failure> {
    match read_file_bounded(path, max) {
        Ok(Some(bytes)) => Ok(bytes),
        Ok(None) => Err(Failure::Other(format!(
            "cannot read {what} {}: file not found",
            path.display()
        ))),
        Err(CodecError::TooLarge { len, max }) => Err(Failure::Other(format!(
            "{what} {} exceeds the {max} byte limit (read {len} bytes)",
            path.display()
        ))),
        Err(error) => Err(Failure::Other(format!(
            "cannot read {what} {}: {error}",
            path.display()
        ))),
    }
}

/// Resolves `--source-profile`: prefers a unique exact match, then a unique
/// ASCII case-insensitive match, and refuses ambiguous or missing names.
fn select_source_profile(available: &[String], wanted: &str, kind: &str) -> Result<usize, Failure> {
    let exact: Vec<usize> = available
        .iter()
        .enumerate()
        .filter(|(_, name)| name.as_str() == wanted)
        .map(|(i, _)| i)
        .collect();
    if exact.len() == 1 {
        return Ok(exact[0]);
    }
    if exact.len() > 1 {
        return Err(Failure::Other(format!(
            "{kind} profile {wanted:?} matches {} profiles identically; cannot select unambiguously",
            exact.len()
        )));
    }
    let folded: Vec<usize> = available
        .iter()
        .enumerate()
        .filter(|(_, name)| name.eq_ignore_ascii_case(wanted))
        .map(|(i, _)| i)
        .collect();
    match folded.as_slice() {
        [index] => Ok(*index),
        [] => Err(Failure::Other(format!(
            "{kind} profile {wanted:?} not found; available: {}",
            available.join(", ")
        ))),
        _ => Err(Failure::Other(format!(
            "{kind} profile {wanted:?} is ambiguous (available: {}); pass the exact name",
            available.join(", ")
        ))),
    }
}

#[derive(Default)]
struct OmittedProfiles {
    count: usize,
    spaces: usize,
    available: Vec<String>,
}

impl Import {
    fn run(self) -> Result<(), Failure> {
        let target = target(&self.options)?;
        let (report, source_label, omitted_profiles) = self.report()?;
        if self.options.apply && omitted_profiles.count > 0 && self.options.source_profile.is_none()
        {
            return Err(Failure::Other(format!(
                "source has {} additional Profile(s) ({} Space(s)) that CLI import would omit; pass --source-profile <name> (available: {}) to import one explicitly",
                omitted_profiles.count,
                omitted_profiles.spaces,
                omitted_profiles.available.join(", ")
            )));
        }
        let bookmarklets_skipped = report
            .entries()
            .filter(|entry| entry.scheme == Scheme::Other(String::from("javascript")))
            .count();
        let canonical = canonical_urls(&report, self.options.allow_bookmarklets);
        let invalid_urls_skipped = report
            .entries()
            .zip(canonical.iter())
            .filter(|(entry, url)| {
                matches!(entry.scheme, Scheme::Http | Scheme::Https) && url.is_none()
            })
            .count();

        // Locked before the read, so nothing merged here can be stale by the
        // time it is written. A dry run writes nothing, not even a lock file.
        let mut lock = None;
        let snapshot = if self.options.apply {
            refuse_running_browser(&target.user_data_dir)?;
            fs::create_dir_all(&target.profile).map_err(|error| {
                Failure::Other(format!(
                    "cannot create Profile folder {}: {error}",
                    target.profile.display()
                ))
            })?;
            lock.insert(WorkspaceLock::acquire(&target.workspace_file)?)
                .load()?
        } else {
            load_workspace_json(&target.workspace_file)?
        };
        let fresh = snapshot.is_none();
        let mut workspace = match snapshot {
            Some(snapshot) => Workspace::from_snapshot(snapshot)
                .map_err(|error| Failure::Other(error.to_string()))?,
            None => Workspace::default(),
        };
        let before_snapshot = workspace.snapshot();
        let preview = arc_workspace::preview(&report, &canonical, &workspace)
            .map_err(|error| Failure::Other(error.to_string()))?;

        if let Some(lock) = &mut lock {
            let applied = if fresh {
                arc_workspace::apply_to_new_profile(&report, &canonical, &mut workspace)
            } else {
                arc_workspace::apply(&report, &canonical, &mut workspace)
            };
            applied.map_err(|error| Failure::Other(error.to_string()))?;
            let after_snapshot = workspace.snapshot();
            if fresh || after_snapshot != before_snapshot {
                // The browser does not take the lock, so ask again.
                refuse_running_browser(&target.user_data_dir)?;
                lock.save(&after_snapshot)?;
            }
        }

        let bookmarklets_skipped = if self.options.allow_bookmarklets {
            0
        } else {
            bookmarklets_skipped
        };
        if self.options.json {
            print_json(&plan_json(
                &source_label,
                &target,
                &preview,
                bookmarklets_skipped,
                invalid_urls_skipped,
                &omitted_profiles,
                self.options.apply,
            ));
        } else {
            print_plan(
                &source_label,
                &target,
                &preview,
                bookmarklets_skipped,
                invalid_urls_skipped,
                &omitted_profiles,
                self.options.apply,
            );
        }
        Ok(())
    }

    fn report(&self) -> Result<(Report, String, OmittedProfiles), Failure> {
        match &self.source {
            Source::Arc { source } => {
                let path = match source {
                    Some(path) => path.clone(),
                    None => default_arc_source()?,
                };
                let bytes = read_arc(&path)?;
                let mut profiles = arc_sidebar::parse_profiles(&bytes).map_err(|error| {
                    Failure::Other(format!(
                        "cannot read Arc sidebar {}: {error}",
                        path.display()
                    ))
                })?;
                if profiles.is_empty() {
                    return Err(Failure::Other(String::from(
                        "Arc sidebar file has no profile to import",
                    )));
                }
                let label_for = |profile: &arc_sidebar::ProfileReport| match &profile.profile {
                    arc_sidebar::ArcProfile::Main => String::from("main"),
                    arc_sidebar::ArcProfile::Custom(dir) => dir.clone(),
                };
                let available: Vec<String> = profiles.iter().map(label_for).collect();
                let index = if let Some(wanted) = &self.options.source_profile {
                    select_source_profile(&available, wanted, "Arc")?
                } else {
                    profiles
                        .iter()
                        .position(|profile| profile.profile == arc_sidebar::ArcProfile::Main)
                        .unwrap_or(0)
                };
                let omitted_spaces: usize = profiles
                    .iter()
                    .enumerate()
                    .filter(|(i, _)| *i != index)
                    .map(|(_, p)| p.report.spaces.len())
                    .sum();
                let omitted = OmittedProfiles {
                    count: profiles.len().saturating_sub(1),
                    spaces: omitted_spaces,
                    available,
                };
                let profile = profiles.remove(index);
                Ok((profile.report, path.display().to_string(), omitted))
            }
            Source::Dia { source, space } => {
                let path = match source {
                    Some(path) => path.clone(),
                    None => default_dia_source()?,
                };
                let (report, label) = dia_report(&path, space.as_deref())?;
                Ok((report, label, OmittedProfiles::default()))
            }
            Source::Bookmarks { file, space } => {
                let bytes =
                    read_bounded(file, netscape_bookmarks::MAX_INPUT_BYTES, "bookmarks file")?;
                let report = netscape_bookmarks::parse(&bytes, space.as_deref())
                    .map_err(|error| Failure::Other(error.to_string()))?;
                Ok((
                    report,
                    file.display().to_string(),
                    OmittedProfiles::default(),
                ))
            }
            Source::Backup { file } => {
                let bytes = read_bounded(file, backup_export::MAX_BACKUP_BYTES, "backup file")?;
                let (snapshot, omitted) =
                    backup_workspace(&bytes, file, self.options.source_profile.as_deref())?;
                Ok((
                    report_from_snapshot(&snapshot),
                    file.display().to_string(),
                    omitted,
                ))
            }
        }
    }
}

/// Dia's `User Data` directory, where its bookmarks files live. Dia is a
/// macOS browser, so other platforms need --source.
fn default_dia_source() -> Result<PathBuf, Failure> {
    if !cfg!(target_os = "macos") {
        return Err(Failure::Other(String::from(
            "Dia is macOS-only, so there is no default User Data directory; pass --source <User Data dir or Bookmarks file>",
        )));
    }
    let home = std::env::var_os("HOME")
        .map(PathBuf::from)
        .ok_or_else(|| Failure::Other(String::from("cannot find HOME")))?;
    Ok(home.join("Library/Application Support/Dia/User Data"))
}

/// Refuses `path` when it is a symbolic link, so a link cannot point the
/// import at a file elsewhere.
fn refuse_symlink(path: &Path, what: &str) -> Result<(), Failure> {
    match fs::symlink_metadata(path) {
        Ok(metadata) if metadata.file_type().is_symlink() => Err(Failure::Other(format!(
            "{what} {} is a symbolic link; symlinks are not followed",
            path.display()
        ))),
        Ok(_) => Ok(()),
        Err(error) => Err(Failure::Other(format!(
            "cannot read {what} {}: {error}",
            path.display()
        ))),
    }
}

/// Reads a file the import may follow, refusing a symbolic link.
fn read_source(path: &Path, max: usize, what: &str) -> Result<Vec<u8>, Failure> {
    refuse_symlink(path, what)?;
    read_bounded(path, max, what)
}

/// The report of a Dia `User Data` directory, of one profile directory inside
/// it, or of a single `Bookmarks` file, plus the source label to print.
fn dia_report(path: &Path, space: Option<&str>) -> Result<(Report, String), Failure> {
    refuse_symlink(path, "Dia user data")?;
    let metadata = fs::metadata(path).map_err(|error| {
        Failure::Other(format!(
            "cannot read Dia user data {}: {error}",
            path.display()
        ))
    })?;
    if !metadata.is_dir() {
        let bytes = read_source(path, dia::MAX_INPUT_BYTES, "Dia bookmarks file")?;
        let report = dia::parse_bookmarks(&bytes, space)
            .map_err(|error| Failure::Other(error.to_string()))?;
        return Ok((report, path.display().to_string()));
    }
    let (profile_dir, selected, profile_count) = dia_profile_directory(path)?;
    let bookmarks = profile_dir.join("Bookmarks");
    if !bookmarks.exists() {
        return Err(Failure::Other(format!(
            "Dia profile {} has no Bookmarks file: {}",
            selected,
            bookmarks.display()
        )));
    }
    let bytes = read_source(&bookmarks, dia::MAX_INPUT_BYTES, "Dia bookmarks file")?;
    // A profile other than the default gets its own Space name, so importing
    // two Dia profiles into one workspace keeps them apart.
    let name = space
        .map(str::to_owned)
        .or_else(|| (selected != dia::DEFAULT_PROFILE).then(|| format!("Dia {selected}")));
    let report = dia::parse_bookmarks(&bytes, name.as_deref())
        .map_err(|error| Failure::Other(error.to_string()))?;
    let label = format!(
        "{} (profile {selected} of {profile_count} Dia profiles)",
        path.display()
    );
    Ok((report, label))
}

/// The profile directory to import from a Dia `User Data` directory: the one
/// Dia used last, else `Default`, else the first `Local State` names. A
/// directory holding a `Bookmarks` file is a profile directory itself.
fn dia_profile_directory(path: &Path) -> Result<(PathBuf, String, usize), Failure> {
    if path.join("Bookmarks").is_file() {
        let selected = path.file_name().map_or_else(
            || String::from(dia::DEFAULT_PROFILE),
            |name| name.to_string_lossy().into_owned(),
        );
        return Ok((path.to_path_buf(), selected, 1));
    }
    let local_state_path = path.join("Local State");
    let local_state = match fs::symlink_metadata(&local_state_path) {
        Ok(_) => read_source(
            &local_state_path,
            dia::MAX_LOCAL_STATE_BYTES,
            "Dia Local State",
        )?,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => Vec::new(),
        Err(error) => {
            return Err(Failure::Other(format!(
                "cannot read Dia Local State {}: {error}",
                local_state_path.display()
            )));
        }
    };
    let directories = dia::profile_directories(&local_state);
    let selected = dia::last_used(&local_state)
        .filter(|directory| directories.contains(directory))
        .or_else(|| {
            directories
                .iter()
                .find(|directory| *directory == dia::DEFAULT_PROFILE)
                .cloned()
        })
        .or_else(|| directories.first().cloned())
        .unwrap_or_else(|| String::from(dia::DEFAULT_PROFILE));
    let profile_count = directories.len().max(1);
    let profile_dir = path.join(&selected);
    refuse_symlink(&profile_dir, "Dia profile directory")?;
    Ok((profile_dir, selected, profile_count))
}

fn read_arc(path: &Path) -> Result<Vec<u8>, Failure> {
    if !path.exists() {
        return Err(Failure::Other(format!(
            "Arc sidebar file not found: {}. Open Arc once, or pass --source <StorableSidebar.json>",
            path.display()
        )));
    }
    read_bounded(path, arc_sidebar::MAX_INPUT_BYTES, "Arc sidebar file")
}

/// One Profile of a `myArc Backup.json` that carries a workspace, sanitized
/// through [`Workspace::from_snapshot`] so duplicate folder IDs, cycles and
/// excess depth are cleaned before building an import report.
fn backup_workspace(
    bytes: &[u8],
    path: &Path,
    source_profile: Option<&str>,
) -> Result<(WorkspaceSnapshot, OmittedProfiles), Failure> {
    let value: Value = serde_json::from_slice(bytes).map_err(|error| {
        Failure::Other(format!(
            "backup file {} is not JSON: {error}",
            path.display()
        ))
    })?;
    let format = value.get("format").and_then(Value::as_str);
    let version = value.get("version").and_then(Value::as_u64);
    if format != Some(backup_export::FORMAT) || version != Some(u64::from(backup_export::VERSION)) {
        return Err(Failure::Other(format!(
            "{} is not a myArc Backup file (format {:?}, version {:?})",
            path.display(),
            format,
            version
        )));
    }
    let profiles = value
        .get("profiles")
        .and_then(Value::as_array)
        .filter(|profiles| !profiles.is_empty())
        .ok_or_else(|| Failure::Other(String::from("backup file has no Profiles")))?;
    let mut with_workspace: Vec<(String, &Value)> = Vec::new();
    for (idx, profile) in profiles.iter().enumerate() {
        if let Some(workspace) = profile.get("workspace").filter(|w| w.is_object()) {
            let name = profile
                .get("name")
                .and_then(Value::as_str)
                .filter(|n| !n.trim().is_empty())
                .map(str::to_owned)
                .unwrap_or_else(|| format!("Profile {}", idx + 1));
            with_workspace.push((name, workspace));
        }
    }
    if with_workspace.is_empty() {
        return Err(Failure::Other(String::from(
            "backup file has no Profile with a workspace",
        )));
    }
    let available: Vec<String> = with_workspace.iter().map(|(n, _)| n.clone()).collect();
    let selected = if let Some(wanted) = source_profile {
        select_source_profile(&available, wanted, "backup")?
    } else {
        0
    };
    let omitted_spaces: usize = with_workspace
        .iter()
        .enumerate()
        .filter(|(i, _)| *i != selected)
        .filter_map(|(_, (_, w))| w.get("spaces").and_then(Value::as_array).map(Vec::len))
        .sum();
    let omitted = OmittedProfiles {
        count: with_workspace.len().saturating_sub(1),
        spaces: omitted_spaces,
        available,
    };
    let encoded = serde_json::to_vec(with_workspace[selected].1)
        .map_err(|error| Failure::Other(format!("cannot read backup workspace: {error}")))?;
    let raw = decode_workspace_json(&encoded).map_err(|error| Failure::Other(error.to_string()))?;
    let sanitized = Workspace::from_snapshot(raw)
        .map_err(|error| Failure::Other(error.to_string()))?
        .snapshot();
    Ok((sanitized, omitted))
}

/// The backup's workspace as an import report, so the same idempotent merge
/// applies: Spaces by name, folders by name and parent, and URLs per owner.
fn report_from_snapshot(snapshot: &WorkspaceSnapshot) -> Report {
    let mut report = Report {
        spaces: Vec::new(),
        favorites: Vec::new(),
        unrecognized: Vec::new(),
        omitted: BTreeMap::new(),
    };
    for item in &snapshot.items {
        if item.placement
            == (Placement::Favorite {
                profile_id: snapshot.profile_id,
            })
        {
            if let Some(entry) = entry_for(item, false) {
                report.favorites.push(entry);
            }
        }
    }
    for space in &snapshot.spaces {
        let mut pins = Vec::new();
        for item in &snapshot.items {
            if item.placement != (Placement::Pin { space_id: space.id }) {
                continue;
            }
            if snapshot
                .folders
                .iter()
                .any(|folder| folder.items.contains(&item.id))
            {
                continue;
            }
            if let Some(entry) = entry_for(item, true) {
                pins.push(entry);
            }
        }
        let groups = groups_in(snapshot, space.id, None);
        report.spaces.push(Space {
            label: space.name.clone(),
            line: 0,
            pins,
            groups,
        });
    }
    report
}

fn entry_for(item: &myarc_workspace::Item, allow_bookmarklets: bool) -> Option<Entry> {
    let url = item.canonical_url.as_deref()?;
    let scheme = scheme_of(url)?;
    if matches!(scheme, Scheme::Other(ref name) if name == "javascript") && !allow_bookmarklets {
        return None;
    }
    Some(Entry {
        url: url.to_owned(),
        scheme,
        line: 0,
        name: item.name.clone(),
        title: item.title.clone(),
    })
}

fn groups_in(
    snapshot: &WorkspaceSnapshot,
    space_id: myarc_workspace::SpaceId,
    parent: Option<myarc_workspace::FolderId>,
) -> Vec<Group> {
    let mut groups = Vec::new();
    for folder in snapshot
        .folders
        .iter()
        .filter(|folder| folder.space_id == space_id && folder.parent_id == parent)
    {
        let entries = folder
            .items
            .iter()
            .filter_map(|id| snapshot.items.iter().find(|item| item.id == *id))
            .filter_map(|item| entry_for(item, true))
            .collect();
        groups.push(Group {
            label: folder.name.clone(),
            line: 0,
            favorites: false,
            entries,
            children: groups_in(snapshot, space_id, Some(folder.id)),
        });
    }
    groups
}

fn scheme_of(url: &str) -> Option<Scheme> {
    let (name, rest) = url.split_once(':')?;
    if rest.is_empty()
        || url.chars().any(|ch| ch.is_control() || ch.is_whitespace())
        || !name.starts_with(|ch: char| ch.is_ascii_alphabetic())
        || !name
            .chars()
            .all(|ch| ch.is_ascii_alphanumeric() || matches!(ch, '+' | '-' | '.'))
    {
        return None;
    }
    let name = name.to_ascii_lowercase();
    Some(match name.as_str() {
        "http" => Scheme::Http,
        "https" => Scheme::Https,
        _ => Scheme::Other(name),
    })
}

/// Parses and canonicalizes an HTTP(S) URL with a WHATWG URL parser (including
/// IDNA/punycode host normalization and path/query percent-encoding) and checks
/// the canonical length against `MAX_URL_BYTES`, matching Chromium's `GURL`.
fn canonicalize_http_url(raw: &str) -> Option<String> {
    if raw.len() > MAX_URL_BYTES
        || raw.chars().any(|ch| ch.is_control() || ch.is_whitespace())
        || raw.contains('\\')
    {
        return None;
    }
    let parsed = Url::parse(raw).ok()?;
    if !matches!(parsed.scheme(), "http" | "https") {
        return None;
    }
    if !parsed.username().is_empty() || parsed.password().is_some() {
        return None;
    }
    let spec = parsed.as_str();
    if spec.len() > MAX_URL_BYTES {
        return None;
    }
    Some(spec.to_owned())
}

/// One slot per report entry, in [`Report::entries`] order: a validated,
/// canonicalized HTTP(S) URL, or a `javascript:` Pin only with
/// `--allow-bookmarklets`. Favorites cannot hold a bookmarklet, so one there
/// is left out. Invalid HTTP(S) URLs return `None` so they are omitted rather
/// than written into a snapshot Chromium would reject.
fn canonical_urls(report: &Report, allow_bookmarklets: bool) -> Vec<Option<String>> {
    let favorite_count = report.favorites.len();
    report
        .entries()
        .enumerate()
        .map(|(index, entry)| match entry.scheme {
            Scheme::Http | Scheme::Https => canonicalize_http_url(&entry.url),
            _ if allow_bookmarklets
                && index >= favorite_count
                && entry.scheme == Scheme::Other(String::from("javascript")) =>
            {
                Some(entry.url.clone())
            }
            _ => None,
        })
        .collect()
}

/// Fails while the browser holds the user data directory, or when that cannot
/// be told: only a missing lock means the browser is closed.
fn refuse_running_browser(user_data_dir: &Path) -> Result<(), Failure> {
    let lock = user_data_dir.join("SingletonLock");
    let metadata = match fs::symlink_metadata(&lock) {
        Ok(metadata) => metadata,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => return Ok(()),
        Err(error) => {
            return Err(Failure::Other(format!(
                "cannot tell whether myArc is running, so nothing was written: cannot read {}: {error}",
                lock.display()
            )));
        }
    };
    if metadata.file_type().is_symlink() {
        if let Ok(target) = fs::read_link(&lock) {
            if let Some(pid) = target
                .to_string_lossy()
                .rsplit_once('-')
                .and_then(|(_, pid)| pid.parse::<u32>().ok())
            {
                if !process_alive(pid) {
                    // The lock outlived a crash; writing is safe.
                    return Ok(());
                }
            }
        }
    }
    Err(Failure::BrowserRunning(format!(
        "myArc appears to be running ({}) - quit it, then run this again; the workspace file is not written while it is open",
        lock.display()
    )))
}

fn process_alive(pid: u32) -> bool {
    match std::process::Command::new("kill")
        .args(["-0", &pid.to_string()])
        .output()
    {
        Ok(output) => {
            output.status.success()
                || !String::from_utf8_lossy(&output.stderr).contains("No such process")
        }
        // Without a way to ask, treat the lock as held rather than risk a
        // concurrent writer.
        Err(_) => true,
    }
}

fn undo(options: &Options) -> Result<(), Failure> {
    let target = target(options)?;
    refuse_running_browser(&target.user_data_dir)?;
    // Only a missing Profile folder can be ruled out before locking. A killed
    // import may have left neither a workspace nor a backup under its usual
    // name, and taking the lock is what puts them back.
    if matches!(fs::metadata(&target.profile), Err(error) if error.kind() == std::io::ErrorKind::NotFound)
    {
        return Err(Failure::Other(format!(
            "nothing to undo: there is no Profile folder {}",
            target.profile.display()
        )));
    }
    let mut lock = WorkspaceLock::acquire(&target.workspace_file)?;
    refuse_running_browser(&target.user_data_dir)?;
    if !lock.undo()? {
        return Err(Failure::Other(format!(
            "nothing to undo: {} has no pre-import backup",
            target.workspace_file.display()
        )));
    }
    if options.json {
        print_json(&json!({
            "mode": "undo",
            "profile": target.profile.display().to_string(),
            "workspace": target.workspace_file.display().to_string(),
            "restored": true,
        }));
    } else {
        println!("restored: {}", target.workspace_file.display());
    }
    Ok(())
}

fn plan_json(
    source: &str,
    target: &Target,
    preview: &Preview,
    bookmarklets_skipped: usize,
    invalid_urls_skipped: usize,
    omitted_profiles: &OmittedProfiles,
    applied: bool,
) -> Value {
    let folders_total = preview.total_folder_count();
    let folders_new = preview.new_folder_count();
    json!({
        "mode": "import",
        "source": source,
        "profile": target.profile.display().to_string(),
        "workspace": target.workspace_file.display().to_string(),
        "applied": applied,
        "counts": {
            "spaces": {"new": preview.new_space_count(), "existing": preview.spaces.len() - preview.new_space_count()},
            "folders": {"new": folders_new, "existing": folders_total - folders_new},
            "pins": {"new": preview.new_pin_count(), "existing": preview.kept_pin_count()},
            "favorites": {"new": preview.new_favorite_count(), "existing": preview.kept_favorites},
            "skipped_duplicates": preview.kept_pin_count() + preview.kept_favorites,
            "bookmarklets_skipped": bookmarklets_skipped,
            "invalid_urls_skipped": invalid_urls_skipped,
            "omitted_profiles": omitted_profiles.count,
            "omitted_profile_spaces": omitted_profiles.spaces,
        },
        "secrets": 0,
    })
}

fn print_json(value: &Value) {
    println!("{value}");
}

fn print_plan(
    source: &str,
    target: &Target,
    preview: &Preview,
    bookmarklets_skipped: usize,
    invalid_urls_skipped: usize,
    omitted_profiles: &OmittedProfiles,
    applied: bool,
) {
    let folders_total = preview.total_folder_count();
    let folders_new = preview.new_folder_count();
    println!("source: {source}");
    println!("profile: {}", target.profile.display());
    println!("workspace: {}", target.workspace_file.display());
    println!(
        "spaces: {} new, {} already present",
        preview.new_space_count(),
        preview.spaces.len() - preview.new_space_count()
    );
    println!(
        "folders: {folders_new} new, {} already present",
        folders_total - folders_new
    );
    println!(
        "pins: {} new, {} already present",
        preview.new_pin_count(),
        preview.kept_pin_count()
    );
    println!(
        "favorites: {} new, {} already present",
        preview.new_favorite_count(),
        preview.kept_favorites
    );
    println!(
        "skipped duplicates: {}",
        preview.kept_pin_count() + preview.kept_favorites
    );
    if bookmarklets_skipped > 0 {
        println!(
            "bookmarklets skipped: {bookmarklets_skipped} (pass --allow-bookmarklets to import them)"
        );
    } else {
        println!("bookmarklets skipped: 0");
    }
    if invalid_urls_skipped > 0 {
        println!("invalid URLs omitted: {invalid_urls_skipped}");
    }
    if omitted_profiles.count > 0 {
        println!(
            "omitted profiles: {} ({} Space(s); available: {}; pass --source-profile <name> to select one)",
            omitted_profiles.count,
            omitted_profiles.spaces,
            omitted_profiles.available.join(", ")
        );
    }
    println!("secrets: 0 (passwords, cookies, and history are never imported)");
    if applied {
        println!("applied: workspace written");
    } else {
        println!("applied: no (dry run; pass --apply to write)");
    }
}

#[cfg(test)]
mod tests {
    use std::fs;

    use super::*;

    /// Unique directory under the system temp dir, removed on drop.
    struct TempDir(PathBuf);

    impl TempDir {
        fn new() -> Self {
            use std::sync::atomic::{AtomicU32, Ordering};
            static NEXT: AtomicU32 = AtomicU32::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let path =
                std::env::temp_dir().join(format!("myarc-import-paths-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&path);
            fs::create_dir_all(&path).expect("create temp dir");
            Self(path)
        }
    }

    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn workspace_in(dir: &Path) -> bool {
        dir.join("Default").join(FILE_NAME).exists()
    }

    fn resolve_result(home: &Path, xdg: Option<PathBuf>, macos: bool) -> Result<PathBuf, Failure> {
        resolve_user_data_dir(Some(home.to_path_buf()), xdg, macos, &workspace_in)
    }

    fn resolve(home: &Path, xdg: Option<&Path>, macos: bool) -> PathBuf {
        match resolve_result(home, xdg.map(Path::to_path_buf), macos) {
            Ok(dir) => dir,
            Err(_) => panic!("home is set"),
        }
    }

    #[test]
    fn macos_uses_capital_a_application_support_myarc() {
        let home = TempDir::new();
        assert_eq!(
            resolve(&home.0, None, true),
            home.0.join("Library/Application Support/myArc")
        );
    }

    #[test]
    fn linux_respects_xdg_config_home() {
        let home = TempDir::new();
        let xdg = TempDir::new();
        assert_eq!(resolve(&home.0, Some(&xdg.0), false), xdg.0.join("myarc"));
    }

    #[test]
    fn linux_falls_back_to_home_config() {
        let home = TempDir::new();
        assert_eq!(resolve(&home.0, None, false), home.0.join(".config/myarc"));
        assert_eq!(
            resolve_result(&home.0, Some(PathBuf::new()), false).ok(),
            Some(home.0.join(".config/myarc")),
            "an empty XDG_CONFIG_HOME is ignored"
        );
    }

    #[test]
    fn linux_uses_legacy_chromium_dir_only_when_it_has_the_workspace() {
        let home = TempDir::new();
        let legacy = home.0.join(".config/chromium");
        assert_eq!(
            resolve(&home.0, None, false),
            home.0.join(".config/myarc"),
            "no workspace anywhere keeps the myArc directory"
        );

        fs::create_dir_all(legacy.join("Default")).expect("create legacy dir");
        fs::write(legacy.join("Default").join(FILE_NAME), b"{}").expect("write workspace");
        assert_eq!(resolve(&home.0, None, false), legacy);

        let myarc = home.0.join(".config/myarc");
        fs::create_dir_all(myarc.join("Default")).expect("create myArc dir");
        fs::write(myarc.join("Default").join(FILE_NAME), b"{}").expect("write workspace");
        assert_eq!(
            resolve(&home.0, None, false),
            myarc,
            "an existing myArc workspace wins over the legacy directory"
        );
    }

    #[cfg(unix)]
    #[test]
    fn only_a_missing_singleton_lock_means_the_browser_is_closed() {
        let dir = TempDir::new();
        assert!(refuse_running_browser(&dir.0).is_ok());
        assert!(refuse_running_browser(&dir.0.join("missing")).is_ok());
        // A file where the directory belongs fails with something other than
        // "not found", as a permission error does.
        let file = dir.0.join("file");
        fs::write(&file, b"x").expect("write file");
        match refuse_running_browser(&file) {
            Err(Failure::Other(message)) => {
                assert!(message.contains("cannot tell whether myArc is running"));
            }
            _ => panic!("an unreadable lock must refuse the write"),
        }
    }

    #[test]
    fn source_profile_prefers_exact_match_and_rejects_ambiguity() {
        let names = vec![String::from("work"), String::from("Work")];
        assert_eq!(
            select_source_profile(&names, "Work", "backup").ok(),
            Some(1)
        );
        assert_eq!(
            select_source_profile(&names, "work", "backup").ok(),
            Some(0)
        );
        assert!(select_source_profile(&names, "WORK", "backup").is_err());
        let unique = vec![String::from("Personal"), String::from("Work")];
        assert_eq!(
            select_source_profile(&unique, "work", "backup").ok(),
            Some(1)
        );
    }

    #[test]
    fn canonicalize_http_url_matches_whatwg_and_length_bounds() {
        assert_eq!(
            canonicalize_http_url("http://école.test/").as_deref(),
            Some("http://xn--cole-9oa.test/")
        );
        assert_eq!(
            canonicalize_http_url("HTTPS://[::1]:8080/ok").as_deref(),
            Some("https://[::1]:8080/ok")
        );
        assert_eq!(canonicalize_http_url("https://example.test:99999/"), None);
        assert_eq!(canonicalize_http_url("https://[abcd]/"), None);
        assert_eq!(canonicalize_http_url("https://256.256.256.256/"), None);
        assert_eq!(canonicalize_http_url("https://example.123/"), None);
        assert_eq!(canonicalize_http_url("https://example.１２３/"), None);
        assert_eq!(
            canonicalize_http_url(&format!("https://example.test/{}", "é".repeat(1500))),
            None
        );
        assert_eq!(
            canonicalize_http_url(&format!("https://example.test/{}", "{".repeat(2800))),
            None
        );
        assert_eq!(
            canonicalize_http_url(&format!("https://école.test/{}", "a".repeat(8171))),
            None
        );
    }
}
