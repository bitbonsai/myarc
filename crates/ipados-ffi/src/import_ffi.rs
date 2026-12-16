//! Arc `StorableSidebar.json` import: preview and all-or-nothing apply.

use myarc_import::arc_markdown::Report;
use myarc_import::arc_report::lines;
use myarc_import::arc_sidebar::parse;
use myarc_import::arc_workspace::{
    FolderAddition, FolderPreview, Preview, apply, apply_to_new_profile, as_written, preview,
};
use myarc_workspace::Workspace;
use serde::Serialize;

use crate::{FfiResult, to_json};

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct NewItemDto {
    url: String,
    name: String,
    title: String,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct FolderPreviewDto {
    name: String,
    existing_folder_id: Option<u64>,
    new_pins: Vec<NewItemDto>,
    moved_item_ids: Vec<u64>,
    children: Vec<FolderPreviewDto>,
}

impl From<&FolderPreview> for FolderPreviewDto {
    fn from(folder: &FolderPreview) -> Self {
        let mut new_pins = Vec::new();
        let mut moved_item_ids = Vec::new();
        for addition in &folder.additions {
            match addition {
                FolderAddition::New(item) => new_pins.push(NewItemDto {
                    url: item.url.clone(),
                    name: item.name.clone(),
                    title: item.title.clone(),
                }),
                FolderAddition::Move(item_id) => moved_item_ids.push(*item_id),
            }
        }
        Self {
            name: folder.name.clone(),
            existing_folder_id: folder.existing,
            new_pins,
            moved_item_ids,
            children: folder.children.iter().map(Self::from).collect(),
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SpacePreviewDto {
    name: String,
    existing_space_id: Option<u64>,
    new_pins: Vec<NewItemDto>,
    favorites_as_pins: usize,
    kept_pins: usize,
    folders: Vec<FolderPreviewDto>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct SkippedDto {
    line: usize,
    url: String,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct PreviewDto {
    is_noop: bool,
    new_space_count: usize,
    new_folder_count: usize,
    kept_folder_count: usize,
    new_favorite_count: usize,
    kept_favorite_count: usize,
    new_pin_count: usize,
    moved_pin_count: usize,
    kept_pin_count: usize,
    new_favorites: Vec<NewItemDto>,
    spaces: Vec<SpacePreviewDto>,
    skipped: Vec<SkippedDto>,
    /// The import summary lines the desktop import sheet shows.
    summary: Vec<String>,
}

fn new_items(items: &[myarc_import::arc_workspace::NewItem]) -> Vec<NewItemDto> {
    items
        .iter()
        .map(|item| NewItemDto {
            url: item.url.clone(),
            name: item.name.clone(),
            title: item.title.clone(),
        })
        .collect()
}

fn preview_dto(report: &Report, canonical: &[Option<String>], plan: &Preview) -> PreviewDto {
    PreviewDto {
        is_noop: plan.is_noop(),
        new_space_count: plan.new_space_count(),
        new_folder_count: plan.new_folder_count(),
        kept_folder_count: plan.kept_folder_count(),
        new_favorite_count: plan.new_favorite_count(),
        kept_favorite_count: plan.kept_favorites,
        new_pin_count: plan.new_pin_count(),
        moved_pin_count: plan.moved_pin_count(),
        kept_pin_count: plan.kept_pin_count(),
        new_favorites: new_items(&plan.new_favorites),
        spaces: plan
            .spaces
            .iter()
            .map(|space| SpacePreviewDto {
                name: space.name.clone(),
                existing_space_id: space.existing,
                new_pins: new_items(&space.new_pins),
                favorites_as_pins: space.favorites_as_pins,
                kept_pins: space.kept_pins,
                folders: space.folders.iter().map(FolderPreviewDto::from).collect(),
            })
            .collect(),
        skipped: plan
            .skipped
            .iter()
            .map(|skipped| SkippedDto {
                line: skipped.line,
                url: skipped.url.clone(),
            })
            .collect(),
        summary: lines(report, canonical, plan)
            .iter()
            .map(|line| line.text())
            .collect(),
    }
}

/// Reads the main Arc profile from `StorableSidebar.json`. The app has no
/// URL parser of its own, so HTTP(S) URLs import as written and others skip.
fn read(sidebar_json: &[u8]) -> Result<(Report, Vec<Option<String>>), String> {
    let report = parse(sidebar_json).map_err(|error| error.to_string())?;
    let canonical = as_written(&report);
    Ok((report, canonical))
}

pub fn arc_preview(workspace: &Workspace, sidebar_json: &[u8]) -> FfiResult {
    let (report, canonical) = read(sidebar_json)?;
    let plan = preview(&report, &canonical, workspace).map_err(|error| error.to_string())?;
    to_json(&preview_dto(&report, &canonical, &plan))
}

pub fn arc_apply(
    workspace: &mut Workspace,
    sidebar_json: &[u8],
    is_new_profile: bool,
) -> FfiResult {
    let (report, canonical) = read(sidebar_json)?;
    let plan = if is_new_profile {
        apply_to_new_profile(&report, &canonical, workspace)
    } else {
        apply(&report, &canonical, workspace)
    }
    .map_err(|error| error.to_string())?;
    to_json(&preview_dto(&report, &canonical, &plan))
}
