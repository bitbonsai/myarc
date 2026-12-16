//! Every `extern "C"` entry point, and the only module allowed `unsafe`.
//!
//! Contract for callers (Swift):
//! - Strings are NUL-terminated UTF-8. A NULL or non-UTF-8 argument returns an
//!   error rather than being read, except where the header marks it nullable.
//! - Byte buffers are `(pointer, length)`; a zero length may pass NULL.
//! - Handles come from the matching `*_new` / `*_from_json` and go back to the
//!   matching `*_free` exactly once. Each wraps a `Mutex`, so concurrent calls
//!   on one handle serialize instead of racing.
//! - Every `MyArcResult` goes to `myarc_result_free` exactly once, and every
//!   `out_error` string to `myarc_string_free`.
//! - Panics never cross the boundary: they come back as `"internal panic"`.

#![allow(clippy::missing_safety_doc)]

use std::ffi::{CStr, CString, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::ptr;
use std::sync::{Mutex, MutexGuard, PoisonError};

use myarc_boosts::BoostStore;
use myarc_feeds::FeedStore;
use myarc_workspace::Workspace;

use crate::{FfiResult, boosts_ffi, feeds_ffi, import_ffi, workspace_ffi};

/// Opaque to C. Holds one core model behind a lock.
pub struct Handle<T> {
    inner: Mutex<T>,
}

impl<T> Handle<T> {
    fn new(value: T) -> Self {
        Self {
            inner: Mutex::new(value),
        }
    }

    /// A panic while locked poisons the lock; the model is still memory
    /// safe, and keeping it lets Swift save the user's data.
    fn lock(&self) -> MutexGuard<'_, T> {
        self.inner.lock().unwrap_or_else(PoisonError::into_inner)
    }
}

pub type MyArcWorkspaceHandle = Handle<Workspace>;
pub type MyArcFeedsHandle = Handle<FeedStore>;
pub type MyArcBoostsHandle = Handle<BoostStore>;

/// Exactly one of `data` and `error` is non-NULL.
#[repr(C)]
#[derive(Debug)]
pub struct MyArcResult {
    pub data: *mut c_char,
    pub error: *mut c_char,
}

pub(crate) const PANIC_MESSAGE: &str = "internal panic";

fn c_string(text: String) -> *mut c_char {
    let text = if text.contains('\0') {
        text.replace('\0', "\u{FFFD}")
    } else {
        text
    };
    // No interior NUL is left, so this cannot fail.
    CString::new(text).map_or(ptr::null_mut(), CString::into_raw)
}

impl MyArcResult {
    fn ok(data: String) -> Self {
        Self {
            data: c_string(data),
            error: ptr::null_mut(),
        }
    }

    fn err(error: String) -> Self {
        Self {
            data: ptr::null_mut(),
            error: c_string(error),
        }
    }
}

/// Runs `body`, turning its result and any panic into a `MyArcResult`.
pub(crate) fn ffi_guard<F: FnOnce() -> FfiResult>(body: F) -> MyArcResult {
    match catch_unwind(AssertUnwindSafe(|| match body() {
        Ok(data) => MyArcResult::ok(data),
        Err(error) => MyArcResult::err(error),
    })) {
        Ok(result) => result,
        Err(_) => MyArcResult::err(String::from(PANIC_MESSAGE)),
    }
}

/// Runs a primitive-returning `body`, answering `fallback` on panic.
fn guard_value<T, F: FnOnce() -> T>(fallback: T, body: F) -> T {
    catch_unwind(AssertUnwindSafe(body)).unwrap_or(fallback)
}

unsafe fn str_arg<'a>(value: *const c_char, name: &str) -> Result<&'a str, String> {
    if value.is_null() {
        return Err(format!("{name} is NULL"));
    }
    // SAFETY: the caller passes a NUL-terminated string that outlives the call.
    let bytes = unsafe { CStr::from_ptr(value) };
    bytes
        .to_str()
        .map_err(|_| format!("{name} is not valid UTF-8"))
}

