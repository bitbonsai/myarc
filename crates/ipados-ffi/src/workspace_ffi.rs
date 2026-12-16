//! Workspace lifecycle, typed command dispatch and the stateless helpers.

use myarc_workspace::archive::{ArchiveCandidate, ArchiveInterval, ArchivePolicy, decide_archive};
use myarc_workspace::command_bar::{self, Action, Context, Selected};
use myarc_workspace::json_codec::{decode_workspace_json, encode_workspace_json};
use myarc_workspace::merge::merge_snapshots;
use myarc_workspace::peek::{
    ClickModifier, Disposition, NavigationRequest, PeekSettings, SiteRef, SourceKind,
};
use myarc_workspace::tab_ops::{ClearCandidate, clear_unpinned as decide_clear};
use myarc_workspace::title_badge::{TitleBadge, format_badge_count, parse_title_badge as parse};
use myarc_workspace::{
    DEFAULT_PROFILE_ID, Placement, SpaceTheme, Workspace, WorkspaceSnapshot, blocker, split,
};
use serde::{Deserialize, Serialize};

use crate::dto::{
    ArchivedTabDto, BadgeModeDto, Changed, DropTargetDto, FolderDeletionDto, IconDto,
    MergeResponse, OK, PlacementDto, SideDto, SidebarDto, SpaceDeletionDto, SplitDto, ThemeDto,
    WorkspaceMergeReportDto,
};
use crate::{FfiResult, parse_command, to_json};

fn decode_snapshot(json: &str) -> Result<WorkspaceSnapshot, String> {
    decode_workspace_json(json.as_bytes()).map_err(|error| error.to_string())
}

/// Loads a workspace from the native file's JSON, with every codec and model
/// check the desktop browser runs.
pub fn workspace_from_json(json: &str) -> Result<Workspace, String> {
    Workspace::from_snapshot(decode_snapshot(json)?).map_err(|error| error.to_string())
}

pub fn encode_json(workspace: &Workspace) -> String {
    encode_workspace_json(&workspace.snapshot())
}

pub fn merge_json(base: Option<&str>, local: &str, remote: &str) -> FfiResult {
    let base = base.map(decode_snapshot).transpose()?;
    let local = decode_snapshot(local)?;
    let remote = decode_snapshot(remote)?;
    let outcome =
        merge_snapshots(base.as_ref(), &local, &remote).map_err(|error| error.to_string())?;
    to_json(&MergeResponse {
        snapshot_json: encode_workspace_json(&outcome.snapshot),
        report: WorkspaceMergeReportDto {
            remapped_spaces: outcome.report.remapped_spaces,
            remapped_folders: outcome.report.remapped_folders,
            remapped_items: outcome.report.remapped_items,
            conflicts_resolved: outcome.report.conflicts_resolved,
        },
    })
}

pub fn sidebar_snapshot(workspace: &Workspace, window_id: u64) -> FfiResult {
    let snapshot = workspace
        .sidebar_snapshot(window_id)
        .map_err(|error| error.to_string())?;
    to_json(&SidebarDto::from(&snapshot))
}

