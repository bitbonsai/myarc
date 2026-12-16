//! Serde shapes the Swift side encodes and decodes. Keys are camelCase except
//! where the plan fixes snake_case (merge responses). Core types stay
//! serde-free; conversions live here.

use myarc_workspace::{
    ArchivedTab, Folder, FolderDeletion, Item, Placement, SidebarSnapshot, Space, SpaceDeletion,
    SpaceIcon, SpaceTheme, Split, SplitSide, UnreadBadgeMode,
};
use serde::{Deserialize, Serialize};

/// `{"ok":true}`, the reply of commands with nothing else to say.
#[derive(Serialize)]
pub struct Done {
    pub ok: bool,
}

pub const OK: Done = Done { ok: true };

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Changed {
    pub changed: bool,
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(tag = "kind", content = "value", rename_all = "camelCase")]
pub enum IconDto {
    Emoji(String),
    Named(String),
}

impl From<&SpaceIcon> for IconDto {
    fn from(icon: &SpaceIcon) -> Self {
        match icon {
            SpaceIcon::Emoji(value) => Self::Emoji(value.clone()),
            SpaceIcon::Named(value) => Self::Named(value.clone()),
        }
    }
}

impl From<IconDto> for SpaceIcon {
    fn from(icon: IconDto) -> Self {
        match icon {
            IconDto::Emoji(value) => Self::Emoji(value),
            IconDto::Named(value) => Self::Named(value),
        }
    }
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(rename_all = "camelCase")]
pub struct ThemeDto {
    pub color: u32,
    pub opacity: u8,
}

impl From<SpaceTheme> for ThemeDto {
    fn from(theme: SpaceTheme) -> Self {
        Self {
            color: theme.color,
            opacity: theme.opacity,
        }
    }
}

