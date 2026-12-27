//! Opt-in iCloud Drive mirror of a Profile's workspace for desktop.
//!
//! Each Profile mirrors to its own `profiles/<sync id>/workspace.json` in the
//! container's Documents folder, so two Profiles never share a file. The mirror
//! holds only what makes sense elsewhere: no windows, and no readings of this
//! device's browser-open clock.
//!
//! A sync has two phases, so an edit made meanwhile is never overwritten:
//! 1. [`prepare`] only reads. It merges the mirror into the local file's
//!    snapshot and returns both results as a [`SyncPlan`].
//! 2. The caller drops the plan if the workspace changed since. Otherwise it
//!    installs and saves [`SyncPlan::local`], then calls [`commit`], which
//!    writes the mirror and then the base.
//!
//! The base, [`BASE_FILE_NAME`], holds the exact bytes this device last left in
//! the mirror. Comparing it with the mirror shows whether another device wrote
//! since, with no separate hash to keep in step. Only an unchanged mirror gets
//! a 3-way merge, which lets local deletions through. Any other mirror gets a
//! 2-way union, which deletes nothing.
//!
//! The mirror is untrusted input: symlinks are refused, reads are bounded, and
//! a file that fails to decode or merge is an actionable [`MirrorSyncError`]
//! before anything is written. A file iCloud has evicted is reported, never
//! treated as missing. Writes are staged, flushed and renamed into place.

use std::ffi::OsString;
use std::fmt;
use std::fs::{self, File};
use std::io::{self, Write};
use std::path::{Path, PathBuf};

use crate::json_codec::{self, CodecError, FILE_NAME};
use crate::merge::merge_snapshots;
use crate::{Workspace, WorkspaceSnapshot, store};

/// The iPadOS app's CloudKit / iCloud Drive container.
pub const ICLOUD_CONTAINER_ID: &str = "iCloud.dev.myarc.browser";

/// The bytes this device last left in the mirror, kept in the local Profile
/// directory. Not the name used with the single shared mirror, whose base says
/// nothing about a per-Profile file.
pub const BASE_FILE_NAME: &str = "myarc-workspace-v1.icloud-profile-base.json";

/// A Profile's mirrored file, inside `profiles/<sync id>`.
pub const MIRROR_FILE_NAME: &str = "workspace.json";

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