/// One mutation of the workspace, tagged by `op`.
#[derive(Debug, Deserialize)]
#[serde(tag = "op", rename_all = "camelCase", rename_all_fields = "camelCase")]
pub enum WorkspaceCommand {
    CreateSpace {
        name: String,
        #[serde(default)]
        icon: Option<IconDto>,
        #[serde(default)]
        theme: Option<ThemeDto>,
    },
    RenameSpace {
        space_id: u64,
        name: String,
    },
    SetSpaceIcon {
        space_id: u64,
        #[serde(default)]
        icon: Option<IconDto>,
    },
    SetSpaceTheme {
        space_id: u64,
        #[serde(default)]
        color: Option<u32>,
        #[serde(default)]
        opacity: Option<u8>,
        #[serde(default)]
        color2: Option<u32>,
        #[serde(default)]
        grain: Option<u8>,
        #[serde(default)]
        angle: Option<u16>,
    },
    DeleteSpace {
        space_id: u64,
        /// Wall-clock seconds to archive the Space's Today tabs at; leave out
        /// to drop them.
        #[serde(default)]
        archive_at_secs: Option<u64>,
    },
    MoveSpaceBefore {
        space_id: u64,
        #[serde(default)]
        before_space_id: Option<u64>,
    },
    CreateWindow {
        space_id: u64,
    },
    CloseWindow {
        window_id: u64,
    },
    SelectSpace {
        window_id: u64,
        space_id: u64,
    },
    SelectItem {
        window_id: u64,
        #[serde(default)]
        item_id: Option<u64>,
    },
    SelectItemInItsSpace {
        window_id: u64,
        item_id: u64,
    },
    SetPinsCollapsed {
        window_id: u64,
        collapsed: bool,
    },
    AddTemporaryItem {
        space_id: u64,
    },
    AddPinUrl {
        space_id: u64,
        url: String,
        title: String,
        #[serde(default)]
        name: Option<String>,
    },
    SetPlacement {
        item_id: u64,
        placement: PlacementDto,
        #[serde(default)]
        canonical_url: Option<String>,
    },
    SetCanonicalUrl {
        item_id: u64,
        url: String,
    },
    SetTitle {
        item_id: u64,
        title: String,
    },
    RenameItem {
        item_id: u64,
        name: String,
    },
    SetUnreadBadgeMode {
        item_id: u64,
        mode: BadgeModeDto,
    },
    SetTemporaryPage {
        item_id: u64,
        url: String,
        title: String,
    },
    LiveTabClosed {
        item_id: u64,
    },
    RemoveSavedItem {
        item_id: u64,
    },
    UnsaveItem {
        item_id: u64,
        keep_live_tab: bool,
        /// Space the live tab stays in; defaults to the Pin's Space, or the
        /// first window's Space for a Favorite.
        #[serde(default)]
        live_space_id: Option<u64>,
    },
    MoveItemBefore {
        item_id: u64,
        #[serde(default)]
        before_item_id: Option<u64>,
    },
    MoveItemsToSpace {
        item_ids: Vec<u64>,
        target_space_id: u64,
    },
    CreateFolder {
        space_id: u64,
        #[serde(default)]
        parent_id: Option<u64>,
        name: String,
    },
    RenameFolder {
        folder_id: u64,
        name: String,
    },
    SetFolderOpen {
        folder_id: u64,
        open: bool,
    },
    MoveFolder {
        folder_id: u64,
        #[serde(default)]
        parent_id: Option<u64>,
        #[serde(default)]
        before_folder_id: Option<u64>,
    },
    MovePinToFolder {
        item_id: u64,
        #[serde(default)]
        folder_id: Option<u64>,
        #[serde(default)]
        before_item_id: Option<u64>,
    },
    DeleteFolder {
        folder_id: u64,
        #[serde(default)]
        archive_at_secs: Option<u64>,
    },
    DropItem {
        window_id: u64,
        item_id: u64,
        target: DropTargetDto,
        #[serde(default)]
        page_url: Option<String>,
    },
    CreateSplit {
        left_item_id: u64,
        right_item_id: u64,
    },
    ReopenSplit {
        left_item_id: u64,
        right_item_id: u64,
        /// Side `leftItemId` held before it closed.
        side: SideDto,
    },
    SeparateSplit {
        item_id: u64,
    },
    SwapSplit {
        item_id: u64,
    },
    AutoArchive {
        elapsed_secs: u64,
        now_secs: u64,
        #[serde(default)]
        selected_ids: Vec<u64>,
        #[serde(default)]
        media_playing_ids: Vec<u64>,
    },
    SetArchiveInterval {
        seconds: u64,
    },
    ArchiveClosedTab {
        item_id: u64,
        #[serde(default)]
        space_id: Option<u64>,
        url: String,
        title: String,
        now_secs: u64,
    },
    ArchivedTabs {
        now_secs: u64,
    },
    RemoveArchivedTab {
        item_id: u64,
    },
    ClearArchivedTabs,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SpaceIdReply {
    space_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct WindowIdReply {
    window_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct ItemIdReply {
    item_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct FolderIdReply {
    folder_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct CreatedReply {
    created: bool,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SplitReply {
    split: Option<SplitDto>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct AutoArchiveReply {
    archived_ids: Vec<u64>,
    /// Browser-open seconds until the next item falls due, if any.
    next_wake_secs: Option<u64>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct ArchivedReply {
    archived: bool,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct ArchivedTabsReply {
    tabs: Vec<ArchivedTabDto>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct RemovedReply {
    removed: usize,
}

fn text<E: ToString>(error: E) -> String {
    error.to_string()
}

pub fn dispatch(workspace: &mut Workspace, command_json: &str) -> FfiResult {
    let command: WorkspaceCommand = parse_command(command_json)?;
    run(workspace, command)
}

fn changed(changed: bool) -> FfiResult {
    to_json(&Changed { changed })
}

fn done(result: Result<(), myarc_workspace::WorkspaceError>) -> FfiResult {
    result.map_err(text)?;
    to_json(&OK)
}

pub fn run(workspace: &mut Workspace, command: WorkspaceCommand) -> FfiResult {
    use WorkspaceCommand as C;
    match command {
        C::CreateSpace { name, icon, theme } => {
            let space_id = workspace
                .create_styled_space(
                    DEFAULT_PROFILE_ID,
                    &name,
                    icon.map(Into::into),
                    theme.map(Into::into),
                )
                .map_err(text)?;
            to_json(&SpaceIdReply { space_id })
        }
        C::RenameSpace { space_id, name } => {
            workspace.rename_space(space_id, &name).map_err(text)?;
            to_json(&OK)
        }
        C::SetSpaceIcon { space_id, icon } => changed(
            workspace
                .set_space_icon(space_id, icon.map(Into::into))
                .map_err(text)?,
        ),
        C::SetSpaceTheme {
            space_id,
            color,
            opacity,
            color2,
            grain,
            angle,
        } => {
            let theme = color.map(|color| SpaceTheme {
                color,
                opacity: opacity.unwrap_or(myarc_workspace::MAX_SPACE_THEME_OPACITY),
            });
            changed(
                workspace
                    .set_space_theme_extended(space_id, theme, color2, grain.unwrap_or(0), angle)
                    .map_err(text)?,
            )
        }
        C::DeleteSpace {
            space_id,
            archive_at_secs,
        } => {
            let deletion = workspace
                .delete_space(space_id, archive_at_secs)
                .map_err(text)?;
            to_json(&SpaceDeletionDto::from(deletion))
        }
        C::MoveSpaceBefore {
            space_id,
            before_space_id,
        } => done(workspace.move_space_before(space_id, before_space_id)),
        C::CreateWindow { space_id } => {
            let window_id = workspace.create_window(space_id).map_err(text)?;
            to_json(&WindowIdReply { window_id })
        }
        C::CloseWindow { window_id } => done(workspace.close_window(window_id)),
        C::SelectSpace {
            window_id,
            space_id,
        } => done(workspace.select_space(window_id, space_id)),
        C::SelectItem { window_id, item_id } => match item_id {
            Some(item_id) => done(workspace.select_item(window_id, item_id)),
            None => Err(String::from(
                "selectItem needs an itemId; the workspace clears selections itself when items close",
            )),
        },
        C::SelectItemInItsSpace { window_id, item_id } => {
            done(workspace.select_item_in_its_space(window_id, item_id))
        }
        C::SetPinsCollapsed {
            window_id,
            collapsed,
        } => done(workspace.set_pins_collapsed(window_id, collapsed)),
        C::AddTemporaryItem { space_id } => {
            let item_id = workspace.add_temporary_item(space_id).map_err(text)?;
            to_json(&ItemIdReply { item_id })
        }
        C::AddPinUrl {
            space_id,
            url,
            title,
            name,
        } => {
            let item_id = add_pin_url(workspace, space_id, &url, &title, name.as_deref())?;
            to_json(&ItemIdReply { item_id })
        }
        C::SetPlacement {
            item_id,
            placement,
            canonical_url,
        } => done(workspace.set_placement(item_id, placement.into(), canonical_url.as_deref())),
        C::SetCanonicalUrl { item_id, url } => done(workspace.set_canonical_url(item_id, &url)),
        C::SetTitle { item_id, title } => {
            changed(workspace.set_title(item_id, &title).map_err(text)?)
        }
        C::RenameItem { item_id, name } => {
            changed(workspace.rename_item(item_id, &name).map_err(text)?)
        }
        C::SetUnreadBadgeMode { item_id, mode } => changed(
            workspace
                .set_item_unread_badge_mode(item_id, mode.into())
                .map_err(text)?,
        ),
        C::SetTemporaryPage {
            item_id,
            url,
            title,
        } => changed(
            workspace
                .set_temporary_page(item_id, &url, &title)
                .map_err(text)?,
        ),
        C::LiveTabClosed { item_id } => done(workspace.live_tab_closed(item_id)),
        C::RemoveSavedItem { item_id } => done(workspace.remove_saved_item(item_id)),
        C::UnsaveItem {
            item_id,
            keep_live_tab,
            live_space_id,
        } => {
            let destination = if keep_live_tab {
                Some(match live_space_id {
                    Some(space_id) => space_id,
                    None => default_live_space(workspace, item_id)?,
                })
            } else {
                None
            };
            done(workspace.unsave_item(item_id, destination))
        }
        C::MoveItemBefore {
            item_id,
            before_item_id,
        } => done(workspace.move_item_before(item_id, before_item_id)),
        C::MoveItemsToSpace {
            item_ids,
            target_space_id,
        } => done(workspace.move_items_to_space(target_space_id, &item_ids)),
        C::CreateFolder {
            space_id,
            parent_id,
            name,
        } => {
            let folder_id = workspace
                .create_folder_in(space_id, parent_id, &name)
                .map_err(text)?;
            to_json(&FolderIdReply { folder_id })
        }
        C::RenameFolder { folder_id, name } => done(workspace.rename_folder(folder_id, &name)),
        C::SetFolderOpen { folder_id, open } => {
            changed(workspace.set_folder_open(folder_id, open).map_err(text)?)
        }
        C::MoveFolder {
            folder_id,
            parent_id,
            before_folder_id,
        } => done(workspace.move_folder(folder_id, parent_id, before_folder_id)),
        C::MovePinToFolder {
            item_id,
            folder_id,
            before_item_id,
        } => done(workspace.move_pin_to_folder(item_id, folder_id, before_item_id)),
        C::DeleteFolder {
            folder_id,
            archive_at_secs,
        } => {
            let deletion = workspace
                .delete_folder(folder_id, archive_at_secs)
                .map_err(text)?;
            to_json(&FolderDeletionDto::from(deletion))
        }
        C::DropItem {
            window_id,
            item_id,
            target,
            page_url,
        } => done(workspace.drop_item(window_id, item_id, target.into(), page_url.as_deref())),
        C::CreateSplit {
            left_item_id,
            right_item_id,
        } => {
            let created = workspace
                .create_split(left_item_id, right_item_id)
                .map_err(text)?;
            to_json(&CreatedReply { created })
        }
        C::ReopenSplit {
            left_item_id,
            right_item_id,
            side,
        } => {
            let created = workspace
                .reopen_split(left_item_id, right_item_id, side.into())
                .map_err(text)?;
            to_json(&CreatedReply { created })
        }
        C::SeparateSplit { item_id } => {
            let split = workspace.separate_split(item_id).map_err(text)?;
            to_json(&SplitReply {
                split: split.map(SplitDto::from),
            })
        }
        C::SwapSplit { item_id } => {
            let split = workspace.swap_split(item_id).map_err(text)?;
            to_json(&SplitReply {
                split: split.map(SplitDto::from),
            })
        }
        C::AutoArchive {
            elapsed_secs,
            now_secs,
            selected_ids,
            media_playing_ids,
        } => auto_archive(
            workspace,
            elapsed_secs,
            now_secs,
            &selected_ids,
            &media_playing_ids,
        ),
        C::SetArchiveInterval { seconds } => {
            let interval = ArchiveInterval::from_seconds(seconds).ok_or_else(|| {
                format!(
                    "archive interval {seconds} s is unsupported; use one of {:?}",
                    ArchiveInterval::ALL.map(ArchiveInterval::seconds)
                )
            })?;
            workspace.set_archive_interval(interval);
            to_json(&OK)
        }
        C::ArchiveClosedTab {
            item_id,
            space_id,
            url,
            title,
            now_secs,
        } => {
            let known = workspace.items().iter().any(|item| item.id == item_id);
            let archived = match (known, space_id) {
                (false, Some(space_id)) => {
                    workspace.archive_standalone_url(space_id, &url, &title, now_secs)
                }
                _ => workspace.archive_closed_tab(item_id, &url, &title, now_secs),
            }
            .map_err(text)?;
            to_json(&ArchivedReply { archived })
        }
        C::ArchivedTabs { now_secs } => to_json(&ArchivedTabsReply {
            tabs: workspace
                .archived_tabs(now_secs)
                .iter()
                .map(ArchivedTabDto::from)
                .collect(),
        }),
        C::RemoveArchivedTab { item_id } => {
            let tab = workspace.remove_archived_tab(item_id).map_err(text)?;
            to_json(&ArchivedTabDto::from(&tab))
        }
        C::ClearArchivedTabs => to_json(&RemovedReply {
            removed: workspace.clear_archived_tabs(),
        }),
    }
}

/// Adds a Pin of `url` at the end of `space_id`'s ungrouped Pins, all or
/// nothing. Unlike `add_pin_url` it needs no window showing the Space.
fn add_pin_url(
    workspace: &mut Workspace,
    space_id: u64,
    url: &str,
    title: &str,
    name: Option<&str>,
) -> Result<u64, String> {
    let before = workspace.snapshot();
    let attempt = (|| {
        let item_id = workspace.add_temporary_item(space_id)?;
        workspace.set_placement(item_id, Placement::Pin { space_id }, Some(url))?;
        workspace.set_title(item_id, title)?;
        if let Some(name) = name.filter(|name| !name.is_empty()) {
            workspace.rename_item(item_id, name)?;
        }
        Ok::<_, myarc_workspace::WorkspaceError>(item_id)
    })();
    match attempt {
        Ok(item_id) => Ok(item_id),
        Err(error) => {
            workspace.restore(before).map_err(text)?;
            Err(error.to_string())
        }
    }
}

fn default_live_space(workspace: &Workspace, item_id: u64) -> Result<u64, String> {
    let item = workspace
        .items()
        .iter()
        .find(|item| item.id == item_id)
        .ok_or_else(|| myarc_workspace::WorkspaceError::UnknownItem(item_id).to_string())?;
    match item.placement {
        Placement::Pin { space_id } | Placement::Temporary { space_id } => Ok(space_id),
        Placement::Favorite { .. } => workspace
            .snapshot()
            .windows
            .first()
            .map(|window| window.space_id)
            .ok_or_else(|| {
                String::from("no window to keep the Favorite's live tab in; pass liveSpaceId")
            }),
    }
}

/// One Auto Archive pass. iPadOS keeps no live pages in Rust, so every
/// Today tab is closable and each due one is archived here with its
/// remembered page at `now_secs`.
fn auto_archive(
    workspace: &mut Workspace,
    elapsed_secs: u64,
    now_secs: u64,
    viewed: &[u64],
    media: &[u64],
) -> FfiResult {
    let closable: Vec<u64> = workspace
        .items()
        .iter()
        .filter(|item| matches!(item.placement, Placement::Temporary { .. }))
        .map(|item| item.id)
        .collect();
    let pass = workspace.auto_archive(viewed, &closable, media, elapsed_secs);
    let mut archived_ids = Vec::with_capacity(pass.due.len());
    for item_id in pass.due {
        let Some(item) = workspace.items().iter().find(|item| item.id == item_id) else {
            continue;
        };
        let url = item.canonical_url.clone().unwrap_or_default();
        let title = item.title.clone();
        if workspace
            .archive_closed_tab(item_id, &url, &title, now_secs)
            .map_err(text)?
            || !workspace.items().iter().any(|item| item.id == item_id)
        {
            archived_ids.push(item_id);
        }
    }
    let snapshot = workspace.snapshot();
    let candidates: Vec<ArchiveCandidate> = snapshot
        .items
        .iter()
        .map(|item| ArchiveCandidate {
            id: item.id,
            placement: item.placement,
            last_viewed_secs: item.last_viewed_secs,
            media_playing: media.contains(&item.id),
        })
        .collect();
    let selected: Vec<u64> = snapshot
        .windows
        .iter()
        .filter_map(|window| window.selected_item_id)
        .collect();
    let policy = ArchivePolicy {
        interval: snapshot.archive_interval,
        little_arc: false,
    };
    let decision = decide_archive(&candidates, &selected, policy, snapshot.open_secs);
    to_json(&AutoArchiveReply {
        archived_ids,
        next_wake_secs: decision
            .next_wake_secs
            .map(|deadline| deadline.saturating_sub(snapshot.open_secs)),
    })
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct TitleBadgeReply {
    kind: &'static str,
    count: u32,
    formatted: String,
}

pub fn parse_title_badge(title: &str) -> FfiResult {
    let reply = match parse(title) {
        TitleBadge::None => TitleBadgeReply {
            kind: "none",
            count: 0,
            formatted: String::new(),
        },
        TitleBadge::Dot => TitleBadgeReply {
            kind: "dot",
            count: 0,
            formatted: String::new(),
        },
        TitleBadge::Count(count) => TitleBadgeReply {
            kind: "count",
            count,
            formatted: format_badge_count(count),
        },
    };
    to_json(&reply)
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
enum SourceDto {
    Temporary,
    Pinned,
    Favorite,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
enum ModifierDto {
    None,
    NewTab,
    Shift,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct SiteDto {
    scheme: String,
    site: String,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct PeekSettingsDto {
    #[serde(default = "yes")]
    peek_enabled: bool,
    #[serde(default = "yes")]
    shift_click_enabled: bool,
}

fn yes() -> bool {
    true
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct PeekRequestDto {
    source: SourceDto,
    from: SiteDto,
    to: SiteDto,
    #[serde(default)]
    modifier: Option<ModifierDto>,
    #[serde(default)]
    settings: Option<PeekSettingsDto>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct PeekReply {
    disposition: &'static str,
}

pub fn peek_route(request_json: &str) -> FfiResult {
    let request: PeekRequestDto = parse_command(request_json)?;
    let settings = request
        .settings
        .map_or_else(PeekSettings::default, |s| PeekSettings {
            peek_enabled: s.peek_enabled,
            shift_click_enabled: s.shift_click_enabled,
        });
    let navigation = NavigationRequest {
        source: match request.source {
            SourceDto::Temporary => SourceKind::Temporary,
            SourceDto::Pinned => SourceKind::Pinned,
            SourceDto::Favorite => SourceKind::Favorite,
        },
        from: SiteRef {
            scheme: &request.from.scheme,
            site: &request.from.site,
        },
        to: SiteRef {
            scheme: &request.to.scheme,
            site: &request.to.site,
        },
        modifier: match request.modifier.unwrap_or(ModifierDto::None) {
            ModifierDto::None => ClickModifier::None,
            ModifierDto::NewTab => ClickModifier::NewTab,
            ModifierDto::Shift => ClickModifier::Shift,
        },
    };
    let disposition = match myarc_workspace::peek::route_navigation(&navigation, &settings) {
        Disposition::Peek => "peek",
        Disposition::CurrentTab => "currentTab",
        Disposition::NewTab => "newTab",
    };
    to_json(&PeekReply { disposition })
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
enum SelectedDto {
    Nothing,
    Today,
    Pin,
    Favorite,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct ContextDto {
    selected: SelectedDto,
    #[serde(default)]
    has_page: bool,
    #[serde(default)]
    in_split: bool,
    #[serde(default)]
    navigated_away: bool,
    #[serde(default)]
    pins_collapsed: bool,
    #[serde(default)]
    dark: bool,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct SpaceNameDto {
    id: u64,
    name: String,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct CommandBarQueryDto {
    query: String,
    context: ContextDto,
    #[serde(default)]
    spaces: Vec<SpaceNameDto>,
    #[serde(default)]
    current_space_id: u64,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct OfferDto {
    /// lowerCamel action name, such as `pinTab`, `switchSpace` or `run`.
    action: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    space_id: Option<u64>,
    /// lowerCamel browser command for `run`, such as `nextSpace`.
    #[serde(skip_serializing_if = "Option::is_none")]
    command: Option<String>,
    title: String,
    shortcut: &'static str,
    strong: bool,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct OffersReply {
    actions: Vec<OfferDto>,
}

fn lower_camel(name: &str) -> String {
    let mut chars = name.chars();
    match chars.next() {
        Some(first) => first.to_ascii_lowercase().to_string() + chars.as_str(),
        None => String::new(),
    }
}

/// The plain variant name of `value`'s `Debug`, without any payload.
pub(crate) fn variant_name<T: std::fmt::Debug>(value: &T) -> String {
    let debug = format!("{value:?}");
    let name = debug
        .split(|c: char| !c.is_ascii_alphanumeric())
        .next()
        .unwrap_or_default();
    lower_camel(name)
}

pub fn command_bar_actions(query_json: &str) -> FfiResult {
    let request: CommandBarQueryDto = parse_command(query_json)?;
    let context = Context {
        selected: match request.context.selected {
            SelectedDto::Nothing => Selected::Nothing,
            SelectedDto::Today => Selected::Today,
            SelectedDto::Pin => Selected::Pin,
            SelectedDto::Favorite => Selected::Favorite,
        },
        has_page: request.context.has_page,
        in_split: request.context.in_split,
        navigated_away: request.context.navigated_away,
        pins_collapsed: request.context.pins_collapsed,
        dark: request.context.dark,
    };
    let spaces: Vec<(u64, &str)> = request
        .spaces
        .iter()
        .take(myarc_workspace::MAX_SPACES)
        .map(|space| (space.id, space.name.as_str()))
        .collect();
    let actions = command_bar::offers(&request.query, &context, &spaces, request.current_space_id)
        .into_iter()
        .map(|offer| {
            let (space_id, command) = match offer.action {
                Action::SwitchSpace(space_id) => (Some(space_id), None),
                Action::Run(command) => (None, Some(variant_name(&command))),
                _ => (None, None),
            };
            OfferDto {
                action: variant_name(&offer.action),
                space_id,
                command,
                title: offer.title,
                shortcut: offer.shortcut,
                strong: offer.strong,
            }
        })
        .collect();
    to_json(&OffersReply { actions })
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct ClearItemDto {
    id: u64,
    placement: PlacementDto,
    #[serde(default)]
    media_playing: bool,
    #[serde(default)]
    selected: bool,
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct ClearRequestDto {
    space_id: u64,
    items: Vec<ClearItemDto>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct ClearReply {
    close: Vec<u64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    selected_after: Option<u64>,
}

pub fn clear_unpinned(request_json: &str) -> FfiResult {
    let request: ClearRequestDto = parse_command(request_json)?;
    if request.items.len() > myarc_workspace::MAX_ITEMS {
        return Err(format!(
            "clearUnpinned takes at most {} items",
            myarc_workspace::MAX_ITEMS
        ));
    }
    let items: Vec<ClearCandidate> = request
        .items
        .iter()
        .map(|item| ClearCandidate {
            id: item.id,
            placement: item.placement.into(),
            media_playing: item.media_playing,
            selected: item.selected,
        })
        .collect();
    let decision = decide_clear(request.space_id, &items);
    to_json(&ClearReply {
        close: decision.close,
        selected_after: decision.selected_after,
    })
}

pub fn split_expand_ratio(current_ratio: f64, focused_pane: u32) -> f64 {
    split::expand_ratio(current_ratio, focused_pane as usize)
}

pub fn blocker_level_for(on: bool, default_level: i32) -> i32 {
    blocker::level_for(on, default_level)
}

pub fn blocker_switch_state(level: i32) -> i32 {
    match blocker::switch_state(level) {
        blocker::SwitchState::Unknown => 0,
        blocker::SwitchState::Off => 1,
        blocker::SwitchState::On => 2,
    }
}
