//! Opt-in iCloud Drive mirror of the Profile's workspace file for desktop.
//!
//! iPadOS keeps `myarc-workspace-v1.json` in the Documents folder of the
//! `iCloud.dev.myarc.browser` ubiquity container. On macOS that folder is
//! visible to ordinary file I/O under `~/Library/Mobile Documents`, so desktop
//! sync is a mirrored copy: [`sync_workspace_mirror`] compares the local file
//! with the mirrored one and pushes, pulls or 3-way merges them against the
//! last snapshot both sides agreed on, kept next to the local file as
//! [`BASE_FILE_NAME`].
//!
//! Safety model:
//! - The local workspace file is never deleted. It is only replaced, atomically,
//!   by a merged snapshot that loads, and the generation it replaces is kept as
//!   `<file>.bak`.
//! - The mirrored file is untrusted input: symlinks are refused without being
//!   followed, files over [`MAX_MIRROR_BYTES`] are refused without reading them
//!   whole, and a file that fails to decode or merge returns an actionable
//!   [`MirrorSyncError`] before anything is written.
//! - A mirrored file that iCloud has evicted (only its `.icloud` placeholder is
//!   present) is reported, never treated as missing, so a push can never
//!   overwrite a newer copy that has not downloaded yet.
//! - Every write stages a temporary sibling, syncs it to disk and renames it
//!   over the target, so a crash leaves one complete generation in place.
//!
//! The caller owns scheduling and must not run this while the browser is
//! writing the local file; the browser should reload the workspace after a
//! `PulledRemote` or `Merged` result.

use std::ffi::OsString;
use std::fmt;
use std::fs::{self, File};
use std::io::{self, Write};
use std::path::{Path, PathBuf};

use crate::json_codec::{self, CodecError, FILE_NAME};
use crate::merge::{MergeReport, merge_snapshots};
use crate::{Workspace, WorkspaceSnapshot};

/// The iPadOS app's CloudKit / iCloud Drive container.
pub const ICLOUD_CONTAINER_ID: &str = "iCloud.dev.myarc.browser";

/// Last snapshot both sides agreed on, kept in the local Profile directory.
pub const BASE_FILE_NAME: &str = "myarc-workspace-v1.icloud-base.json";

/// Largest mirrored file accepted, matching iPadOS
/// `SyncConflictResolver.byteLimit`.
pub const MAX_MIRROR_BYTES: usize = 20 * 1024 * 1024;

/// The iCloud Drive Documents folder of [`ICLOUD_CONTAINER_ID`], or `None`
/// off macOS or when `HOME` is unset. The folder may not exist yet.
pub fn default_icloud_documents_dir() -> Option<PathBuf> {
    #[cfg(target_os = "macos")]
    {
        let home = std::env::var_os("HOME").filter(|home| !home.is_empty())?;
        Some(
            PathBuf::from(home)
                .join("Library")
                .join("Mobile Documents")
                .join(ICLOUD_CONTAINER_ID.replace('.', "~"))
                .join("Documents"),
        )
    }
    #[cfg(not(target_os = "macos"))]
    {
        None
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MirrorSyncDirection {
    /// Both copies already matched.
    NoOp,
    /// The mirror was missing or behind and now holds the local snapshot.
    PushedLocal,
    /// The local file was behind and now holds the mirrored snapshot.
    PulledRemote,
    /// Both sides changed; both now hold the merged snapshot.
    Merged,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct MirrorSyncResult {
    pub direction: MirrorSyncDirection,
    /// Set whenever a merge ran, including merges that reduced to a push or pull.
    pub merged_report: Option<MergeReport>,
}

#[derive(Debug)]
pub enum MirrorSyncError {
    /// The local workspace file does not exist yet; save the workspace first.
    LocalMissing(PathBuf),
    /// iCloud has not downloaded the mirrored file; only its placeholder exists.
    RemoteNotDownloaded(PathBuf),
    /// A path is a symbolic link and was not followed.
    Symlink(PathBuf),
    /// A file is larger than the limit and was not read.
    TooLarge { path: PathBuf, max: usize },
    /// A file is not a workspace this build can read.
    Invalid { path: PathBuf, reason: String },
    /// The two snapshots cannot be merged.
    Merge(String),
    /// iCloud Drive is unavailable or restricted on this Mac.
    ICloudUnavailable(PathBuf),
    /// An I/O error while reading, writing or renaming.
    Io { path: PathBuf, message: String },
}

impl fmt::Display for MirrorSyncError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::LocalMissing(path) => write!(
                f,
                "no local workspace at {}; open myArc once so it saves one, then sync again",
                path.display()
            ),
            Self::RemoteNotDownloaded(path) => write!(
                f,
                "iCloud has not downloaded {} yet; open it in Finder or wait for iCloud Drive, then sync again",
                path.display()
            ),
            Self::Symlink(path) => write!(
                f,
                "refusing {}: it is a symbolic link; replace it with a real file or directory",
                path.display()
            ),
            Self::TooLarge { path, max } => write!(
                f,
                "{} is larger than {max} bytes; the local workspace was left untouched; move the file aside to sync again",
                path.display()
            ),
            Self::Invalid { path, reason } => write!(
                f,
                "{} is not a readable workspace ({reason}); the local workspace was left untouched; move the file aside to sync again",
                path.display()
            ),
            Self::Merge(reason) => write!(
                f,
                "cannot merge the iCloud workspace ({reason}); the local workspace was left untouched"
            ),
            Self::ICloudUnavailable(_) => write!(
                f,
                "iCloud Drive isn't available on this Mac. Sign in to iCloud Drive in System Settings, or check if your organization restricts it."
            ),
            Self::Io { path, message } => write!(f, "{}: {message}", path.display()),
        }
    }
}

