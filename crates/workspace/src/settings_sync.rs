//! Portable settings in the sync folder: which settings leave the device, how
//! two devices' copies merge, and the files that hold them.
//!
//! Settings for the whole app live in `settings.json` at the folder's root, and
//! a Profile's own in `profiles/<sync id>/settings.json`, next to the
//! `workspace.json` that [`crate::icloud_mirror`] keeps. Only the settings
//! [`kind`] lists are ever written or applied. Secrets, permissions such as
//! agent control, and anything naming a path on this device are not listed, so
//! they stay here even when a caller passes them.
//!
//! Each setting carries a revision, one higher for every edit. The higher
//! revision wins and a tie goes to the greater value, so devices that sync in
//! any order end up with the same settings and then stop writing. A setting put
//! back to its default stays in the file as `null`, so a copy that lacks it
//! only means that its writer had not seen it, never that it was reset.
//!
//! The base file, kept outside the folder, holds the settings as last synced
//! and what this device had set then. A setting counts as edited here when it
//! differs from the latter. When both sides edited a list, its entries merge.
//! Settings from a newer build pass through the file untouched and unapplied.
//!
//! An Air Traffic Control rule names its Space by Profile directory and ID here
//! and by Profile and Space name in the folder, because the former differ
//! between devices. A Space this device lacks is kept as a placeholder, which
//! routes like a deleted Space until a Space of that name exists.

#![forbid(unsafe_code)]

use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};

use crate::air_traffic_control::{MAX_ATC_PATTERN_BYTES, MAX_ATC_RULES, MatchKind};
use crate::icloud_mirror::{
    MirrorSyncError, PROFILES_DIR, create_mirror_dir, io_error, is_sync_id, profile_file,
    read_mirror, read_untrusted, refuse_symlink, write_atomically,
};
use crate::json_codec::{Object, Value, object_get, parse_value, push_value};
use crate::{MAX_SPACE_NAME_BYTES, site_search, sync_folder};

/// The settings file's name, at the folder's root and in a Profile's directory.
pub const SETTINGS_FILE_NAME: &str = "settings.json";
/// The base file's name, in the user data directory for the app's settings and
/// in the Profile directory for a Profile's.
pub const BASE_FILE_NAME: &str = "myarc-settings-v1.sync-base.json";
/// Largest settings file read or written.
pub const MAX_SETTINGS_BYTES: usize = 2 * 1024 * 1024;

const VERSION: u64 = 1;
/// The base holds two copies of the settings.
const MAX_BASE_BYTES: usize = 2 * MAX_SETTINGS_BYTES + 64 * 1024;
const MAX_SETTINGS: usize = 1024;
const MAX_KEY_BYTES: usize = 128;
/// Largest encoded value, which 128 rules or 64 searches fit in.
const MAX_VALUE_BYTES: usize = 512 * 1024;
/// Exact in the `f64` the parser reads, with room for every edit.
const MAX_REV: u64 = 1 << 52;
const MAX_PROFILE_NAME_BYTES: usize = 100;
/// Most Profile directories looked at when linking.
const MAX_LINK_DIRS: usize = 256;
/// Starts the Profile directory of a rule whose Space this device lacks. No
/// real Profile directory has a separator from [`SPACE_MARK`] in it.
const PLACEHOLDER: &str = "sync:";
const SPACE_MARK: char = '\u{1f}';

/// Which settings file.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Scope<'a> {
    App,
    /// A Profile's own settings, with its name for [`link_profile`].
    Profile {
        sync_id: &'a str,
        name: &'a str,
    },
}

/// A Space on this device, for the rules that name one.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SpaceRef {
    pub profile_dir: String,
    pub profile_name: String,
    pub space_id: u64,
    pub space_name: String,
}

/// What [`prepare`] worked out. Nothing is written until the caller acts on it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SettingsPlan {
    /// The settings to change here, as a JSON object like the one passed in, or
    /// `None` when nothing changes.
    pub local: Option<String>,
    /// What the mirror should hold.
    pub mirror: Vec<u8>,
    /// What the mirror held when read; empty when it was missing.
    pub observed: Vec<u8>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Kind {
    Bool,
    ArchiveSecs,
    Shortcut,
    Priority,
    Target,
    Rules,
    SiteSearch,
    SidebarSide,
}

/// The settings that sync, and the shape each must have. Shortcuts keep one set
/// per platform, whose modifier keys and defaults differ.
fn kind(scope: Scope, key: &str) -> Option<Kind> {
    if let Scope::Profile { .. } = scope {
        return match key {
            "sidebar.side" => Some(Kind::SidebarSide),
            "feeds.refuse_cookie_banners" | "library.media_enabled" => Some(Kind::Bool),
            _ => None,
        };
    }
    match key {
        "auto_pip"
        | "confirm_to_quit"
        | "little_arc.global_hotkey"
        | "little_arc.modifier_click"
        | "local_page.ring"
        | "peek.enabled"
        | "peek.shift_click"
        | "show_toolbar" => Some(Kind::Bool),
        "little_arc.archive_after_secs" => Some(Kind::ArchiveSecs),
        "air_traffic_control.default" => Some(Kind::Target),
        "air_traffic_control.rules" => Some(Kind::Rules),
        "site_search.entries" => Some(Kind::SiteSearch),
        _ => {
            let (group, action) = key.split_once('/')?;
            let valid = !action.is_empty()
                && action
                    .bytes()
                    .all(|byte| matches!(byte, b'a'..=b'z' | b'0'..=b'9' | b'_'));
            match group {
                _ if !valid => None,
                "shortcuts.mac" | "shortcuts.linux" => Some(Kind::Shortcut),
                "shortcut_priorities" => Some(Kind::Priority),
                _ => None,
            }
        }
    }
}

fn text(value: &str) -> Value {
    Value::String(value.to_owned())
}

fn object<const N: usize>(fields: [(&str, Value); N]) -> Value {
    Value::Object(
        fields
            .into_iter()
            .map(|(key, value)| (key.to_owned(), value))
            .collect(),
    )
}

fn encoded(value: &Value) -> String {
    let mut out = String::new();
    push_value(&mut out, value);
    out
}

/// `name` without control characters, cut to `max` bytes.
fn clean_name(name: &str, max: usize) -> String {
    let mut out = String::new();
    for ch in name.chars().filter(|ch| !ch.is_control()) {
        if out.len() + ch.len_utf8() > max {
            break;
        }
        out.push(ch);
    }
    out
}

fn field<'a>(object: &'a Object, key: &str) -> Option<&'a str> {
    object_get(object, key).and_then(Value::as_str)
}

