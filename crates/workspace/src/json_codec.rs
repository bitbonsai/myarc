//! Dependency-free codec for the Profile's workspace file,
//! `myarc-workspace-v1.json`, that `WorkspaceService` reads and writes.
//!
//! The file is the browser's storage format, not a private one: the C++
//! encoder and decoder in `browser/foundation/workspace_service.cc` are the
//! authority, and this module follows them key for key, including which keys
//! are only written when set and which damaged values are read as unset rather
//! than failing the file. A change an older build must not ignore needs a new
//! version, so `version` stays 1.
//!
//! Encoding writes compact JSON with IDs as decimal strings, the same shape
//! `base::WriteJson` gives the native encoder. Decoding is bounded: it refuses
//! more than [`MAX_FILE_BYTES`], nesting deeper than [`MAX_JSON_DEPTH`], or
//! more than [`MAX_VALUES`] parsed values before building owned state, and it
//! checks the workspace's own count and text limits while mapping.
//!
//! [`load_workspace_json`] reads the file. [`WorkspaceLock`] keeps other
//! `myarc import` runs out from the read to the write. Its save writes a
//! temporary sibling and renames it over the target, which is atomic within a
//! directory, and keeps the file it replaces as
//! `myarc-workspace-v1.json.pre-import.bak`, so `myarc import --undo` restores
//! the state from before the last import. Both refuse a symlinked file or
//! directory, including a path with a trailing slash, which POSIX APIs would
//! otherwise follow into a directory.

use std::collections::BTreeSet;
use std::fmt;
use std::fs::{self, File, OpenOptions, TryLockError};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};

use crate::archive::ArchiveInterval;
use crate::folder::Folder;
use crate::split::Split;
use crate::store::{self, sibling};
use crate::{
    ArchivedTab, FolderId, Item, ItemId, MAX_ARCHIVED_TABS, MAX_FOLDERS, MAX_ITEMS,
    MAX_SPACE_ICON_BYTES, MAX_SPACE_NAME_BYTES, MAX_SPACES, MAX_TITLE_BYTES, MAX_URL_BYTES,
    MAX_WINDOWS, Placement, SNAPSHOT_VERSION, Space, SpaceIcon, SpaceId, SpaceTheme, WindowState,
    Workspace, WorkspaceSnapshot,
};

/// Name of the workspace file inside a Profile directory.
pub const FILE_NAME: &str = "myarc-workspace-v1.json";

/// Suffix of the copy a save through this module keeps, so `myarc
/// import --undo` can restore the state from before the last import.
pub const PRE_IMPORT_BACKUP_SUFFIX: &str = ".pre-import.bak";

/// Suffix of the recovery copy [`WorkspaceLock::undo`] saves from the
/// workspace it replaced.
pub const PRE_UNDO_BACKUP_SUFFIX: &str = ".pre-undo.bak";

/// Starts the suffix of an undo point whose workspace was gone when a new one
/// was saved. The save's token follows, so each keeps a file of its own.
const UNPAIRED_PREFIX: &str = ".pre-import.unpaired-";

const LOCK_SUFFIX: &str = ".lock";

const STAGED_PREFIX: &str = ".import-";
const STAGED_NEW_SUFFIX: &str = ".new";
const STAGED_UNDO_SUFFIX: &str = ".bak";

/// Largest workspace file accepted, the native decoder's bound.
pub const MAX_FILE_BYTES: usize = 20 * 1024 * 1024;

/// Deepest JSON nesting accepted, the native decoder's bound.
pub const MAX_JSON_DEPTH: usize = 8;

/// Most values one file may parse into, which bounds the intermediate tree
/// before owned state is built.
pub const MAX_VALUES: usize = 200_000;

/// Auto Archive's default, which the file leaves unwritten.
const DEFAULT_ARCHIVE_INTERVAL_SECS: u64 = 12 * 60 * 60;

#[derive(Debug)]
pub enum CodecError {
    /// The file is larger than [`MAX_FILE_BYTES`].
    TooLarge { len: usize, max: usize },
    /// The file is not UTF-8 text.
    NotUtf8,
    /// The file is not valid JSON, or is valid JSON of the wrong shape.
    Invalid(&'static str),
    /// A newer build wrote it, so this build must not replace it.
    UnsupportedVersion(u32),
    /// The path or one of its directories is a symlink.
    Symlink(PathBuf),
    /// Another process holds the lock at this path.
    Locked(PathBuf),
    /// The file changed after it was read, so writing would lose the change.
    Changed(PathBuf),
    /// An I/O error while reading, writing or renaming the file.
    Io(String),
}

impl fmt::Display for CodecError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::TooLarge { len, max } => {
                write!(
                    formatter,
                    "workspace file is {len} bytes; the limit is {max} bytes"
                )
            }
            Self::NotUtf8 => formatter.write_str("workspace file is not UTF-8 text"),
            Self::Invalid(reason) => write!(formatter, "workspace file is invalid: {reason}"),
            Self::UnsupportedVersion(version) => write!(
                formatter,
                "workspace file version {version} is newer than this build reads; move it aside rather than replacing it"
            ),
            Self::Symlink(path) => write!(
                formatter,
                "refusing {}: it is a symbolic link; replace it with a real file or directory",
                path.display()
            ),
            Self::Locked(path) => write!(
                formatter,
                "another myarc import is using this workspace ({} is locked); run this again when it finishes",
                path.display()
            ),
            Self::Changed(path) => write!(
                formatter,
                "{} changed while it was being updated, so nothing was written; run this again",
                path.display()
            ),
            Self::Io(message) => formatter.write_str(message),
        }
    }
}

impl std::error::Error for CodecError {}

fn io_error(action: &str, path: &Path, error: io::Error) -> CodecError {
    CodecError::Io(format!("{action} {}: {error}", path.display()))
}

/// `path` without a trailing separator, which POSIX would otherwise resolve
/// through a symlink to a directory.
fn normalized(path: &Path) -> PathBuf {
    path.components().collect()
}

/// Refuses `path` when it or one of its existing directories is a symlink.
pub fn check_not_symlink(path: &Path) -> Result<PathBuf, CodecError> {
    // Only the target itself is checked: system directories such as /var are
    // symlinks themselves, and a user's Profile path is expected to be usable.
    let path = normalized(path);
    match fs::symlink_metadata(&path) {
        Ok(metadata) if metadata.file_type().is_symlink() => Err(CodecError::Symlink(path)),
        _ => Ok(path),
    }
}

/// Opens `path` once and reads at most `max` bytes, refusing larger files
/// without allocating the full size. Returns `Ok(None)` when missing.
pub fn read_file_bounded(path: &Path, max: usize) -> Result<Option<Vec<u8>>, CodecError> {
    let file = match File::open(path) {
        Ok(file) => file,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(error) => return Err(io_error("cannot read", path, error)),
    };
    let mut bytes = Vec::new();
    file.take(max as u64 + 1)
        .read_to_end(&mut bytes)
        .map_err(|error| io_error("cannot read", path, error))?;
    if bytes.len() > max {
        return Err(CodecError::TooLarge {
            len: bytes.len(),
            max,
        });
    }
    Ok(Some(bytes))
}

/// Reads and decodes `path`. Returns `None` when the file does not exist,
/// which is a Profile that has not saved a workspace yet.
pub fn load_workspace_json(path: &Path) -> Result<Option<WorkspaceSnapshot>, CodecError> {
    let path = check_not_symlink(path)?;
    match read_file_bounded(&path, MAX_FILE_BYTES)? {
        Some(bytes) => decode_workspace_json(&bytes).map(Some),
        None => Ok(None),
    }
}

/// Where a save through this module keeps the workspace it replaced.
pub fn pre_import_backup_path(path: &Path) -> PathBuf {
    sibling(path, PRE_IMPORT_BACKUP_SUFFIX)
}

/// Where [`WorkspaceLock::undo`] preserves the workspace it replaced.
pub fn pre_undo_backup_path(path: &Path) -> PathBuf {
    sibling(path, PRE_UNDO_BACKUP_SUFFIX)
}

/// Where the lock that [`WorkspaceLock`] holds lives. The file stays after the
/// lock is released, because removing it would let two writers lock two files.
pub fn lock_path(path: &Path) -> PathBuf {
    sibling(path, LOCK_SUFFIX)
}

/// Writes `bytes` to `path` in one atomic rename.
fn replace_atomically(path: &Path, bytes: &[u8]) -> Result<(), CodecError> {
    let temp = store::write_temp(path, bytes, true)
        .map_err(|error| io_error("cannot write", path, error))?;
    fs::rename(&temp, path)
        .inspect_err(|_| {
            let _ = fs::remove_file(&temp);
        })
        .map_err(|error| io_error("cannot replace", path, error))
}

/// Removes `path`, which may already be gone.
fn remove_if_present(path: &Path) -> Result<(), CodecError> {
    match fs::remove_file(path) {
        Err(error) if error.kind() != io::ErrorKind::NotFound => {
            Err(io_error("cannot remove", path, error))
        }
        _ => Ok(()),
    }
}

/// The files of one save, named by its token. They tell a later run how far a
/// killed save got: `.new` is written first, and committing renames it over the
/// workspace. While `.new` exists the save never happened, so its `.bak` is
/// dropped and a backup it moved to `.unpaired-<token>.bak` goes back. Without
/// `.new` the save did happen: `.bak` is its undo point, and an unpaired backup
/// stays where it is.
struct Staged {
    path: PathBuf,
    new: PathBuf,
    /// The replaced workspace. Not written when there was none.
    undo: PathBuf,
    /// Where an undo point goes whose workspace was gone before this save.
    unpaired: PathBuf,
}