impl std::error::Error for MirrorSyncError {}

fn sibling(path: &Path, suffix: &str) -> PathBuf {
    let mut name = OsString::from(path.as_os_str());
    name.push(suffix);
    PathBuf::from(name)
}

fn io_error(path: &Path, action: &str, error: io::Error) -> MirrorSyncError {
    MirrorSyncError::Io {
        path: path.to_path_buf(),
        message: format!("cannot {action}: {error}"),
    }
}

fn codec_error(path: &Path, error: CodecError) -> MirrorSyncError {
    match error {
        CodecError::TooLarge { max, .. } => MirrorSyncError::TooLarge {
            path: path.to_path_buf(),
            max,
        },
        CodecError::Symlink(path) => MirrorSyncError::Symlink(path),
        CodecError::Io(message) => MirrorSyncError::Io {
            path: path.to_path_buf(),
            message,
        },
        other => MirrorSyncError::Invalid {
            path: path.to_path_buf(),
            reason: other.to_string(),
        },
    }
}

/// Refuses a symlink at `path` without following it.
fn refuse_symlink(path: &Path) -> Result<(), MirrorSyncError> {
    json_codec::check_not_symlink(path)
        .map(|_| ())
        .map_err(|error| codec_error(path, error))
}

/// Reads a regular file of at most `max` bytes; `None` when missing.
fn read_untrusted(path: &Path, max: usize) -> Result<Option<Vec<u8>>, MirrorSyncError> {
    refuse_symlink(path)?;
    match fs::symlink_metadata(path) {
        Ok(metadata) if !metadata.is_file() => {
            return Err(MirrorSyncError::Invalid {
                path: path.to_path_buf(),
                reason: String::from("not a regular file"),
            });
        }
        Ok(metadata) if metadata.len() > max as u64 => {
            return Err(MirrorSyncError::TooLarge {
                path: path.to_path_buf(),
                max,
            });
        }
        Ok(_) => {}
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(error) => return Err(io_error(path, "inspect", error)),
    }
    json_codec::read_file_bounded(path, max).map_err(|error| codec_error(path, error))
}

/// Decodes a workspace and checks that the browser would load it.
fn decode(path: &Path, bytes: &[u8]) -> Result<WorkspaceSnapshot, MirrorSyncError> {
    let snapshot =
        json_codec::decode_workspace_json(bytes).map_err(|error| codec_error(path, error))?;
    Workspace::from_snapshot(snapshot.clone()).map_err(|error| MirrorSyncError::Invalid {
        path: path.to_path_buf(),
        reason: error.to_string(),
    })?;
    Ok(snapshot)
}

