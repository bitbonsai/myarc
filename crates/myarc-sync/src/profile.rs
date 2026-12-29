//! Where each Profile's workspace and settings live in the synced document.
//!
//! Every Profile has its own two keys, so Profiles never overwrite each other:
//! - `profiles/<profile_key>/workspace`
//! - `profiles/<profile_key>/settings`
//! - `global/settings` for what belongs to the whole browser
//!
//! The value is an [`Envelope`] around the browser's JSON.

use std::borrow::Cow;

use serde::{Deserialize, Serialize};

use crate::helper::clean_name;
use crate::protocol::{Event, is_json};
use crate::wire::MAX_EPOCH;

/// What the browser calls the settings that belong to no Profile.
pub const GLOBAL: &str = "__global__";
pub const GLOBAL_KEY: &str = "global/settings";
pub const PROFILE_PREFIX: &str = "profiles/";
const MAX_PROFILE_KEY_BYTES: usize = 64;

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub enum Kind {
    Workspace,
    Settings,
}

/// One value in the document.
#[derive(Debug, Clone, PartialEq, Eq, PartialOrd, Ord)]
pub struct Slot {
    kind: Kind,
    /// A checked profile key, or [`GLOBAL`].
    profile: String,
}

impl Slot {
    /// The place for a Profile's payload, or none if the key isn't valid. An
    /// empty key and [`GLOBAL`] name the global settings.
    pub fn new(kind: Kind, profile_key: &str) -> Option<Self> {
        let profile = if profile_key.is_empty() {
            GLOBAL
        } else {
            profile_key
        };
        let valid = if profile == GLOBAL {
            kind == Kind::Settings
        } else {
            is_profile_key(profile)
        };
        valid.then(|| Self {
            kind,
            profile: profile.to_owned(),
        })
    }

    /// Reads a document key, which any paired device could have written.
    pub fn parse(key: &[u8]) -> Option<Self> {
        let key = std::str::from_utf8(key).ok()?;
        if key == GLOBAL_KEY {
            return Self::new(Kind::Settings, GLOBAL);
        }
        let (profile, kind) = key.strip_prefix(PROFILE_PREFIX)?.split_once('/')?;
        let kind = match kind {
            "workspace" => Kind::Workspace,
            "settings" => Kind::Settings,
            _ => return None,
        };
        // Global settings have a single place, which is not among the Profiles.
        if profile.is_empty() || profile == GLOBAL {
            return None;
        }
        Self::new(kind, profile)
    }

    /// The key inside the synced document.
    pub fn key(&self) -> String {
        let kind = match self.kind {
            _ if self.is_global() => return GLOBAL_KEY.to_owned(),
            Kind::Workspace => "workspace",
            Kind::Settings => "settings",
        };
        format!("{PROFILE_PREFIX}{}/{kind}", self.profile)
    }

    pub fn is_global(&self) -> bool {
        self.profile == GLOBAL
    }
}

fn is_profile_key(key: &str) -> bool {
    (1..=MAX_PROFILE_KEY_BYTES).contains(&key.len())
        && key
            .bytes()
            .all(|byte| matches!(byte, b'a'..=b'z' | b'0'..=b'9' | b'_' | b'-'))
}

/// A payload on its way to or from the document.
#[derive(Debug, PartialEq, Eq)]
pub struct Push {
    pub slot: Slot,
    pub profile_name: String,
    /// Set when the payload replaces what other devices have, in Unix ms.
    pub replace_epoch: u64,
    pub json: String,
}

impl Push {
    /// The event that hands this payload to the browser.
    pub fn event(&self, author: String, timestamp_us: u64) -> Event<'_> {
        let (profile_key, profile_name) = (self.slot.profile.as_str(), self.profile_name.as_str());
        let (replace_epoch, json) = (self.replace_epoch, self.json.as_str());
        match self.slot.kind {
            Kind::Workspace => Event::RemoteWorkspace {
                profile_key,
                profile_name,
                replace_epoch,
                author,
                timestamp_us,
                json,
            },
            Kind::Settings => Event::RemoteSettings {
                profile_key,
                profile_name,
                replace_epoch,
                author,
                timestamp_us,
                json,
            },
        }
    }
}

/// The value of a document key.
#[derive(Serialize, Deserialize)]
struct Envelope<'a> {
    profile_key: Cow<'a, str>,
    profile_name: String,
    #[serde(default)]
    replace_epoch: u64,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    workspace_json: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    settings_json: Option<String>,
}

