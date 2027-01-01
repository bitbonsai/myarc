//! Opt-in mirror of a Profile's workspace in the sync folder, for desktop.
//!
//! The folder is iCloud Drive by default on macOS and any folder the user picks
//! on macOS and Linux ([`crate::sync_folder`]). Each Profile mirrors to its own
//! `profiles/<sync id>/workspace.json` there, so two Profiles never share a
//! file. [`crate::settings_sync`] keeps settings next to it. The mirror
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
//! The base, [`BASE_FILE_NAME`], holds the workspace as last synced, with this
//! device's IDs, and the hash of the mirror it matched. Every mirror lists the
//! hashes of the mirrors its content was merged from. That tells a deletion
//! from ignorance: when the list has the base's mirror, whatever the mirror
//! lacks was deleted there, and a 3-way merge deletes it here unless it was
//! edited. Otherwise its writer never saw that mirror, as when a sync client
//! kept one of two concurrent writes, and what it lacks is kept.
//!
//! The base lists its own ancestors too. A mirror that shares none of them comes
//! from a device this one never synced with, as when two devices pair. That
//! sync is a first one, base or not: Spaces with different names stay apart
//! even when they share an ID or a Pin.
//!
//! The mirror is untrusted input: symlinks are refused, reads are bounded, and
//! a file that fails to decode or merge is an actionable [`MirrorSyncError`]
//! before anything is written. A file iCloud has evicted is reported, never
//! treated as missing. Writes are staged, flushed and renamed into place.

use std::collections::{BTreeMap, BTreeSet};
use std::ffi::OsString;
use std::fmt;
use std::fs::{self, File};
use std::io::{self, Write};
use std::path::{Path, PathBuf};

use crate::json_codec::{self, CodecError, FILE_NAME, Value, object_get};
use crate::merge::{align, has_saved_items, merge_diverged, merge_snapshots, same_content};
use crate::{Item, Placement, Workspace, WorkspaceError, WorkspaceSnapshot, store, sync_folder};

/// The workspace as last synced, kept in the local Profile directory. Not the name used with the single shared mirror, whose base says
/// nothing about a per-Profile file.
pub const BASE_FILE_NAME: &str = "myarc-workspace-v1.icloud-profile-base.json";

/// Holds one directory per mirrored Profile.
pub(crate) const PROFILES_DIR: &str = "profiles";

/// A Profile's mirrored file, inside `profiles/<sync id>`.
pub const MIRROR_FILE_NAME: &str = "workspace.json";

/// Largest mirrored file accepted, matching iPadOS
/// `SyncConflictResolver.byteLimit`.
pub const MAX_MIRROR_BYTES: usize = 20 * 1024 * 1024;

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
    /// What the base file should hold.
    pub base: Vec<u8>,
}