impl Staged {
    fn named(path: &Path, token: &str) -> Self {
        let staged = |suffix| sibling(path, &format!("{STAGED_PREFIX}{token}{suffix}"));
        Self {
            path: path.to_owned(),
            new: staged(STAGED_NEW_SUFFIX),
            undo: staged(STAGED_UNDO_SUFFIX),
            unpaired: sibling(path, &format!("{UNPAIRED_PREFIX}{token}.bak")),
        }
    }

    /// Drops an uncommitted save. `.new` goes last, once everything else is on
    /// the disk, because it is what marks the save as uncommitted.
    fn discard(&self) -> Result<(), CodecError> {
        remove_if_present(&self.undo)?;
        let backup = pre_import_backup_path(&self.path);
        if exists(&self.unpaired)? && !exists(&backup)? {
            fs::rename(&self.unpaired, &backup)
                .map_err(|error| io_error("cannot restore", &backup, error))?;
        }
        sync_dir(&self.path)?;
        remove_if_present(&self.new)
    }
}

/// Whether anything is at `path`, a symlink included.
fn exists(path: &Path) -> Result<bool, CodecError> {
    match fs::symlink_metadata(path) {
        Ok(_) => Ok(true),
        Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(false),
        Err(error) => Err(io_error("cannot read", path, error)),
    }
}

fn sync_dir(path: &Path) -> Result<(), CodecError> {
    store::sync_dir(path).map_err(|error| io_error("cannot flush the folder of", path, error))
}

/// Exclusive access to a Profile's workspace file for one read-merge-write or
/// undo. Other `myarc import` runs are refused until it is dropped. The
/// browser does not take this lock, so callers also check that it is closed,
/// and every write first checks that the file is still the one that was read.
#[derive(Debug)]
pub struct WorkspaceLock {
    path: PathBuf,
    /// The file's bytes when last read or written here.
    current: Option<Vec<u8>>,
    _lock: File,
}

impl WorkspaceLock {
    /// Locks the workspace file at `path`, finishes or drops a save that was
    /// killed halfway, and reads the file. Fails with [`CodecError::Locked`]
    /// when another process holds the lock, and on any other lock error.
    pub fn acquire(path: &Path) -> Result<Self, CodecError> {
        let path = check_not_symlink(path)?;
        let lock_path = check_not_symlink(&lock_path(&path))?;
        let mut options = OpenOptions::new();
        options.read(true).write(true).create(true).truncate(false);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        let lock = options
            .open(&lock_path)
            .map_err(|error| io_error("cannot open lock file", &lock_path, error))?;
        match lock.try_lock() {
            Ok(()) => {}
            Err(TryLockError::WouldBlock) => return Err(CodecError::Locked(lock_path)),
            Err(TryLockError::Error(error)) => {
                return Err(io_error("cannot lock", &lock_path, error));
            }
        }
        recover(&path)?;
        let current = read_file_bounded(&path, MAX_FILE_BYTES)?;
        Ok(Self {
            path,
            current,
            _lock: lock,
        })
    }

    /// Decodes the workspace, or `None` when the Profile has not saved one.
    pub fn load(&self) -> Result<Option<WorkspaceSnapshot>, CodecError> {
        self.current
            .as_deref()
            .map(decode_workspace_json)
            .transpose()
    }

    /// Saves `snapshot` and keeps the workspace it replaces as the undo point.
    /// A process killed at any step leaves the old workspace with the old undo
    /// point or the new workspace with the new one, once the next `acquire`
    /// has run.
    pub fn save(&mut self, snapshot: &WorkspaceSnapshot) -> Result<(), CodecError> {
        let backup = regular_or_missing(&pre_import_backup_path(&self.path))?;
        let encoded = encode_workspace_json(snapshot).into_bytes();
        let staged = self.stage(&encoded)?;
        if let Err(error) = self.commit(&staged, &backup) {
            // Whatever is left is dropped by the next `acquire`.
            let _ = staged.discard();
            return Err(error);
        }
        if self.current.is_some() {
            let undo = &staged.undo;
            if let Err(error) = fs::rename(undo, &backup) {
                // Put the old workspace back rather than keep the new one
                // without its undo point. If that fails too, the staged undo
                // point stays and the next `acquire` moves it into place.
                return Err(match fs::rename(undo, &self.path) {
                    Ok(()) => io_error("cannot replace", &backup, error),
                    Err(rollback) => CodecError::Io(format!(
                        "cannot replace {}: {error}; rollback of {} also failed ({rollback}); previous workspace preserved at {}",
                        backup.display(),
                        self.path.display(),
                        undo.display()
                    )),
                });
            }
        }
        self.current = Some(encoded);
        sync_dir(&self.path)
    }

    /// Writes and flushes the new workspace and the undo point under names of
    /// their own, touching nothing in use.
    fn stage(&self, encoded: &[u8]) -> Result<Staged, CodecError> {
        let staged = Staged::named(&self.path, &store::unique_token());
        let write = |path: &Path, bytes: &[u8]| {
            store::create_private(path)
                .and_then(|mut file| {
                    file.write_all(bytes)?;
                    file.sync_all()
                })
                .map_err(|error| io_error("cannot write", path, error))
        };
        let mut result = write(&staged.new, encoded);
        if let (Ok(()), Some(current)) = (&result, &self.current) {
            result = write(&staged.undo, current);
        }
        if let Err(error) = result.and_then(|()| sync_dir(&self.path)) {
            let _ = staged.discard();
            return Err(error);
        }
        Ok(staged)
    }

    /// Renames the staged workspace into place, which decides the save.
    fn commit(&self, staged: &Staged, backup: &Path) -> Result<(), CodecError> {
        self.check_unchanged()?;
        // Nothing to go back to: an undo point from an earlier workspace must
        // not be taken for this one's. It may be the only copy, so keep it.
        // Until the next rename, `discard` puts it back.
        if self.current.is_none() && exists(backup)? {
            fs::rename(backup, &staged.unpaired)
                .map_err(|error| io_error("cannot set aside", backup, error))?;
            sync_dir(&self.path)?;
        }
        fs::rename(&staged.new, &self.path)
            .map_err(|error| io_error("cannot replace", &self.path, error))
    }

    /// Validates the undo point and renames it over the workspace, which
    /// restores and consumes it in one step, so a repeated undo cannot
    /// overwrite later work. The workspace it replaces is kept as
    /// `.pre-undo.bak`. Returns `false` when there is nothing to restore.
    pub fn undo(&mut self) -> Result<bool, CodecError> {
        let backup = check_not_symlink(&pre_import_backup_path(&self.path))?;
        let Some(bytes) = read_file_bounded(&backup, MAX_FILE_BYTES)? else {
            return Ok(false);
        };
        let snapshot = decode_workspace_json(&bytes)?;
        Workspace::from_snapshot(snapshot)
            .map_err(|_| CodecError::Invalid("pre-import backup failed workspace validation"))?;
        if let Some(current) = &self.current {
            let pre_undo = check_not_symlink(&pre_undo_backup_path(&self.path))?;
            replace_atomically(&pre_undo, current)?;
            sync_dir(&self.path)?;
        }
        self.check_unchanged()?;
        // The older workspace must not read as deletions on the next sync.
        crate::icloud_mirror::forget_base(store::parent_dir(&self.path));
        fs::rename(&backup, &self.path)
            .map_err(|error| io_error("cannot replace", &self.path, error))?;
        self.current = Some(bytes);
        sync_dir(&self.path)?;
        Ok(true)
    }

    /// Refuses to go on when a writer that ignores the lock changed the file.
    /// Compares the bytes, which unlike the modification time cannot miss a
    /// change within the clock's resolution.
    fn check_unchanged(&self) -> Result<(), CodecError> {
        check_not_symlink(&self.path)?;
        if read_file_bounded(&self.path, MAX_FILE_BYTES)? == self.current {
            Ok(())
        } else {
            Err(CodecError::Changed(self.path.clone()))
        }
    }
}

/// Refuses `path` when something other than a regular file is there, before
/// anything is renamed.
fn regular_or_missing(path: &Path) -> Result<PathBuf, CodecError> {
    let path = check_not_symlink(path)?;
    match fs::symlink_metadata(&path) {
        Ok(metadata) if !metadata.is_file() => Err(CodecError::Io(format!(
            "cannot replace {}: it is not a regular file",
            path.display()
        ))),
        Err(error) if error.kind() != io::ErrorKind::NotFound => {
            Err(io_error("cannot read", &path, error))
        }
        _ => Ok(path),
    }
}

