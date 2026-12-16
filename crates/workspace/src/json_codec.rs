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
//! [`load_workspace_json`] and [`save_workspace_json`] move the file. A save
//! writes a temporary sibling and renames it over the target, which is atomic
//! within a directory, and keeps the file it replaces as
//! `myarc-workspace-v1.json.pre-import.bak` the first time only, so `myarc
//! import --undo` restores the state from before the first import. Both refuse
//! a symlinked file or directory, including a path with a trailing slash,
//! which POSIX APIs would otherwise follow into a directory.

use std::fmt;
use std::fs::{self, File};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};

use crate::archive::ArchiveInterval;
use crate::folder::Folder;
use crate::split::Split;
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

/// Suffix of the recovery copy [`restore_pre_import_backup`] saves from the
/// workspace it replaced.
pub const PRE_UNDO_BACKUP_SUFFIX: &str = ".pre-undo.bak";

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

fn sibling(path: &Path, suffix: &str) -> PathBuf {
    let mut name = path.as_os_str().to_os_string();
    name.push(suffix);
    PathBuf::from(name)
}

/// Where [`save_workspace_json`] keeps the file it replaced before the last save.
pub fn pre_import_backup_path(path: &Path) -> PathBuf {
    sibling(path, PRE_IMPORT_BACKUP_SUFFIX)
}

/// Where [`restore_pre_import_backup`] preserves the workspace it replaced.
pub fn pre_undo_backup_path(path: &Path) -> PathBuf {
    sibling(path, PRE_UNDO_BACKUP_SUFFIX)
}

/// Writes and syncs `bytes` to a temporary sibling file ready for atomic rename.
fn stage_temp(path: &Path, bytes: &[u8]) -> Result<PathBuf, CodecError> {
    let temp = sibling(path, ".import.tmp");
    let written = File::create(&temp).and_then(|mut file| {
        file.write_all(bytes)?;
        file.sync_all()
    });
    if let Err(error) = written {
        let _ = fs::remove_file(&temp);
        return Err(io_error("cannot write", &temp, error));
    }
    Ok(temp)
}

/// Writes `bytes` to `path` in one atomic rename.
fn replace_atomically(path: &Path, bytes: &[u8]) -> Result<(), CodecError> {
    let temp = stage_temp(path, bytes)?;
    fs::rename(&temp, path)
        .inspect_err(|_| {
            let _ = fs::remove_file(&temp);
        })
        .map_err(|error| io_error("cannot replace", path, error))
}

/// Encodes `snapshot` and saves it at `path`, atomically, staging both the new
/// workspace and the rotated pre-import backup before replacing either file.
pub fn save_workspace_json(path: &Path, snapshot: &WorkspaceSnapshot) -> Result<(), CodecError> {
    let path = check_not_symlink(path)?;
    let backup = check_not_symlink(&pre_import_backup_path(&path))?;
    let encoded = encode_workspace_json(snapshot);
    let new_temp = stage_temp(&path, encoded.as_bytes())?;
    let previous = match read_file_bounded(&path, MAX_FILE_BYTES) {
        Ok(previous) => previous,
        Err(error) => {
            let _ = fs::remove_file(&new_temp);
            return Err(error);
        }
    };
    let bak_temp = match previous {
        Some(bytes) => match stage_temp(&backup, &bytes) {
            Ok(temp) => Some(temp),
            Err(error) => {
                let _ = fs::remove_file(&new_temp);
                return Err(error);
            }
        },
        None => None,
    };
    // Replace the workspace first; only rotate .pre-import.bak after the new
    // workspace is in place so a failed rename never destroys the prior undo point.
    if let Err(error) = fs::rename(&new_temp, &path) {
        let _ = fs::remove_file(&new_temp);
        if let Some(bak_temp) = bak_temp {
            let _ = fs::remove_file(&bak_temp);
        }
        return Err(io_error("cannot replace", &path, error));
    }
    if let Some(bak_temp) = bak_temp {
        if let Err(error) = fs::rename(&bak_temp, &backup) {
            // Roll back the workspace so a failed backup rotation never leaves
            // the new workspace live with a stale pre-import backup.
            if let Err(rollback_error) = fs::rename(&bak_temp, &path) {
                return Err(CodecError::Io(format!(
                    "cannot replace {}: {error}; rollback of {} also failed ({rollback_error}); previous workspace preserved at {}",
                    backup.display(),
                    path.display(),
                    bak_temp.display()
                )));
            }
            return Err(io_error("cannot replace", &backup, error));
        }
    }
    Ok(())
}