/// Checks a portable value and rebuilds it from the fields this build knows, so
/// equal settings compare equal. `null` is the default for every kind.
fn normalize(kind: Kind, value: &Value) -> Result<Value, &'static str> {
    if *value == Value::Null {
        return Ok(Value::Null);
    }
    match kind {
        Kind::Bool => value
            .as_bool()
            .map(Value::Bool)
            .ok_or("must be true or false"),
        Kind::ArchiveSecs => match value.as_u64() {
            Some(21_600 | 43_200 | 86_400 | 604_800 | 2_592_000) => Ok(value.clone()),
            _ => Err("must be an offered archive time in seconds"),
        },
        Kind::Shortcut => {
            if value.as_str() == Some("unbound") {
                return Ok(value.clone());
            }
            let number = |key, max| {
                let object = value.as_object()?;
                object_get(object, key)?
                    .as_u64()
                    .filter(|number| *number <= max)
            };
            match (number("key", 0xff), number("modifiers", 0xffff)) {
                (Some(key), Some(modifiers)) => Ok(object([
                    ("key", Value::Number(key as f64)),
                    ("modifiers", Value::Number(modifiers as f64)),
                ])),
                _ => Err("must be \"unbound\" or a key and modifiers"),
            }
        }
        Kind::Priority => match value.as_str() {
            Some("browser" | "website") => Ok(value.clone()),
            _ => Err("must be \"browser\" or \"website\""),
        },
        Kind::SidebarSide => match value.as_str() {
            Some("left" | "right") => Ok(value.clone()),
            _ => Err("must be \"left\" or \"right\""),
        },
        Kind::Target => normalize_target(value),
        Kind::Rules => {
            let rules = value.as_array().ok_or("must be a list of rules")?;
            if rules.len() > MAX_ATC_RULES {
                return Err("has too many rules");
            }
            rules.iter().map(normalize_rule).collect()
        }
        Kind::SiteSearch => {
            let entries = value.as_array().ok_or("must be a list of searches")?;
            if entries.len() > site_search::MAX_ENTRIES {
                return Err("has too many searches");
            }
            entries.iter().map(normalize_search).collect()
        }
    }
}

impl FromIterator<Value> for Value {
    fn from_iter<T: IntoIterator<Item = Value>>(values: T) -> Self {
        Self::Array(values.into_iter().collect())
    }
}

fn normalize_target(value: &Value) -> Result<Value, &'static str> {
    const INVALID: &str = "has a destination this build does not know";
    let target = value.as_object().ok_or(INVALID)?;
    match field(target, "kind") {
        Some(kind @ ("little_arc" | "most_recent_space")) => Ok(object([("kind", text(kind))])),
        Some("space") => {
            let name = |key, max| {
                field(target, key).filter(|name| !name.is_empty() && clean_name(name, max) == *name)
            };
            match (
                name("profile", MAX_PROFILE_NAME_BYTES),
                name("space", MAX_SPACE_NAME_BYTES),
            ) {
                (Some(profile), Some(space)) => Ok(space_target(profile, space)),
                _ => Err("has a destination with an invalid Profile or Space name"),
            }
        }
        _ => Err(INVALID),
    }
}

fn space_target(profile: &str, space: &str) -> Value {
    object([
        ("kind", text("space")),
        ("profile", text(profile)),
        ("space", text(space)),
    ])
}

fn normalize_rule(value: &Value) -> Result<Value, &'static str> {
    let rule = value
        .as_object()
        .ok_or("has a rule that is not an object")?;
    let kind = field(rule, "match")
        .and_then(MatchKind::parse)
        .ok_or("has a rule with an unknown match")?;
    let pattern = field(rule, "pattern")
        .filter(|pattern| pattern.len() <= MAX_ATC_PATTERN_BYTES)
        .ok_or("has a rule with a missing or oversized pattern")?;
    let target = object_get(rule, "target").ok_or("has a rule without a destination")?;
    Ok(object([
        ("match", text(kind.as_str())),
        ("pattern", text(pattern)),
        ("target", normalize_target(target)?),
    ]))
}

fn normalize_search(value: &Value) -> Result<Value, &'static str> {
    const INVALID: &str = "has a search without a name, shortcut or URL";
    let entry = value.as_object().ok_or(INVALID)?;
    let get = |key| field(entry, key).ok_or(INVALID);
    let (name, shortcut, url) = (get("name")?, get("shortcut")?, get("url")?);
    site_search::validate_entry(name, shortcut, url)?;
    let color = object_get(entry, "color")
        .and_then(Value::as_u64)
        .filter(|color| *color <= 0xff_ffff)
        .ok_or("has a search with an invalid color")?;
    Ok(object([
        ("color", Value::Number(color as f64)),
        ("name", text(name)),
        ("shortcut", text(shortcut)),
        ("url", text(url)),
    ]))
}

/// Applies `convert` to every destination in a rules or destination setting.
fn map_targets(kind: Kind, value: &Value, convert: &dyn Fn(&Value) -> Value) -> Value {
    match (kind, value) {
        (Kind::Target, Value::Object(_)) => convert(value),
        (Kind::Rules, Value::Array(rules)) => rules
            .iter()
            .map(|rule| match rule {
                Value::Object(fields) => Value::Object(
                    fields
                        .iter()
                        .map(|(key, value)| match key.as_str() {
                            "target" => (key.clone(), convert(value)),
                            _ => (key.clone(), value.clone()),
                        })
                        .collect(),
                ),
                other => other.clone(),
            })
            .collect(),
        _ => value.clone(),
    }
}

/// A destination as this device stores it, with names in place of its Profile
/// directory and Space ID. A Space that is gone routes to the most recent one.
fn target_to_portable(target: &Value, spaces: &[SpaceRef]) -> Value {
    let Some(fields) = target.as_object() else {
        return target.clone();
    };
    if field(fields, "kind") != Some("space") {
        return target.clone();
    }
    let dir = field(fields, "profile_dir").unwrap_or_default();
    let names = dir
        .strip_prefix(PLACEHOLDER)
        .and_then(|names| names.split_once(SPACE_MARK));
    if let Some((profile, space)) = names {
        return space_target(profile, space);
    }
    let id = field(fields, "space_id").and_then(|id| id.parse::<u64>().ok());
    spaces
        .iter()
        .find(|space| space.profile_dir == dir && Some(space.space_id) == id)
        .map(|space| {
            space_target(
                &clean_name(&space.profile_name, MAX_PROFILE_NAME_BYTES),
                &clean_name(&space.space_name, MAX_SPACE_NAME_BYTES),
            )
        })
        .unwrap_or_else(|| object([("kind", text("most_recent_space"))]))
}

/// The reverse, with a placeholder for a Space this device lacks.
fn target_to_local(target: &Value, spaces: &[SpaceRef]) -> Value {
    let Some(fields) = target.as_object() else {
        return target.clone();
    };
    let (Some(profile), Some(name)) = (field(fields, "profile"), field(fields, "space")) else {
        return target.clone();
    };
    let found = spaces.iter().find(|space| {
        clean_name(&space.profile_name, MAX_PROFILE_NAME_BYTES) == profile
            && clean_name(&space.space_name, MAX_SPACE_NAME_BYTES) == name
    });
    let (dir, id) = match found {
        Some(space) => (space.profile_dir.clone(), space.space_id),
        // The ID only has to be one the browser reads as set.
        None => (format!("{PLACEHOLDER}{profile}{SPACE_MARK}{name}"), 1),
    };
    object([
        ("kind", text("space")),
        ("profile_dir", text(&dir)),
        ("space_id", text(&id.to_string())),
    ])
}