/// Finishes or drops saves of `path` that were killed halfway, as [`Staged`]
/// describes. Only call it with the lock held.
fn recover(path: &Path) -> Result<(), CodecError> {
    let Some(prefix) = path
        .file_name()
        .and_then(|name| name.to_str())
        .map(|name| format!("{name}{STAGED_PREFIX}"))
    else {
        return Ok(());
    };
    let dir = store::parent_dir(path);
    let list_error = |error| io_error("cannot list", dir, error);
    let mut unfinished = BTreeSet::new();
    let mut undo_points = BTreeSet::new();
    for entry in fs::read_dir(dir).map_err(list_error)? {
        let entry = entry.map_err(list_error)?;
        let name = entry.file_name();
        let Some(rest) = name.to_str().and_then(|name| name.strip_prefix(&prefix)) else {
            continue;
        };
        // Anything without a token of ours is someone else's file.
        let token = |suffix| {
            rest.strip_suffix(suffix)
                .filter(|text| store::is_token(text))
        };
        if let Some(token) = token(STAGED_NEW_SUFFIX) {
            unfinished.insert(token.to_owned());
        } else if let Some(token) = token(STAGED_UNDO_SUFFIX) {
            undo_points.insert(token.to_owned());
        }
    }
    if unfinished.is_empty() && undo_points.is_empty() {
        return Ok(());
    }
    for token in &unfinished {
        Staged::named(path, token).discard()?;
    }
    // Tokens sort by time, so the newest undo point ends up in place.
    for token in undo_points.difference(&unfinished) {
        let backup = regular_or_missing(&pre_import_backup_path(path))?;
        fs::rename(Staged::named(path, token).undo, &backup)
            .map_err(|error| io_error("cannot replace", &backup, error))?;
    }
    sync_dir(path)
}

/// Locks `path`, then saves `snapshot` over whatever is there, keeping it as
/// the undo point. To merge into the current workspace, hold a
/// [`WorkspaceLock`] from the read to the save instead.
pub fn save_workspace_json(path: &Path, snapshot: &WorkspaceSnapshot) -> Result<(), CodecError> {
    WorkspaceLock::acquire(path)?.save(snapshot)
}

/// Locks `path`, then restores its undo point; see [`WorkspaceLock::undo`].
pub fn restore_pre_import_backup(path: &Path) -> Result<bool, CodecError> {
    WorkspaceLock::acquire(path)?.undo()
}

/// Encodes `snapshot` in the native file's shape: compact JSON, IDs as decimal
/// strings, and optional keys only when set.
pub fn encode_workspace_json(snapshot: &WorkspaceSnapshot) -> String {
    let mut out = String::new();
    out.push('{');
    out.push_str("\"version\":");
    out.push_str(&snapshot.version.to_string());
    push_id(&mut out, "profile_id", snapshot.profile_id);
    push_id(&mut out, "next_space_id", snapshot.next_space_id);
    push_id(&mut out, "next_item_id", snapshot.next_item_id);
    push_id(&mut out, "next_window_id", snapshot.next_window_id);

    out.push_str(",\"spaces\":[");
    for (index, space) in snapshot.spaces.iter().enumerate() {
        if index > 0 {
            out.push(',');
        }
        out.push('{');
        push_id(&mut out, "id", space.id);
        push_id(&mut out, "profile_id", space.profile_id);
        out.push_str(",\"name\":");
        push_json_string(&mut out, &space.name);
        if let Some(icon) = &space.icon {
            let (kind, text) = match icon {
                SpaceIcon::Emoji(text) => (1, text.as_str()),
                SpaceIcon::Named(text) => (2, text.as_str()),
            };
            out.push_str(",\"icon_kind\":");
            out.push_str(&kind.to_string());
            out.push_str(",\"icon\":");
            push_json_string(&mut out, text);
        }
        if let Some(theme) = &space.theme {
            out.push_str(",\"theme_color\":");
            out.push_str(&theme.color.to_string());
            out.push_str(",\"theme_opacity\":");
            out.push_str(&theme.opacity.to_string());
            if let Some(color_2) = space.theme_color_2 {
                out.push_str(",\"theme_color_2\":");
                out.push_str(&color_2.to_string());
            }
            if space.theme_grain > 0 {
                out.push_str(",\"theme_grain\":");
                out.push_str(&space.theme_grain.to_string());
            }
            if let Some(angle) = space.theme_angle {
                out.push_str(",\"theme_angle\":");
                out.push_str(&angle.to_string());
            }
        }
        if space.agent {
            out.push_str(",\"agent\":true");
        }
        out.push('}');
    }
    out.push(']');

    out.push_str(",\"items\":[");
    for (index, item) in snapshot.items.iter().enumerate() {
        if index > 0 {
            out.push(',');
        }
        out.push('{');
        push_id(&mut out, "id", item.id);
        let (placement, owner) = match item.placement {
            Placement::Temporary { space_id } => (0, space_id),
            Placement::Pin { space_id } => (1, space_id),
            Placement::Favorite { profile_id } => (2, profile_id),
        };
        out.push_str(",\"placement\":");
        out.push_str(&placement.to_string());
        push_id(&mut out, "owner_id", owner);
        out.push_str(",\"has_url\":");
        out.push_str(if item.canonical_url.is_some() {
            "true"
        } else {
            "false"
        });
        out.push_str(",\"canonical_url\":");
        push_json_string(&mut out, item.canonical_url.as_deref().unwrap_or(""));
        if !item.title.is_empty() {
            out.push_str(",\"title\":");
            push_json_string(&mut out, &item.title);
        }
        if !item.name.is_empty() {
            out.push_str(",\"name\":");
            push_json_string(&mut out, &item.name);
        }
        match item.unread_badge_mode {
            crate::UnreadBadgeMode::Count => {}
            crate::UnreadBadgeMode::Dot => out.push_str(",\"unread_badge_mode\":\"dot\""),
            crate::UnreadBadgeMode::Off => out.push_str(",\"unread_badge_mode\":\"off\""),
        }
        if item.last_viewed_secs > 0 {
            push_id(&mut out, "viewed_secs", item.last_viewed_secs);
        }
        out.push('}');
    }
    out.push(']');

    out.push_str(",\"windows\":[");
    for (index, window) in snapshot.windows.iter().enumerate() {
        if index > 0 {
            out.push(',');
        }
        out.push('{');
        push_id(&mut out, "id", window.id);
        push_id(&mut out, "space_id", window.space_id);
        push_id(
            &mut out,
            "selected_item_id",
            window.selected_item_id.unwrap_or(0),
        );
        out.push('}');
    }
    out.push(']');

    if !snapshot.archived.is_empty() {
        out.push_str(",\"archived\":[");
        for (index, tab) in snapshot.archived.iter().enumerate() {
            if index > 0 {
                out.push(',');
            }
            out.push('{');
            push_id(&mut out, "id", tab.id);
            push_id(&mut out, "space_id", tab.space_id);
            out.push_str(",\"url\":");
            push_json_string(&mut out, &tab.url);
            out.push_str(",\"title\":");
            push_json_string(&mut out, &tab.title);
            push_id(&mut out, "archived_secs", tab.archived_secs);
            out.push('}');
        }
        out.push(']');
    }

    if !snapshot.folders.is_empty() {
        out.push_str(",\"folders\":[");
        for (index, folder) in snapshot.folders.iter().enumerate() {
            if index > 0 {
                out.push(',');
            }
            out.push('{');
            push_id(&mut out, "id", folder.id);
            push_id(&mut out, "space_id", folder.space_id);
            if let Some(parent_id) = folder.parent_id {
                push_id(&mut out, "parent_id", parent_id);
            }
            out.push_str(",\"name\":");
            push_json_string(&mut out, &folder.name);
            out.push_str(",\"open\":");
            out.push_str(if folder.open { "true" } else { "false" });
            out.push_str(",\"items\":[");
            for (item_index, item) in folder.items.iter().enumerate() {
                if item_index > 0 {
                    out.push(',');
                }
                push_json_string(&mut out, &item.to_string());
            }
            out.push_str("]}");
        }
        out.push(']');
        push_id(&mut out, "next_folder_id", snapshot.next_folder_id);
    }

    if !snapshot.splits.is_empty() {
        out.push_str(",\"splits\":[");
        for (index, split) in snapshot.splits.iter().enumerate() {
            if index > 0 {
                out.push(',');
            }
            out.push('{');
            push_id(&mut out, "left", split.left);
            push_id(&mut out, "right", split.right);
            out.push('}');
        }
        out.push(']');
    }

    if snapshot.open_secs > 0 {
        push_id(&mut out, "open_secs", snapshot.open_secs);
    }
    let interval = snapshot.archive_interval.seconds();
    if interval != DEFAULT_ARCHIVE_INTERVAL_SECS {
        push_id(&mut out, "archive_interval_secs", interval);
    }
    if snapshot.quick_start_pending {
        out.push_str(",\"quick_start_pending\":true");
    }
    out.push('}');
    out
}

fn push_id(out: &mut String, key: &str, id: u64) {
    if !out.ends_with('{') {
        out.push(',');
    }
    out.push('"');
    out.push_str(key);
    out.push_str("\":\"");
    out.push_str(&id.to_string());
    out.push('"');
}

fn push_json_string(out: &mut String, text: &str) {
    out.push('"');
    for ch in text.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            ch if (ch as u32) < 0x20 => {
                out.push_str(&format!("\\u{:04x}", ch as u32));
            }
            ch => out.push(ch),
        }
    }
    out.push('"');
}