/// What [`prepare`] worked out. Nothing is written until the caller acts on it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SyncPlan {
    /// The merged workspace file to install, or `None` when the mirror adds
    /// nothing to the local one.
    pub local: Option<Vec<u8>>,
    /// What the mirror should hold.
    pub mirror: Vec<u8>,
    /// What the mirror held when read; empty when it was missing.
    pub observed: Vec<u8>,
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
    /// The Profile's sync ID is not a lowercase UUID.
    InvalidSyncId,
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
            Self::InvalidSyncId => write!(
                f,
                "this Profile's iCloud sync ID is not valid; turn iCloud Sync off and on again"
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
/// sibling to disk. The temporary name is hidden so iCloud Drive does not upload it.
fn write_atomically(path: &Path, bytes: &[u8]) -> Result<(), MirrorSyncError> {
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

/// Forgets the last sync, best-effort. Call it when an older local workspace
/// comes back from a backup: the next sync is then a union, so what the backup
/// lacks is not taken for a deletion.
pub fn forget_base(local_dir: &Path) {
    let _ = fs::remove_file(local_dir.join(BASE_FILE_NAME));
}

/// The Profile's mirrored file. The ID comes from an editable preference and
/// names a directory, so anything but a lowercase UUID is refused.
fn mirror_path(documents_dir: &Path, sync_id: &str) -> Result<PathBuf, MirrorSyncError> {
    let valid = sync_id.len() == 36
        && sync_id
            .bytes()
            .enumerate()
            .all(|(index, byte)| match index {
                8 | 13 | 18 | 23 => byte == b'-',
                _ => matches!(byte, b'0'..=b'9' | b'a'..=b'f'),
            });
    if !valid {
        return Err(MirrorSyncError::InvalidSyncId);
    }
    let profiles = documents_dir.join("profiles");
    let dir = profiles.join(sync_id);
    for dir in [documents_dir, &profiles, &dir] {
        refuse_symlink(dir)?;
    }
    Ok(dir.join(MIRROR_FILE_NAME))
}

/// Reads a mirrored file, or `None` when there is none in iCloud either.
fn read_mirror(path: &Path) -> Result<Option<Vec<u8>>, MirrorSyncError> {
    let bytes = read_untrusted(path, MAX_MIRROR_BYTES)?;
    if bytes.is_none() {
        let name = path.file_name().unwrap_or_default().to_string_lossy();
        let placeholder = path.with_file_name(format!(".{name}.icloud"));
        if fs::symlink_metadata(&placeholder).is_ok() {
            return Err(MirrorSyncError::RemoteNotDownloaded(path.to_path_buf()));
        }
    }
    Ok(bytes)
}

/// `snapshot` without what belongs to one device: its windows, its
/// browser-open clock, and the view times read from that clock. With another
/// device's clock, Today tabs here would expire early.
fn shared(snapshot: &WorkspaceSnapshot) -> WorkspaceSnapshot {
    let mut shared = snapshot.clone();
    shared.windows.clear();
    shared.next_window_id = 1;
    shared.open_secs = 0;
    for item in &mut shared.items {
        item.last_viewed_secs = 0;
    }
    shared
}

/// Phase 1: works out a sync of `local_dir`'s workspace file with the mirror of
/// `sync_id`, writing nothing. With `seed_legacy` (the default Profile), a first
/// sync that finds no mirror merges the single file older builds and iPadOS
/// keep in `documents_dir`.
pub fn prepare(
    local_dir: &Path,
    documents_dir: &Path,
    sync_id: &str,
    seed_legacy: bool,
) -> Result<SyncPlan, MirrorSyncError> {
    let local_path = local_dir.join(FILE_NAME);
    let base_path = local_dir.join(BASE_FILE_NAME);
    let mut remote_path = mirror_path(documents_dir, sync_id)?;
    let local_bytes = read_untrusted(&local_path, json_codec::MAX_FILE_BYTES)?
        .ok_or_else(|| MirrorSyncError::LocalMissing(local_path.clone()))?;
    let local = decode(&local_path, &local_bytes)?;
    // An unreadable base only loses the history, which makes this a union.
    let base_bytes = read_untrusted(&base_path, MAX_MIRROR_BYTES).ok().flatten();

    let mut remote_bytes = read_mirror(&remote_path)?;
    let observed = remote_bytes.clone().unwrap_or_default();
    if remote_bytes.is_none() && base_bytes.is_none() && seed_legacy {
        remote_path = documents_dir.join(FILE_NAME);
        remote_bytes = read_mirror(&remote_path)?;
    }
    let Some(remote_bytes) = remote_bytes else {
        return Ok(SyncPlan {
            local: None,
            mirror: json_codec::encode_workspace_json(&shared(&local)).into_bytes(),
            observed,
        });
    };

    let remote = shared(&decode(&remote_path, &remote_bytes)?);
    let base = (base_bytes.as_ref() == Some(&remote_bytes)).then_some(&remote);
    let merged = merge_snapshots(base, &local, &remote)
        .map_err(|error| MirrorSyncError::Merge(error.to_string()))?
        .snapshot;
    let merged_bytes = json_codec::encode_workspace_json(&merged).into_bytes();
    if merged_bytes.len() > json_codec::MAX_FILE_BYTES {
        return Err(MirrorSyncError::Merge(format!(
            "the merged workspace is larger than {} bytes",
            json_codec::MAX_FILE_BYTES
        )));
    }
    // The merged bytes must read back before they replace anything. Compare
    // with `local` as the browser loads it, not as the file spells it.
    decode(&local_path, &merged_bytes)?;
    let loaded = Workspace::from_snapshot(local)
        .map_err(|error| MirrorSyncError::Merge(error.to_string()))?
        .snapshot();
    Ok(SyncPlan {
        local: (merged != loaded).then_some(merged_bytes),
        mirror: json_codec::encode_workspace_json(&shared(&merged)).into_bytes(),
        observed,
    })
}

/// Phase 2: writes the mirror, then the base. Call it only once
/// [`SyncPlan::local`] is saved, so a crash in between leaves the old base and
/// the next sync a union. Returns `false`, with nothing written, when the
/// mirror changed since [`prepare`]; sync again then.
pub fn commit(
    local_dir: &Path,
    documents_dir: &Path,
    sync_id: &str,
    plan: &SyncPlan,
) -> Result<bool, MirrorSyncError> {
    let path = mirror_path(documents_dir, sync_id)?;
    if read_mirror(&path)?.unwrap_or_default() != plan.observed {
        return Ok(false);
    }
    if plan.mirror != plan.observed {
        let dir = store::parent_dir(&path);
        fs::create_dir_all(dir).map_err(|error| {
            if error.kind() == io::ErrorKind::PermissionDenied {
                MirrorSyncError::ICloudUnavailable(dir.to_path_buf())
            } else {
                io_error(dir, "create", error)
            }
        })?;
        write_atomically(&path, &plan.mirror)?;
    }
    let base_path = local_dir.join(BASE_FILE_NAME);
    let base = read_untrusted(&base_path, MAX_MIRROR_BYTES).ok().flatten();
    if base.as_ref() != Some(&plan.mirror) {
        write_atomically(&base_path, &plan.mirror)?;
    }
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Item, Placement, UnreadBadgeMode};
    use std::sync::atomic::{AtomicUsize, Ordering};

    const ID: &str = "0b8f3c52-6d1e-4f7a-9c1b-2a3d4e5f6071";
    const OTHER_ID: &str = "7d0c9a1e-3b52-4c68-8f0d-1e2f3a4b5c6d";

    /// Two Macs' Profile directories and the iCloud folder they share.
    struct Dirs {
        root: PathBuf,
        a: PathBuf,
        b: PathBuf,
        docs: PathBuf,
    }

    impl Dirs {
        fn new() -> Self {
            static NEXT: AtomicUsize = AtomicUsize::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let root = std::env::temp_dir()
                .join(format!("myarc-icloud-mirror-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&root);
            let (a, b) = (root.join("a"), root.join("b"));
            fs::create_dir_all(&a).unwrap();
            fs::create_dir_all(&b).unwrap();
            // The Documents folder does not exist until the first push.
            let docs = root.join("Mobile Documents").join("Documents");
            Self { root, a, b, docs }
        }

        fn mirror(&self, id: &str) -> PathBuf {
            self.docs.join("profiles").join(id).join("workspace.json")
        }

        fn prepare(&self, local: &Path) -> Result<SyncPlan, MirrorSyncError> {
            prepare(local, &self.docs, ID, false)
        }

        /// A whole sync with no edit in between, as the browser runs it.
        fn sync(&self, local: &Path) -> SyncPlan {
            let plan = self.prepare(local).unwrap();
            if let Some(bytes) = &plan.local {
                fs::write(local.join(FILE_NAME), bytes).unwrap();
            }
            assert!(commit(local, &self.docs, ID, &plan).unwrap());
            plan
        }
    }

    impl Drop for Dirs {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.root);
        }
    }

    fn add(snapshot: &mut WorkspaceSnapshot, placement: Placement, url: &str, viewed: u64) {
        snapshot.items.push(Item {
            unread_badge_mode: UnreadBadgeMode::Count,
            id: snapshot.next_item_id,
            placement,
            canonical_url: Some(url.to_string()),
            title: String::new(),
            name: String::new(),
            last_viewed_secs: viewed,
        });
        snapshot.next_item_id += 1;
    }

    fn with_pins(urls: &[&str]) -> WorkspaceSnapshot {
        let mut snapshot = Workspace::default().snapshot();
        let space_id = snapshot.spaces[0].id;
        for url in urls {
            add(&mut snapshot, Placement::Pin { space_id }, url, 0);
        }
        snapshot
    }

    fn save(path: &Path, snapshot: &WorkspaceSnapshot) {
        Workspace::from_snapshot(snapshot.clone()).expect("fixture loads");
        fs::create_dir_all(path.parent().unwrap()).unwrap();
        fs::write(path, json_codec::encode_workspace_json(snapshot)).unwrap();
    }

    fn save_pins(local: &Path, urls: &[&str]) {
        save(&local.join(FILE_NAME), &with_pins(urls));
    }

    fn load(path: &Path) -> WorkspaceSnapshot {
        json_codec::decode_workspace_json(&fs::read(path).unwrap()).unwrap()
    }

    fn urls(path: &Path) -> Vec<String> {
        let items = load(path).items;
        let mut urls: Vec<_> = items.into_iter().filter_map(|i| i.canonical_url).collect();
        urls.sort();
        urls
    }

    const START: &str = "https://start.test/";
    const A: &str = "https://a.test/";
    const B: &str = "https://b.test/";

    #[test]
    fn a_first_sync_pushes_and_then_settles() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[START]);
        assert_eq!(dirs.sync(&dirs.a).local, None);
        let mirror = fs::read(dirs.mirror(ID)).unwrap();
        assert_eq!(fs::read(dirs.a.join(BASE_FILE_NAME)).unwrap(), mirror);
        // No temporary file is left for iCloud to upload.
        let dir = dirs.mirror(ID).parent().unwrap().to_path_buf();
        assert_eq!(fs::read_dir(dir).unwrap().count(), 1);

        let plan = dirs.sync(&dirs.a);
        assert_eq!((plan.local, plan.mirror), (None, plan.observed));

        // The mirror is as this Mac left it, so a deletion goes through.
        let mut emptied = load(&dirs.a.join(FILE_NAME));
        emptied.items.clear();
        save(&dirs.a.join(FILE_NAME), &emptied);
        assert_eq!(dirs.sync(&dirs.a).local, None);
        assert!(urls(&dirs.mirror(ID)).is_empty());
    }

    #[test]
    fn a_plan_dropped_for_an_edit_during_sync_changes_nothing() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[START]);
        dirs.sync(&dirs.a);
        save(&dirs.mirror(ID), &with_pins(&[START, B]));
        let mirror = fs::read(dirs.mirror(ID)).unwrap();
        let base = fs::read(dirs.a.join(BASE_FILE_NAME)).unwrap();

        let dropped = dirs.prepare(&dirs.a).unwrap();
        assert!(dropped.local.is_some());
        save_pins(&dirs.a, &[START, A]);
        assert_eq!(fs::read(dirs.mirror(ID)).unwrap(), mirror);
        assert_eq!(fs::read(dirs.a.join(BASE_FILE_NAME)).unwrap(), base);

        // The follow-up sync keeps the edit and the mirror's addition.
        dirs.sync(&dirs.a);
        assert_eq!(urls(&dirs.a.join(FILE_NAME)), [A, B, START]);
        assert_eq!(urls(&dirs.mirror(ID)), [A, B, START]);
    }

    #[test]
    fn concurrent_offline_additions_are_never_deleted() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[START]);
        dirs.sync(&dirs.a);
        save_pins(&dirs.b, &[START]);
        dirs.sync(&dirs.b);

        // Both add a Pin offline under the same item ID, then sync in turn.
        save_pins(&dirs.a, &[START, A]);
        save_pins(&dirs.b, &[START, B]);
        dirs.sync(&dirs.a);
        dirs.sync(&dirs.b);
        dirs.sync(&dirs.a);
        for path in [
            dirs.a.join(FILE_NAME),
            dirs.b.join(FILE_NAME),
            dirs.mirror(ID),
        ] {
            assert_eq!(urls(&path), [A, B, START]);
        }

        // A mirror without a Pin this Mac has is no deletion either.
        save(&dirs.mirror(ID), &with_pins(&[START]));
        dirs.sync(&dirs.a);
        assert_eq!(urls(&dirs.a.join(FILE_NAME)), [A, B, START]);
    }

    #[test]
    fn a_mirror_that_changed_after_prepare_is_not_overwritten() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[A]);
        let plan = dirs.prepare(&dirs.a).unwrap();
        save(&dirs.mirror(ID), &with_pins(&[B]));
        assert!(!commit(&dirs.a, &dirs.docs, ID, &plan).unwrap());
        assert_eq!(urls(&dirs.mirror(ID)), [B]);
        assert!(!dirs.a.join(BASE_FILE_NAME).exists());
    }

    #[test]
    fn profiles_mirror_to_separate_files() {
        let dirs = Dirs::new();
        for (local, id, url) in [(&dirs.a, ID, A), (&dirs.b, OTHER_ID, B)] {
            save_pins(local, &[url]);
            let plan = prepare(local, &dirs.docs, id, false).unwrap();
            assert!(commit(local, &dirs.docs, id, &plan).unwrap());
        }
        assert_eq!(urls(&dirs.mirror(ID)), [A]);
        assert_eq!(urls(&dirs.mirror(OTHER_ID)), [B]);

        for id in ["", "..", "../../etc", &ID.to_uppercase()] {
            let result = prepare(&dirs.a, &dirs.docs, id, false);
            assert!(matches!(result, Err(MirrorSyncError::InvalidSyncId)));
        }
    }

    #[test]
    fn only_the_default_profile_seeds_from_the_legacy_mirror_and_only_once() {
        let dirs = Dirs::new();
        let legacy = dirs.docs.join(FILE_NAME);
        save(&legacy, &with_pins(&[B]));
        save_pins(&dirs.a, &[A]);
        assert_eq!(dirs.prepare(&dirs.a).unwrap().local, None);

        let plan = prepare(&dirs.a, &dirs.docs, ID, true).unwrap();
        fs::write(dirs.a.join(FILE_NAME), plan.local.as_ref().unwrap()).unwrap();
        assert!(commit(&dirs.a, &dirs.docs, ID, &plan).unwrap());
        assert_eq!(urls(&dirs.mirror(ID)), [A, B]);
        assert_eq!(urls(&legacy), [B], "the legacy file is left alone");

        fs::remove_file(dirs.mirror(ID)).unwrap();
        save_pins(&dirs.a, &[A]);
        let plan = prepare(&dirs.a, &dirs.docs, ID, true).unwrap();
        assert_eq!(plan.local, None);
    }

    #[test]
    fn windows_and_the_open_clock_stay_local() {
        let dirs = Dirs::new();
        let mut local = with_pins(&[START]);
        let today = Placement::Temporary {
            space_id: local.spaces[0].id,
        };
        local.open_secs = 100;
        add(&mut local, today, A, 90);
        save(&dirs.a.join(FILE_NAME), &local);
        dirs.sync(&dirs.a);
        let mirror = load(&dirs.mirror(ID));
        assert!(mirror.windows.is_empty());
        assert_eq!(mirror.open_secs, 0);
        assert!(mirror.items.iter().all(|item| item.last_viewed_secs == 0));

        // Another build's mirror may still carry all of it.
        let mut remote = local.clone();
        remote.open_secs = 9_000_000;
        remote.items[1].last_viewed_secs = 8_000_000;
        add(&mut remote, today, B, 5);
        save(&dirs.mirror(ID), &remote);
        dirs.sync(&dirs.a);
        let merged = load(&dirs.a.join(FILE_NAME));
        assert_eq!(merged.windows, local.windows);
        assert_eq!(merged.open_secs, 100);
        let viewed: Vec<_> = merged.items.iter().map(|i| i.last_viewed_secs).collect();
        // Zero is unrecorded: the next Auto Archive pass stamps it.
        assert_eq!(viewed, [0, 90, 0]);
    }

    #[test]
    fn an_unusable_mirror_is_an_error_and_is_left_alone() {
        let dirs = Dirs::new();
        assert!(matches!(
            dirs.prepare(&dirs.a),
            Err(MirrorSyncError::LocalMissing(_))
        ));
        save_pins(&dirs.a, &[A]);
        let mirror = dirs.mirror(ID);
        fs::create_dir_all(mirror.parent().unwrap()).unwrap();

        let placeholder = mirror.with_file_name(".workspace.json.icloud");
        fs::write(&placeholder, b"").unwrap();
        assert!(matches!(
            dirs.prepare(&dirs.a),
            Err(MirrorSyncError::RemoteNotDownloaded(_))
        ));
        fs::remove_file(&placeholder).unwrap();

        fs::write(&mirror, b"{\"version\":1,\"spaces\":[").unwrap();
        assert!(matches!(
            dirs.prepare(&dirs.a),
            Err(MirrorSyncError::Invalid { .. })
        ));

        let file = File::create(&mirror).unwrap();
        file.set_len(MAX_MIRROR_BYTES as u64 + 1).unwrap();
        assert!(matches!(
            dirs.prepare(&dirs.a),
            Err(MirrorSyncError::TooLarge { .. })
        ));
    }

    #[cfg(unix)]
    #[test]
    fn symlinks_are_refused_without_following() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[A]);
        let outside = dirs.root.join("outside");
        fs::create_dir_all(&outside).unwrap();
        fs::write(outside.join(MIRROR_FILE_NAME), b"not mine").unwrap();
        fs::create_dir_all(dirs.docs.join("profiles")).unwrap();
        std::os::unix::fs::symlink(&outside, dirs.docs.join("profiles").join(ID)).unwrap();
        let result = dirs.prepare(&dirs.a);
        assert!(matches!(result, Err(MirrorSyncError::Symlink(_))));
        let left = fs::read(outside.join(MIRROR_FILE_NAME)).unwrap();
        assert_eq!(left, b"not mine");
    }

    #[cfg(target_os = "macos")]
    #[test]
    fn the_default_dir_is_the_containers_documents_folder() {
        let dir = default_icloud_documents_dir().expect("HOME is set");
        assert!(dir.ends_with("Library/Mobile Documents/iCloud~dev~myarc~browser/Documents"));
    }
}