unsafe fn optional_str_arg<'a>(
    value: *const c_char,
    name: &str,
) -> Result<Option<&'a str>, String> {
    if value.is_null() {
        Ok(None)
    } else {
        // SAFETY: as for `str_arg`.
        unsafe { str_arg(value, name) }.map(Some)
    }
}

unsafe fn bytes_arg<'a>(value: *const u8, len: usize, name: &str) -> Result<&'a [u8], String> {
    if len == 0 {
        return Ok(&[]);
    }
    if value.is_null() {
        return Err(format!("{name} is NULL"));
    }
    if len > isize::MAX as usize {
        return Err(format!("{name} length is out of range"));
    }
    // SAFETY: the caller passes `len` readable bytes that outlive the call.
    Ok(unsafe { std::slice::from_raw_parts(value, len) })
}

unsafe fn handle_arg<'a, T>(handle: *const Handle<T>, name: &str) -> Result<&'a Handle<T>, String> {
    if handle.is_null() {
        return Err(format!("{name} is NULL"));
    }
    // SAFETY: the caller passes a live handle from the matching constructor.
    Ok(unsafe { &*handle })
}

unsafe fn set_out_error(out_error: *mut *mut c_char, error: String) {
    if !out_error.is_null() {
        // SAFETY: the caller passes NULL or a writable `char*` slot.
        unsafe { *out_error = c_string(error) };
    }
}

unsafe fn handle_from_json<T>(
    json: *const c_char,
    out_error: *mut *mut c_char,
    load: fn(&str) -> Result<T, String>,
) -> *mut Handle<T> {
    let outcome = catch_unwind(AssertUnwindSafe(|| {
        if !out_error.is_null() {
            // SAFETY: as for `set_out_error`.
            unsafe { *out_error = ptr::null_mut() };
        }
        // SAFETY: forwarded caller contract.
        match unsafe { str_arg(json, "json") }.and_then(load) {
            Ok(value) => Box::into_raw(Box::new(Handle::new(value))),
            Err(error) => {
                // SAFETY: forwarded caller contract.
                unsafe { set_out_error(out_error, error) };
                ptr::null_mut()
            }
        }
    }));
    match outcome {
        Ok(handle) => handle,
        Err(_) => {
            guard_value((), || {
                // SAFETY: forwarded caller contract.
                unsafe { set_out_error(out_error, String::from(PANIC_MESSAGE)) };
            });
            ptr::null_mut()
        }
    }
}

fn new_handle<T>(make: fn() -> T) -> *mut Handle<T> {
    catch_unwind(|| Box::into_raw(Box::new(Handle::new(make())))).unwrap_or(ptr::null_mut())
}

unsafe fn free_handle<T>(handle: *mut Handle<T>) {
    guard_value((), || {
        if handle.is_null() {
            return;
        }
        // SAFETY: the caller hands back a handle from the matching constructor once.
        drop(unsafe { Box::from_raw(handle) });
    });
}