/// Lists, in a mirror, the hashes of the mirrors its content came from.
const PARENTS_KEY: &str = "sync_parents";
/// Names, in the base, the hash of the mirror it matched.
const MIRROR_KEY: &str = "sync_mirror";
/// Most hashes a mirror lists. A device that falls further behind keeps what
/// others deleted in the meantime.
const MAX_PARENTS: usize = 64;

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
    /// A file is not a workspace or settings file this build can read.
    Invalid { path: PathBuf, reason: String },
    /// A newer build wrote the file, so this one must not replace it.
    Newer(PathBuf),
    /// Merging would keep more entries than fit.
    Full(&'static str),
    /// The sync folder is gone, as on a drive that is not mounted.
    FolderMissing(PathBuf),
    /// The sync folder's path is not absolute.
    FolderNotAbsolute(PathBuf),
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
                "{} is larger than {max} bytes; nothing on this device was changed; move the file aside to sync again",
                path.display()
            ),
            Self::Invalid { path, reason } => write!(
                f,
                "{} is not readable ({reason}); nothing on this device was changed; move the file aside to sync again",
                path.display()
            ),
            Self::InvalidSyncId => write!(
                f,
                "this Profile's sync ID is not valid; turn Folder Sync off and on again"
            ),
            Self::Newer(path) => write!(
                f,
                "a newer myArc wrote {}; update myArc on this device to sync again",
                path.display()
            ),
            Self::Full(what) => write!(
                f,
                "this device and the sync folder together have too many {what}; remove some here, then sync again"
            ),
            Self::FolderMissing(_) => f.write_str(
                "the sync folder is missing; reconnect its drive or choose another folder",
            ),
            Self::FolderNotAbsolute(path) => write!(
                f,
                "the sync folder {} is not a full path; choose the folder again",
                path.display()
            ),
            Self::Merge(reason) => write!(
                f,
                "cannot merge the synced workspace ({reason}); the local workspace was left untouched"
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

pub(crate) fn io_error(path: &Path, action: &str, error: io::Error) -> MirrorSyncError {
    MirrorSyncError::Io {
        path: path.to_path_buf(),
        message: format!("cannot {action}: {error}"),
    }
}

pub(crate) fn codec_error(path: &Path, error: CodecError) -> MirrorSyncError {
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
pub(crate) fn refuse_symlink(path: &Path) -> Result<(), MirrorSyncError> {
    json_codec::check_not_symlink(path)
        .map(|_| ())
        .map_err(|error| codec_error(path, error))
}

/// Reads a regular file of at most `max` bytes; `None` when missing.
pub(crate) fn read_untrusted(path: &Path, max: usize) -> Result<Option<Vec<u8>>, MirrorSyncError> {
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
/// sibling to disk. The temporary name is hidden so a sync client does not upload it.
pub(crate) fn write_atomically(path: &Path, bytes: &[u8]) -> Result<(), MirrorSyncError> {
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

/// Whether `id` is a lowercase UUID.
pub(crate) fn is_sync_id(id: &str) -> bool {
    id.len() == 36
        && id.bytes().enumerate().all(|(index, byte)| match index {
            8 | 13 | 18 | 23 => byte == b'-',
            _ => matches!(byte, b'0'..=b'9' | b'a'..=b'f'),
        })
}

/// `file` in the Profile's mirrored directory. The ID comes from an editable
/// preference and names a directory, so anything but a lowercase UUID is
/// refused.
pub(crate) fn profile_file(
    folder: &Path,
    sync_id: &str,
    file: &str,
) -> Result<PathBuf, MirrorSyncError> {
    if !is_sync_id(sync_id) {
        return Err(MirrorSyncError::InvalidSyncId);
    }
    let profiles = folder.join(PROFILES_DIR);
    let dir = profiles.join(sync_id);
    for dir in [folder, &profiles, &dir] {
        refuse_symlink(dir)?;
    }
    Ok(dir.join(file))
}

/// Creates the directory that holds the mirrored file at `path`.
pub(crate) fn create_mirror_dir(path: &Path) -> Result<(), MirrorSyncError> {
    let dir = store::parent_dir(path);
    fs::create_dir_all(dir).map_err(|error| {
        if error.kind() == io::ErrorKind::PermissionDenied && sync_folder::is_icloud(dir) {
            MirrorSyncError::ICloudUnavailable(dir.to_path_buf())
        } else {
            io_error(dir, "create", error)
        }
    })
}

/// Reads a mirrored file, or `None` when there is none in iCloud either.
pub(crate) fn read_mirror(path: &Path, max: usize) -> Result<Option<Vec<u8>>, MirrorSyncError> {
    let bytes = read_untrusted(path, max)?;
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
/// browser-open clock, the view times read from that clock, and Today tabs with
/// no page to open elsewhere, such as a New Tab. With another device's clock,
/// Today tabs here would expire early. A tab without a page lasts only where it
/// is open: the other device would drop it, this one add it again, and so on.
fn shared(snapshot: &WorkspaceSnapshot) -> WorkspaceSnapshot {
    let mut shared = snapshot.clone();
    shared.windows.clear();
    shared.next_window_id = 1;
    shared.open_secs = 0;
    for item in &mut shared.items {
        item.last_viewed_secs = 0;
    }
    let blank = |item: &Item| {
        matches!(item.placement, Placement::Temporary { .. }) && item.canonical_url.is_none()
    };
    let blanks: BTreeSet<_> = snapshot
        .items
        .iter()
        .filter(|i| blank(i))
        .map(|i| i.id)
        .collect();
    shared.items.retain(|item| !blanks.contains(&item.id));
    shared
        .splits
        .retain(|split| !blanks.contains(&split.left) && !blanks.contains(&split.right));
    shared
}

/// FNV-1a, which tells versions of one file apart. It guards nothing: whoever
/// can write a chosen hash into the folder can write the workspace too.
fn hash(bytes: &[u8]) -> String {
    let hash = bytes.iter().fold(0xcbf2_9ce4_8422_2325_u64, |hash, byte| {
        (hash ^ u64::from(*byte)).wrapping_mul(0x0100_0000_01b3)
    });
    format!("{hash:016x}")
}

/// Encodes a workspace with more fields, which readers ignore.
fn encode_with(snapshot: &WorkspaceSnapshot, fields: &[(&str, Value)]) -> Vec<u8> {
    let mut json = json_codec::encode_workspace_json(snapshot);
    json.pop();
    for (key, value) in fields {
        json.push_str(&format!(",\"{key}\":"));
        json_codec::push_value(&mut json, value);
    }
    json.push('}');
    json.into_bytes()
}

/// A top-level field of a file that already decoded as a workspace.
fn extra_field(bytes: &[u8], key: &str) -> Option<Value> {
    let root = json_codec::parse_value(std::str::from_utf8(bytes).ok()?).ok()?;
    object_get(root.as_object()?, key).cloned()
}

/// The last sync, with this device's IDs.
struct Base {
    snapshot: WorkspaceSnapshot,
    /// The hash of the mirror it matched.
    mirror: String,
    /// The hashes of the mirrors that one came from.
    ancestors: Vec<String>,
}

impl Base {
    /// Whether a mirror with this hash and these parents has a history in
    /// common with this device.
    fn related(&self, remote_hash: &str, parents: &[String]) -> bool {
        // Two new devices can write the same empty workspace by chance.
        let own = has_saved_items(&self.snapshot).then_some(&self.mirror);
        own.into_iter()
            .chain(&self.ancestors)
            .any(|hash| hash == remote_hash || parents.contains(hash))
    }
}

/// Reads the base. An unreadable one only loses the history, which makes the
/// sync a union.
fn read_base(path: &Path) -> Option<Base> {
    let bytes = read_untrusted(path, MAX_MIRROR_BYTES).ok().flatten()?;
    // Older builds synced tabs without a page.
    let snapshot = shared(&decode(path, &bytes).ok()?);
    let mirror = match extra_field(&bytes, MIRROR_KEY) {
        Some(value) => value.as_str()?.to_owned(),
        // Older builds kept a copy of the mirror itself.
        None => hash(&bytes),
    };
    Some(Base {
        snapshot,
        mirror,
        ancestors: parents_of(&bytes),
    })
}

/// Whether `mirror` was merged from `ancestor`, or is `ancestor`. Devices that
/// send each other mirrors directly have no shared file to settle on one, so
/// they drop a mirror theirs already contains: merged again, it would bring
/// back what was deleted since.
pub fn descends_from(mirror: &[u8], ancestor: &[u8]) -> bool {
    if mirror == ancestor {
        return true;
    }
    if mirror.len() > MAX_MIRROR_BYTES || ancestor.is_empty() {
        return false;
    }
    parents_of(mirror).contains(&hash(ancestor))
}

/// Hashes as a file lists them: each once, and the first [`MAX_PARENTS`].
fn hash_list(mut hashes: Vec<String>) -> Value {
    let mut seen = BTreeSet::new();
    hashes.retain(|hash| seen.insert(hash.clone()));
    hashes.truncate(MAX_PARENTS);
    Value::Array(hashes.into_iter().map(Value::String).collect())
}

/// The hashes a mirror or a base lists.
fn parents_of(mirror: &[u8]) -> Vec<String> {
    extra_field(mirror, PARENTS_KEY)
        .as_ref()
        .and_then(Value::as_array)
        .unwrap_or_default()
        .iter()
        .filter_map(Value::as_str)
        .take(MAX_PARENTS)
        .map(str::to_owned)
        .collect()
}

/// `mirror`'s workspace in a mirror that also descends from `other`, for when
/// a merge of the two found nothing in `other` to add. Without it, `other`
/// sent again later would pass for new. The same two arguments give the same
/// bytes on every device. `None` when `mirror` can't be read.
pub fn absorb(mirror: &[u8], other: &[u8]) -> Option<Vec<u8>> {
    let snapshot = decode(Path::new(MIRROR_FILE_NAME), mirror).ok()?;
    let (ours, theirs) = (parents_of(mirror), parents_of(other));
    let mut seen = BTreeSet::new();
    let mut parents: Vec<Value> = Vec::new();
    // Interleaved, so neither history is cut off first.
    let pairs = (0..ours.len().max(theirs.len()))
        .flat_map(|index| [ours.get(index).cloned(), theirs.get(index).cloned()]);
    for parent in [Some(hash(mirror)), Some(hash(other))]
        .into_iter()
        .chain(pairs)
        .flatten()
    {
        if parents.len() < MAX_PARENTS && seen.insert(parent.clone()) {
            parents.push(Value::String(parent));
        }
    }
    Some(encode_with(
        &shared(&snapshot),
        &[(PARENTS_KEY, Value::Array(parents))],
    ))
}

/// Merges the mirror's workspace into `local`. `parents` are the hashes the
/// mirror lists.
fn merge(
    base: Option<&Base>,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
    remote_hash: &str,
    parents: &[String],
) -> Result<WorkspaceSnapshot, WorkspaceError> {
    let related = |base: &&Base| {
        base.mirror == remote_hash
            || parents.contains(&base.mirror)
            || base.related(remote_hash, parents)
    };
    let Some(base) = base.filter(related) else {
        return Ok(merge_snapshots(None, local, remote)?.snapshot);
    };
    // The base has no view times, so none may read as an edit here.
    let mut plain = local.clone();
    for item in &mut plain.items {
        item.last_viewed_secs = 0;
    }
    let mut merged = if base.mirror == remote_hash {
        merge_snapshots(Some(&base.snapshot), &plain, &base.snapshot)?
    } else {
        let remote = align(&base.snapshot, remote)?;
        if parents.contains(&base.mirror) {
            merge_snapshots(Some(&base.snapshot), &plain, &remote)?
        } else {
            merge_diverged(&base.snapshot, &plain, &remote)?
        }
    }
    .snapshot;
    let viewed: BTreeMap<_, _> = local
        .items
        .iter()
        .map(|item| (item.id, item.last_viewed_secs))
        .collect();
    for item in &mut merged.items {
        item.last_viewed_secs = viewed.get(&item.id).copied().unwrap_or(0);
    }
    Ok(merged)
}

/// Phase 1: works out a sync of `local_dir`'s workspace file with the mirror of
/// `sync_id`, writing nothing. With `seed_legacy` (the default Profile), a first
/// sync that finds no mirror merges the single file older builds and iPadOS
/// keep in `folder`.
pub fn prepare(
    local_dir: &Path,
    folder: &Path,
    sync_id: &str,
    seed_legacy: bool,
) -> Result<SyncPlan, MirrorSyncError> {
    sync_folder::check(folder)?;
    let local_path = local_dir.join(FILE_NAME);
    let mut remote_path = profile_file(folder, sync_id, MIRROR_FILE_NAME)?;
    let local_bytes = read_untrusted(&local_path, json_codec::MAX_FILE_BYTES)?
        .ok_or_else(|| MirrorSyncError::LocalMissing(local_path.clone()))?;
    let local = decode(&local_path, &local_bytes)?;
    let base = read_base(&local_dir.join(BASE_FILE_NAME));

    let mut remote_bytes = read_mirror(&remote_path, MAX_MIRROR_BYTES)?;
    let observed = remote_bytes.clone().unwrap_or_default();
    if remote_bytes.is_none() && base.is_none() && seed_legacy {
        remote_path = folder.join(FILE_NAME);
        remote_bytes = read_mirror(&remote_path, MAX_MIRROR_BYTES)?;
    }

    let mut parents: Vec<String> = Vec::new();
    // What the base will list: the parents that prove a shared history.
    let mut ancestors: Vec<String> = Vec::new();
    let mut unchanged = false;
    let merged = match &remote_bytes {
        None => local.clone(),
        Some(bytes) => {
            let remote = shared(&decode(&remote_path, bytes)?);
            let remote_hash = hash(bytes);
            let listed = parents_of(bytes);
            let failed = |error: WorkspaceError| MirrorSyncError::Merge(error.to_string());
            let merged =
                merge(base.as_ref(), &local, &remote, &remote_hash, &listed).map_err(failed)?;
            unchanged = !observed.is_empty()
                && match &base {
                    // A tab without a page still takes an ID here.
                    Some(base) if base.mirror == remote_hash => {
                        let counters = |snapshot: &WorkspaceSnapshot| WorkspaceSnapshot {
                            next_item_id: 0,
                            ..snapshot.clone()
                        };
                        json_codec::encode_workspace_json(&counters(&shared(&merged)))
                            == json_codec::encode_workspace_json(&counters(&base.snapshot))
                    }
                    // Another device's IDs are no reason to write.
                    _ => {
                        let ours = shared(&merged);
                        same_content(&ours, &align(&ours, &remote).map_err(failed)?)
                    }
                };
            if has_saved_items(&remote) {
                ancestors.push(remote_hash.clone());
            }
            ancestors.extend(listed.iter().cloned());
            parents.push(remote_hash);
            parents.extend(base.iter().map(|base| base.mirror.clone()));
            parents.extend(listed);
            merged
        }
    };
    if remote_bytes.is_none() {
        parents.extend(base.iter().map(|base| base.mirror.clone()));
    }
    if let Some(base) = &base {
        if has_saved_items(&base.snapshot) {
            ancestors.push(base.mirror.clone());
        }
        ancestors.extend(base.ancestors.iter().cloned());
    }

    let mirror = if unchanged {
        observed.clone()
    } else {
        encode_with(&shared(&merged), &[(PARENTS_KEY, hash_list(parents))])
    };
    let base = encode_with(
        &shared(&merged),
        &[
            (MIRROR_KEY, Value::String(hash(&mirror))),
            (PARENTS_KEY, hash_list(ancestors)),
        ],
    );
    let merged_bytes = json_codec::encode_workspace_json(&merged).into_bytes();
    if [&merged_bytes, &mirror, &base]
        .iter()
        .any(|bytes| bytes.len() > json_codec::MAX_FILE_BYTES)
    {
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
    let changed = remote_bytes.is_some() && merged != loaded;
    Ok(SyncPlan {
        local: changed.then_some(merged_bytes),
        mirror,
        observed,
        base,
    })
}

/// Phase 2: writes the mirror, then the base. Call it only once
/// [`SyncPlan::local`] is saved, so a crash in between leaves the old base and
/// the next sync a union. Returns `false`, with nothing written, when the
/// mirror changed since [`prepare`]; sync again then.
pub fn commit(
    local_dir: &Path,
    folder: &Path,
    sync_id: &str,
    plan: &SyncPlan,
) -> Result<bool, MirrorSyncError> {
    sync_folder::check(folder)?;
    let path = profile_file(folder, sync_id, MIRROR_FILE_NAME)?;
    if read_mirror(&path, MAX_MIRROR_BYTES)?.unwrap_or_default() != plan.observed {
        return Ok(false);
    }
    if plan.mirror != plan.observed {
        create_mirror_dir(&path)?;
        write_atomically(&path, &plan.mirror)?;
    }
    let base_path = local_dir.join(BASE_FILE_NAME);
    let base = read_untrusted(&base_path, MAX_MIRROR_BYTES).ok().flatten();
    if base.as_ref() != Some(&plan.base) {
        write_atomically(&base_path, &plan.base)?;
    }
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Item, Placement, SpaceIcon, SpaceTheme, UnreadBadgeMode};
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
    const C: &str = "https://c.test/";

    #[test]
    fn a_first_sync_pushes_and_then_settles() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[START]);
        assert_eq!(dirs.sync(&dirs.a).local, None);
        let mirror = fs::read(dirs.mirror(ID)).unwrap();
        let base = fs::read(dirs.a.join(BASE_FILE_NAME)).unwrap();
        let matched = extra_field(&base, MIRROR_KEY);
        assert_eq!(matched, Some(Value::String(hash(&mirror))));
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

    /// A device under Direct Sync: a mirror folder of its own, which remote
    /// mirrors are put into. Mirrors `WorkspaceService::PrepareFolderSync`.
    struct Peer {
        local: PathBuf,
        folder: PathBuf,
    }

    impl Peer {
        fn new(dirs: &Dirs, name: &str, urls: &[&str]) -> Self {
            let local = dirs.root.join(name);
            let folder = local.join("mirror");
            fs::create_dir_all(&folder).unwrap();
            save_pins(&local, urls);
            Self { local, folder }
        }

        fn file(&self) -> PathBuf {
            self.folder.join("profiles").join(ID).join("workspace.json")
        }

        /// Returns the mirror to push, if any.
        fn sync(&self, remote: Option<&[u8]>) -> Option<Vec<u8>> {
            let before = fs::read(self.file()).unwrap_or_default();
            let prepare = || prepare(&self.local, &self.folder, ID, false).unwrap();
            let mut plan = None;
            if let Some(remote) = remote.filter(|remote| !descends_from(&before, remote)) {
                fs::create_dir_all(self.file().parent().unwrap()).unwrap();
                fs::write(self.file(), remote).unwrap();
                let merged = prepare();
                if merged.mirror == remote && !before.is_empty() && !descends_from(remote, &before)
                {
                    let both = if merged.local.is_none() && before.as_slice() < remote {
                        absorb(&before, remote)
                    } else {
                        absorb(remote, &before)
                    };
                    fs::write(self.file(), both.unwrap()).unwrap();
                } else {
                    plan = Some(merged);
                }
            }
            let plan = plan.unwrap_or_else(prepare);
            if let Some(bytes) = &plan.local {
                fs::write(self.local.join(FILE_NAME), bytes).unwrap();
            }
            assert!(commit(&self.local, &self.folder, ID, &plan).unwrap());
            (plan.mirror != before && Some(plan.mirror.as_slice()) != remote).then_some(plan.mirror)
        }

        fn urls(&self) -> Vec<String> {
            urls(&self.local.join(FILE_NAME))
        }
    }

    /// Delivers what each peer pushes until neither pushes. `sent` keeps the
    /// last document of each, as iroh does per author.
    fn exchange(a: &Peer, b: &Peer, sent: &mut [Vec<u8>; 2]) {
        let mut pushed = [a.sync(None), b.sync(None)];
        for _ in 0..8 {
            for (last, new) in sent.iter_mut().zip(&pushed) {
                if let Some(new) = new {
                    last.clone_from(new);
                }
            }
            if pushed == [None, None] {
                assert_eq!(fs::read(a.file()).unwrap(), fs::read(b.file()).unwrap());
                return;
            }
            let [to_b, to_a] = pushed;
            pushed = [
                to_a.and_then(|bytes| a.sync(Some(&bytes))),
                to_b.and_then(|bytes| b.sync(Some(&bytes))),
            ];
        }
        panic!("peers keep pushing");
    }

    fn remove(peer: &Peer, url: &str) {
        let mut edited = load(&peer.local.join(FILE_NAME));
        edited
            .items
            .retain(|item| item.canonical_url.as_deref() != Some(url));
        save(&peer.local.join(FILE_NAME), &edited);
    }

    #[test]
    fn peers_that_push_at_once_settle_on_one_mirror() {
        // The last two: one side has all that the other has, or just the same.
        for (left, right) in [
            (vec![START, A], vec![B, START]),
            (vec![START], vec![B, A, START]),
            (vec![B, A, START], vec![START, A, B]),
        ] {
            let dirs = Dirs::new();
            let a = Peer::new(&dirs, "peer-a", &left);
            let b = Peer::new(&dirs, "peer-b", &right);
            let mut sent = [Vec::new(), Vec::new()];
            exchange(&a, &b, &mut sent);
            assert_eq!(a.urls(), [A, B, START]);
            assert_eq!(b.urls(), [A, B, START]);

            // With one mirror settled, a deletion on either side goes through,
            // also when a restart delivers the other's last document again.
            for (peer, gone, left) in [(&a, B, vec![A, START]), (&b, A, vec![START])] {
                remove(peer, gone);
                if let Some(new) = peer.sync(None) {
                    let index = usize::from(std::ptr::eq(peer, &b));
                    assert_eq!(peer.sync(Some(&sent[1 - index])), None);
                    let other = if index == 0 { &b } else { &a };
                    assert_eq!(other.sync(Some(&new)), None);
                    sent[index] = new;
                }
                exchange(&a, &b, &mut sent);
                assert_eq!(a.urls(), left);
                assert_eq!(b.urls(), left);
            }
        }
    }

    /// Names the only Space and gives it an icon and a theme.
    fn style(peer: &Peer, name: &str, icon: Option<&str>, color: Option<u32>) {
        let mut edited = load(&peer.local.join(FILE_NAME));
        edited.spaces[0].name = name.to_string();
        edited.spaces[0].icon = icon.map(|icon| SpaceIcon::Named(icon.to_string()));
        edited.spaces[0].theme = color.map(|color| SpaceTheme { color, opacity: 80 });
        save(&peer.local.join(FILE_NAME), &edited);
    }

    /// A Space's name, icon, theme color and Pins.
    type Look = (String, Option<SpaceIcon>, Option<u32>, Vec<String>);

    /// What each Space looks like, by name.
    fn looks(peer: &Peer) -> Vec<Look> {
        let workspace = load(&peer.local.join(FILE_NAME));
        let mut looks: Vec<_> = workspace
            .spaces
            .iter()
            .map(|space| {
                let mut pins: Vec<String> = workspace
                    .items
                    .iter()
                    .filter(|item| item.placement == Placement::Pin { space_id: space.id })
                    .filter_map(|item| item.canonical_url.clone())
                    .collect();
                pins.sort();
                let color = space.theme.map(|theme| theme.color);
                (space.name.clone(), space.icon.clone(), color, pins)
            })
            .collect();
        looks.sort_by(|a, b| a.0.cmp(&b.0));
        looks
    }

    #[test]
    fn unrelated_spaces_that_share_a_pin_both_survive_pairing() {
        let dirs = Dirs::new();
        let mac = Peer::new(&dirs, "peer-a", &[START, A]);
        let linux = Peer::new(&dirs, "peer-b", &[B, START]);
        style(&mac, "Personal", Some("dog"), None);
        style(&linux, "Bit", Some("code"), Some(0xff69b4));
        // `exchange` syncs each device on its own first, so both have a base.
        let mut sent = [Vec::new(), Vec::new()];
        exchange(&mac, &linux, &mut sent);
        let named = |icon: &str| Some(SpaceIcon::Named(icon.to_string()));
        let pins = |urls: [&str; 2]| urls.map(str::to_owned).to_vec();
        let both = [
            (
                "Bit".to_owned(),
                named("code"),
                Some(0xff69b4),
                pins([B, START]),
            ),
            ("Personal".to_owned(), named("dog"), None, pins([A, START])),
        ];
        assert_eq!(looks(&mac), both);
        assert_eq!(looks(&linux), both);
    }

    #[test]
    fn an_untouched_default_space_gives_way_when_pairing() {
        let dirs = Dirs::new();
        let mac = Peer::new(&dirs, "peer-a", &[START, A]);
        let linux = Peer::new(&dirs, "peer-b", &[]);
        style(&mac, "Personal", Some("dog"), None);
        exchange(&mac, &linux, &mut [Vec::new(), Vec::new()]);
        let dog = Some(SpaceIcon::Named("dog".to_owned()));
        let personal = (
            "Personal".to_owned(),
            dog,
            None,
            vec![A.to_owned(), START.to_owned()],
        );
        assert_eq!(looks(&mac), std::slice::from_ref(&personal));
        assert_eq!(looks(&linux), [personal]);
    }

    /// A tab on a blank page has a row only where it is open: the browser adds one
    /// for a live tab without, and drops one without a live tab.
    #[test]
    fn blank_tabs_stay_on_their_device() {
        let dirs = Dirs::new();
        let mac = Peer::new(&dirs, "peer-a", &[START, A]);
        let linux = Peer::new(&dirs, "peer-b", &[START, A]);
        exchange(&mac, &linux, &mut [Vec::new(), Vec::new()]);
        let blanks = |peer: &Peer| {
            let items = load(&peer.local.join(FILE_NAME)).items;
            items.iter().filter(|i| i.canonical_url.is_none()).count()
        };
        let bind = |peer: &Peer, open: usize| {
            let path = peer.local.join(FILE_NAME);
            let mut workspace = Workspace::from_snapshot(load(&path)).unwrap();
            if open == 0 {
                workspace.reconcile_live_items(&[]).unwrap();
            }
            for _ in blanks(peer)..open {
                let space = workspace.snapshot().spaces[0].id;
                workspace.add_temporary_item(space).unwrap();
            }
            save(&path, &workspace.snapshot());
        };
        bind(&mac, 2);
        let mut sent = mac.sync(None);
        for _ in 0..6 {
            let Some(bytes) = sent else { break };
            linux.sync(Some(&bytes));
            bind(&linux, 0);
            sent = linux.sync(None);
            if let Some(bytes) = &sent {
                mac.sync(Some(bytes));
                bind(&mac, 2);
                sent = mac.sync(None);
            }
        }
        assert_eq!(sent, None, "blank tabs bounce");
        assert_eq!((blanks(&mac), blanks(&linux)), (2, 0));
        // An edit still goes through, and leaves them alone.
        remove(&mac, A);
        let sent = mac.sync(None).expect("the edit is pushed");
        assert_eq!(linux.sync(Some(&sent)), None);
        assert_eq!(linux.urls(), [START]);
        assert_eq!((blanks(&mac), blanks(&linux)), (2, 0));
    }

    #[test]
    fn devices_that_started_out_alike_are_still_unrelated() {
        let dirs = Dirs::new();
        let mac = Peer::new(&dirs, "peer-a", &[]);
        let linux = Peer::new(&dirs, "peer-b", &[]);
        // Both synced the same empty workspace before their users set it up.
        assert_eq!(mac.sync(None), linux.sync(None));
        for (peer, name, urls) in [(&mac, "Personal", [START, A]), (&linux, "Bit", [START, B])] {
            save_pins(&peer.local, &urls);
            style(peer, name, None, None);
        }
        exchange(&mac, &linux, &mut [Vec::new(), Vec::new()]);
        for peer in [&mac, &linux] {
            let names: Vec<_> = looks(peer).into_iter().map(|look| look.0).collect();
            assert_eq!(names, ["Bit", "Personal"]);
        }
    }

    #[test]
    fn paired_spaces_with_one_name_settle_and_later_renames_go_through() {
        let dirs = Dirs::new();
        let mac = Peer::new(&dirs, "peer-a", &[START, A]);
        let linux = Peer::new(&dirs, "peer-b", &[B, START]);
        style(&mac, "Bit", Some("dog"), None);
        style(&linux, "bit", Some("code"), Some(0xff69b4));
        let mut sent = [Vec::new(), Vec::new()];
        exchange(&mac, &linux, &mut sent);
        assert_eq!(looks(&mac), looks(&linux));
        assert_eq!(looks(&mac).len(), 1);
        assert_eq!(looks(&mac)[0].2, Some(0xff69b4), "the only theme was lost");

        style(&mac, "Home", Some("dog"), Some(0x112233));
        exchange(&mac, &linux, &mut sent);
        assert_eq!(looks(&mac), looks(&linux));
        assert_eq!(looks(&mac).len(), 1);
        assert_eq!(looks(&mac)[0].0, "Home");
    }

    #[test]
    fn a_mirror_sent_late_does_not_bring_back_a_deletion() {
        let dirs = Dirs::new();
        let a = Peer::new(&dirs, "peer-a", &[START, A]);
        let old = a.sync(None).unwrap();
        save_pins(&a.local, &[START]);
        let new = a.sync(None).unwrap();
        assert!(descends_from(&new, &old) && !descends_from(&old, &new));
        assert_eq!(a.sync(Some(&old)), None);
        assert_eq!(a.urls(), [START]);
        assert!(!descends_from(b"not json", &old) && !descends_from(&new, b""));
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

    /// Two devices that both start with content of their own, so their IDs for
    /// the same Pin differ.
    fn two_settled_devices() -> Dirs {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[START, A, C]);
        save_pins(&dirs.b, &[C, START]);
        dirs.sync(&dirs.a);
        dirs.sync(&dirs.b);
        dirs.sync(&dirs.a);
        assert_eq!(urls(&dirs.b.join(FILE_NAME)), [A, C, START]);
        dirs
    }

    fn settle(dirs: &Dirs) {
        for dir in [&dirs.b, &dirs.a, &dirs.b, &dirs.a] {
            dirs.sync(dir);
        }
        for dir in [&dirs.a, &dirs.b] {
            let plan = dirs.sync(dir);
            assert_eq!(plan.local, None);
            assert_eq!(plan.mirror, plan.observed, "devices keep rewriting");
        }
    }

    #[test]
    fn a_rename_and_a_deletion_reach_the_other_device() {
        let dirs = two_settled_devices();
        for (from, to, space, gone) in
            [(&dirs.a, &dirs.b, "Work", A), (&dirs.b, &dirs.a, "Play", C)]
        {
            let mut edited = load(&from.join(FILE_NAME));
            edited.spaces[0].name = String::from(space);
            edited
                .items
                .retain(|item| item.canonical_url.as_deref() != Some(gone));
            edited.items[0].name = format!("Pin in {space}");
            save(&from.join(FILE_NAME), &edited);
            dirs.sync(from);
            dirs.sync(to);
            settle(&dirs);
            for dir in [from, to] {
                let workspace = load(&dir.join(FILE_NAME));
                let names: Vec<_> = workspace.spaces.iter().map(|s| s.name.as_str()).collect();
                assert_eq!(names, [space]);
                assert!(!urls(&dir.join(FILE_NAME)).contains(&gone.to_string()));
                let renamed = format!("Pin in {space}");
                assert_eq!(
                    workspace.items.iter().filter(|i| i.name == renamed).count(),
                    1
                );
            }
        }
        assert_eq!(urls(&dirs.a.join(FILE_NAME)), [START]);
    }

    #[test]
    fn a_viewed_tab_closed_elsewhere_closes_here() {
        let dirs = two_settled_devices();
        let mut viewed = load(&dirs.b.join(FILE_NAME));
        for item in &mut viewed.items {
            item.last_viewed_secs = 50;
        }
        viewed.open_secs = 60;
        save(&dirs.b.join(FILE_NAME), &viewed);
        save_pins(&dirs.a, &[START]);
        dirs.sync(&dirs.a);
        dirs.sync(&dirs.b);
        let left = load(&dirs.b.join(FILE_NAME)).items;
        assert_eq!(left.len(), 1);
        assert_eq!(left[0].last_viewed_secs, 50);
    }

    #[test]
    fn an_edit_here_survives_a_deletion_elsewhere() {
        let dirs = two_settled_devices();
        let mut edited = load(&dirs.b.join(FILE_NAME));
        for item in &mut edited.items {
            item.name = String::from("Mine");
        }
        save(&dirs.b.join(FILE_NAME), &edited);
        save_pins(&dirs.a, &[START]);
        dirs.sync(&dirs.a);
        settle(&dirs);
        assert_eq!(urls(&dirs.a.join(FILE_NAME)), [A, C, START]);
    }

    #[test]
    fn a_write_that_never_saw_ours_deletes_nothing() {
        let dirs = two_settled_devices();
        let stale = fs::read(dirs.mirror(ID)).unwrap();
        save_pins(&dirs.a, &[START, A, C, B]);
        dirs.sync(&dirs.a);
        // The sync client drops this device's write and keeps the other's,
        // which was made from the older mirror.
        fs::write(dirs.mirror(ID), &stale).unwrap();
        let mut renamed = load(&dirs.b.join(FILE_NAME));
        renamed.spaces[0].name = String::from("Work");
        save(&dirs.b.join(FILE_NAME), &renamed);
        dirs.sync(&dirs.b);
        settle(&dirs);
        for dir in [&dirs.a, &dirs.b] {
            assert_eq!(urls(&dir.join(FILE_NAME)), [A, B, C, START]);
            let spaces = load(&dir.join(FILE_NAME)).spaces;
            assert_eq!(spaces.len(), 1);
            assert_eq!(spaces[0].name, "Work");
        }
    }

    #[test]
    fn three_devices_editing_at_random_stop_writing() {
        for seed in 1..=8_u64 {
            let dirs = Dirs::new();
            let c = dirs.root.join("c");
            fs::create_dir_all(&c).unwrap();
            let devices = [&dirs.a, &dirs.b, &c];
            save_pins(&dirs.a, &[START, A]);
            save_pins(&dirs.b, &[B, START]);
            save_pins(&c, &[C]);
            let mut state = seed;
            let mut random = |max: u64| {
                state = state
                    .wrapping_mul(6_364_136_223_846_793_005)
                    .wrapping_add(1);
                (state >> 33) % max
            };
            for step in 0..25 {
                let device = devices[random(3) as usize];
                let path = device.join(FILE_NAME);
                let mut edited = load(&path);
                let pick = random(edited.items.len().max(1) as u64) as usize;
                match random(5) {
                    0 if !edited.items.is_empty() => {
                        edited.items.remove(pick);
                    }
                    1 if !edited.items.is_empty() => {
                        edited.items[pick].name = format!("name {step}");
                    }
                    2 => edited.spaces[0].name = format!("Space {step}"),
                    3 => {
                        let space_id = edited.spaces[0].id;
                        let url = format!("https://new-{step}.test/");
                        add(&mut edited, Placement::Pin { space_id }, &url, 0);
                    }
                    4 if !edited.items.is_empty() => {
                        let last = edited.items.len() - 1;
                        edited.items.swap(pick, last);
                    }
                    _ => {}
                }
                save(&path, &edited);
                dirs.sync(devices[random(3) as usize]);
            }
            for _ in 0..4 {
                devices.iter().for_each(|device| {
                    dirs.sync(device);
                });
            }
            let mirrored = urls(&dirs.mirror(ID));
            for device in devices {
                let plan = dirs.sync(device);
                assert_eq!(plan.mirror, plan.observed, "seed {seed} keeps rewriting");
                assert_eq!(urls(&device.join(FILE_NAME)), mirrored, "seed {seed}");
                let ours = shared(&load(&device.join(FILE_NAME)));
                let mirror = align(&ours, &load(&dirs.mirror(ID))).unwrap();
                assert!(same_content(&ours, &mirror), "seed {seed}");
            }
        }
    }

    /// The Pins' URLs as shown.
    fn shown(path: &Path) -> Vec<String> {
        let items = load(path).items;
        items.into_iter().filter_map(|i| i.canonical_url).collect()
    }

    fn reorder(path: &Path, urls: &[&str]) {
        let mut edited = load(path);
        let place = |item: &Item| {
            let url = item.canonical_url.as_deref();
            urls.iter().position(|other| Some(*other) == url)
        };
        edited.items.sort_by_key(place);
        save(path, &edited);
    }

    #[test]
    fn a_reorder_reaches_the_other_device_and_stays() {
        let dirs = two_settled_devices();
        for (from, to, order) in [
            (&dirs.a, &dirs.b, [A, START, C]),
            (&dirs.b, &dirs.a, [C, A, START]),
        ] {
            reorder(&from.join(FILE_NAME), &order);
            let plan = dirs.sync(from);
            assert_ne!(plan.mirror, plan.observed, "the reorder is not pushed");
            let plan = dirs.sync(to);
            assert_eq!(plan.mirror, plan.observed, "the reorder bounces");
            settle(&dirs);
            for dir in [from, to] {
                assert_eq!(shown(&dir.join(FILE_NAME)), order);
            }
        }
        // Both reorder before either syncs.
        reorder(&dirs.a.join(FILE_NAME), &[START, C, A]);
        reorder(&dirs.b.join(FILE_NAME), &[A, C, START]);
        settle(&dirs);
        assert_eq!(
            shown(&dirs.a.join(FILE_NAME)),
            shown(&dirs.b.join(FILE_NAME))
        );
    }

    #[test]
    fn peers_that_reorder_at_once_settle_on_one_order() {
        let dirs = Dirs::new();
        let a = Peer::new(&dirs, "peer-a", &[START, A, C]);
        let b = Peer::new(&dirs, "peer-b", &[C, B, START]);
        let mut sent = [Vec::new(), Vec::new()];
        exchange(&a, &b, &mut sent);
        let files = [a.local.join(FILE_NAME), b.local.join(FILE_NAME)];
        assert_eq!(shown(&files[0]), shown(&files[1]));
        for (left, right) in [
            ([A, B, C, START], [START, C, B, A]),
            ([C, START, A, B], [B, A, START, C]),
        ] {
            reorder(&files[0], &left);
            reorder(&files[1], &right);
            exchange(&a, &b, &mut sent);
            assert_eq!(shown(&files[0]), shown(&files[1]));
        }
        // One at a time, the reorder is what both end up with.
        reorder(&files[0], &[B, START, C, A]);
        exchange(&a, &b, &mut sent);
        assert_eq!(shown(&files[1]), [B, START, C, A]);
        assert_eq!(shown(&files[0]), [B, START, C, A]);
    }

    #[test]
    fn peers_editing_at_random_settle_on_one_order() {
        for seed in 1..=4_u64 {
            let dirs = Dirs::new();
            let a = Peer::new(&dirs, "peer-a", &[START, A, C]);
            let b = Peer::new(&dirs, "peer-b", &[C, B, START]);
            let mut sent = [Vec::new(), Vec::new()];
            let mut state = seed;
            let mut random = |max: usize| {
                state = state
                    .wrapping_mul(6_364_136_223_846_793_005)
                    .wrapping_add(1);
                (state >> 33) as usize % max
            };
            for step in 0..12 {
                for (peer, name) in [(&a, "a"), (&b, "b")] {
                    let path = peer.local.join(FILE_NAME);
                    let mut edited = load(&path);
                    let space_id = edited.spaces[0].id;
                    for _ in 0..random(3) {
                        let (from, to) = (random(edited.items.len()), random(edited.items.len()));
                        let mut item = edited.items.remove(from);
                        if random(3) == 0 {
                            item.placement = Placement::Favorite {
                                profile_id: edited.profile_id,
                            };
                        }
                        edited.items.insert(to, item);
                    }
                    if random(3) == 0 {
                        let url = format!("https://{name}-{step}.test/");
                        add(&mut edited, Placement::Pin { space_id }, &url, 0);
                        let last = edited.items.len() - 1;
                        edited.items.swap(random(last), last);
                    }
                    save(&path, &edited);
                }
                exchange(&a, &b, &mut sent);
                let [left, right] = [&a, &b].map(|peer| {
                    let mut items = load(&peer.local.join(FILE_NAME)).items;
                    items.sort_by_key(|item| matches!(item.placement, Placement::Pin { .. }));
                    let seen = items.into_iter().map(|i| (i.placement, i.canonical_url));
                    seen.collect::<Vec<_>>()
                });
                assert_eq!(left, right, "seed {seed} step {step}");
            }
        }
    }

    #[test]
    fn a_base_from_an_older_build_still_counts() {
        let dirs = Dirs::new();
        save_pins(&dirs.a, &[START, A]);
        // It was a copy of the mirror, which listed no parents.
        let old = json_codec::encode_workspace_json(&shared(&with_pins(&[START, A])));
        fs::create_dir_all(dirs.mirror(ID).parent().unwrap()).unwrap();
        fs::write(dirs.mirror(ID), &old).unwrap();
        fs::write(dirs.a.join(BASE_FILE_NAME), &old).unwrap();
        let mut edited = load(&dirs.a.join(FILE_NAME));
        edited.items.truncate(1);
        save(&dirs.a.join(FILE_NAME), &edited);
        assert_eq!(dirs.sync(&dirs.a).local, None);
        assert_eq!(urls(&dirs.mirror(ID)), [START]);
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
}