type Values = BTreeMap<String, Value>;

#[derive(Clone, Debug, PartialEq)]
struct Entry {
    value: Value,
    rev: u64,
}

#[derive(Clone, Debug, Default, PartialEq)]
struct Document {
    /// The Profile's name on the device that made the file.
    profile_name: Option<String>,
    settings: BTreeMap<String, Entry>,
}

/// This device's settings.
struct Local {
    /// Portable, one entry per setting this build has here. `null` when it is
    /// at its default.
    values: Values,
    /// Settings with a placeholder for a Space that now exists here.
    resolved: BTreeSet<String>,
}

/// Reads the settings the browser passes in: a JSON object of keys from
/// [`kind`], with `null` for a setting at its default and no entry for one this
/// platform lacks. Unlisted keys and values out of shape never leave here.
fn read_local(scope: Scope, json: &str, spaces: &[SpaceRef]) -> Result<Local, &'static str> {
    const INVALID: &str = "this device's settings could not be read";
    if json.len() > MAX_SETTINGS_BYTES {
        return Err("this device's settings are too large to sync");
    }
    let Ok(Value::Object(fields)) = parse_value(json) else {
        return Err(INVALID);
    };
    let mut local = Local {
        values: Values::new(),
        resolved: BTreeSet::new(),
    };
    for (key, raw) in &fields {
        let Some(kind) = kind(scope, key) else {
            continue;
        };
        let portable = map_targets(kind, raw, &|target| target_to_portable(target, spaces));
        let Ok(value) = normalize(kind, &portable) else {
            continue;
        };
        let has_placeholder = matches!(kind, Kind::Target | Kind::Rules)
            && encoded(raw).contains(&format!("\"{PLACEHOLDER}"));
        if has_placeholder {
            // Resolved when a round trip leaves fewer placeholders than before.
            let count = |value: &Value| encoded(value).matches(&format!("\"{PLACEHOLDER}")).count();
            let back = map_targets(kind, &value, &|target| target_to_local(target, spaces));
            if count(&back) < count(raw) {
                local.resolved.insert(key.clone());
            }
        }
        local.values.insert(key.clone(), value);
    }
    Ok(local)
}

fn encode_settings(out: &mut String, document: &Document) {
    out.push_str("{\"version\":1,");
    if let Some(name) = &document.profile_name {
        out.push_str("\"profile_name\":");
        push_value(out, &text(name));
        out.push(',');
    }
    out.push_str("\"settings\":{");
    for (index, (key, entry)) in document.settings.iter().enumerate() {
        out.push_str(if index > 0 { ",\n" } else { "\n" });
        push_value(out, &text(key));
        out.push_str(&format!(":{{\"rev\":{},\"value\":", entry.rev));
        push_value(out, &entry.value);
        out.push('}');
    }
    out.push_str("}}");
}

/// Why a settings file cannot be used.
enum Unreadable {
    Newer,
    Reason(String),
}

impl From<&str> for Unreadable {
    fn from(reason: &str) -> Self {
        Self::Reason(reason.to_owned())
    }
}

fn read_settings(scope: Scope, value: &Value) -> Result<Document, Unreadable> {
    let root = value.as_object().ok_or("not a JSON object")?;
    match object_get(root, "version").and_then(Value::as_u64) {
        Some(VERSION) => {}
        Some(version) if version > VERSION => return Err(Unreadable::Newer),
        _ => return Err("no valid version".into()),
    }
    let settings = object_get(root, "settings")
        .and_then(Value::as_object)
        .ok_or("no settings")?;
    if settings.len() > MAX_SETTINGS {
        return Err("too many settings".into());
    }
    let mut document = Document {
        profile_name: field(root, "profile_name")
            .map(|name| clean_name(name, MAX_PROFILE_NAME_BYTES))
            .filter(|name| !name.is_empty()),
        settings: BTreeMap::new(),
    };
    for (key, entry) in settings {
        let valid_key = !key.is_empty()
            && key.len() <= MAX_KEY_BYTES
            && key
                .bytes()
                .all(|byte| byte.is_ascii_alphanumeric() || b"._/-".contains(&byte));
        if !valid_key {
            return Err("a setting has an invalid name".into());
        }
        let entry = entry
            .as_object()
            .ok_or_else(|| Unreadable::Reason(format!("{key} is not an object")))?;
        let rev = object_get(entry, "rev")
            .and_then(Value::as_u64)
            .filter(|rev| (1..=MAX_REV).contains(rev))
            .ok_or_else(|| Unreadable::Reason(format!("{key} has no valid revision")))?;
        let value = object_get(entry, "value")
            .ok_or_else(|| Unreadable::Reason(format!("{key} has no value")))?;
        if has_infinite_number(value) || encoded(value).len() > MAX_VALUE_BYTES {
            return Err(Unreadable::Reason(format!("{key} is too large")));
        }
        let value = match kind(scope, key) {
            Some(kind) => normalize(kind, value)
                .map_err(|reason| Unreadable::Reason(format!("{key} {reason}")))?,
            None => value.clone(),
        };
        let entry = Entry { value, rev };
        if document.settings.insert(key.clone(), entry).is_some() {
            return Err(Unreadable::Reason(format!("{key} appears twice")));
        }
    }
    Ok(document)
}

/// A number like `1e999` parses as infinity, which JSON cannot hold.
fn has_infinite_number(value: &Value) -> bool {
    match value {
        Value::Number(number) => !number.is_finite(),
        Value::Array(values) => values.iter().any(has_infinite_number),
        Value::Object(object) => object.iter().any(|(_, value)| has_infinite_number(value)),
        _ => false,
    }
}

fn decode(scope: Scope, path: &Path, bytes: &[u8]) -> Result<Document, MirrorSyncError> {
    let invalid = |reason: String| MirrorSyncError::Invalid {
        path: path.to_path_buf(),
        reason,
    };
    let json = std::str::from_utf8(bytes).map_err(|_| invalid(String::from("not UTF-8 text")))?;
    let value = parse_value(json).map_err(|_| {
        invalid(String::from(
            "not valid JSON, or nested or sized past the limits",
        ))
    })?;
    read_settings(scope, &value).map_err(|error| match error {
        Unreadable::Newer => MirrorSyncError::Newer(path.to_path_buf()),
        Unreadable::Reason(reason) => invalid(reason),
    })
}

/// The last sync with this folder.
#[derive(Default)]
struct Base {
    document: Document,
    /// What this device had set after it.
    local: Values,
}