// ---------------------------------------------------------------------------
// Memory

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_result_free(result: MyArcResult) {
    guard_value((), || {
        for text in [result.data, result.error] {
            if !text.is_null() {
                // SAFETY: both came from `CString::into_raw` and are freed once.
                drop(unsafe { CString::from_raw(text) });
            }
        }
    });
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_string_free(text: *mut c_char) {
    guard_value((), || {
        if !text.is_null() {
            // SAFETY: `text` came from `CString::into_raw` and is freed once.
            drop(unsafe { CString::from_raw(text) });
        }
    });
}

// ---------------------------------------------------------------------------
// Workspace lifecycle & persistence

#[unsafe(no_mangle)]
pub extern "C" fn myarc_workspace_new() -> *mut MyArcWorkspaceHandle {
    new_handle(Workspace::default)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_workspace_from_json(
    json: *const c_char,
    out_error: *mut *mut c_char,
) -> *mut MyArcWorkspaceHandle {
    // SAFETY: forwarded caller contract.
    unsafe { handle_from_json(json, out_error, workspace_ffi::workspace_from_json) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_workspace_free(handle: *mut MyArcWorkspaceHandle) {
    // SAFETY: forwarded caller contract.
    unsafe { free_handle(handle) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_workspace_encode_json(
    handle: *const MyArcWorkspaceHandle,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let handle = unsafe { handle_arg(handle, "handle") }?;
        Ok(workspace_ffi::encode_json(&handle.lock()))
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_workspace_merge_json(
    base_json_nullable: *const c_char,
    local_json: *const c_char,
    remote_json: *const c_char,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (base, local, remote) = unsafe {
            (
                optional_str_arg(base_json_nullable, "base_json")?,
                str_arg(local_json, "local_json")?,
                str_arg(remote_json, "remote_json")?,
            )
        };
        workspace_ffi::merge_json(base, local, remote)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_workspace_sidebar_snapshot(
    handle: *const MyArcWorkspaceHandle,
    window_id: u64,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let handle = unsafe { handle_arg(handle, "handle") }?;
        workspace_ffi::sidebar_snapshot(&handle.lock(), window_id)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_workspace_dispatch(
    handle: *mut MyArcWorkspaceHandle,
    command_json: *const c_char,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (handle, command) = unsafe {
            (
                handle_arg(handle, "handle")?,
                str_arg(command_json, "command_json")?,
            )
        };
        workspace_ffi::dispatch(&mut handle.lock(), command)
    })
}

// ---------------------------------------------------------------------------
// Stateless workspace helpers

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_parse_title_badge(title: *const c_char) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let title = unsafe { str_arg(title, "title") }?;
        workspace_ffi::parse_title_badge(title)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_peek_route(request_json: *const c_char) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let request = unsafe { str_arg(request_json, "request_json") }?;
        workspace_ffi::peek_route(request)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_command_bar_actions(query_json: *const c_char) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let query = unsafe { str_arg(query_json, "query_json") }?;
        workspace_ffi::command_bar_actions(query)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_clear_unpinned(request_json: *const c_char) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let request = unsafe { str_arg(request_json, "request_json") }?;
        workspace_ffi::clear_unpinned(request)
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn myarc_split_expand_ratio(current_ratio: f64, focused_pane: u32) -> f64 {
    guard_value(0.5, || {
        workspace_ffi::split_expand_ratio(current_ratio, focused_pane)
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn myarc_blocker_level_for(on: bool, default_level: i32) -> i32 {
    guard_value(default_level, || {
        workspace_ffi::blocker_level_for(on, default_level)
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn myarc_blocker_switch_state(level: i32) -> i32 {
    guard_value(0, || workspace_ffi::blocker_switch_state(level))
}

// ---------------------------------------------------------------------------
// Feeds

#[unsafe(no_mangle)]
pub extern "C" fn myarc_feeds_new() -> *mut MyArcFeedsHandle {
    new_handle(FeedStore::new)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_from_json(
    json: *const c_char,
    out_error: *mut *mut c_char,
) -> *mut MyArcFeedsHandle {
    // SAFETY: forwarded caller contract.
    unsafe { handle_from_json(json, out_error, feeds_ffi::feeds_from_json) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_free(handle: *mut MyArcFeedsHandle) {
    // SAFETY: forwarded caller contract.
    unsafe { free_handle(handle) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_encode_json(handle: *const MyArcFeedsHandle) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let handle = unsafe { handle_arg(handle, "handle") }?;
        Ok(feeds_ffi::encode_json(&handle.lock()))
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_merge_json(
    base_json_nullable: *const c_char,
    local_json: *const c_char,
    remote_json: *const c_char,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (base, local, remote) = unsafe {
            (
                optional_str_arg(base_json_nullable, "base_json")?,
                str_arg(local_json, "local_json")?,
                str_arg(remote_json, "remote_json")?,
            )
        };
        feeds_ffi::merge_json(base, local, remote)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_dispatch(
    handle: *mut MyArcFeedsHandle,
    command_json: *const c_char,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (handle, command) = unsafe {
            (
                handle_arg(handle, "handle")?,
                str_arg(command_json, "command_json")?,
            )
        };
        feeds_ffi::dispatch(&mut handle.lock(), command)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_looks_like_feed(
    content_type: *const c_char,
    prefix: *const u8,
    prefix_len: usize,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (content_type, prefix) = unsafe {
            (
                optional_str_arg(content_type, "content_type")?,
                bytes_arg(prefix, prefix_len, "prefix")?,
            )
        };
        feeds_ffi::looks_like_feed(content_type.unwrap_or_default(), prefix)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_parse_and_render(
    handle: *mut MyArcFeedsHandle,
    bytes: *const u8,
    len: usize,
    request_url: *const c_char,
    options_json: *const c_char,
    now_secs: u64,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (handle, bytes, request_url, options) = unsafe {
            (
                handle_arg(handle, "handle")?,
                bytes_arg(bytes, len, "bytes")?,
                optional_str_arg(request_url, "request_url")?,
                optional_str_arg(options_json, "options_json")?,
            )
        };
        feeds_ffi::parse_and_render(&mut handle.lock(), bytes, request_url, options, now_secs)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_discover_html(
    html: *const u8,
    len: usize,
    page_url: *const c_char,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (html, page_url) = unsafe {
            (
                bytes_arg(html, len, "html")?,
                str_arg(page_url, "page_url")?,
            )
        };
        feeds_ffi::discover_html(html, page_url)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_parse_opml(xml: *const u8, len: usize) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let xml = unsafe { bytes_arg(xml, len, "xml") }?;
        feeds_ffi::parse_opml(xml)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_feeds_export_opml(handle: *const MyArcFeedsHandle) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let handle = unsafe { handle_arg(handle, "handle") }?;
        Ok(feeds_ffi::export(&handle.lock()))
    })
}

// ---------------------------------------------------------------------------
// Boosts

#[unsafe(no_mangle)]
pub extern "C" fn myarc_boosts_new() -> *mut MyArcBoostsHandle {
    new_handle(BoostStore::new)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_boosts_from_json(
    json: *const c_char,
    out_error: *mut *mut c_char,
) -> *mut MyArcBoostsHandle {
    // SAFETY: forwarded caller contract.
    unsafe { handle_from_json(json, out_error, boosts_ffi::boosts_from_json) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_boosts_free(handle: *mut MyArcBoostsHandle) {
    // SAFETY: forwarded caller contract.
    unsafe { free_handle(handle) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_boosts_encode_json(handle: *const MyArcBoostsHandle) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let handle = unsafe { handle_arg(handle, "handle") }?;
        Ok(boosts_ffi::encode_json(&handle.lock()))
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_boosts_dispatch(
    handle: *mut MyArcBoostsHandle,
    command_json: *const c_char,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (handle, command) = unsafe {
            (
                handle_arg(handle, "handle")?,
                str_arg(command_json, "command_json")?,
            )
        };
        boosts_ffi::dispatch(&mut handle.lock(), command)
    })
}

// ---------------------------------------------------------------------------
// Arc import

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_import_arc_preview(
    handle: *const MyArcWorkspaceHandle,
    sidebar_json_bytes: *const u8,
    len: usize,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (handle, bytes) = unsafe {
            (
                handle_arg(handle, "handle")?,
                bytes_arg(sidebar_json_bytes, len, "sidebar_json_bytes")?,
            )
        };
        import_ffi::arc_preview(&handle.lock(), bytes)
    })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn myarc_import_arc_apply(
    handle: *mut MyArcWorkspaceHandle,
    sidebar_json_bytes: *const u8,
    len: usize,
    is_new_profile: bool,
) -> MyArcResult {
    ffi_guard(|| {
        // SAFETY: forwarded caller contract.
        let (handle, bytes) = unsafe {
            (
                handle_arg(handle, "handle")?,
                bytes_arg(sidebar_json_bytes, len, "sidebar_json_bytes")?,
            )
        };
        import_ffi::arc_apply(&mut handle.lock(), bytes, is_new_profile)
    })
}

#[cfg(test)]
#[path = "ffi_tests.rs"]
mod tests;