/// Replaces `path` with `bytes` in one atomic rename after syncing a temporary
/// sibling to disk. With `keep_backup`, the current file is kept as `.bak`.
/// The temporary name is hidden so iCloud Drive does not upload it.
fn write_atomically(path: &Path, bytes: &[u8], keep_backup: bool) -> Result<(), MirrorSyncError> {
    refuse_symlink(path)?;
    let dir = path.parent().unwrap_or_else(|| Path::new("."));
    let mut temp_name = OsString::from(".");
    temp_name.push(path.file_name().unwrap_or_default());
    temp_name.push(".mirror.tmp");
    let temp = dir.join(temp_name);
    refuse_symlink(&temp)?;
    let _ = fs::remove_file(&temp);
    let written = File::create(&temp).and_then(|mut file| {
        file.write_all(bytes)?;
        file.sync_all()
    });
    if let Err(error) = written {
        let _ = fs::remove_file(&temp);
        return Err(io_error(&temp, "write", error));
    }
    if keep_backup && path.exists() {
        let backup = sibling(path, ".bak");
        let staged = sibling(path, ".bak.tmp");
        let kept = refuse_symlink(&backup).and_then(|()| {
            refuse_symlink(&staged)?;
            fs::copy(path, &staged)
                .and_then(|_| File::open(&staged)?.sync_all())
                .and_then(|()| fs::rename(&staged, &backup))
                .map_err(|error| io_error(&backup, "keep backup", error))
        });
        if let Err(error) = kept {
            let _ = fs::remove_file(&staged);
            let _ = fs::remove_file(&temp);
            return Err(error);
        }
    }
    if let Err(error) = fs::rename(&temp, path) {
        let _ = fs::remove_file(&temp);
        return Err(io_error(path, "replace", error));
    }
    // Flushing the directory makes the rename durable; failing it does not
    // undo a write the kernel already holds.
    if let Ok(dir) = File::open(dir) {
        let _ = dir.sync_all();
    }
    Ok(())
}

/// Writes the base file unless it already holds `bytes`.
fn update_base(
    base_path: &Path,
    current: Option<&[u8]>,
    bytes: &[u8],
) -> Result<(), MirrorSyncError> {
    if current == Some(bytes) {
        return Ok(());
    }
    write_atomically(base_path, bytes, false)
}