fn encode_base(folder: &Path, document: &Document, local: &Values) -> Vec<u8> {
    let mut out = String::from("{\"version\":1,\"folder\":");
    push_value(&mut out, &text(&folder.to_string_lossy()));
    out.push_str(",\"synced\":");
    encode_settings(&mut out, document);
    out.push_str(",\"local\":");
    let local = local
        .iter()
        .map(|(key, value)| (key.clone(), value.clone()))
        .collect();
    push_value(&mut out, &Value::Object(local));
    out.push('}');
    out.into_bytes()
}

/// Reads the base. One that is missing, damaged or from another folder reads as
/// none, which makes this a first sync: that never drops a setting only one
/// side has.
fn read_base(scope: Scope, path: &Path, folder: &Path) -> Option<Base> {
    let bytes = read_untrusted(path, MAX_BASE_BYTES).ok().flatten()?;
    let value = parse_value(std::str::from_utf8(&bytes).ok()?).ok()?;
    let root = value.as_object()?;
    if field(root, "folder")? != folder.to_string_lossy() {
        return None;
    }
    let document = read_settings(scope, object_get(root, "synced")?).ok()?;
    let local = object_get(root, "local")?.as_object()?;
    Some(Base {
        document,
        local: local.iter().cloned().collect(),
    })
}

/// The entry both devices settle on, whichever of them compares.
fn newer<'a>(a: Option<&'a Entry>, b: Option<&'a Entry>) -> Option<&'a Entry> {
    match (a, b) {
        (Some(a), Some(b)) => {
            let order = a
                .rev
                .cmp(&b.rev)
                .then_with(|| encoded(&a.value).cmp(&encoded(&b.value)));
            Some(if order.is_lt() { b } else { a })
        }
        (entry, None) | (None, entry) => entry,
    }
}

/// Merges two edited lists: `theirs` in order, then what only `ours` has.
/// Whatever either side removed since `base` is gone.
fn merge_lists(kind: Kind, base: &Value, ours: &Value, theirs: &Value) -> Value {
    fn items(value: &Value) -> &[Value] {
        value.as_array().unwrap_or_default()
    }
    // One search per shortcut; a rule has nothing but itself to go by.
    let same = |a: &Value, b: &Value| match kind {
        Kind::SiteSearch => {
            let shortcut = |value: &Value| {
                let fields = value.as_object()?;
                field(fields, "shortcut").map(str::to_lowercase)
            };
            shortcut(a) == shortcut(b)
        }
        _ => a == b,
    };
    let (base, ours, theirs) = (items(base), items(ours), items(theirs));
    let has = |list: &[Value], item: &Value| list.iter().any(|other| same(other, item));
    let kept = theirs
        .iter()
        .filter(|item| has(ours, item) || !base.contains(item));
    let added = ours
        .iter()
        .filter(|item| !has(theirs, item) && !base.contains(item));
    kept.chain(added).cloned().collect()
}

/// Settles one setting. `ours` is `None` when this platform lacks it, and
/// `seen` is `None` when this device never synced it.
fn merge_entry(
    kind: Option<Kind>,
    base: Option<&Entry>,
    seen: Option<&Value>,
    ours: Option<&Value>,
    theirs: Option<&Entry>,
) -> Option<Entry> {
    let shared = newer(base, theirs);
    let edited = ours.filter(|ours| match seen {
        Some(seen) => seen != *ours,
        None => **ours != Value::Null,
    });
    let Some(ours) = edited else {
        return shared.cloned();
    };
    let Some(shared) = shared else {
        return Some(Entry {
            value: ours.clone(),
            rev: 1,
        });
    };
    if shared.value == *ours {
        return Some(shared.clone());
    }
    let edit = |value: Value| {
        Some(Entry {
            value,
            rev: (shared.rev + 1).min(MAX_REV),
        })
    };
    let lists = matches!(kind, Some(Kind::Rules | Kind::SiteSearch))
        && *ours != Value::Null
        && shared.value != Value::Null;
    match seen {
        // A device that joins takes the folder's settings and adds its own.
        None if lists => {
            let merged = merge_lists(kind?, &Value::Null, ours, &shared.value);
            if merged == shared.value {
                Some(shared.clone())
            } else {
                edit(merged)
            }
        }
        None if shared.value != Value::Null => Some(shared.clone()),
        // Both sides edited it since the last sync.
        Some(seen) if lists && base.is_none_or(|base| shared.rev > base.rev) => {
            edit(merge_lists(kind?, seen, ours, &shared.value))
        }
        _ => edit(ours.clone()),
    }
}

fn mirror_path(scope: Scope, folder: &Path) -> Result<PathBuf, MirrorSyncError> {
    sync_folder::check(folder)?;
    match scope {
        Scope::App => Ok(folder.join(SETTINGS_FILE_NAME)),
        Scope::Profile { sync_id, .. } => profile_file(folder, sync_id, SETTINGS_FILE_NAME),
    }
}

/// Phase 1: works out a sync of `json`, this device's settings, with the mirror
/// in `folder`, writing nothing. `base_dir` holds the base file.
pub fn prepare(
    scope: Scope,
    folder: &Path,
    base_dir: &Path,
    json: &str,
    spaces: &[SpaceRef],
) -> Result<SettingsPlan, MirrorSyncError> {
    let path = mirror_path(scope, folder)?;
    let local =
        read_local(scope, json, spaces).map_err(|error| MirrorSyncError::Merge(error.into()))?;
    let observed = read_mirror(&path, MAX_SETTINGS_BYTES)?;
    let theirs = match &observed {
        Some(bytes) => decode(scope, &path, bytes)?,
        None => Document::default(),
    };
    let base = read_base(scope, &base_dir.join(BASE_FILE_NAME), folder).unwrap_or_default();

    let mut merged = Document {
        profile_name: match (scope, &theirs.profile_name) {
            (_, Some(name)) => Some(name.clone()),
            (Scope::Profile { name, .. }, None) => {
                Some(clean_name(name, MAX_PROFILE_NAME_BYTES)).filter(|name| !name.is_empty())
            }
            (Scope::App, None) => None,
        },
        settings: BTreeMap::new(),
    };
    let mut changes = Object::new();
    let keys: BTreeSet<&String> = base
        .document
        .settings
        .keys()
        .chain(theirs.settings.keys())
        .chain(local.values.keys())
        .collect();
    for key in keys {
        let kind = kind(scope, key);
        let ours = local.values.get(key);
        let before = base.document.settings.get(key);
        let Some(entry) = merge_entry(
            kind,
            before,
            base.local.get(key),
            ours,
            theirs.settings.get(key),
        ) else {
            continue;
        };
        let entries = entry.value.as_array().map_or(0, <[Value]>::len);
        match kind {
            Some(Kind::Rules) if entries > MAX_ATC_RULES => {
                return Err(MirrorSyncError::Full("Air Traffic Control rules"));
            }
            Some(Kind::SiteSearch) if entries > site_search::MAX_ENTRIES => {
                return Err(MirrorSyncError::Full("Site Search entries"));
            }
            _ => {}
        }
        // Apply only what the merge changed. Going by `ours` alone would apply
        // a value the browser refuses again on every sync.
        let news = before.is_none_or(|before| before.value != entry.value);
        if let (Some(kind), Some(ours)) = (kind, ours)
            && ((news && *ours != entry.value) || local.resolved.contains(key))
        {
            let value = map_targets(kind, &entry.value, &|target| {
                target_to_local(target, spaces)
            });
            changes.push((key.clone(), value));
        }
        merged.settings.insert(key.clone(), entry);
    }
    if merged.settings.len() > MAX_SETTINGS {
        return Err(MirrorSyncError::Full("settings"));
    }

    // An equal file stays as its writer spelled it, so nobody writes it again.
    let mirror = match &observed {
        Some(bytes) if merged == theirs => bytes.clone(),
        _ => {
            let mut out = String::new();
            encode_settings(&mut out, &merged);
            out.push('\n');
            out.into_bytes()
        }
    };
    if mirror.len() > MAX_SETTINGS_BYTES {
        return Err(MirrorSyncError::TooLarge {
            path,
            max: MAX_SETTINGS_BYTES,
        });
    }
    Ok(SettingsPlan {
        local: (!changes.is_empty()).then(|| encoded(&Value::Object(changes))),
        mirror,
        observed: observed.unwrap_or_default(),
    })
}

