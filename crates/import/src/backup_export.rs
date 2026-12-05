//! Writes a portable, versioned JSON backup of myArc's local Profile data:
//! workspace metadata (Spaces, folders, pins, Favorites, themes, icons,
//! archived tabs), CSS Boosts, and RSS/Atom/JSON Feed subscriptions.
//!
//! No cookies, passwords, history, or credentials are ever included. Every
//! component is parsed and validated as a JSON object before inclusion, and
//! output size and profile count are bounded so untrusted or corrupt files
//! fail cleanly instead of producing invalid JSON or unbounded allocations.

use serde_json::{Map, Value};

/// Default file name for the full backup save panel.
pub const DEFAULT_FILE_NAME: &str = "myArc Backup.json";

/// Schema identifier written at the top level of every backup file.
pub const FORMAT: &str = "myarc-backup";

/// Current backup schema version.
pub const VERSION: u32 = 1;

/// Maximum number of Profiles accepted in one backup.
pub const MAX_PROFILES: usize = 64;

/// Maximum encoded backup size in bytes (64 MiB).
pub const MAX_BACKUP_BYTES: usize = 64 * 1024 * 1024;

#[derive(Debug, Clone)]
struct ProfileEntry {
    name: String,
    workspace: Option<Value>,
    boosts: Option<Value>,
    feeds: Option<Value>,
}

/// Accumulates validated per-Profile JSON payloads for one backup file.
#[derive(Debug, Default)]
pub struct BackupExport {
    profiles: Vec<ProfileEntry>,
}

fn parse_optional_object(raw: &str) -> Result<Option<Value>, ()> {
    if raw.trim().is_empty() {
        return Ok(None);
    }
    let value: Value = serde_json::from_str(raw).map_err(|_| ())?;
    if !value.is_object() {
        return Err(());
    }
    Ok(Some(value))
}

impl BackupExport {
    /// Creates an empty backup builder.
    pub fn new() -> Self {
        Self::default()
    }

    /// Validates and adds one Profile's workspace, Boosts, and feeds JSON.
    /// Empty strings are stored as `null`. Returns `false` if any non-empty
    /// payload is not a valid JSON object or if `MAX_PROFILES` is exceeded.
    pub fn add_profile(
        &mut self,
        name: &str,
        workspace_json: &str,
        boosts_json: &str,
        feeds_json: &str,
    ) -> bool {
        if self.profiles.len() >= MAX_PROFILES {
            return false;
        }
        let Ok(workspace) = parse_optional_object(workspace_json) else {
            return false;
        };
        let Ok(boosts) = parse_optional_object(boosts_json) else {
            return false;
        };
        let Ok(feeds) = parse_optional_object(feeds_json) else {
            return false;
        };
        self.profiles.push(ProfileEntry {
            name: name.to_owned(),
            workspace,
            boosts,
            feeds,
        });
        true
    }

    /// Serializes the accumulated backup as pretty-printed JSON. Returns
    /// `None` if serialization fails or exceeds `MAX_BACKUP_BYTES`.
    pub fn encode(&self, exported_at_unix_secs: u64) -> Option<String> {
        let mut profiles = Vec::with_capacity(self.profiles.len());
        for entry in &self.profiles {
            let mut obj = Map::new();
            obj.insert("name".to_owned(), Value::String(entry.name.clone()));
            obj.insert(
                "workspace".to_owned(),
                entry.workspace.clone().unwrap_or(Value::Null),
            );
            obj.insert(
                "boosts".to_owned(),
                entry.boosts.clone().unwrap_or(Value::Null),
            );
            obj.insert(
                "feeds".to_owned(),
                entry.feeds.clone().unwrap_or(Value::Null),
            );
            profiles.push(Value::Object(obj));
        }

        let mut root = Map::new();
        root.insert("format".to_owned(), Value::String(FORMAT.to_owned()));
        root.insert("version".to_owned(), Value::from(VERSION));
        root.insert(
            "exported_at_unix_secs".to_owned(),
            Value::from(exported_at_unix_secs),
        );
        root.insert("profiles".to_owned(), Value::Array(profiles));

        let mut out = serde_json::to_string_pretty(&Value::Object(root)).ok()?;
        out.push('\n');
        if out.len() > MAX_BACKUP_BYTES {
            return None;
        }
        Some(out)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn encodes_empty_backup() {
        let backup = BackupExport::new();
        let encoded = backup.encode(1_764_930_000).expect("encode empty");
        let parsed: Value = serde_json::from_str(&encoded).expect("valid json");
        assert_eq!(parsed["format"], FORMAT);
        assert_eq!(parsed["version"], VERSION);
        assert_eq!(parsed["exported_at_unix_secs"], 1_764_930_000);
        assert_eq!(parsed["profiles"].as_array().unwrap().len(), 0);
        assert!(encoded.ends_with('\n'));
    }

    #[test]
    fn encodes_multiple_profiles_with_optional_sections() {
        let mut backup = BackupExport::new();
        assert!(backup.add_profile(
            "Personal",
            r#"{"version":1,"spaces":[{"id":1,"name":"Home"}]}"#,
            r#"{"version":1,"global_enabled":true,"boosts":[]}"#,
            r#"{"version":1,"subscriptions":[]}"#,
        ));
        assert!(backup.add_profile("Work", r#"{"version":1,"spaces":[]}"#, "", "   "));

        let encoded = backup.encode(42).expect("encode");
        let parsed: Value = serde_json::from_str(&encoded).expect("valid json");
        let profiles = parsed["profiles"].as_array().unwrap();
        assert_eq!(profiles.len(), 2);

        assert_eq!(profiles[0]["name"], "Personal");
        assert_eq!(profiles[0]["workspace"]["spaces"][0]["name"], "Home");
        assert_eq!(profiles[0]["boosts"]["global_enabled"], true);
        assert!(profiles[0]["feeds"]["subscriptions"].is_array());

        assert_eq!(profiles[1]["name"], "Work");
        assert!(profiles[1]["workspace"].is_object());
        assert!(profiles[1]["boosts"].is_null());
        assert!(profiles[1]["feeds"].is_null());
    }

    #[test]
    fn rejects_invalid_or_non_object_json() {
        let mut backup = BackupExport::new();
        assert!(!backup.add_profile("Bad1", "{not json", "", ""));
        assert!(!backup.add_profile("Bad2", "[1,2,3]", "", ""));
        assert!(!backup.add_profile("Bad3", "", "\"string\"", ""));
        assert!(!backup.add_profile("Bad4", "", "", "42"));

        let encoded = backup.encode(0).expect("encode");
        let parsed: Value = serde_json::from_str(&encoded).expect("valid json");
        assert_eq!(parsed["profiles"].as_array().unwrap().len(), 0);
    }

    #[test]
    fn enforces_profile_limit() {
        let mut backup = BackupExport::new();
        for i in 0..MAX_PROFILES {
            assert!(backup.add_profile(&format!("P{i}"), "{}", "", ""));
        }
        assert!(!backup.add_profile("Overflow", "{}", "", ""));
    }
}