/// Mirrors `local_dir/myarc-workspace-v1.json` with
/// `mirror_dir/myarc-workspace-v1.json`, 3-way merging when both changed.
///
/// See the module docs for the safety model. On error nothing in `local_dir`
/// has been replaced unless the error names a later write.
pub fn sync_workspace_mirror(
    local_dir: &Path,
    mirror_dir: &Path,
) -> Result<MirrorSyncResult, MirrorSyncError> {
    let local_path = local_dir.join(FILE_NAME);
    let base_path = local_dir.join(BASE_FILE_NAME);
    let remote_path = mirror_dir.join(FILE_NAME);

    refuse_symlink(mirror_dir)?;
    let local_bytes = read_untrusted(&local_path, json_codec::MAX_FILE_BYTES)?
        .ok_or_else(|| MirrorSyncError::LocalMissing(local_path.clone()))?;
    let local = decode(&local_path, &local_bytes)?;

    let remote_bytes = read_untrusted(&remote_path, MAX_MIRROR_BYTES)?;
    // A damaged or unreadable base only loses the 3-way history: the merge then
    // falls back to a 2-way union, which never drops either side's data.
    let base_bytes = read_untrusted(&base_path, MAX_MIRROR_BYTES).ok().flatten();

    let Some(remote_bytes) = remote_bytes else {
        let placeholder = mirror_dir.join(format!(".{FILE_NAME}.icloud"));
        if fs::symlink_metadata(&placeholder).is_ok() {
            return Err(MirrorSyncError::RemoteNotDownloaded(remote_path));
        }
        match fs::symlink_metadata(mirror_dir) {
            Ok(metadata) if metadata.is_dir() => {}
            Ok(_) => {
                return Err(MirrorSyncError::Invalid {
                    path: mirror_dir.to_path_buf(),
                    reason: String::from("not a directory"),
                });
            }
            Err(_) => {
                fs::create_dir_all(mirror_dir).map_err(|error| {
                    if error.kind() == io::ErrorKind::PermissionDenied {
                        MirrorSyncError::ICloudUnavailable(mirror_dir.to_path_buf())
                    } else {
                        io_error(mirror_dir, "create", error)
                    }
                })?;
            }
        }
        write_atomically(&remote_path, &local_bytes, false)?;
        update_base(&base_path, base_bytes.as_deref(), &local_bytes)?;
        return Ok(MirrorSyncResult {
            direction: MirrorSyncDirection::PushedLocal,
            merged_report: None,
        });
    };

    if remote_bytes == local_bytes {
        update_base(&base_path, base_bytes.as_deref(), &local_bytes)?;
        return Ok(MirrorSyncResult {
            direction: MirrorSyncDirection::NoOp,
            merged_report: None,
        });
    }

    let remote = decode(&remote_path, &remote_bytes)?;
    let base = base_bytes
        .as_deref()
        .and_then(|bytes| decode(&base_path, bytes).ok())
        .filter(|base| base.profile_id == local.profile_id && base.version == local.version);
    let outcome = merge_snapshots(base.as_ref(), &local, &remote)
        .map_err(|error| MirrorSyncError::Merge(error.to_string()))?;
    let merged = json_codec::encode_workspace_json(&outcome.snapshot).into_bytes();
    if merged.len() > MAX_MIRROR_BYTES {
        return Err(MirrorSyncError::Merge(format!(
            "the merged workspace is larger than {MAX_MIRROR_BYTES} bytes"
        )));
    }
    // The merged bytes must read back as the merged snapshot before they
    // replace anything.
    decode(&local_path, &merged)?;

    let local_changed = merged != local_bytes;
    let remote_changed = merged != remote_bytes;
    if local_changed {
        write_atomically(&local_path, &merged, true)?;
    }
    if remote_changed {
        write_atomically(&remote_path, &merged, false)?;
    }
    update_base(&base_path, base_bytes.as_deref(), &merged)?;
    let direction = match (local_changed, remote_changed) {
        (false, _) => MirrorSyncDirection::PushedLocal,
        (true, false) => MirrorSyncDirection::PulledRemote,
        (true, true) => MirrorSyncDirection::Merged,
    };
    Ok(MirrorSyncResult {
        direction,
        merged_report: Some(outcome.report),
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{DEFAULT_PROFILE_ID, Item, Placement, Space, UnreadBadgeMode};
    use std::sync::atomic::{AtomicUsize, Ordering};

    struct Dirs {
        root: PathBuf,
        local: PathBuf,
        mirror: PathBuf,
    }

    impl Dirs {
        fn new() -> Self {
            static NEXT: AtomicUsize = AtomicUsize::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let root = std::env::temp_dir()
                .join(format!("myarc-icloud-mirror-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&root);
            let local = root.join("profile");
            fs::create_dir_all(&local).unwrap();
            // The mirror's Documents folder does not exist until first push.
            let mirror = root.join("Mobile Documents").join("Documents");
            Self {
                root,
                local,
                mirror,
            }
        }

        fn local_file(&self) -> PathBuf {
            self.local.join(FILE_NAME)
        }

        fn remote_file(&self) -> PathBuf {
            self.mirror.join(FILE_NAME)
        }

        fn base_file(&self) -> PathBuf {
            self.local.join(BASE_FILE_NAME)
        }

        fn sync(&self) -> Result<MirrorSyncResult, MirrorSyncError> {
            sync_workspace_mirror(&self.local, &self.mirror)
        }
    }

    impl Drop for Dirs {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.root);
        }
    }

    fn pin(id: u64, space_id: u64, url: &str) -> Item {
        Item {
            unread_badge_mode: UnreadBadgeMode::Count,
            id,
            placement: Placement::Pin { space_id },
            canonical_url: Some(url.to_string()),
            title: String::new(),
            name: String::new(),
            last_viewed_secs: 0,
        }
    }

    fn space(id: u64, name: &str) -> Space {
        Space {
            id,
            profile_id: DEFAULT_PROFILE_ID,
            name: name.to_string(),
            icon: None,
            theme: None,
            theme_color_2: None,
            theme_grain: 0,
            theme_angle: None,
            agent: false,
        }
    }

    fn starting_snapshot() -> WorkspaceSnapshot {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.quick_start_pending = false;
        let first = snapshot.next_item_id;
        snapshot
            .items
            .push(pin(first, snapshot.spaces[0].id, "https://myarc.dev/"));
        snapshot.next_item_id = first + 1;
        Workspace::from_snapshot(snapshot.clone()).expect("fixture loads");
        snapshot
    }

    fn write_snapshot(path: &Path, snapshot: &WorkspaceSnapshot) {
        Workspace::from_snapshot(snapshot.clone()).expect("fixture loads");
        fs::write(path, json_codec::encode_workspace_json(snapshot)).unwrap();
    }

    fn read_snapshot(path: &Path) -> WorkspaceSnapshot {
        json_codec::decode_workspace_json(&fs::read(path).unwrap()).unwrap()
    }

    fn has_url(snapshot: &WorkspaceSnapshot, url: &str, favorite: bool) -> bool {
        snapshot.items.iter().any(|item| {
            item.canonical_url.as_deref() == Some(url)
                && matches!(item.placement, Placement::Favorite { .. }) == favorite
        })
    }

    #[test]
    fn first_push_creates_the_mirror_and_base_then_settles() {
        let dirs = Dirs::new();
        write_snapshot(&dirs.local_file(), &starting_snapshot());
        let local = fs::read(dirs.local_file()).unwrap();

        let first = dirs.sync().unwrap();
        assert_eq!(first.direction, MirrorSyncDirection::PushedLocal);
        assert_eq!(first.merged_report, None);
        assert_eq!(fs::read(dirs.remote_file()).unwrap(), local);
        assert_eq!(fs::read(dirs.base_file()).unwrap(), local);
        assert_eq!(fs::read(dirs.local_file()).unwrap(), local);

        let second = dirs.sync().unwrap();
        assert_eq!(second.direction, MirrorSyncDirection::NoOp);
        // No temporary files are left for iCloud to upload.
        let names: Vec<_> = fs::read_dir(&dirs.mirror)
            .unwrap()
            .map(|entry| entry.unwrap().file_name())
            .collect();
        assert_eq!(names, [OsString::from(FILE_NAME)]);
    }

    #[test]
    fn concurrent_edits_merge_both_sides_and_converge() {
        let dirs = Dirs::new();
        let start = starting_snapshot();
        write_snapshot(&dirs.local_file(), &start);
        assert_eq!(
            dirs.sync().unwrap().direction,
            MirrorSyncDirection::PushedLocal
        );
        let before = fs::read(dirs.local_file()).unwrap();

        // Desktop pins a tab.
        let mut desktop = start.clone();
        let id = desktop.next_item_id;
        desktop
            .items
            .push(pin(id, desktop.spaces[0].id, "https://desktop.test/"));
        desktop.next_item_id = id + 1;
        write_snapshot(&dirs.local_file(), &desktop);

        // The iPad adds a Space and a favorite, minting the same item ID.
        let mut ipad = start.clone();
        let space_id = ipad.next_space_id;
        ipad.spaces.push(space(space_id, "Reading"));
        ipad.next_space_id = space_id + 1;
        let mut favorite = pin(ipad.next_item_id, 0, "https://ipad.test/");
        favorite.placement = Placement::Favorite {
            profile_id: DEFAULT_PROFILE_ID,
        };
        ipad.items.push(favorite);
        ipad.next_item_id += 1;
        write_snapshot(&dirs.remote_file(), &ipad);

        let result = dirs.sync().unwrap();
        assert_eq!(result.direction, MirrorSyncDirection::Merged);
        let report = result.merged_report.expect("merge ran");
        assert_eq!(report.remapped_items, 1, "colliding iPad item remapped");

        let merged = read_snapshot(&dirs.local_file());
        Workspace::from_snapshot(merged.clone()).expect("merged workspace loads");
        assert!(has_url(&merged, "https://myarc.dev/", false));
        assert!(has_url(&merged, "https://desktop.test/", false));
        assert!(has_url(&merged, "https://ipad.test/", true));
        assert!(merged.spaces.iter().any(|space| space.name == "Reading"));
        let merged_bytes = fs::read(dirs.local_file()).unwrap();
        assert_eq!(fs::read(dirs.remote_file()).unwrap(), merged_bytes);
        assert_eq!(fs::read(dirs.base_file()).unwrap(), merged_bytes);
        // The replaced local generation is kept.
        let backup = fs::read(sibling(&dirs.local_file(), ".bak")).unwrap();
        assert_ne!(backup, before, "backup is the desktop edit, not the start");
        assert_eq!(read_snapshot(&sibling(&dirs.local_file(), ".bak")), desktop);

        assert_eq!(dirs.sync().unwrap().direction, MirrorSyncDirection::NoOp);
        assert_eq!(fs::read(dirs.local_file()).unwrap(), merged_bytes);
    }

    #[test]
    fn a_remote_only_edit_is_pulled() {
        let dirs = Dirs::new();
        let start = starting_snapshot();
        write_snapshot(&dirs.local_file(), &start);
        dirs.sync().unwrap();

        let mut ipad = start.clone();
        ipad.items[0].name = String::from("Home");
        write_snapshot(&dirs.remote_file(), &ipad);

        let result = dirs.sync().unwrap();
        assert_eq!(result.direction, MirrorSyncDirection::PulledRemote);
        assert_eq!(read_snapshot(&dirs.local_file()).items[0].name, "Home");
        assert_eq!(dirs.sync().unwrap().direction, MirrorSyncDirection::NoOp);
    }

    #[test]
    fn corrupt_or_oversized_remote_leaves_local_untouched() {
        let dirs = Dirs::new();
        write_snapshot(&dirs.local_file(), &starting_snapshot());
        dirs.sync().unwrap();
        let local = fs::read(dirs.local_file()).unwrap();
        let base = fs::read(dirs.base_file()).unwrap();

        fs::write(dirs.remote_file(), b"{\"version\":1,\"spaces\":[").unwrap();
        let error = dirs.sync().unwrap_err();
        assert!(
            matches!(error, MirrorSyncError::Invalid { .. }),
            "{error:?}"
        );
        assert!(error.to_string().contains("move the file aside"));
        assert_eq!(fs::read(dirs.local_file()).unwrap(), local);
        assert_eq!(fs::read(dirs.base_file()).unwrap(), base);

        let file = File::create(dirs.remote_file()).unwrap();
        file.set_len(MAX_MIRROR_BYTES as u64 + 1).unwrap();
        drop(file);
        let error = dirs.sync().unwrap_err();
        assert!(
            matches!(error, MirrorSyncError::TooLarge { max, .. } if max == MAX_MIRROR_BYTES),
            "{error:?}"
        );
        assert!(error.to_string().contains("left untouched"));
        assert_eq!(fs::read(dirs.local_file()).unwrap(), local);
        assert!(!sibling(&dirs.local_file(), ".bak").exists());
    }

    #[cfg(unix)]
    #[test]
    fn a_symlinked_remote_is_refused_without_following() {
        let dirs = Dirs::new();
        write_snapshot(&dirs.local_file(), &starting_snapshot());
        let local = fs::read(dirs.local_file()).unwrap();
        fs::create_dir_all(&dirs.mirror).unwrap();
        // A symlink pointing at a file outside the mirror, which a push would
        // otherwise overwrite through the link.
        let target = dirs.root.join("elsewhere.json");
        fs::write(&target, b"not mine").unwrap();
        std::os::unix::fs::symlink(&target, dirs.remote_file()).unwrap();

        let error = dirs.sync().unwrap_err();
        assert!(matches!(error, MirrorSyncError::Symlink(_)), "{error:?}");
        assert_eq!(fs::read(&target).unwrap(), b"not mine");
        assert_eq!(fs::read(dirs.local_file()).unwrap(), local);
        assert!(!dirs.base_file().exists());
        assert!(
            fs::symlink_metadata(dirs.remote_file())
                .unwrap()
                .file_type()
                .is_symlink()
        );
    }

    #[test]
    fn an_evicted_remote_is_not_overwritten() {
        let dirs = Dirs::new();
        write_snapshot(&dirs.local_file(), &starting_snapshot());
        fs::create_dir_all(&dirs.mirror).unwrap();
        fs::write(dirs.mirror.join(format!(".{FILE_NAME}.icloud")), b"").unwrap();

        let error = dirs.sync().unwrap_err();
        assert!(
            matches!(error, MirrorSyncError::RemoteNotDownloaded(_)),
            "{error:?}"
        );
        assert!(!dirs.remote_file().exists());
    }

    #[test]
    fn a_missing_local_workspace_is_reported() {
        let dirs = Dirs::new();
        let error = dirs.sync().unwrap_err();
        assert!(
            matches!(error, MirrorSyncError::LocalMissing(_)),
            "{error:?}"
        );
        assert!(!dirs.mirror.exists());
    }

    #[cfg(target_os = "macos")]
    #[test]
    fn the_default_dir_is_the_containers_documents_folder() {
        let dir = default_icloud_documents_dir().expect("HOME is set");
        assert!(dir.ends_with("Library/Mobile Documents/iCloud~dev~myarc~browser/Documents"));
    }
}