/// Phase 2: writes the mirror, then the base. Call it once
/// [`SettingsPlan::local`] is applied, with `json` as this device's settings
/// read back after that. Returns `false`, with nothing written, when the mirror
/// changed since [`prepare`]; sync again then.
pub fn commit(
    scope: Scope,
    folder: &Path,
    base_dir: &Path,
    json: &str,
    spaces: &[SpaceRef],
    plan: &SettingsPlan,
) -> Result<bool, MirrorSyncError> {
    let path = mirror_path(scope, folder)?;
    if read_mirror(&path, MAX_SETTINGS_BYTES)?.unwrap_or_default() != plan.observed {
        return Ok(false);
    }
    let local =
        read_local(scope, json, spaces).map_err(|error| MirrorSyncError::Merge(error.into()))?;
    let document = decode(scope, &path, &plan.mirror)?;
    if plan.mirror != plan.observed {
        create_mirror_dir(&path)?;
        write_atomically(&path, &plan.mirror)?;
    }
    let base_path = base_dir.join(BASE_FILE_NAME);
    let base = encode_base(folder, &document, &local.values);
    let old = read_untrusted(&base_path, MAX_BASE_BYTES).ok().flatten();
    if old.as_ref() != Some(&base) {
        write_atomically(&base_path, &base)?;
    }
    Ok(true)
}

