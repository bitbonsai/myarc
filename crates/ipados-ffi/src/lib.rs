#![deny(unsafe_code)]

//! C ABI for the iPadOS app. `ffi` holds every `extern "C"` entry point and is
//! the only module allowed `unsafe`: it checks pointers and UTF-8, catches
//! panics and hands safe Rust values to the `*_ffi` modules, which call the
//! core crates and answer with JSON. The C declarations are in
//! `include/myarc_ipados.h`; `tools/build_ipados_xcframework.sh` packages
//! the static library as `MyArcCore.xcframework`.

pub mod boosts_ffi;
pub mod dto;
pub mod feeds_ffi;
#[allow(unsafe_code)]
pub mod ffi;
pub mod import_ffi;
pub mod workspace_ffi;

use serde::Serialize;
use serde::de::DeserializeOwned;

/// Largest command or request JSON accepted from Swift. Snapshots go through
/// their codecs, which carry their own, larger bounds.
pub const MAX_COMMAND_BYTES: usize = 1024 * 1024;

/// The body of an entry point: a UTF-8 payload or an actionable error.
pub type FfiResult = Result<String, String>;

pub(crate) fn to_json<T: Serialize>(value: &T) -> FfiResult {
    serde_json::to_string(value).map_err(|error| format!("cannot encode response: {error}"))
}

pub(crate) fn parse_command<T: DeserializeOwned>(json: &str) -> Result<T, String> {
    if json.len() > MAX_COMMAND_BYTES {
        return Err(format!(
            "command JSON is {} bytes; the limit is {MAX_COMMAND_BYTES} bytes",
            json.len()
        ));
    }
    serde_json::from_str(json).map_err(|error| format!("invalid command JSON: {error}"))
}

/// Wall-clock seconds, for commands that leave `nowSecs` out.
pub(crate) fn now_secs() -> u64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |elapsed| elapsed.as_secs())
}