/// Decodes a workspace file.
pub fn decode_workspace_json(bytes: &[u8]) -> Result<WorkspaceSnapshot, CodecError> {
    if bytes.len() > MAX_FILE_BYTES {
        return Err(CodecError::TooLarge {
            len: bytes.len(),
            max: MAX_FILE_BYTES,
        });
    }
    let text = std::str::from_utf8(bytes).map_err(|_| CodecError::NotUtf8)?;
    let value = Parser::new(text).parse_document()?;
    let root = value
        .as_object()
        .ok_or(CodecError::Invalid("root is not an object"))?;

    let version = root
        .get("version")
        .and_then(Value::as_u64)
        .ok_or(CodecError::Invalid("missing version"))?;
    let version = u32::try_from(version).unwrap_or(u32::MAX);
    if version != SNAPSHOT_VERSION {
        return Err(CodecError::UnsupportedVersion(version));
    }

    let spaces = root
        .get("spaces")
        .and_then(Value::as_array)
        .ok_or(CodecError::Invalid("missing spaces"))?;
    let items = root
        .get("items")
        .and_then(Value::as_array)
        .ok_or(CodecError::Invalid("missing items"))?;
    let windows = root
        .get("windows")
        .and_then(Value::as_array)
        .ok_or(CodecError::Invalid("missing windows"))?;
    if spaces.len() > MAX_SPACES || items.len() > MAX_ITEMS || windows.len() > MAX_WINDOWS {
        return Err(CodecError::Invalid("too many spaces, items or windows"));
    }

    let mut snapshot = WorkspaceSnapshot {
        version,
        profile_id: read_id(root, "profile_id")?,
        next_space_id: read_id(root, "next_space_id")?,
        next_item_id: read_id(root, "next_item_id")?,
        next_window_id: read_id(root, "next_window_id")?,
        open_secs: optional_id(root, "open_secs").unwrap_or(0),
        archive_interval: optional_id(root, "archive_interval_secs")
            .and_then(ArchiveInterval::from_seconds)
            .unwrap_or_default(),
        quick_start_pending: root
            .get("quick_start_pending")
            .and_then(Value::as_bool)
            .unwrap_or(false),
        spaces: Vec::new(),
        items: Vec::new(),
        windows: Vec::new(),
        archived: Vec::new(),
        folders: Vec::new(),
        splits: Vec::new(),
        next_folder_id: 1,
    };

    for value in spaces {
        snapshot.spaces.push(read_space(value)?);
    }
    for value in items {
        snapshot.items.push(read_item(value)?);
    }
    for value in windows {
        snapshot.windows.push(read_window(value)?);
    }
    if let Some(archived) = root.get("archived").and_then(Value::as_array) {
        let skip = archived.len().saturating_sub(MAX_ARCHIVED_TABS);
        for value in &archived[skip..] {
            if let Some(tab) = read_archived_tab(value) {
                snapshot.archived.push(tab);
            }
        }
    }
    if let Some(folders) = root.get("folders").and_then(Value::as_array) {
        snapshot.next_folder_id = optional_id(root, "next_folder_id").unwrap_or(1);
        for value in folders.iter().take(MAX_FOLDERS) {
            if let Some(folder) = read_folder(value) {
                snapshot.folders.push(folder);
            }
        }
    }
    if let Some(splits) = root.get("splits").and_then(Value::as_array) {
        for value in splits {
            if snapshot.splits.len() >= crate::MAX_SPLITS {
                break;
            }
            if let Some(record) = value.as_object() {
                if let (Some(left), Some(right)) =
                    (optional_id(record, "left"), optional_id(record, "right"))
                {
                    snapshot.splits.push(Split { left, right });
                }
            }
        }
    }
    Ok(snapshot)
}

fn bounded_text(value: &str, max: usize) -> Option<&str> {
    (value.len() <= max).then_some(value)
}

fn read_id(object: &Object, key: &str) -> Result<u64, CodecError> {
    optional_id(object, key).ok_or(CodecError::Invalid("missing or malformed ID"))
}

fn optional_id(object: &Object, key: &str) -> Option<u64> {
    let text = object.get(key)?.as_str()?;
    if text.len() > 20 || text.is_empty() {
        return None;
    }
    let id = text.parse::<u64>().ok()?;
    (id.to_string() == text).then_some(id)
}

fn read_space(value: &Value) -> Result<Space, CodecError> {
    let record = value
        .as_object()
        .ok_or(CodecError::Invalid("space is not an object"))?;
    let name = record
        .get("name")
        .and_then(Value::as_str)
        .and_then(|name| bounded_text(name, MAX_SPACE_NAME_BYTES))
        .ok_or(CodecError::Invalid("space has no usable name"))?;
    let mut space = Space {
        id: read_id(record, "id")?,
        profile_id: read_id(record, "profile_id")?,
        name: name.to_owned(),
        icon: None,
        theme: None,
        theme_color_2: None,
        theme_grain: 0,
        theme_angle: None,
        agent: record
            .get("agent")
            .and_then(Value::as_bool)
            .unwrap_or(false),
    };
    let icon_kind = record.get("icon_kind").and_then(Value::as_u64);
    if let (Some(kind), Some(icon)) = (icon_kind, record.get("icon").and_then(Value::as_str)) {
        if let Some(icon) = bounded_text(icon, MAX_SPACE_ICON_BYTES) {
            match kind {
                1 => space.icon = Some(SpaceIcon::Emoji(icon.to_owned())),
                2 => space.icon = Some(SpaceIcon::Named(icon.to_owned())),
                _ => {}
            }
        }
    }
    let color = record.get("theme_color").and_then(Value::as_u64);
    let opacity = record.get("theme_opacity").and_then(Value::as_u64);
    if let (Some(color), Some(opacity)) = (color, opacity) {
        if color <= 0xFFFFFF && opacity <= 100 {
            space.theme = Some(SpaceTheme {
                color: color as u32,
                opacity: opacity as u8,
            });
            space.theme_color_2 = record
                .get("theme_color_2")
                .and_then(Value::as_u64)
                .filter(|color| *color <= 0xFFFFFF)
                .map(|color| color as u32);
            space.theme_grain = record
                .get("theme_grain")
                .and_then(Value::as_u64)
                .filter(|grain| *grain > 0 && *grain <= 100)
                .unwrap_or(0) as u8;
            space.theme_angle = record
                .get("theme_angle")
                .and_then(Value::as_u64)
                .filter(|angle| *angle < 360)
                .map(|angle| angle as u16);
        }
    }
    Ok(space)
}

fn read_item(value: &Value) -> Result<Item, CodecError> {
    let record = value
        .as_object()
        .ok_or(CodecError::Invalid("item is not an object"))?;
    let placement = record
        .get("placement")
        .and_then(Value::as_u64)
        .ok_or(CodecError::Invalid("item has no placement"))?;
    let owner_id = read_id(record, "owner_id")?;
    let placement = match placement {
        0 => Placement::Temporary { space_id: owner_id },
        1 => Placement::Pin { space_id: owner_id },
        2 => Placement::Favorite {
            profile_id: owner_id,
        },
        _ => return Err(CodecError::Invalid("item has an unknown placement")),
    };
    let has_url = record
        .get("has_url")
        .and_then(Value::as_bool)
        .ok_or(CodecError::Invalid("item has no has_url"))?;
    let url = record
        .get("canonical_url")
        .and_then(Value::as_str)
        .and_then(|url| bounded_text(url, MAX_URL_BYTES))
        .ok_or(CodecError::Invalid("item has no usable canonical_url"))?;
    if !has_url && !url.is_empty() {
        return Err(CodecError::Invalid("temporary item stores a URL"));
    }
    let title = match record.get("title") {
        None => "",
        Some(Value::String(title)) => bounded_text(title, MAX_TITLE_BYTES)
            .ok_or(CodecError::Invalid("item title is too long"))?,
        Some(_) => return Err(CodecError::Invalid("item title is not a string")),
    };
    let name = record
        .get("name")
        .and_then(Value::as_str)
        .and_then(|name| bounded_text(name, MAX_TITLE_BYTES))
        .unwrap_or("");
    let last_viewed_secs = optional_id(record, "viewed_secs").unwrap_or(0);
    Ok(Item {
        id: read_id(record, "id")?,
        placement,
        canonical_url: has_url.then(|| url.to_owned()),
        title: title.to_owned(),
        name: name.to_owned(),
        unread_badge_mode: match record.get("unread_badge_mode").and_then(Value::as_str) {
            Some("dot") => crate::UnreadBadgeMode::Dot,
            Some("off") => crate::UnreadBadgeMode::Off,
            _ => crate::UnreadBadgeMode::Count,
        },
        last_viewed_secs,
    })
}

fn read_window(value: &Value) -> Result<WindowState, CodecError> {
    let record = value
        .as_object()
        .ok_or(CodecError::Invalid("window is not an object"))?;
    let selected = read_id(record, "selected_item_id")?;
    Ok(WindowState {
        id: read_id(record, "id")?,
        space_id: read_id(record, "space_id")?,
        selected_item_id: (selected != 0).then_some(selected),
    })
}

fn read_archived_tab(value: &Value) -> Option<ArchivedTab> {
    let record = value.as_object()?;
    let url = record.get("url")?.as_str()?;
    let title = record.get("title")?.as_str()?;
    if url.len() > MAX_URL_BYTES || title.len() > MAX_TITLE_BYTES {
        return None;
    }
    Some(ArchivedTab {
        id: optional_id(record, "id")?,
        space_id: optional_id(record, "space_id")?,
        url: url.to_owned(),
        title: title.to_owned(),
        archived_secs: optional_id(record, "archived_secs")?,
    })
}