/// Picks the sync ID, and with it the mirror, for a Profile called `name`.
///
/// A Profile keeps `current` unless `relink` is set, as when the user has just
/// turned sync on or picked another folder. Otherwise it joins the mirror whose
/// Profile had the same name, so the same Profile on two devices shares one.
/// Several such mirrors, made before either device saw the other's, settle on
/// the lowest ID. `taken` are the IDs of this device's other Profiles, which
/// are never joined. With nothing to join, it keeps `current`, or takes `fresh`.
pub fn link_profile(
    folder: &Path,
    current: &str,
    fresh: &str,
    name: &str,
    taken: &[String],
    relink: bool,
) -> Result<String, MirrorSyncError> {
    if !is_sync_id(fresh) {
        return Err(MirrorSyncError::InvalidSyncId);
    }
    let own = is_sync_id(current) && !taken.iter().any(|id| id == current);
    if own && !relink {
        return Ok(current.to_owned());
    }
    sync_folder::check(folder)?;
    let profiles = folder.join(PROFILES_DIR);
    refuse_symlink(&profiles)?;
    let name = clean_name(name, MAX_PROFILE_NAME_BYTES);
    let mut found: Option<String> = None;
    let entries = match fs::read_dir(&profiles) {
        Ok(entries) => Some(entries),
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => None,
        Err(error) => return Err(io_error(&profiles, "read", error)),
    };
    for entry in entries.into_iter().flatten().flatten().take(MAX_LINK_DIRS) {
        let Ok(id) = entry.file_name().into_string() else {
            continue;
        };
        if !is_sync_id(&id) || taken.contains(&id) || found.as_ref().is_some_and(|min| *min <= id) {
            continue;
        }
        let scope = Scope::Profile {
            sync_id: &id,
            name: "",
        };
        let read = profile_file(folder, &id, SETTINGS_FILE_NAME).and_then(|path| {
            read_mirror(&path, MAX_SETTINGS_BYTES)?
                .map(|bytes| decode(scope, &path, &bytes))
                .transpose()
        });
        match read {
            Ok(Some(document))
                if !name.is_empty() && document.profile_name == Some(name.clone()) =>
            {
                found = Some(id);
            }
            // It may be this Profile's, so a new mirror now could be a second.
            Err(error @ MirrorSyncError::RemoteNotDownloaded(_)) => return Err(error),
            // Another Profile's damaged file is not this one's problem.
            _ => {}
        }
    }
    Ok(found.unwrap_or_else(|| if own { current } else { fresh }.to_owned()))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicUsize, Ordering};

    const ID: &str = "0b8f3c52-6d1e-4f7a-9c1b-2a3d4e5f6071";
    const OTHER_ID: &str = "7d0c9a1e-3b52-4c68-8f0d-1e2f3a4b5c6d";
    const THIRD_ID: &str = "9e0c9a1e-3b52-4c68-8f0d-1e2f3a4b5c6d";

    struct Root {
        root: PathBuf,
        folder: PathBuf,
    }

    impl Root {
        fn new() -> Self {
            static NEXT: AtomicUsize = AtomicUsize::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let root = std::env::temp_dir()
                .join(format!("myarc-settings-sync-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&root);
            let folder = root.join("Sync");
            fs::create_dir_all(&folder).unwrap();
            Self { root, folder }
        }

        fn device(&self, name: &str, json: &str) -> Device {
            let dir = self.root.join(name);
            fs::create_dir_all(&dir).unwrap();
            let mut device = Device {
                folder: self.folder.clone(),
                dir,
                settings: Values::new(),
                spaces: Vec::new(),
            };
            device.set(json);
            device
        }

        fn mirror(&self) -> PathBuf {
            self.folder.join(SETTINGS_FILE_NAME)
        }

        fn read(&self) -> String {
            fs::read_to_string(self.mirror()).unwrap()
        }

        fn settings(&self) -> BTreeMap<String, Entry> {
            decode(Scope::App, &self.mirror(), self.read().as_bytes())
                .unwrap()
                .settings
        }
    }

    impl Drop for Root {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.root);
        }
    }

    /// A browser with settings of its own, stored as it stores them.
    struct Device {
        folder: PathBuf,
        dir: PathBuf,
        settings: Values,
        spaces: Vec<SpaceRef>,
    }

    impl Device {
        fn set(&mut self, json: &str) {
            let Value::Object(fields) = parse_value(json).unwrap() else {
                panic!("not an object");
            };
            self.settings.extend(fields);
        }

        fn json(&self) -> String {
            encoded(&Value::Object(self.settings.clone().into_iter().collect()))
        }

        fn get(&self, key: &str) -> String {
            encoded(&self.settings[key])
        }

        fn prepare(&self) -> Result<SettingsPlan, MirrorSyncError> {
            prepare(
                Scope::App,
                &self.folder,
                &self.dir,
                &self.json(),
                &self.spaces,
            )
        }

        fn commit(&self, plan: &SettingsPlan) -> Result<bool, MirrorSyncError> {
            let json = self.json();
            commit(
                Scope::App,
                &self.folder,
                &self.dir,
                &json,
                &self.spaces,
                plan,
            )
        }

        /// A whole sync, as the browser runs it. Returns whether it wrote.
        fn sync(&mut self) -> bool {
            let plan = self.prepare().unwrap();
            if let Some(changes) = &plan.local {
                self.set(changes);
            }
            assert!(self.commit(&plan).unwrap());
            plan.mirror != plan.observed
        }
    }

    fn rules(patterns: &[&str]) -> String {
        let rules: Vec<_> = patterns
            .iter()
            .map(|pattern| {
                format!(
                    r#"{{"match":"contains","pattern":"{pattern}","target":{{"kind":"little_arc"}}}}"#
                )
            })
            .collect();
        format!(r#"{{"air_traffic_control.rules":[{}]}}"#, rules.join(","))
    }

    fn patterns(device: &Device) -> Vec<String> {
        device.settings["air_traffic_control.rules"]
            .as_array()
            .unwrap()
            .iter()
            .map(|rule| field(rule.as_object().unwrap(), "pattern").unwrap().into())
            .collect()
    }

    fn space(dir: &str, profile: &str, id: u64, name: &str) -> SpaceRef {
        SpaceRef {
            profile_dir: dir.into(),
            profile_name: profile.into(),
            space_id: id,
            space_name: name.into(),
        }
    }

    #[test]
    fn settings_round_trip_to_a_new_device_and_settle() {
        let root = Root::new();
        let everything = r#"{
            "peek.enabled": false, "auto_pip": true, "show_toolbar": true,
            "little_arc.archive_after_secs": 43200,
            "shortcuts.mac/toggle_sidebar": {"key": 66, "modifiers": 16},
            "shortcuts.mac/print": "unbound",
            "shortcut_priorities/find": "website",
            "air_traffic_control.default": {"kind": "most_recent_space"},
            "air_traffic_control.rules": [
              {"match": "contains", "pattern": "a\"b", "target": {"kind": "little_arc"}}],
            "site_search.entries": [
              {"color": 255, "name": "Docs", "shortcut": "d", "url": "https://d.test/?q=%s"}]
        }"#;
        let mut a = root.device("a", everything);
        assert!(a.sync());
        assert!(!a.sync(), "a second sync writes nothing");

        let mut b = root.device("b", everything);
        for value in b.settings.values_mut() {
            *value = Value::Null;
        }
        assert!(!b.sync(), "joining with nothing set writes nothing");
        assert_eq!(b.settings, a.settings);
        assert!(!a.sync() && !b.sync());
    }

    #[test]
    fn secrets_permissions_and_device_paths_never_leave() {
        let root = Root::new();
        let mut a = root.device(
            "a",
            r#"{"peek.enabled": false,
                "control.enabled": true, "control.eval_enabled": true,
                "myarc.sync.folder": "/Users/me/Sync", "password": "hunter2",
                "spaces_index": {"Profile 1": []}, "sidebar.side": "right",
                "shortcuts.mac/../../x": "unbound",
                "auto_pip": "/Users/me/secret",
                "air_traffic_control.default":
                  {"kind": "space", "profile_dir": "Profile 7", "space_id": "3",
                   "token": "hunter2"}}"#,
        );
        a.spaces = vec![space("Profile 7", "Work", 3, "Client")];
        a.sync();
        let file = root.read();
        for private in [
            "hunter2",
            "/Users",
            "\"control.",
            "Profile 7",
            "spaces_index",
            "sidebar",
        ] {
            assert!(!file.contains(private), "{private} in {file}");
        }
        let keys: Vec<_> = root.settings().into_keys().collect();
        assert_eq!(keys, ["air_traffic_control.default", "peek.enabled"]);
    }

    #[test]
    fn a_mirror_cannot_set_what_does_not_sync() {
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": null}"#);
        let theirs = r#"{"version":1,"settings":{
            "control.enabled":{"rev":9,"value":true},
            "future.setting":{"rev":2,"value":{"a":[1.5,"x"]}}}}"#;
        fs::write(root.mirror(), theirs).unwrap();
        assert_eq!(a.prepare().unwrap().local, None);
        assert!(!a.sync());

        // A newer build's setting survives this build's writes.
        a.set(r#"{"peek.enabled": false}"#);
        assert!(a.sync());
        assert!(root.settings().contains_key("future.setting"));
        assert!(root.read().contains(r#"{"a":[1.5,"x"]}"#));
        assert!(!a.settings.contains_key("control.enabled"));
    }

    #[test]
    fn edits_resets_and_stale_copies_converge() {
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": null, "auto_pip": null}"#);
        let mut b = root.device("b", r#"{"peek.enabled": null, "auto_pip": null}"#);
        a.set(r#"{"peek.enabled": false}"#);
        a.sync();
        b.sync();
        assert_eq!(b.get("peek.enabled"), "false");

        // A reset travels as null rather than coming back.
        let stale = fs::read(root.mirror()).unwrap();
        b.set(r#"{"peek.enabled": null}"#);
        b.sync();
        a.sync();
        assert_eq!(a.get("peek.enabled"), "null");

        // A sync client may put an older copy back; nothing is lost.
        a.set(r#"{"auto_pip": false}"#);
        a.sync();
        fs::write(root.mirror(), &stale).unwrap();
        a.sync();
        b.sync();
        assert_eq!(a.settings, b.settings);
        assert_eq!(b.get("auto_pip"), "false");
        assert_eq!(b.get("peek.enabled"), "null");
        // So does a folder emptied by hand.
        fs::remove_file(root.mirror()).unwrap();
        a.sync();
        assert_eq!(a.get("auto_pip"), "false");

        // Both edit offline, and either order of syncs settles.
        a.set(r#"{"peek.enabled": false, "auto_pip": true}"#);
        b.set(r#"{"peek.enabled": true}"#);
        for _ in 0..3 {
            a.sync();
            b.sync();
        }
        assert_eq!(a.settings, b.settings);
        assert!(!a.sync() && !b.sync());
    }

    #[test]
    fn two_devices_writing_blind_settle_on_one_value() {
        // Neither saw the other's file, as when a sync client keeps one of two.
        let (one, two) = (Root::new(), Root::new());
        let mut a = one.device("a", r#"{"shortcuts.mac/find": "unbound"}"#);
        let mut b = two.device(
            "b",
            r#"{"shortcuts.mac/find": {"key": 70, "modifiers": 4}}"#,
        );
        a.sync();
        b.sync();
        let (from_a, from_b) = (one.read(), two.read());
        fs::write(one.mirror(), &from_b).unwrap();
        fs::write(two.mirror(), &from_a).unwrap();
        a.sync();
        b.sync();
        assert_eq!(a.settings, b.settings);
        assert_eq!(one.settings(), two.settings());
    }

    #[test]
    fn a_device_that_joins_loses_no_rules() {
        let root = Root::new();
        let mut a = root.device("a", &rules(&["one", "two"]));
        a.set(r#"{"peek.enabled": false}"#);
        a.sync();
        let mut b = root.device("b", &rules(&["two", "three"]));
        b.set(r#"{"peek.enabled": true}"#);
        b.sync();
        a.sync();
        for device in [&a, &b] {
            assert_eq!(patterns(device), ["one", "two", "three"]);
            // A single value can't merge, so the folder's stands.
            assert_eq!(device.get("peek.enabled"), "false");
        }

        // Both edit offline: a removal and an addition both stay.
        a.set(&rules(&["two", "three"]));
        b.set(&rules(&["one", "two", "three", "four"]));
        a.sync();
        b.sync();
        a.sync();
        assert_eq!(patterns(&a), ["two", "three", "four"]);
        assert_eq!(patterns(&b), ["two", "three", "four"]);
    }

    #[test]
    fn too_many_merged_rules_are_an_error_not_a_loss() {
        let root = Root::new();
        let names = |prefix: &str| -> Vec<String> {
            (0..MAX_ATC_RULES).map(|n| format!("{prefix}{n}")).collect()
        };
        let list = |names: &[String]| rules(&names.iter().map(String::as_str).collect::<Vec<_>>());
        root.device("a", &list(&names("a"))).sync();
        let b = root.device("b", &list(&names("b")));
        let error = b.prepare().unwrap_err();
        assert!(matches!(error, MirrorSyncError::Full(_)));
        assert!(error.to_string().contains("remove some"));
    }

    #[test]
    fn platforms_keep_their_own_shortcuts() {
        let root = Root::new();
        let mut mac = root.device("mac", r#"{"shortcuts.mac/find": "unbound"}"#);
        mac.sync();
        let mut linux = root.device("linux", r#"{"shortcuts.linux/find": null}"#);
        assert!(!linux.sync());
        linux.set(r#"{"shortcuts.linux/find": {"key": 70, "modifiers": 4}}"#);
        linux.sync();
        assert!(!mac.sync());
        assert_eq!(mac.get("shortcuts.mac/find"), "\"unbound\"");
        assert_eq!(root.settings().len(), 2);
    }

    #[test]
    fn rules_follow_a_space_by_name() {
        let root = Root::new();
        let target = r#"{"air_traffic_control.default":
            {"kind": "space", "profile_dir": "Default", "space_id": "3"}}"#;
        let mut a = root.device("a", target);
        a.spaces = vec![space("Default", "Me", 3, "Work")];
        a.sync();

        // Without that Space the rule waits, and stays intact for others.
        let mut b = root.device("b", r#"{"air_traffic_control.default": null}"#);
        b.sync();
        assert!(b.get("air_traffic_control.default").contains(PLACEHOLDER));
        assert!(!b.sync() && !a.sync());

        b.spaces = vec![
            space("Default", "Other", 3, "Work"),
            space("Profile 2", "Me", 8, "Work"),
        ];
        assert!(!b.sync());
        let resolved = r#"{"kind":"space","profile_dir":"Profile 2","space_id":"8"}"#;
        assert_eq!(b.get("air_traffic_control.default"), resolved);
        assert_eq!(b.prepare().unwrap().local, None);
        assert!(!a.sync());
    }

    #[test]
    fn a_value_the_browser_refuses_is_not_taken_for_an_edit() {
        let root = Root::new();
        root.device(
            "a",
            r#"{"shortcuts.mac/find": {"key": 70, "modifiers": 4}}"#,
        )
        .sync();
        let b = root.device("b", r#"{"shortcuts.mac/find": null}"#);
        let plan = b.prepare().unwrap();
        assert!(plan.local.is_some());
        // The browser keeps its default instead of applying the change.
        assert!(b.commit(&plan).unwrap());
        let next = b.prepare().unwrap();
        assert_eq!((next.local, next.mirror), (None, next.observed));
    }

    #[test]
    fn an_edit_during_a_sync_and_a_changed_mirror_are_both_kept() {
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": false, "auto_pip": null}"#);
        let plan = a.prepare().unwrap();
        let theirs = r#"{"version":1,"settings":{"auto_pip":{"rev":1,"value":false}}}"#;
        fs::write(root.mirror(), theirs).unwrap();
        assert!(!a.commit(&plan).unwrap());
        assert_eq!(root.read(), theirs);
        assert!(!a.dir.join(BASE_FILE_NAME).exists());
        a.sync();
        assert_eq!(a.get("auto_pip"), "false");
        assert_eq!(root.settings().len(), 2);
    }

    #[test]
    fn another_folder_starts_over_instead_of_resetting() {
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": false}"#);
        a.sync();
        a.folder = root.root.join("Other");
        fs::create_dir_all(&a.folder).unwrap();
        assert!(a.sync());
        assert_eq!(a.get("peek.enabled"), "false");
    }

    #[test]
    fn unusable_mirrors_are_errors_and_left_alone() {
        let root = Root::new();
        let a = root.device("a", r#"{"peek.enabled": false}"#);
        let setting = |value: &str| {
            format!(r#"{{"version":1,"settings":{{"peek.enabled":{{"rev":1,"value":{value}}}}}}}"#)
        };
        let deep = setting(&format!("{}1{}", "[".repeat(40), "]".repeat(40)));
        let many = format!(
            r#"{{"version":1,"settings":{{{}}}}}"#,
            (0..=MAX_SETTINGS)
                .map(|n| format!(r#""x{n}":{{"rev":1,"value":1}}"#))
                .collect::<Vec<_>>()
                .join(",")
        );
        let long_key = setting("true").replace("peek.enabled", &"k".repeat(MAX_KEY_BYTES + 1));
        let huge = setting(&format!("\"{}\"", "x".repeat(MAX_VALUE_BYTES)))
            .replace("peek.enabled", "future");
        let long_pattern = format!(
            r#"{{"version":1,"settings":{{"air_traffic_control.rules":{{"rev":1,"value":[
               {{"match":"contains","pattern":"{}","target":{{"kind":"little_arc"}}}}]}}}}}}"#,
            "p".repeat(MAX_ATC_PATTERN_BYTES + 1)
        );
        for bad in [
            "",
            "{",
            "[]",
            "\u{0}",
            r#"{"settings":{}}"#,
            r#"{"version":1}"#,
            r#"{"version":1,"settings":{"a":{"rev":0,"value":1}}}"#,
            r#"{"version":1,"settings":{"a":{"rev":1e300,"value":1}}}"#,
            r#"{"version":1,"settings":{"a":{"rev":1,"value":1e999}}}"#,
            r#"{"version":1,"settings":{"a":{"rev":1}}}"#,
            r#"{"version":1,"settings":{"a b":{"rev":1,"value":1}}}"#,
            r#"{"version":1,"settings":{"a":{"rev":1,"value":1},"a":{"rev":2,"value":2}}}"#,
            &setting("\"yes\""),
            &deep,
            &many,
            &long_key,
            &huge,
            &long_pattern,
        ] {
            fs::write(root.mirror(), bad).unwrap();
            let error = a.prepare().unwrap_err();
            assert!(
                matches!(error, MirrorSyncError::Invalid { .. }),
                "{error} for {}",
                &bad[..bad.len().min(80)]
            );
            assert!(error.to_string().contains("move the file aside"));
            assert_eq!(root.read(), bad);
        }

        fs::write(root.mirror(), r#"{"version":2,"settings":[]}"#).unwrap();
        assert!(matches!(a.prepare(), Err(MirrorSyncError::Newer(_))));
        fs::write(root.mirror(), vec![b' '; MAX_SETTINGS_BYTES + 1]).unwrap();
        assert!(matches!(a.prepare(), Err(MirrorSyncError::TooLarge { .. })));
        assert!(!a.dir.join(BASE_FILE_NAME).exists());
    }

    #[test]
    fn a_damaged_base_drops_nothing() {
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": false, "auto_pip": false}"#);
        a.sync();
        fs::write(a.dir.join(BASE_FILE_NAME), b"{\"version\":1,").unwrap();
        assert!(!a.sync());
        assert_eq!(a.get("auto_pip"), "false");
    }

    #[test]
    fn writes_leave_no_temporary_file_behind() {
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": false}"#);
        // A crashed write's leftover is replaced, not appended to.
        let temp = root.folder.join(".settings.json.mirror.tmp");
        fs::write(&temp, b"half a fi").unwrap();
        a.sync();
        a.set(r#"{"peek.enabled": true}"#);
        a.sync();
        assert!(!temp.exists());
        assert_eq!(fs::read_dir(&root.folder).unwrap().count(), 1);
        assert_eq!(fs::read_dir(&a.dir).unwrap().count(), 1);
        assert_eq!(root.settings()["peek.enabled"].rev, 2);
    }

    #[cfg(unix)]
    #[test]
    fn symlinks_are_refused_without_following() {
        use std::os::unix::fs::symlink;
        let root = Root::new();
        let mut a = root.device("a", r#"{"peek.enabled": false}"#);
        let outside = root.root.join("outside");
        fs::write(&outside, b"not mine").unwrap();
        symlink(&outside, root.mirror()).unwrap();
        assert!(matches!(a.prepare(), Err(MirrorSyncError::Symlink(_))));
        assert_eq!(fs::read(&outside).unwrap(), b"not mine");

        // One that shows up after the plan was made is refused as well.
        fs::remove_file(root.mirror()).unwrap();
        let plan = a.prepare().unwrap();
        symlink(&outside, root.mirror()).unwrap();
        assert!(matches!(a.commit(&plan), Err(MirrorSyncError::Symlink(_))));
        assert_eq!(fs::read(&outside).unwrap(), b"not mine");
        fs::remove_file(root.mirror()).unwrap();

        let link = root.root.join("link");
        symlink(&root.folder, &link).unwrap();
        a.folder = link;
        assert!(matches!(a.prepare(), Err(MirrorSyncError::Symlink(_))));
    }

    #[test]
    fn a_profiles_settings_sit_next_to_its_workspace() {
        let root = Root::new();
        let scope = Scope::Profile {
            sync_id: ID,
            name: "Work",
        };
        let json = r#"{"sidebar.side": "right", "peek.enabled": false}"#;
        let plan = prepare(scope, &root.folder, &root.root, json, &[]).unwrap();
        assert!(commit(scope, &root.folder, &root.root, json, &[], &plan).unwrap());
        let path = root.folder.join("profiles").join(ID).join("settings.json");
        let document = decode(scope, &path, &fs::read(&path).unwrap()).unwrap();
        assert_eq!(document.profile_name.as_deref(), Some("Work"));
        assert_eq!(
            document.settings.into_keys().collect::<Vec<_>>(),
            ["sidebar.side"]
        );

        let bad = Scope::Profile {
            sync_id: "../..",
            name: "Work",
        };
        let result = prepare(bad, &root.folder, &root.root, json, &[]);
        assert!(matches!(result, Err(MirrorSyncError::InvalidSyncId)));
    }

    #[test]
    fn a_profile_joins_the_mirror_of_its_name() {
        let root = Root::new();
        let link = |current: &str, name: &str, taken: &[&str], relink| {
            let taken: Vec<_> = taken.iter().map(|id| id.to_string()).collect();
            link_profile(&root.folder, current, THIRD_ID, name, &taken, relink).unwrap()
        };
        assert_eq!(link("", "Work", &[], true), THIRD_ID);
        assert_eq!(link(ID, "Work", &[], true), ID);
        for (id, name) in [(OTHER_ID, "Work"), (ID, "Work")] {
            let scope = Scope::Profile { sync_id: id, name };
            let plan = prepare(scope, &root.folder, &root.root, "{}", &[]).unwrap();
            assert!(commit(scope, &root.folder, &root.root, "{}", &[], &plan).unwrap());
        }
        assert_eq!(link("", "Work", &[], false), ID);
        assert_eq!(link(OTHER_ID, "Work", &[], true), ID, "both settle on one");
        assert_eq!(link(OTHER_ID, "Work", &[], false), OTHER_ID);
        assert_eq!(link("", "Work", &[ID], true), OTHER_ID);
        assert_eq!(link(ID, "Work", &[ID, OTHER_ID], false), THIRD_ID);
        assert_eq!(link("", "Home", &[], true), THIRD_ID);
        assert_eq!(link("", "", &[], true), THIRD_ID);

        let missing = root.folder.join("profiles").join(ID);
        fs::rename(
            missing.join("settings.json"),
            missing.join(".settings.json.icloud"),
        )
        .unwrap();
        let result = link_profile(&root.folder, "", THIRD_ID, "Work", &[], true);
        assert!(matches!(
            result,
            Err(MirrorSyncError::RemoteNotDownloaded(_))
        ));
    }
}
