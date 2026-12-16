/*
 * myarc_ipados.h — C ABI of MyArcCore, the Rust core for myArc on iPadOS.
 *
 * Memory and error convention:
 * - Strings are NUL-terminated UTF-8. A NULL or non-UTF-8 argument returns an
 *   error unless the parameter name ends in `_nullable` or the comment says
 *   NULL is allowed.
 * - Byte buffers are (pointer, length); a zero length may pass NULL.
 * - Every MyArcResult must go to myarc_result_free() exactly once. Exactly one
 *   of `data` and `error` is non-NULL.
 * - Strings written to `out_error` must go to myarc_string_free().
 * - Handles from *_new() / *_from_json() go to the matching *_free() exactly
 *   once. Each handle serializes concurrent calls behind a lock, but callers
 *   must finish all in-flight calls on a handle before freeing it (the lock
 *   serializes operations, not destruction).
 * - Rust panics never cross this boundary: MyArcResult functions return
 *   "internal panic", constructors return NULL (and set *out_error to
 *   "internal panic" when non-NULL), free functions are no-ops, and primitive
 *   helpers return safe fallbacks (myarc_split_expand_ratio -> 0.5,
 *   myarc_blocker_level_for -> default_level, myarc_blocker_switch_state -> 0).
 *
 * Command payloads are JSON objects tagged by "op" with camelCase keys; see
 * crates/ipados-ffi/src/{workspace,feeds,boosts}_ffi.rs for every variant.
 */

#ifndef MYARC_IPADOS_H
#define MYARC_IPADOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MyArcWorkspaceHandle MyArcWorkspaceHandle;
typedef struct MyArcFeedsHandle MyArcFeedsHandle;
typedef struct MyArcBoostsHandle MyArcBoostsHandle;

typedef struct {
  char* data;  /* Non-NULL UTF-8 payload (usually JSON) on success; NULL on error */
  char* error; /* Non-NULL UTF-8 error message on failure; NULL on success */
} MyArcResult;

void myarc_result_free(MyArcResult result);
void myarc_string_free(char* string);

/* Workspace lifecycle & persistence. JSON is the desktop workspace file shape. */
MyArcWorkspaceHandle* myarc_workspace_new(void);
/* Returns NULL on failure and, when out_error is not NULL, sets *out_error. */
MyArcWorkspaceHandle* myarc_workspace_from_json(const char* json, char** out_error);
void myarc_workspace_free(MyArcWorkspaceHandle* handle);
MyArcResult myarc_workspace_encode_json(const MyArcWorkspaceHandle* handle);
/* -> {"snapshot_json": "...", "report": {"remapped_spaces", "remapped_folders",
 *     "remapped_items", "conflicts_resolved"}} */
MyArcResult myarc_workspace_merge_json(const char* base_json_nullable,
                                       const char* local_json,
                                       const char* remote_json);
MyArcResult myarc_workspace_sidebar_snapshot(const MyArcWorkspaceHandle* handle,
                                             uint64_t window_id);
MyArcResult myarc_workspace_dispatch(MyArcWorkspaceHandle* handle,
                                     const char* command_json);

/* Stateless workspace helpers. */
/* -> {"kind": "none"|"dot"|"count", "count": 0, "formatted": ""} */
MyArcResult myarc_parse_title_badge(const char* title);
/* -> {"disposition": "peek"|"currentTab"|"newTab"} */
MyArcResult myarc_peek_route(const char* request_json);
/* -> {"actions": [{"action", "spaceId"?, "command"?, "title", "shortcut", "strong"}]} */
MyArcResult myarc_command_bar_actions(const char* query_json);
/* -> {"close": [u64], "selectedAfter"?: u64} */
MyArcResult myarc_clear_unpinned(const char* request_json);
double myarc_split_expand_ratio(double current_ratio, uint32_t focused_pane);
int32_t myarc_blocker_level_for(bool on, int32_t default_level);
/* 0 = unknown, 1 = off, 2 = on */
int32_t myarc_blocker_switch_state(int32_t level);

/* Feeds. */
MyArcFeedsHandle* myarc_feeds_new(void);
/* Returns NULL on failure and, when out_error is not NULL, sets *out_error. */
MyArcFeedsHandle* myarc_feeds_from_json(const char* json, char** out_error);
void myarc_feeds_free(MyArcFeedsHandle* handle);
MyArcResult myarc_feeds_encode_json(const MyArcFeedsHandle* handle);
/* -> {"snapshot_json": "...", "report": {"subscriptions_added",
 *     "subscriptions_removed", "conflicts_resolved"}} */
MyArcResult myarc_feeds_merge_json(const char* base_json_nullable,
                                   const char* local_json,
                                   const char* remote_json);
MyArcResult myarc_feeds_dispatch(MyArcFeedsHandle* handle, const char* command_json);
/* content_type may be NULL. -> {"kind": "rss"|"atom"|"jsonFeed"|null} */
MyArcResult myarc_feeds_looks_like_feed(const char* content_type,
                                        const uint8_t* prefix,
                                        size_t prefix_len);
/* request_url and options_json may be NULL.
 * -> {"feed": {...}, "html": "...", "unreadCount": u32|null} */
MyArcResult myarc_feeds_parse_and_render(MyArcFeedsHandle* handle,
                                         const uint8_t* bytes,
                                         size_t len,
                                         const char* request_url,
                                         const char* options_json,
                                         uint64_t now_secs);
/* -> {"feeds": [{"url", "title", "kind"}]} */
MyArcResult myarc_feeds_discover_html(const uint8_t* html, size_t len, const char* page_url);
/* -> {"entries": [{"feedUrl", "title", "siteUrl", "folder"}]} */
MyArcResult myarc_feeds_parse_opml(const uint8_t* xml, size_t len);
/* -> OPML XML document (not JSON) */
MyArcResult myarc_feeds_export_opml(const MyArcFeedsHandle* handle);

/* Boosts. */
MyArcBoostsHandle* myarc_boosts_new(void);
/* Returns NULL on failure and, when out_error is not NULL, sets *out_error. */
MyArcBoostsHandle* myarc_boosts_from_json(const char* json, char** out_error);
void myarc_boosts_free(MyArcBoostsHandle* handle);
MyArcResult myarc_boosts_encode_json(const MyArcBoostsHandle* handle);
MyArcResult myarc_boosts_dispatch(MyArcBoostsHandle* handle, const char* command_json);

/* Arc import from StorableSidebar.json. Both return the import preview. */
MyArcResult myarc_import_arc_preview(const MyArcWorkspaceHandle* handle,
                                     const uint8_t* sidebar_json_bytes,
                                     size_t len);
MyArcResult myarc_import_arc_apply(MyArcWorkspaceHandle* handle,
                                   const uint8_t* sidebar_json_bytes,
                                   size_t len,
                                   bool is_new_profile);

#ifdef __cplusplus
}
#endif

#endif /* MYARC_IPADOS_H */