fn read_folder(value: &Value) -> Option<Folder> {
    let record = value.as_object()?;
    let name = record.get("name")?.as_str()?;
    if name.len() > MAX_SPACE_NAME_BYTES {
        return None;
    }
    let entries = record.get("items")?.as_array()?;
    if entries.len() > MAX_ITEMS {
        return None;
    }
    let id: FolderId = optional_id(record, "id")?;
    let space_id: SpaceId = optional_id(record, "space_id")?;
    let parent_id: Option<FolderId> = optional_id(record, "parent_id");
    let mut items = Vec::new();
    for entry in entries {
        if let Some(item) = entry.as_str().and_then(|text| text.parse::<ItemId>().ok()) {
            if item > 0 {
                items.push(item);
            }
        }
    }
    Some(Folder {
        id,
        space_id,
        parent_id,
        name: name.to_owned(),
        open: record.get("open").and_then(Value::as_bool).unwrap_or(true),
        items,
    })
}

pub(crate) type Object = Vec<(String, Value)>;

pub(crate) fn object_get<'a>(object: &'a Object, key: &str) -> Option<&'a Value> {
    object
        .iter()
        .find(|(name, _)| name == key)
        .map(|(_, value)| value)
}

trait ObjectExt {
    fn get(&self, key: &str) -> Option<&Value>;
}

impl ObjectExt for Object {
    fn get(&self, key: &str) -> Option<&Value> {
        object_get(self, key)
    }
}

#[derive(Clone, Debug, PartialEq)]
pub(crate) enum Value {
    Null,
    Bool(bool),
    Number(f64),
    String(String),
    Array(Vec<Value>),
    Object(Object),
}

impl Value {
    pub(crate) fn as_u64(&self) -> Option<u64> {
        match *self {
            Self::Number(number)
                if number >= 0.0 && number.fract() == 0.0 && number <= u64::MAX as f64 =>
            {
                Some(number as u64)
            }
            _ => None,
        }
    }

    pub(crate) fn as_bool(&self) -> Option<bool> {
        match *self {
            Self::Bool(value) => Some(value),
            _ => None,
        }
    }

    pub(crate) fn as_str(&self) -> Option<&str> {
        match self {
            Self::String(value) => Some(value),
            _ => None,
        }
    }

    pub(crate) fn as_array(&self) -> Option<&[Value]> {
        match self {
            Self::Array(values) => Some(values),
            _ => None,
        }
    }

    pub(crate) fn as_object(&self) -> Option<&Object> {
        match self {
            Self::Object(object) => Some(object),
            _ => None,
        }
    }
}

/// Parses `text` into a tree within the depth and value bounds. The caller
/// bounds the length first.
pub(crate) fn parse_value(text: &str) -> Result<Value, CodecError> {
    Parser::new(text).parse_document()
}

/// Appends `value` as compact JSON.
pub(crate) fn push_value(out: &mut String, value: &Value) {
    match value {
        Value::Null => out.push_str("null"),
        Value::Bool(value) => out.push_str(if *value { "true" } else { "false" }),
        // `f64` displays without an exponent, which is a valid JSON number.
        Value::Number(number) => out.push_str(&number.to_string()),
        Value::String(text) => push_json_string(out, text),
        Value::Array(values) => {
            out.push('[');
            for (index, value) in values.iter().enumerate() {
                if index > 0 {
                    out.push(',');
                }
                push_value(out, value);
            }
            out.push(']');
        }
        Value::Object(object) => {
            out.push('{');
            for (index, (key, value)) in object.iter().enumerate() {
                if index > 0 {
                    out.push(',');
                }
                push_json_string(out, key);
                out.push(':');
                push_value(out, value);
            }
            out.push('}');
        }
    }
}

/// A bounded JSON parser. Its depth and value budget keep a small input from
/// becoming a large owned tree.
struct Parser<'a> {
    src: &'a str,
    pos: usize,
    depth: usize,
    values: usize,
}

impl<'a> Parser<'a> {
    fn new(src: &'a str) -> Self {
        Self {
            src,
            pos: 0,
            depth: 0,
            values: 0,
        }
    }

    fn parse_document(mut self) -> Result<Value, CodecError> {
        let value = self.parse_value()?;
        self.skip_ws();
        if self.pos != self.src.len() {
            return Err(CodecError::Invalid("trailing bytes after JSON"));
        }
        Ok(value)
    }

    fn peek(&self) -> Option<u8> {
        self.src.as_bytes().get(self.pos).copied()
    }

    fn skip_ws(&mut self) {
        while self
            .peek()
            .is_some_and(|byte| matches!(byte, b' ' | b'\t' | b'\n' | b'\r'))
        {
            self.pos += 1;
        }
    }

    fn enter(&mut self) -> Result<(), CodecError> {
        self.depth += 1;
        if self.depth > MAX_JSON_DEPTH {
            return Err(CodecError::Invalid("JSON nests too deeply"));
        }
        self.count_value()
    }

    fn leave(&mut self) {
        self.depth -= 1;
    }

    fn count_value(&mut self) -> Result<(), CodecError> {
        self.values += 1;
        if self.values > MAX_VALUES {
            return Err(CodecError::Invalid("JSON has too many values"));
        }
        Ok(())
    }

    fn expect(&mut self, byte: u8) -> Result<(), CodecError> {
        self.skip_ws();
        if self.peek() == Some(byte) {
            self.pos += 1;
            Ok(())
        } else {
            Err(CodecError::Invalid("unexpected JSON token"))
        }
    }

    fn parse_value(&mut self) -> Result<Value, CodecError> {
        self.skip_ws();
        match self.peek() {
            Some(b'{') => self.parse_object(),
            Some(b'[') => self.parse_array(),
            Some(b'"') => self.parse_string().map(Value::String),
            Some(b't' | b'f') => self.parse_bool().map(Value::Bool),
            Some(b'n') => {
                self.literal("null")?;
                self.count_value()?;
                Ok(Value::Null)
            }
            Some(b'-' | b'0'..=b'9') => self.parse_number(),
            _ => Err(CodecError::Invalid("unexpected JSON value")),
        }
    }

    fn literal(&mut self, text: &str) -> Result<(), CodecError> {
        if self.src[self.pos..].starts_with(text) {
            self.pos += text.len();
            Ok(())
        } else {
            Err(CodecError::Invalid("invalid JSON literal"))
        }
    }

    fn parse_bool(&mut self) -> Result<bool, CodecError> {
        if self.src[self.pos..].starts_with("true") {
            self.pos += 4;
            self.count_value()?;
            Ok(true)
        } else if self.src[self.pos..].starts_with("false") {
            self.pos += 5;
            self.count_value()?;
            Ok(false)
        } else {
            Err(CodecError::Invalid("invalid JSON literal"))
        }
    }

