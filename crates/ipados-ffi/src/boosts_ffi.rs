//! Boost store lifecycle and commands. Boosts are pure CSS; nothing here runs
//! page script, and imported script payloads stay inert.

use myarc_boosts::{
    BoostAppearance, BoostPalette, BoostStore, ColorMode, FontPreset, TextTransform,
    decode_snapshot, encode_boost, encode_snapshot, sanitize_css,
};
use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::dto::{Changed, OK};
use crate::{FfiResult, now_secs, parse_command, to_json};

pub fn boosts_from_json(json: &str) -> Result<BoostStore, String> {
    let snapshot = decode_snapshot(json.as_bytes()).map_err(|error| error.to_string())?;
    BoostStore::from_snapshot(snapshot).map_err(|error| error.to_string())
}

pub fn encode_json(store: &BoostStore) -> String {
    encode_snapshot(&store.snapshot())
}

#[derive(Clone, Copy, Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PaletteDto {
    background: u32,
    text: u32,
    accent: u32,
    contrast: u8,
    brightness: u8,
    saturation: u8,
    tint_strength: u8,
}

/// Appearance as the Boost card edits it. Enum values use the core's own
/// names (`ColorMode::as_str`, `FontPreset::as_str`, `TextTransform::as_str`).
#[derive(Clone, Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AppearanceDto {
    #[serde(default)]
    color_mode: Option<String>,
    #[serde(default)]
    palette: Option<PaletteDto>,
    #[serde(default)]
    font: Option<String>,
    #[serde(default)]
    text_scale_pct: Option<u16>,
    #[serde(default)]
    text_transform: Option<String>,
}

impl AppearanceDto {
    fn into_appearance(self) -> Result<BoostAppearance, String> {
        let defaults = BoostAppearance::default();
        Ok(BoostAppearance {
            color_mode: match self.color_mode {
                Some(mode) => {
                    ColorMode::parse(&mode).ok_or_else(|| format!("unknown colorMode {mode:?}"))?
                }
                None => defaults.color_mode,
            },
            palette: self.palette.map(|p| BoostPalette {
                background: p.background,
                text: p.text,
                accent: p.accent,
                contrast: p.contrast,
                brightness: p.brightness,
                saturation: p.saturation,
                tint_strength: p.tint_strength,
            }),
            font: match self.font {
                Some(font) => {
                    FontPreset::parse(&font).ok_or_else(|| format!("unknown font {font:?}"))?
                }
                None => defaults.font,
            },
            text_scale_pct: self.text_scale_pct.unwrap_or(defaults.text_scale_pct),
            text_transform: match self.text_transform {
                Some(transform) => TextTransform::parse(&transform)
                    .ok_or_else(|| format!("unknown textTransform {transform:?}"))?,
                None => defaults.text_transform,
            },
        })
    }
}

/// One Boost store command, tagged by `op`.
#[derive(Debug, Deserialize)]
#[serde(tag = "op", rename_all = "camelCase", rename_all_fields = "camelCase")]
pub enum BoostsCommand {
    List,
    ListForOrigin {
        origin: String,
        #[serde(default)]
        is_subframe: bool,
    },
    Create {
        name: String,
        origins: Vec<String>,
        #[serde(default)]
        now_secs: Option<u64>,
    },
    /// Changes only the fields given, all or nothing.
    Update {
        boost_id: u64,
        #[serde(default)]
        now_secs: Option<u64>,
        #[serde(default)]
        name: Option<String>,
        #[serde(default)]
        origins: Option<Vec<String>>,
        #[serde(default)]
        include_subdomains: Option<bool>,
        #[serde(default)]
        apply_to_subframes: Option<bool>,
        #[serde(default)]
        appearance: Option<AppearanceDto>,
        #[serde(default)]
        hidden_selectors: Option<Vec<String>>,
        #[serde(default)]
        custom_css: Option<String>,
    },
    SetEnabled {
        boost_id: u64,
        enabled: bool,
        #[serde(default)]
        now_secs: Option<u64>,
    },
    SetGlobalEnabled {
        enabled: bool,
    },
    Delete {
        boost_id: u64,
    },
    CompileForOrigin {
        origin: String,
        #[serde(default)]
        is_subframe: bool,
    },
    SanitizeCss {
        css: String,
    },
}