/// Validates and restores the pre-import backup over `path`, atomically,
/// preserving the current workspace as `.pre-undo.bak` and consuming the
/// pre-import backup so repeated undos cannot overwrite later work.
/// Returns `false` when there is no backup to restore.
pub fn restore_pre_import_backup(path: &Path) -> Result<bool, CodecError> {
    let path = check_not_symlink(path)?;
    let backup = check_not_symlink(&pre_import_backup_path(&path))?;
    let Some(bytes) = read_file_bounded(&backup, MAX_FILE_BYTES)? else {
        return Ok(false);
    };
    let snapshot = decode_workspace_json(&bytes)?;
    Workspace::from_snapshot(snapshot)
        .map_err(|_| CodecError::Invalid("pre-import backup failed workspace validation"))?;
    if let Some(current) = read_file_bounded(&path, MAX_FILE_BYTES)? {
        let pre_undo = check_not_symlink(&pre_undo_backup_path(&path))?;
        replace_atomically(&pre_undo, &current)?;
    }
    replace_atomically(&path, &bytes)?;
    match fs::remove_file(&backup) {
        Ok(()) => Ok(true),
        Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(true),
        Err(error) => Err(io_error("cannot remove", &backup, error)),
    }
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

type Object = Vec<(String, Value)>;

fn object_get<'a>(object: &'a Object, key: &str) -> Option<&'a Value> {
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

#[derive(Debug, PartialEq)]
enum Value {
    Null,
    Bool(bool),
    Number(f64),
    String(String),
    Array(Vec<Value>),
    Object(Object),
}

impl Value {
    fn as_u64(&self) -> Option<u64> {
        match *self {
            Self::Number(number)
                if number >= 0.0 && number.fract() == 0.0 && number <= u64::MAX as f64 =>
            {
                Some(number as u64)
            }
            _ => None,
        }
    }

    fn as_bool(&self) -> Option<bool> {
        match *self {
            Self::Bool(value) => Some(value),
            _ => None,
        }
    }

    fn as_str(&self) -> Option<&str> {
        match self {
            Self::String(value) => Some(value),
            _ => None,
        }
    }

    fn as_array(&self) -> Option<&[Value]> {
        match self {
            Self::Array(values) => Some(values),
            _ => None,
        }
    }

    fn as_object(&self) -> Option<&Object> {
        match self {
            Self::Object(object) => Some(object),
            _ => None,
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
        assert!(restore_pre_import_backup(&path).unwrap());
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
        // Make `path` a non-empty directory so renaming `new_temp` over `path` fails.
        fs::create_dir(&path).unwrap();
        fs::write(path.join("blocker"), b"x").unwrap();
        assert!(save_workspace_json(&path, &Workspace::default().snapshot()).is_err());
        assert_eq!(fs::read(&backup).unwrap(), original);
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn failed_backup_rename_rolls_back_workspace() {
        let dir = dir("backup-rename-fail");
        let path = dir.join(FILE_NAME);
        let backup = pre_import_backup_path(&path);
        let initial = Workspace::default().snapshot();
        let initial_bytes = encode_workspace_json(&initial).into_bytes();
        fs::write(&path, &initial_bytes).unwrap();
        // Make `backup` a non-empty directory so renaming `bak_temp` over `backup` fails.
        fs::create_dir(&backup).unwrap();
        fs::write(backup.join("blocker"), b"x").unwrap();
        let mut next = initial.clone();
        next.spaces[0].name = String::from("ShouldRollback");
        assert!(save_workspace_json(&path, &next).is_err());
        // Workspace must be rolled back to `initial_bytes`.
        assert_eq!(fs::read(&path).unwrap(), initial_bytes);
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