    fn parse_object(&mut self) -> Result<Value, CodecError> {
        self.enter()?;
        self.pos += 1;
        let mut object = Object::new();
        self.skip_ws();
        if self.peek() == Some(b'}') {
            self.pos += 1;
            self.leave();
            return Ok(Value::Object(object));
        }
        loop {
            let key = self.parse_string()?;
            self.expect(b':')?;
            let value = self.parse_value()?;
            object.push((key, value));
            self.skip_ws();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b'}') => {
                    self.pos += 1;
                    self.leave();
                    return Ok(Value::Object(object));
                }
                _ => return Err(CodecError::Invalid("expected ',' or '}' in object")),
            }
        }
    }

    fn parse_array(&mut self) -> Result<Value, CodecError> {
        self.enter()?;
        self.pos += 1;
        let mut values = Vec::new();
        self.skip_ws();
        if self.peek() == Some(b']') {
            self.pos += 1;
            self.leave();
            return Ok(Value::Array(values));
        }
        loop {
            values.push(self.parse_value()?);
            self.skip_ws();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b']') => {
                    self.pos += 1;
                    self.leave();
                    return Ok(Value::Array(values));
                }
                _ => return Err(CodecError::Invalid("expected ',' or ']' in array")),
            }
        }
    }

    fn parse_string(&mut self) -> Result<String, CodecError> {
        self.skip_ws();
        if self.peek() != Some(b'"') {
            return Err(CodecError::Invalid("expected JSON string"));
        }
        self.pos += 1;
        let mut out = String::new();
        loop {
            let Some(byte) = self.peek() else {
                return Err(CodecError::Invalid("unterminated JSON string"));
            };
            match byte {
                b'"' => {
                    self.pos += 1;
                    self.count_value()?;
                    return Ok(out);
                }
                b'\\' => {
                    self.pos += 1;
                    let escape = self
                        .peek()
                        .ok_or(CodecError::Invalid("unterminated JSON escape"))?;
                    self.pos += 1;
                    match escape {
                        b'"' => out.push('"'),
                        b'\\' => out.push('\\'),
                        b'/' => out.push('/'),
                        b'b' => out.push('\x08'),
                        b'f' => out.push('\x0c'),
                        b'n' => out.push('\n'),
                        b'r' => out.push('\r'),
                        b't' => out.push('\t'),
                        b'u' => out.push(self.parse_unicode_escape()?),
                        _ => return Err(CodecError::Invalid("invalid JSON escape")),
                    }
                }
                byte if byte < 0x20 => {
                    return Err(CodecError::Invalid("unescaped control character in string"));
                }
                _ => {
                    let ch = self.src[self.pos..]
                        .chars()
                        .next()
                        .ok_or(CodecError::Invalid("unterminated JSON string"))?;
                    out.push(ch);
                    self.pos += ch.len_utf8();
                }
            }
        }
    }

    fn parse_unicode_escape(&mut self) -> Result<char, CodecError> {
        let high = self.parse_hex4()?;
        let code = if (0xD800..=0xDBFF).contains(&high) {
            if !self.src[self.pos..].starts_with("\\u") {
                return Err(CodecError::Invalid("unpaired UTF-16 high surrogate"));
            }
            self.pos += 2;
            let low = self.parse_hex4()?;
            if !(0xDC00..=0xDFFF).contains(&low) {
                return Err(CodecError::Invalid("invalid UTF-16 low surrogate"));
            }
            0x10000 + ((u32::from(high) - 0xD800) << 10) + (u32::from(low) - 0xDC00)
        } else if (0xDC00..=0xDFFF).contains(&high) {
            return Err(CodecError::Invalid("unpaired UTF-16 low surrogate"));
        } else {
            u32::from(high)
        };
        char::from_u32(code).ok_or(CodecError::Invalid("invalid Unicode scalar"))
    }

    fn parse_hex4(&mut self) -> Result<u16, CodecError> {
        let Some(bytes) = self.src.as_bytes().get(self.pos..self.pos + 4) else {
            return Err(CodecError::Invalid("truncated \\uXXXX escape"));
        };
        let text = std::str::from_utf8(bytes)
            .map_err(|_| CodecError::Invalid("invalid \\uXXXX escape"))?;
        if !text.bytes().all(|byte| byte.is_ascii_hexdigit()) {
            return Err(CodecError::Invalid("invalid \\uXXXX escape"));
        }
        self.pos += 4;
        u16::from_str_radix(text, 16).map_err(|_| CodecError::Invalid("invalid \\uXXXX escape"))
    }

    fn parse_number(&mut self) -> Result<Value, CodecError> {
        let start = self.pos;
        if self.peek() == Some(b'-') {
            self.pos += 1;
        }
        if self.peek() == Some(b'0') {
            self.pos += 1;
            if self.peek().is_some_and(|byte| byte.is_ascii_digit()) {
                return Err(CodecError::Invalid("leading zero in JSON number"));
            }
        } else {
            let digits = self.pos;
            while self.peek().is_some_and(|byte| byte.is_ascii_digit()) {
                self.pos += 1;
            }
            if self.pos == digits {
                return Err(CodecError::Invalid("invalid JSON number"));
            }
        }
        if self.peek() == Some(b'.') {
            self.pos += 1;
            let fraction = self.pos;
            while self.peek().is_some_and(|byte| byte.is_ascii_digit()) {
                self.pos += 1;
            }
            if self.pos == fraction {
                return Err(CodecError::Invalid("invalid JSON fraction"));
            }
        }
        if matches!(self.peek(), Some(b'e' | b'E')) {
            self.pos += 1;
            if matches!(self.peek(), Some(b'+' | b'-')) {
                self.pos += 1;
            }
            let exponent = self.pos;
            while self.peek().is_some_and(|byte| byte.is_ascii_digit()) {
                self.pos += 1;
            }
            if self.pos == exponent {
                return Err(CodecError::Invalid("invalid JSON exponent"));
            }
        }
        self.count_value()?;
        let number = self.src[start..self.pos]
            .parse::<f64>()
            .map_err(|_| CodecError::Invalid("invalid JSON number"))?;
        Ok(Value::Number(number))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A file in the exact shape `WorkspaceService` writes, with every
    /// optional key set.
    const GOLDEN: &str = r#"{"version":1,"profile_id":"1","next_space_id":"4","next_item_id":"7","next_window_id":"2","spaces":[{"id":"1","profile_id":"1","name":"Everyday","icon_kind":1,"icon":"🌿","theme_color":3342579,"theme_opacity":60,"theme_color_2":9868950,"theme_grain":12,"theme_angle":45},{"id":"2","profile_id":"1","name":"Work","icon_kind":2,"icon":"briefcase","agent":true},{"id":"3","profile_id":"1","name":"Plain"}],"items":[{"id":"1","placement":1,"owner_id":"1","has_url":true,"canonical_url":"https://example.test/docs","title":"Docs","name":"Team Docs"},{"id":"2","placement":2,"owner_id":"1","has_url":true,"canonical_url":"javascript:alert(1)","title":"Bookmarklet","name":"Run"},{"id":"3","placement":0,"owner_id":"2","has_url":false,"canonical_url":"","title":"Today"}],"windows":[{"id":"1","space_id":"1","selected_item_id":"1"}],"archived":[{"id":"4","space_id":"2","url":"https://example.test/old","title":"Old","archived_secs":"1764930000"}],"folders":[{"id":"1","space_id":"1","name":"Reading","open":false,"items":["1"]},{"id":"2","space_id":"1","parent_id":"1","name":"Later","open":true,"items":[]}],"next_folder_id":"3","splits":[{"left":"3","right":"1"}],"open_secs":"120","archive_interval_secs":"86400","quick_start_pending":true}"#;

    fn golden_snapshot() -> WorkspaceSnapshot {
        WorkspaceSnapshot {
            version: 1,
            profile_id: 1,
            next_space_id: 4,
            next_item_id: 7,
            next_window_id: 2,
            spaces: vec![
                Space {
                    id: 1,
                    profile_id: 1,
                    name: String::from("Everyday"),
                    icon: Some(SpaceIcon::Emoji(String::from("🌿"))),
                    theme: Some(SpaceTheme {
                        color: 0x3300f3,
                        opacity: 60,
                    }),
                    theme_color_2: Some(0x969696),
                    theme_grain: 12,
                    theme_angle: Some(45),
                    agent: false,
                },
                Space {
                    id: 2,
                    profile_id: 1,
                    name: String::from("Work"),
                    icon: Some(SpaceIcon::Named(String::from("briefcase"))),
                    theme: None,
                    theme_color_2: None,
                    theme_grain: 0,
                    theme_angle: None,
                    agent: true,
                },
                Space {
                    id: 3,
                    profile_id: 1,
                    name: String::from("Plain"),
                    icon: None,
                    theme: None,
                    theme_color_2: None,
                    theme_grain: 0,
                    theme_angle: None,
                    agent: false,
                },
            ],
            items: vec![
                Item {
                    id: 1,
                    placement: Placement::Pin { space_id: 1 },
                    canonical_url: Some(String::from("https://example.test/docs")),
                    title: String::from("Docs"),
                    name: String::from("Team Docs"),
                    unread_badge_mode: Default::default(),
                    last_viewed_secs: 0,
                },
                Item {
                    id: 2,
                    placement: Placement::Favorite { profile_id: 1 },
                    canonical_url: Some(String::from("javascript:alert(1)")),
                    title: String::from("Bookmarklet"),
                    name: String::from("Run"),
                    unread_badge_mode: Default::default(),
                    last_viewed_secs: 0,
                },
                Item {
                    id: 3,
                    placement: Placement::Temporary { space_id: 2 },
                    canonical_url: None,
                    title: String::from("Today"),
                    name: String::new(),
                    unread_badge_mode: Default::default(),
                    last_viewed_secs: 0,
                },
            ],
            windows: vec![WindowState {
                id: 1,
                space_id: 1,
                selected_item_id: Some(1),
            }],
            archived: vec![ArchivedTab {
                id: 4,
                space_id: 2,
                url: String::from("https://example.test/old"),
                title: String::from("Old"),
                archived_secs: 1_764_930_000,
            }],
            folders: vec![
                Folder {
                    id: 1,
                    space_id: 1,
                    parent_id: None,
                    name: String::from("Reading"),
                    open: false,
                    items: vec![1],
                },
                Folder {
                    id: 2,
                    space_id: 1,
                    parent_id: Some(1),
                    name: String::from("Later"),
                    open: true,
                    items: Vec::new(),
                },
            ],
            splits: vec![Split { left: 3, right: 1 }],
            open_secs: 120,
            archive_interval: ArchiveInterval::Hours24,
            quick_start_pending: true,
            next_folder_id: 3,
        }
    }

    #[test]
    fn golden_file_decodes_to_the_snapshot() {
        let decoded = decode_workspace_json(GOLDEN.as_bytes()).unwrap();
        assert_eq!(decoded, golden_snapshot());
    }

    #[test]
    fn the_golden_snapshot_encodes_to_the_same_keys_the_native_encoder_writes() {
        let encoded = encode_workspace_json(&golden_snapshot());
        let reparsed: serde_json::Value = serde_json::from_str(&encoded).expect("valid JSON");
        let native: serde_json::Value = serde_json::from_str(GOLDEN).expect("valid JSON");
        assert_eq!(reparsed, native);
    }

    #[test]
    fn round_trip_through_the_encoded_file_keeps_the_snapshot() {
        let encoded = encode_workspace_json(&golden_snapshot());
        assert_eq!(
            decode_workspace_json(encoded.as_bytes()).unwrap(),
            golden_snapshot()
        );
    }

    #[test]
    fn badge_modes_round_trip_only_when_overridden() {
        use crate::UnreadBadgeMode::{Count, Dot, Off};
        let mut ws = crate::Workspace::default();
        let pin = ws.add_temporary_item(1).unwrap();
        let favorite = ws.add_temporary_item(1).unwrap();
        let today = ws.add_temporary_item(1).unwrap();
        ws.set_placement(
            pin,
            Placement::Pin { space_id: 1 },
            Some("https://example.test/"),
        )
        .unwrap();
        ws.set_placement(
            favorite,
            Placement::Favorite { profile_id: 1 },
            Some("https://example.test/mail"),
        )
        .unwrap();
        let original = encode_workspace_json(&ws.snapshot());
        assert!(!original.contains("unread_badge_mode"));
        assert!(ws.set_item_unread_badge_mode(today, Dot).is_err());
        for (id, mode) in [(pin, Dot), (favorite, Off)] {
            assert!(ws.set_item_unread_badge_mode(id, mode).unwrap());
            assert!(!ws.set_item_unread_badge_mode(id, mode).unwrap());
        }
        let encoded = encode_workspace_json(&ws.snapshot());
        assert_eq!(
            decode_workspace_json(encoded.as_bytes()).unwrap(),
            ws.snapshot()
        );
        for id in [pin, favorite] {
            ws.set_item_unread_badge_mode(id, Count).unwrap();
        }
        assert_eq!(encode_workspace_json(&ws.snapshot()), original);
    }

    #[test]
    fn the_default_workspace_round_trips() {
        let snapshot = crate::Workspace::default().snapshot();
        let encoded = encode_workspace_json(&snapshot);
        assert_eq!(decode_workspace_json(encoded.as_bytes()).unwrap(), snapshot);
        // A fresh workspace leaves the optional keys out, as the native
        // encoder does, so older builds read it unchanged.
        for key in [
            "archived",
            "folders",
            "splits",
            "open_secs",
            "archive_interval_secs",
        ] {
            let parsed: serde_json::Value = serde_json::from_str(&encoded).unwrap();
            assert!(parsed.get(key).is_none(), "{key} is written when unset");
        }
    }

    #[test]
    fn unknown_keys_are_ignored() {
        let with_extra = GOLDEN.replace(
            "\"version\":1",
            "\"version\":1,\"future_key\":{\"nested\":[1,2]}",
        );
        assert_eq!(
            decode_workspace_json(with_extra.as_bytes()).unwrap(),
            golden_snapshot()
        );
    }

    #[test]
    fn a_newer_version_is_not_damaged() {
        let newer = GOLDEN.replace("\"version\":1", "\"version\":2");
        assert!(matches!(
            decode_workspace_json(newer.as_bytes()),
            Err(CodecError::UnsupportedVersion(2))
        ));
    }

    #[test]
    fn damaged_cosmetic_values_read_as_unset() {
        let damaged = GOLDEN
            .replace(
                "\"icon_kind\":1,\"icon\":\"🌿\"",
                "\"icon_kind\":9,\"icon\":\"🌿\"",
            )
            .replace("\"theme_opacity\":60", "\"theme_opacity\":500")
            .replace("\"theme_angle\":45", "\"theme_angle\":720")
            .replace("\"theme_grain\":12", "\"theme_grain\":140");
        let snapshot = decode_workspace_json(damaged.as_bytes()).unwrap();
        assert_eq!(snapshot.spaces[0].icon, None);
        assert_eq!(snapshot.spaces[0].theme, None);
        assert_eq!(snapshot.spaces[0].theme_angle, None);
        assert_eq!(snapshot.spaces[0].theme_grain, 0);
        // A bad theme drops its optional stops with it.
        assert_eq!(snapshot.spaces[0].theme_color_2, None);
    }

    #[test]
    fn a_bad_archived_folder_or_split_is_dropped_not_fatal() {
        let damaged = GOLDEN
            .replace(
                "\"archived_secs\":\"1764930000\"",
                "\"archived_secs\":\"x\"",
            )
            .replace("\"name\":\"Later\"", "\"name\":7")
            .replace("\"left\":\"3\"", "\"left\":\"x\"");
        let snapshot = decode_workspace_json(damaged.as_bytes()).unwrap();
        assert!(snapshot.archived.is_empty());
        assert_eq!(snapshot.folders.len(), 1);
        assert!(snapshot.splits.is_empty());
    }

    #[test]
    fn malformed_ids_and_shapes_fail() {
        for damaged in [
            GOLDEN.replace(
                "\"id\":\"1\",\"profile_id\"",
                "\"id\":\"01\",\"profile_id\"",
            ),
            GOLDEN.replace("\"placement\":0", "\"placement\":9"),
            GOLDEN.replace("\"windows\":[", "\"windows\":7,\"nope\":["),
        ] {
            assert!(decode_workspace_json(damaged.as_bytes()).is_err());
        }
        assert!(matches!(
            decode_workspace_json(b""),
            Err(CodecError::Invalid(_))
        ));
    }

    #[test]
    fn deep_nesting_is_refused_before_it_grows() {
        let mut nested = String::from("{\"version\":1,\"deep\":");
        for _ in 0..MAX_JSON_DEPTH + 1 {
            nested.push('[');
        }
        for _ in 0..MAX_JSON_DEPTH + 1 {
            nested.push(']');
        }
        nested.push('}');
        assert!(matches!(
            decode_workspace_json(nested.as_bytes()),
            Err(CodecError::Invalid(_))
        ));
    }

    fn dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("myarc-codec-{}-{name}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn saving_rotates_backup_and_undo_validates_preserves_and_consumes() {
        let dir = dir("backup");
        let path = dir.join(FILE_NAME);
        let initial = Workspace::default().snapshot();
        let initial_bytes = encode_workspace_json(&initial).into_bytes();
        fs::write(&path, &initial_bytes).unwrap();
        let mut next = initial.clone();
        next.spaces[0].name = String::from("Renamed");
        save_workspace_json(&path, &next).unwrap();
        assert_eq!(
            fs::read(pre_import_backup_path(&path)).unwrap(),
            initial_bytes
        );
        let after_first = fs::read(&path).unwrap();
        // A second save rotates the backup to the state from before the second save.
        save_workspace_json(&path, &initial).unwrap();
        assert_eq!(
            fs::read(pre_import_backup_path(&path)).unwrap(),
            after_first
        );
        let before_undo = fs::read(&path).unwrap();
        let icloud_base = dir.join(crate::icloud_mirror::BASE_FILE_NAME);
        fs::write(&icloud_base, b"base").unwrap();
        assert!(restore_pre_import_backup(&path).unwrap());
        assert!(!icloud_base.exists(), "the next iCloud sync is a union");
        assert_eq!(fs::read(&path).unwrap(), after_first);
        // Current workspace was preserved for recovery and backup was consumed.
        assert_eq!(fs::read(pre_undo_backup_path(&path)).unwrap(), before_undo);
        assert!(!pre_import_backup_path(&path).exists());
        assert!(!restore_pre_import_backup(&path).unwrap());

        // Corrupt backup is refused without overwriting workspace.
        fs::write(pre_import_backup_path(&path), b"{not valid json").unwrap();
        assert!(restore_pre_import_backup(&path).is_err());
        assert_eq!(fs::read(&path).unwrap(), after_first);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn failed_workspace_rename_preserves_prior_pre_import_backup() {
        let dir = dir("rename-fail");
        let path = dir.join(FILE_NAME);
        let backup = pre_import_backup_path(&path);
        let original = encode_workspace_json(&Workspace::default().snapshot()).into_bytes();
        fs::write(&backup, &original).unwrap();
        // Make `path` a non-empty directory so it cannot be replaced by a file.
        fs::create_dir(&path).unwrap();
        fs::write(path.join("blocker"), b"x").unwrap();
        assert!(save_workspace_json(&path, &Workspace::default().snapshot()).is_err());
        assert_eq!(fs::read(&backup).unwrap(), original);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn an_unusable_backup_path_leaves_the_workspace_unchanged() {
        let dir = dir("backup-rename-fail");
        let path = dir.join(FILE_NAME);
        let backup = pre_import_backup_path(&path);
        let initial = Workspace::default().snapshot();
        let initial_bytes = encode_workspace_json(&initial).into_bytes();
        fs::write(&path, &initial_bytes).unwrap();
        // A non-empty directory at `backup` cannot be replaced by a file.
        fs::create_dir(&backup).unwrap();
        fs::write(backup.join("blocker"), b"x").unwrap();
        let mut next = initial.clone();
        next.spaces[0].name = String::from("ShouldRollback");
        assert!(save_workspace_json(&path, &next).is_err());
        assert_eq!(fs::read(&path).unwrap(), initial_bytes);
        let _ = fs::remove_dir_all(&dir);
    }

    fn renamed(name: &str) -> WorkspaceSnapshot {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces[0].name = String::from(name);
        snapshot
    }

    fn name_in(path: &Path) -> String {
        let snapshot = load_workspace_json(path).unwrap().unwrap();
        snapshot.spaces[0].name.clone()
    }

    fn staged_files(dir: &Path) -> usize {
        fs::read_dir(dir)
            .unwrap()
            .filter(|entry| {
                let name = entry.as_ref().unwrap().file_name();
                let name = name.to_str().unwrap();
                name.contains(STAGED_PREFIX) || name.ends_with(".tmp")
            })
            .count()
    }

    #[test]
    fn a_second_writer_is_refused_while_the_lock_is_held() {
        let dir = dir("lock");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        let held = WorkspaceLock::acquire(&path).unwrap();
        assert!(matches!(
            save_workspace_json(&path, &renamed("Two")),
            Err(CodecError::Locked(_))
        ));
        assert!(matches!(
            restore_pre_import_backup(&path),
            Err(CodecError::Locked(_))
        ));
        assert_eq!(name_in(&path), "One");
        drop(held);
        save_workspace_json(&path, &renamed("Two")).unwrap();
        assert_eq!(name_in(&path), "Two");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn racing_read_modify_writes_lose_no_update() {
        let dir = dir("race");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("")).unwrap();
        std::thread::scope(|scope| {
            for _ in 0..4 {
                scope.spawn(|| {
                    let mut done = 0;
                    while done < 5 {
                        let mut lock = match WorkspaceLock::acquire(&path) {
                            Ok(lock) => lock,
                            Err(CodecError::Locked(_)) => {
                                std::thread::yield_now();
                                continue;
                            }
                            Err(error) => panic!("{error}"),
                        };
                        let mut snapshot = lock.load().unwrap().unwrap();
                        snapshot.spaces[0].name.push('x');
                        lock.save(&snapshot).unwrap();
                        done += 1;
                    }
                });
            }
        });
        assert_eq!(name_in(&path), "x".repeat(20));
        assert_eq!(staged_files(&dir), 0);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_lock_that_cannot_be_opened_fails_closed() {
        let dir = dir("lock-error");
        let path = dir.join(FILE_NAME);
        fs::create_dir(lock_path(&path)).unwrap();
        assert!(matches!(
            save_workspace_json(&path, &renamed("One")),
            Err(CodecError::Io(_))
        ));
        assert!(!path.exists());
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_change_by_a_writer_without_the_lock_is_not_overwritten() {
        let dir = dir("changed");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        let mut lock = WorkspaceLock::acquire(&path).unwrap();
        let theirs = encode_workspace_json(&renamed("Theirs"));
        fs::write(&path, &theirs).unwrap();
        assert!(matches!(
            lock.save(&renamed("Ours")),
            Err(CodecError::Changed(_))
        ));
        assert!(matches!(lock.undo(), Err(CodecError::Changed(_))));
        assert_eq!(name_in(&path), "Theirs");
        assert_eq!(name_in(&pre_import_backup_path(&path)), "One");
        assert_eq!(staged_files(&dir), 0);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_crash_before_the_commit_keeps_the_workspace_and_its_undo_point() {
        let dir = dir("crash-before");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        let lock = WorkspaceLock::acquire(&path).unwrap();
        lock.stage(encode_workspace_json(&renamed("Three")).as_bytes())
            .unwrap();
        drop(lock);
        assert_eq!(staged_files(&dir), 2);
        // The browser saves before anyone runs the CLI again.
        fs::write(&path, encode_workspace_json(&renamed("Edited"))).unwrap();
        assert!(restore_pre_import_backup(&path).unwrap());
        assert_eq!(name_in(&path), "One");
        assert_eq!(name_in(&pre_undo_backup_path(&path)), "Edited");
        assert_eq!(staged_files(&dir), 0);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_crash_after_the_commit_still_undoes_that_import() {
        let dir = dir("crash-after");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        let lock = WorkspaceLock::acquire(&path).unwrap();
        let staged = lock
            .stage(encode_workspace_json(&renamed("Three")).as_bytes())
            .unwrap();
        let backup = pre_import_backup_path(&path);
        lock.commit(&staged, &backup).unwrap();
        drop(lock);
        // The new workspace is live and the backup in place is a stale one.
        assert_eq!(name_in(&path), "Three");
        assert_eq!(name_in(&backup), "One");
        assert!(restore_pre_import_backup(&path).unwrap());
        assert_eq!(name_in(&path), "Two");
        assert!(!restore_pre_import_backup(&path).unwrap());
        assert_eq!(staged_files(&dir), 0);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_crash_before_an_undo_commits_can_be_retried() {
        let dir = dir("crash-undo");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        // Killed after writing the recovery copy, before the rename.
        fs::copy(&path, pre_undo_backup_path(&path)).unwrap();
        assert!(restore_pre_import_backup(&path).unwrap());
        assert_eq!(name_in(&path), "One");
        assert_eq!(name_in(&pre_undo_backup_path(&path)), "Two");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_new_workspace_is_not_paired_with_an_older_ones_backup() {
        let dir = dir("unpaired");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        fs::remove_file(&path).unwrap();
        save_workspace_json(&path, &renamed("Fresh")).unwrap();
        assert!(!restore_pre_import_backup(&path).unwrap());
        assert_eq!(name_in(&path), "Fresh");
        // The older copy could be the user's last, so it is kept.
        assert_eq!(unpaired_names(&dir), ["One"]);

        // A second one does not overwrite the first.
        save_workspace_json(&path, &renamed("Later")).unwrap();
        fs::remove_file(&path).unwrap();
        save_workspace_json(&path, &renamed("Fresher")).unwrap();
        assert_eq!(unpaired_names(&dir), ["One", "Fresh"]);
        let _ = fs::remove_dir_all(&dir);
    }

    /// The Space names in the unpaired backups, oldest first.
    fn unpaired_names(dir: &Path) -> Vec<String> {
        let mut paths: Vec<PathBuf> = fs::read_dir(dir)
            .unwrap()
            .map(|entry| entry.unwrap().path())
            .filter(|path| path.to_str().unwrap().contains(UNPAIRED_PREFIX))
            .collect();
        paths.sort();
        paths.iter().map(|path| name_in(path)).collect()
    }

    #[test]
    fn a_crash_after_setting_an_unpaired_backup_aside_puts_it_back() {
        let dir = dir("crash-unpaired");
        let path = dir.join(FILE_NAME);
        let backup = pre_import_backup_path(&path);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        fs::remove_file(&path).unwrap();
        let lock = WorkspaceLock::acquire(&path).unwrap();
        let staged = lock
            .stage(encode_workspace_json(&renamed("Fresh")).as_bytes())
            .unwrap();
        // Killed between the two renames of `commit`.
        fs::rename(&backup, &staged.unpaired).unwrap();
        drop(lock);
        assert!(restore_pre_import_backup(&path).unwrap());
        assert_eq!(name_in(&path), "One");
        assert!(unpaired_names(&dir).is_empty());
        assert_eq!(staged_files(&dir), 0);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_failed_commit_puts_an_unpaired_backup_back() {
        let dir = dir("rollback-unpaired");
        let path = dir.join(FILE_NAME);
        let backup = pre_import_backup_path(&path);
        fs::write(&backup, encode_workspace_json(&renamed("One"))).unwrap();
        let lock = WorkspaceLock::acquire(&path).unwrap();
        let staged = lock.stage(b"{}").unwrap();
        // Without the staged file the last rename fails.
        fs::remove_file(&staged.new).unwrap();
        assert!(lock.commit(&staged, &backup).is_err());
        assert!(!backup.exists());
        staged.discard().unwrap();
        assert_eq!(name_in(&backup), "One");
        assert!(unpaired_names(&dir).is_empty());
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn recovery_leaves_files_without_a_token_alone() {
        let dir = dir("foreign");
        let path = dir.join(FILE_NAME);
        save_workspace_json(&path, &renamed("One")).unwrap();
        save_workspace_json(&path, &renamed("Two")).unwrap();
        let token = store::unique_token();
        let foreign: Vec<PathBuf> = [
            String::from("notes.bak"),
            String::from("notes.new"),
            String::from(".bak"),
            String::from(".new"),
            format!("{token}0.bak"),
            format!("{}.new", &token[1..]),
            format!("{}.bak", token.replace('-', "_")),
            format!("{}g.bak", &token[..token.len() - 1]),
        ]
        .iter()
        .map(|rest| sibling(&path, &format!("{STAGED_PREFIX}{rest}")))
        .collect();
        for file in &foreign {
            fs::write(file, encode_workspace_json(&renamed("Foreign"))).unwrap();
        }
        // Pairs match by token: this commit's undo point is adopted although
        // another save's `.new` is there.
        let committed = Staged::named(&path, &store::unique_token());
        fs::write(&committed.undo, encode_workspace_json(&renamed("Mine"))).unwrap();
        let killed = Staged::named(&path, &store::unique_token());
        fs::write(&killed.new, b"{").unwrap();
        fs::write(&killed.undo, encode_workspace_json(&renamed("Killed"))).unwrap();

        assert!(restore_pre_import_backup(&path).unwrap());
        assert_eq!(name_in(&path), "Mine");
        for file in &foreign {
            assert_eq!(name_in(file), "Foreign", "{}", file.display());
        }
        assert_eq!(staged_files(&dir), foreign.len());
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_profile_without_a_file_has_no_workspace_and_no_backup() {
        let dir = dir("missing");
        let path = dir.join(FILE_NAME);
        assert!(load_workspace_json(&path).unwrap().is_none());
        assert!(!restore_pre_import_backup(&path).unwrap());
        let _ = fs::remove_dir_all(&dir);
    }

    #[cfg(unix)]
    #[test]
    fn symlinked_targets_and_directories_are_refused() {
        use std::os::unix::fs::symlink;
        let dir = dir("symlink");
        let real = dir.join("real.json");
        fs::write(&real, GOLDEN).unwrap();
        let link = dir.join(FILE_NAME);
        symlink(&real, &link).unwrap();
        assert!(matches!(
            load_workspace_json(&link),
            Err(CodecError::Symlink(_))
        ));
        assert!(matches!(
            save_workspace_json(&link, &golden_snapshot()),
            Err(CodecError::Symlink(_))
        ));
        let real_dir = dir.join("realdir");
        fs::create_dir(&real_dir).unwrap();
        symlink(&real_dir, dir.join("linkdir")).unwrap();
        assert!(matches!(
            load_workspace_json(&dir.join("linkdir")),
            Err(CodecError::Symlink(_))
        ));
        // A trailing slash must not make POSIX resolve through the link.
        assert!(matches!(
            save_workspace_json(&dir.join("linkdir/"), &golden_snapshot()),
            Err(CodecError::Symlink(_))
        ));
        let _ = fs::remove_dir_all(&dir);
    }
}