impl From<ThemeDto> for SpaceTheme {
    fn from(theme: ThemeDto) -> Self {
        Self {
            color: theme.color,
            opacity: theme.opacity,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SpaceDto {
    pub id: u64,
    pub profile_id: u64,
    pub name: String,
    pub icon: Option<IconDto>,
    pub theme: Option<ThemeDto>,
    pub theme_color_2: Option<u32>,
    pub theme_grain: u8,
    pub theme_angle: Option<u16>,
    pub agent: bool,
}

impl From<&Space> for SpaceDto {
    fn from(space: &Space) -> Self {
        Self {
            id: space.id,
            profile_id: space.profile_id,
            name: space.name.clone(),
            icon: space.icon.as_ref().map(IconDto::from),
            theme: space.theme.map(ThemeDto::from),
            theme_color_2: space.theme_color_2,
            theme_grain: space.theme_grain,
            theme_angle: space.theme_angle,
            agent: space.agent,
        }
    }
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(
    tag = "kind",
    rename_all = "camelCase",
    rename_all_fields = "camelCase"
)]
pub enum PlacementDto {
    Temporary { space_id: u64 },
    Pin { space_id: u64 },
    Favorite { profile_id: u64 },
}

impl From<Placement> for PlacementDto {
    fn from(placement: Placement) -> Self {
        match placement {
            Placement::Temporary { space_id } => Self::Temporary { space_id },
            Placement::Pin { space_id } => Self::Pin { space_id },
            Placement::Favorite { profile_id } => Self::Favorite { profile_id },
        }
    }
}

impl From<PlacementDto> for Placement {
    fn from(placement: PlacementDto) -> Self {
        match placement {
            PlacementDto::Temporary { space_id } => Self::Temporary { space_id },
            PlacementDto::Pin { space_id } => Self::Pin { space_id },
            PlacementDto::Favorite { profile_id } => Self::Favorite { profile_id },
        }
    }
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(rename_all = "camelCase")]
pub enum BadgeModeDto {
    Count,
    Dot,
    Off,
}

impl From<UnreadBadgeMode> for BadgeModeDto {
    fn from(mode: UnreadBadgeMode) -> Self {
        match mode {
            UnreadBadgeMode::Count => Self::Count,
            UnreadBadgeMode::Dot => Self::Dot,
            UnreadBadgeMode::Off => Self::Off,
        }
    }
}

impl From<BadgeModeDto> for UnreadBadgeMode {
    fn from(mode: BadgeModeDto) -> Self {
        match mode {
            BadgeModeDto::Count => Self::Count,
            BadgeModeDto::Dot => Self::Dot,
            BadgeModeDto::Off => Self::Off,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ItemDto {
    pub id: u64,
    pub placement: PlacementDto,
    pub canonical_url: Option<String>,
    pub title: String,
    pub name: String,
    pub unread_badge_mode: BadgeModeDto,
    pub last_viewed_secs: u64,
}

impl From<&Item> for ItemDto {
    fn from(item: &Item) -> Self {
        Self {
            id: item.id,
            placement: item.placement.into(),
            canonical_url: item.canonical_url.clone(),
            title: item.title.clone(),
            name: item.name.clone(),
            unread_badge_mode: item.unread_badge_mode.into(),
            last_viewed_secs: item.last_viewed_secs,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct FolderDto {
    pub id: u64,
    pub space_id: u64,
    pub parent_id: Option<u64>,
    pub name: String,
    pub open: bool,
    pub items: Vec<u64>,
}

impl From<&Folder> for FolderDto {
    fn from(folder: &Folder) -> Self {
        Self {
            id: folder.id,
            space_id: folder.space_id,
            parent_id: folder.parent_id,
            name: folder.name.clone(),
            open: folder.open,
            items: folder.items.clone(),
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SplitDto {
    pub left: u64,
    pub right: u64,
}

impl From<Split> for SplitDto {
    fn from(split: Split) -> Self {
        Self {
            left: split.left,
            right: split.right,
        }
    }
}

#[derive(Clone, Copy, Debug, Deserialize, PartialEq, Eq)]
#[serde(rename_all = "camelCase")]
pub enum SideDto {
    Left,
    Right,
}

impl From<SideDto> for SplitSide {
    fn from(side: SideDto) -> Self {
        match side {
            SideDto::Left => Self::Left,
            SideDto::Right => Self::Right,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ArchivedTabDto {
    pub id: u64,
    pub space_id: u64,
    pub url: String,
    pub title: String,
    pub archived_secs: u64,
}

impl From<&ArchivedTab> for ArchivedTabDto {
    fn from(tab: &ArchivedTab) -> Self {
        Self {
            id: tab.id,
            space_id: tab.space_id,
            url: tab.url.clone(),
            title: tab.title.clone(),
            archived_secs: tab.archived_secs,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SpaceDeletionDto {
    pub fallback_space: u64,
    pub removed_items: Vec<u64>,
    pub archived: usize,
    pub moved_windows: Vec<u64>,
}

impl From<SpaceDeletion> for SpaceDeletionDto {
    fn from(deletion: SpaceDeletion) -> Self {
        Self {
            fallback_space: deletion.fallback_space,
            removed_items: deletion.removed_items,
            archived: deletion.archived,
            moved_windows: deletion.moved_windows,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct FolderDeletionDto {
    pub removed_folders: Vec<u64>,
    pub removed_items: Vec<u64>,
    pub archived: usize,
}

impl From<FolderDeletion> for FolderDeletionDto {
    fn from(deletion: FolderDeletion) -> Self {
        Self {
            removed_folders: deletion.removed_folders,
            removed_items: deletion.removed_items,
            archived: deletion.archived,
        }
    }
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SidebarDto {
    pub window_id: u64,
    pub current_space: SpaceDto,
    pub spaces: Vec<SpaceDto>,
    pub selected_item_id: Option<u64>,
    pub favorites: Vec<ItemDto>,
    pub pins: Vec<ItemDto>,
    pub temporary: Vec<ItemDto>,
    pub space_pins: Vec<ItemDto>,
    pub folders: Vec<FolderDto>,
    pub splits: Vec<SplitDto>,
    pub pins_collapsed: bool,
}

impl From<&SidebarSnapshot> for SidebarDto {
    fn from(snapshot: &SidebarSnapshot) -> Self {
        let items = |items: &[Item]| items.iter().map(ItemDto::from).collect();
        Self {
            window_id: snapshot.window_id,
            current_space: SpaceDto::from(&snapshot.current_space),
            spaces: snapshot.spaces.iter().map(SpaceDto::from).collect(),
            selected_item_id: snapshot.selected_item_id,
            favorites: items(&snapshot.favorites),
            pins: items(&snapshot.pins),
            temporary: items(&snapshot.temporary),
            space_pins: items(&snapshot.space_pins),
            folders: snapshot.folders.iter().map(FolderDto::from).collect(),
            splits: snapshot
                .splits
                .iter()
                .copied()
                .map(SplitDto::from)
                .collect(),
            pins_collapsed: snapshot.pins_collapsed,
        }
    }
}

/// Where a dragged row lands; see `myarc_workspace::DropTarget`.
#[derive(Clone, Copy, Debug, Deserialize, PartialEq, Eq)]
#[serde(
    tag = "kind",
    rename_all = "camelCase",
    rename_all_fields = "camelCase"
)]
pub enum DropTargetDto {
    Pins {
        #[serde(default)]
        before: Option<u64>,
    },
    Folder {
        folder_id: u64,
        #[serde(default)]
        before: Option<u64>,
    },
    Today {
        #[serde(default)]
        before: Option<u64>,
    },
}

impl From<DropTargetDto> for myarc_workspace::DropTarget {
    fn from(target: DropTargetDto) -> Self {
        match target {
            DropTargetDto::Pins { before } => Self::Pins { before },
            DropTargetDto::Folder { folder_id, before } => Self::Folder {
                folder: folder_id,
                before,
            },
            DropTargetDto::Today { before } => Self::Today { before },
        }
    }
}

/// The snake_case report the plan fixes for 3-way merges.
#[derive(Serialize)]
pub struct MergeResponse<R: Serialize> {
    pub snapshot_json: String,
    pub report: R,
}

#[derive(Serialize)]
pub struct WorkspaceMergeReportDto {
    pub remapped_spaces: usize,
    pub remapped_folders: usize,
    pub remapped_items: usize,
    pub conflicts_resolved: usize,
}

#[derive(Serialize)]
pub struct FeedMergeReportDto {
    pub subscriptions_added: usize,
    pub subscriptions_removed: usize,
    pub conflicts_resolved: usize,
}