pub fn encode_envelope(push: &Push) -> serde_json::Result<Vec<u8>> {
    let json = Some(push.json.clone());
    let (workspace_json, settings_json) = match push.slot.kind {
        Kind::Workspace => (json, None),
        Kind::Settings => (None, json),
    };
    serde_json::to_vec(&Envelope {
        profile_key: Cow::Borrowed(&push.slot.profile),
        profile_name: push.profile_name.clone(),
        replace_epoch: push.replace_epoch,
        workspace_json,
        settings_json,
    })
}

/// Reads the value another device stored in `slot`. The error says what is
/// wrong with it and never quotes it.
pub fn decode_envelope(slot: &Slot, bytes: &[u8]) -> Result<Push, &'static str> {
    let envelope: Envelope<'_> = serde_json::from_slice(bytes).map_err(|_| "is not valid")?;
    if envelope.profile_key != slot.profile {
        return Err("names another Profile");
    }
    if envelope.replace_epoch > MAX_EPOCH {
        return Err("is not valid");
    }
    let json = match slot.kind {
        Kind::Workspace => envelope.workspace_json,
        Kind::Settings => envelope.settings_json,
    };
    let json = json.ok_or("is not valid")?;
    if !is_json(json.as_bytes()) {
        return Err("is not valid JSON");
    }
    Ok(Push {
        slot: slot.clone(),
        profile_name: clean_name(&envelope.profile_name),
        replace_epoch: envelope.replace_epoch,
        json,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn profile_keys_are_strict_and_map_to_their_own_place() {
        let longest = "a".repeat(MAX_PROFILE_KEY_BYTES);
        for key in ["personal", "work-2", "a_b", "0", &longest] {
            for kind in [Kind::Workspace, Kind::Settings] {
                let slot = Slot::new(kind, key).unwrap();
                assert_eq!(Slot::parse(slot.key().as_bytes()), Some(slot));
            }
        }
        let too_long = "a".repeat(MAX_PROFILE_KEY_BYTES + 1);
        for key in [
            "Work", "a/b", "..", ".", "a.b", "a b", "é", "a\0", "a\\b", &too_long,
        ] {
            assert_eq!(Slot::new(Kind::Workspace, key), None, "{key}");
            let key = format!("profiles/{key}/workspace");
            assert_eq!(Slot::parse(key.as_bytes()), None, "{key}");
        }
        for key in ["", GLOBAL] {
            assert_eq!(Slot::new(Kind::Workspace, key), None);
            assert_eq!(Slot::new(Kind::Settings, key).unwrap().key(), GLOBAL_KEY);
        }
        for key in [
            &b"workspace"[..],
            b"global/workspace",
            b"profiles/__global__/settings",
            b"profiles//settings",
            b"profiles/work",
            b"profiles/work/other",
            b"profiles/work/settings/x",
            b"profiles/work/settings\0",
            b"\xff",
        ] {
            assert_eq!(Slot::parse(key), None);
        }
    }

    #[test]
    fn envelopes_are_checked_against_their_key() {
        let push = Push {
            slot: Slot::new(Kind::Workspace, "work").unwrap(),
            profile_name: "Work \"1\"".into(),
            replace_epoch: 5,
            json: r#"{"spaces":["é"]}"#.into(),
        };
        let bytes = encode_envelope(&push).unwrap();
        let value: serde_json::Value = serde_json::from_slice(&bytes).unwrap();
        assert_eq!(value["profile_key"], "work");
        assert_eq!(value["workspace_json"], push.json);
        assert_eq!(decode_envelope(&push.slot, &bytes), Ok(push));

        let work = Slot::new(Kind::Workspace, "work").unwrap();
        let home = Slot::new(Kind::Workspace, "home").unwrap();
        let settings = Slot::new(Kind::Settings, "work").unwrap();
        assert_eq!(decode_envelope(&home, &bytes), Err("names another Profile"));
        assert_eq!(decode_envelope(&settings, &bytes), Err("is not valid"));
        for (bad, error) in [
            ("[]", "is not valid"),
            (
                r#"{"profile_key":"work","profile_name":"","workspace_json":"{"}"#,
                "is not valid JSON",
            ),
            (
                r#"{"profile_key":"work","profile_name":"","replace_epoch":18446744073709551615,"workspace_json":"1"}"#,
                "is not valid",
            ),
        ] {
            assert_eq!(decode_envelope(&work, bad.as_bytes()), Err(error));
        }
    }
}