/// A Boost in the snapshot codec's own JSON shape.
fn boost_value(boost: &myarc_boosts::Boost) -> Result<Value, String> {
    serde_json::from_str(&encode_boost(boost))
        .map_err(|error| format!("cannot encode Boost: {error}"))
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct ListReply {
    global_enabled: bool,
    boosts: Vec<Value>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct CreatedReply {
    boost_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct UpdatedReply {
    changed: bool,
    boost: Value,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct CssReply {
    css: String,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct FindingDto {
    line: usize,
    reason: String,
    message: String,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SanitizeReply {
    sanitized: String,
    findings: Vec<FindingDto>,
}

fn text<E: ToString>(error: E) -> String {
    error.to_string()
}

fn list(store: &BoostStore, boosts: Vec<&myarc_boosts::Boost>) -> FfiResult {
    to_json(&ListReply {
        global_enabled: store.global_enabled(),
        boosts: boosts
            .into_iter()
            .map(boost_value)
            .collect::<Result<_, _>>()?,
    })
}

pub fn dispatch(store: &mut BoostStore, command_json: &str) -> FfiResult {
    let command: BoostsCommand = parse_command(command_json)?;
    match command {
        BoostsCommand::List => list(store, store.boosts().iter().collect()),
        BoostsCommand::ListForOrigin {
            origin,
            is_subframe,
        } => list(store, store.matching_boosts(&origin, is_subframe)),
        BoostsCommand::Create {
            name,
            origins,
            now_secs: now,
        } => {
            let origins: Vec<&str> = origins.iter().map(String::as_str).collect();
            let boost_id = store
                .create_boost(&name, &origins, now.unwrap_or_else(now_secs))
                .map_err(text)?;
            to_json(&CreatedReply { boost_id })
        }
        BoostsCommand::Update {
            boost_id,
            now_secs: now,
            name,
            origins,
            include_subdomains,
            apply_to_subframes,
            appearance,
            hidden_selectors,
            custom_css,
        } => {
            let now = now.unwrap_or_else(now_secs);
            // Edit a copy so a rejected field leaves the store unchanged.
            let mut draft = store.clone();
            let current = draft
                .boost(boost_id)
                .cloned()
                .ok_or_else(|| myarc_boosts::BoostsError::UnknownBoost(boost_id).to_string())?;
            let mut changed = false;
            if let Some(name) = name {
                changed |= draft.rename_boost(boost_id, &name, now).map_err(text)?;
            }
            if origins.is_some() || include_subdomains.is_some() || apply_to_subframes.is_some() {
                let origins = origins.unwrap_or_else(|| current.origins.clone());
                let origins: Vec<&str> = origins.iter().map(String::as_str).collect();
                changed |= draft
                    .set_scope(
                        boost_id,
                        &origins,
                        include_subdomains.unwrap_or(current.include_subdomains),
                        apply_to_subframes.unwrap_or(current.apply_to_subframes),
                        now,
                    )
                    .map_err(text)?;
            }
            if let Some(appearance) = appearance {
                changed |= draft
                    .set_appearance(boost_id, appearance.into_appearance()?, now)
                    .map_err(text)?;
            }
            if let Some(selectors) = hidden_selectors.filter(|s| *s != current.hidden_selectors) {
                draft.clear_hidden_selectors(boost_id, now).map_err(text)?;
                for selector in &selectors {
                    draft
                        .add_hidden_selector(boost_id, selector, now)
                        .map_err(text)?;
                }
                changed = true;
            }
            if let Some(css) = custom_css {
                changed |= draft.set_custom_css(boost_id, &css, now).map_err(text)?;
            }
            let boost =
                boost_value(draft.boost(boost_id).ok_or_else(|| {
                    myarc_boosts::BoostsError::UnknownBoost(boost_id).to_string()
                })?)?;
            *store = draft;
            to_json(&UpdatedReply { changed, boost })
        }
        BoostsCommand::SetEnabled {
            boost_id,
            enabled,
            now_secs: now,
        } => to_json(&Changed {
            changed: store
                .set_enabled(boost_id, enabled, now.unwrap_or_else(now_secs))
                .map_err(text)?,
        }),
        BoostsCommand::SetGlobalEnabled { enabled } => to_json(&Changed {
            changed: store.set_global_enabled(enabled),
        }),
        BoostsCommand::Delete { boost_id } => {
            store.delete_boost(boost_id).map_err(text)?;
            to_json(&OK)
        }
        BoostsCommand::CompileForOrigin {
            origin,
            is_subframe,
        } => to_json(&CssReply {
            css: store.compile_for_origin(&origin, is_subframe),
        }),
        BoostsCommand::SanitizeCss { css } => {
            let result = sanitize_css(&css);
            to_json(&SanitizeReply {
                sanitized: result.sanitized,
                findings: result
                    .findings
                    .iter()
                    .map(|finding| FindingDto {
                        line: finding.line,
                        reason: crate::workspace_ffi::variant_name(&finding.reason),
                        message: finding.reason.to_string(),
                    })
                    .collect(),
            })
        }
    }
}
