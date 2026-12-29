//! Deterministic merge of two workspace snapshots for file-based sync.
//!
//! Two devices edit the same workspace offline and sync through a shared file
//! (iCloud Drive), with no server to order their edits. `merge_snapshots`
//! combines the local and remote snapshots against the last snapshot both
//! agreed on (`base`), or as a 2-way union on the very first sync when there is
//! no common base.
//!
//! The rules, in order of precedence:
//! - Edited user data is never dropped: an entity deleted on one side and
//!   modified on the other survives, and so does a Space or folder that the
//!   other side filled with new or edited Pins.
//! - Fields merge 3-way: a field changed on one side only takes that change;
//!   a field both sides changed differently takes the local value and counts
//!   one resolved conflict. On a first sync, where nothing tells which side
//!   changed, both devices settle on the same value, and a set icon, theme or
//!   name beats an empty one.
//! - Spaces with different names are different Spaces unless `base` shows a
//!   rename, whatever their IDs. Only the untouched default Space gives way to
//!   a real one.
//! - The order of Spaces, folders, a folder's Pins, and each section of
//!   ungrouped Pins or Favorites merges 3-way too: the side that reordered
//!   decides, and what the other side added goes next to its neighbors there.
//!   Local wins when both reordered. Without an agreed order to compare with,
//!   both devices pick the same one. Today tabs keep this device's order.
//! - IDs both sides minted offline for different entities are kept on the
//!   local side and remapped on the remote side, cascading to every reference.
//! - Window state is device-local: the local windows stay, repaired to point at
//!   Spaces and items that still exist.
//! - The result always loads with `Workspace::from_snapshot`.
//!
//! Merging is pure and deterministic: the same inputs give the same output on
//! every device, with no clock, randomness or I/O.

#![forbid(unsafe_code)]

use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Debug;

use crate::archive::ArchiveInterval;
use crate::{
    ArchivedTab, DEFAULT_SPACE_NAME, Folder, FolderId, Item, ItemId, MAX_ARCHIVED_TABS,
    MAX_FOLDER_DEPTH, MAX_FOLDERS, MAX_ITEMS, MAX_SPACES, MAX_SPLITS, Placement, ProfileId,
    SNAPSHOT_VERSION, Space, SpaceIcon, SpaceId, SpaceTheme, Split, UnreadBadgeMode, Workspace,
    WorkspaceError, WorkspaceSnapshot, folder::folder_depth_in, is_bookmarklet_url, next_id,
    validate_pin_url, validate_url, visible,
};

/// What a merge changed beyond copying fields, for logs and diagnostics.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct MergeReport {
    /// Remote Spaces whose ID changed, to a fresh ID or to a matching local Space.
    pub remapped_spaces: usize,
    /// Remote folders whose ID changed, to a fresh ID or to a matching local folder.
    pub remapped_folders: usize,
    /// Remote items and archived tabs whose ID changed, to a fresh ID or to a
    /// matching local item.
    pub remapped_items: usize,
    /// Fields or entities both sides changed differently, settled
    /// deterministically (local wins a field unless it is a first sync, an edit
    /// wins over a delete).
    pub conflicts_resolved: usize,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct MergeOutcome {
    pub snapshot: WorkspaceSnapshot,
    pub report: MergeReport,
}

/// Merges `local` and `remote` against their common ancestor `base`, or as a
/// 2-way union when `base` is `None` (the first sync between two devices).
///
/// Both `local` and `remote` must load with `Workspace::from_snapshot`; `base`
/// must have the same version and Profile. The returned snapshot always loads.
///
/// Callers must advance `base` to the merged snapshot after every sync, as the
/// iCloud sync base does: the merged result is what both devices agree on
/// next. With a base, entities created since it are never matched by content,
/// because two offline creations that look alike (two Spaces named "Work")
/// are still different entities; a colliding ID is remapped instead. Merging
/// against the advanced base is idempotent:
/// `merge(Some(&merged), &merged, &merged) == merged`.
///
/// Without a base (first sync), entities are matched by content so merging a
/// device with a copy of itself adds nothing twice.
pub fn merge_snapshots(
    base: Option<&WorkspaceSnapshot>,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
) -> Result<MergeOutcome, WorkspaceError> {
    merge_with(base, local, remote, false)
}

/// Merges a `remote` that may never have seen `base`, as when two devices write
/// at once: what it lacks is kept. `base` holds this device's own order then, so
/// it can't tell who reordered, and both devices settle on the same order
/// instead of swapping theirs forever.
pub(crate) fn merge_diverged(
    base: &WorkspaceSnapshot,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
) -> Result<MergeOutcome, WorkspaceError> {
    merge_with(Some(&shared_with(base, remote)), local, remote, true)
}

fn merge_with(
    base: Option<&WorkspaceSnapshot>,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
    diverged: bool,
) -> Result<MergeOutcome, WorkspaceError> {
    check_header(local)?;
    check_header(remote)?;
    if let Some(base) = base {
        check_header(base)?;
    }
    if remote.profile_id != local.profile_id
        || base.is_some_and(|base| base.profile_id != local.profile_id)
    {
        return Err(WorkspaceError::InvalidSnapshot(
            "snapshots to merge belong to different Profiles",
        ));
    }
    // Loading normalizes both sides the same way the browser would see them.
    let mut local = Workspace::from_snapshot(local.clone())?.snapshot();
    let mut remote = Workspace::from_snapshot(remote.clone())?.snapshot();
    if base.is_none() {
        replace_default_space(&mut local, &remote);
        replace_default_space(&mut remote, &local);
    }

    let mut report = MergeReport::default();
    let mut ids = Allocator::new(base, &local, &remote);
    let remote = remap_remote(base, &local, &remote, &mut ids, &mut report, false)?;
    let mut picker = Picker {
        diverged,
        ..Picker::default()
    };
    let snapshot = merge_remapped(base, &local, &remote, &mut ids, &mut picker);
    report.conflicts_resolved = picker.conflicts;

    // The final gate: what `from_snapshot` accepts is what the browser loads.
    let snapshot = Workspace::from_snapshot(snapshot)?.snapshot();
    Ok(MergeOutcome { snapshot, report })
}

/// Turns the default Space of `side` into a Space of `other` when nobody made it
/// their own: it still has its name, and no icon, theme, folder or saved item.
/// Its Today tabs and windows stay in it. A first sync then matches the two by
/// name instead of keeping an empty "Everyday" around.
///
/// It becomes the Space with its ID, or the first one when `side` has no other
/// Space of its own.
fn replace_default_space(side: &mut WorkspaceSnapshot, other: &WorkspaceSnapshot) {
    let untouched = |space: &Space| {
        let plain = Space {
            id: space.id,
            profile_id: space.profile_id,
            name: String::from(DEFAULT_SPACE_NAME),
            icon: None,
            theme: None,
            theme_color_2: None,
            theme_grain: 0,
            theme_angle: None,
            agent: false,
        };
        let saves = |item: &Item| match item.placement {
            Placement::Pin { space_id } => space_id == space.id,
            Placement::Favorite { profile_id } => profile_id == space.profile_id,
            Placement::Temporary { .. } => false,
        };
        *space == plain
            && !side.items.iter().any(saves)
            && side
                .folders
                .iter()
                .all(|folder| folder.space_id != space.id)
    };
    let Some(at) = side.spaces.iter().position(untouched) else {
        return;
    };
    let default = &side.spaces[at];
    let named_in = |spaces: &[Space], key| spaces.iter().any(|space| space_key(space) == key);
    if named_in(&other.spaces, space_key(default)) {
        return;
    }
    let only = side.spaces.iter().filter(|space| !space.agent).count() == 1;
    let mut real = other.spaces.iter().filter(|space| {
        !space.agent
            && space.profile_id == default.profile_id
            && !named_in(&side.spaces, space_key(space))
    });
    let same_id = real.clone().find(|space| space.id == default.id);
    if let Some(space) = same_id.or_else(|| real.next().filter(|_| only)) {
        side.spaces[at] = Space {
            id: default.id,
            ..space.clone()
        };
    }
}

/// Whether a workspace holds a Pin or Favorite. Without one, two devices that
/// never met can hold the very same workspace.
pub(crate) fn has_saved_items(snapshot: &WorkspaceSnapshot) -> bool {
    snapshot.items.iter().any(|item| is_saved(item.placement))
}

/// A copy of `remote` with the IDs of `base` for every entity they share, for a
/// `remote` whose writer descends from `base` but numbers entities its own way.
/// Merge the copy against `base`, or against [`shared_with`] when `remote` may
/// not have seen `base`.
///
/// Entities match by content as on a first sync. An entity edited since still
/// matches by something telling: a Space by the URL of a Pin it still holds, and
/// a folder or item that kept its ID by a Pin or its URL. One that changed past that reads as
/// deleted and added again, which loses nothing.
pub fn align(
    base: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
) -> Result<WorkspaceSnapshot, WorkspaceError> {
    check_header(base)?;
    check_header(remote)?;
    let base = Workspace::from_snapshot(base.clone())?.snapshot();
    let remote = Workspace::from_snapshot(remote.clone())?.snapshot();
    let mut ids = Allocator::new(None, &base, &remote);
    let mut report = MergeReport::default();
    let mut aligned = remap_remote(None, &base, &remote, &mut ids, &mut report, true)?;
    aligned.windows = remote.windows;
    for window in &mut aligned.windows {
        window.space_id = aligned.spaces[0].id;
        window.selected_item_id = None;
    }
    aligned.next_space_id = ids.space;
    aligned.next_folder_id = ids.folder;
    aligned.next_item_id = ids.item;
    Ok(aligned)
}

/// What `base` holds that `remote` holds too. As the base of a merge, it keeps
/// whatever `remote` lacks, for a `remote` that may never have seen it.
pub fn shared_with(base: &WorkspaceSnapshot, remote: &WorkspaceSnapshot) -> WorkspaceSnapshot {
    let spaces: BTreeSet<SpaceId> = remote.spaces.iter().map(|space| space.id).collect();
    let folders = index_by(&remote.folders, |folder| folder.id);
    let items: BTreeSet<ItemId> = remote.items.iter().map(|item| item.id).collect();
    let archived: BTreeSet<ItemId> = remote.archived.iter().map(|tab| tab.id).collect();
    let mut shared = base.clone();
    shared.spaces.retain(|space| spaces.contains(&space.id));
    shared.items.retain(|item| items.contains(&item.id));
    shared.archived.retain(|tab| archived.contains(&tab.id));
    shared.splits.retain(|split| remote.splits.contains(split));
    shared.folders.retain_mut(|folder| {
        let Some(theirs) = folders.get(&folder.id) else {
            return false;
        };
        folder.items.retain(|item| theirs.items.contains(item));
        true
    });
    shared
}

/// Whether two snapshots with aligned IDs hold the same, in the same order where
/// the user sets one: Spaces, folders among their siblings, a folder's Pins, and
/// each section of ungrouped Pins or Favorites. Windows, clocks, counters and
/// the order of Today tabs don't count, nor does how sections interleave in the
/// lists, which no one sees.
pub fn same_content(a: &WorkspaceSnapshot, b: &WorkspaceSnapshot) -> bool {
    fn plain(snapshot: &WorkspaceSnapshot) -> WorkspaceSnapshot {
        let mut plain = snapshot.clone();
        plain.windows.clear();
        plain.open_secs = 0;
        for next in [
            &mut plain.next_space_id,
            &mut plain.next_item_id,
            &mut plain.next_window_id,
            &mut plain.next_folder_id,
        ] {
            *next = 0;
        }
        // Stable sorts, so each section keeps its order.
        let foldered = foldered_pins(&snapshot.folders);
        plain.items.sort_by_key(|item| {
            let ordered = is_saved(item.placement) && !foldered.contains(&item.id);
            let id = if ordered { 0 } else { item.id };
            (placement_key(item.placement), id)
        });
        for item in &mut plain.items {
            item.last_viewed_secs = 0;
        }
        plain.archived.sort_by_key(|tab| tab.id);
        plain
            .folders
            .sort_by_key(|folder| (folder.space_id, folder.parent_id));
        plain.splits.sort_by_key(|split| (split.left, split.right));
        plain
    }
    plain(a) == plain(b)
}

fn check_header(snapshot: &WorkspaceSnapshot) -> Result<(), WorkspaceError> {
    if snapshot.version != SNAPSHOT_VERSION {
        return Err(WorkspaceError::UnsupportedSnapshotVersion(snapshot.version));
    }
    Ok(())
}

/// Hands out IDs past every ID any of the three snapshots used or reserved.
struct Allocator {
    space: SpaceId,
    folder: FolderId,
    item: ItemId,
    window: u64,
}

impl Allocator {
    fn new(
        base: Option<&WorkspaceSnapshot>,
        local: &WorkspaceSnapshot,
        remote: &WorkspaceSnapshot,
    ) -> Self {
        let mut allocator = Self {
            space: 1,
            folder: 1,
            item: 1,
            window: 1,
        };
        for snapshot in base.into_iter().chain([local, remote]) {
            allocator.reserve(snapshot);
        }
        allocator
    }

    fn reserve(&mut self, snapshot: &WorkspaceSnapshot) {
        let past = |ids: &mut dyn Iterator<Item = u64>| ids.map(|id| id.saturating_add(1)).max();
        self.space = self
            .space
            .max(snapshot.next_space_id)
            .max(past(&mut snapshot.spaces.iter().map(|space| space.id)).unwrap_or(1));
        self.folder = self
            .folder
            .max(snapshot.next_folder_id)
            .max(past(&mut snapshot.folders.iter().map(|folder| folder.id)).unwrap_or(1));
        let item_ids = snapshot
            .items
            .iter()
            .map(|item| item.id)
            .chain(snapshot.archived.iter().map(|tab| tab.id));
        self.item = self
            .item
            .max(snapshot.next_item_id)
            .max(past(&mut item_ids.into_iter()).unwrap_or(1));
        self.window = self
            .window
            .max(snapshot.next_window_id)
            .max(past(&mut snapshot.windows.iter().map(|window| window.id)).unwrap_or(1));
    }

    fn take(counter: &mut u64, kind: &'static str) -> Result<u64, WorkspaceError> {
        let id = *counter;
        *counter = next_id(id, kind)?;
        Ok(id)
    }
}

/// Settles one field 3-way and counts the conflicts it had to break.
#[derive(Default)]
struct Picker {
    conflicts: usize,
    /// See [`merge_diverged`].
    diverged: bool,
}

impl Picker {
    /// The changed side when only one side changed `base`; local when both
    /// changed differently. Without a base nothing tells which one changed, so
    /// the greater debug text wins: the same value on both devices, or they
    /// would swap values forever, and one that puts `Some` before `None` and a
    /// name before no name.
    fn pick<V: Clone + PartialEq + Debug>(&mut self, base: Option<&V>, local: &V, remote: &V) -> V {
        if local == remote {
            return local.clone();
        }
        match base {
            Some(base) if local == base => remote.clone(),
            Some(base) if remote == base => local.clone(),
            None => {
                self.conflicts += 1;
                std::cmp::max_by_key(local, remote, |value| format!("{value:?}")).clone()
            }
            Some(_) => {
                self.conflicts += 1;
                local.clone()
            }
        }
    }

    /// Like [`Self::pick`] for a field that decides which section shows an entity.
    /// Two devices that wrote at once would otherwise swap it forever, so both
    /// settle on the greater `rank`.
    fn pick_section<V: Clone + PartialEq + Debug, R: Ord>(
        &mut self,
        base: Option<&V>,
        local: &V,
        remote: &V,
        rank: impl Fn(&V) -> R,
    ) -> V {
        if !self.diverged || local == remote || base == Some(remote) {
            return self.pick(base, local, remote);
        }
        self.conflicts += 1;
        std::cmp::max_by_key(local, remote, |value| rank(value)).clone()
    }

    /// An entity present on one side only: added there (kept), or deleted on
    /// the other side (dropped unless this side modified it since `base`).
    fn one_sided<T: Clone>(&mut self, in_base: bool, side: &T, modified: bool) -> Option<T> {
        if !in_base {
            return Some(side.clone());
        }
        if modified {
            self.conflicts += 1;
            Some(side.clone())
        } else {
            None
        }
    }
}

#[derive(Default)]
struct Remap {
    spaces: BTreeMap<SpaceId, SpaceId>,
    folders: BTreeMap<FolderId, FolderId>,
    items: BTreeMap<ItemId, ItemId>,
    archived: BTreeMap<ItemId, ItemId>,
}

impl Remap {
    fn space(&self, id: SpaceId) -> SpaceId {
        self.spaces.get(&id).copied().unwrap_or(id)
    }

    fn folder(&self, id: FolderId) -> FolderId {
        self.folders.get(&id).copied().unwrap_or(id)
    }

    fn item(&self, id: ItemId) -> ItemId {
        self.items.get(&id).copied().unwrap_or(id)
    }

    fn placement(&self, placement: Placement) -> Placement {
        match placement {
            Placement::Temporary { space_id } => Placement::Temporary {
                space_id: self.space(space_id),
            },
            Placement::Pin { space_id } => Placement::Pin {
                space_id: self.space(space_id),
            },
            favorite @ Placement::Favorite { .. } => favorite,
        }
    }
}

fn count_changed(map: &BTreeMap<u64, u64>) -> usize {
    map.iter().filter(|(from, to)| from != to).count()
}

fn space_key(space: &Space) -> (ProfileId, String) {
    (space.profile_id, space.name.to_ascii_lowercase())
}

/// An ordered stand-in for `Placement`, which has no `Ord`.
fn placement_key(placement: Placement) -> (u8, u64) {
    match placement {
        Placement::Temporary { space_id } => (0, space_id),
        Placement::Pin { space_id } => (1, space_id),
        Placement::Favorite { profile_id } => (2, profile_id),
    }
}

fn is_saved(placement: Placement) -> bool {
    !matches!(placement, Placement::Temporary { .. })
}

/// Item IDs and archived tab IDs share one counter, so they share a namespace.
fn used_item_ids(snapshot: &WorkspaceSnapshot) -> BTreeSet<ItemId> {
    snapshot
        .items
        .iter()
        .map(|item| item.id)
        .chain(snapshot.archived.iter().map(|tab| tab.id))
        .collect()
}

/// Local entities a remote entity may turn out to be, grouped by match key,
/// in local order. Each local entity matches at most one remote entity.
struct Candidates<K> {
    by_key: BTreeMap<K, Vec<u64>>,
    keys: BTreeMap<u64, K>,
    taken: BTreeSet<u64>,
}

impl<K: Ord + Clone> Candidates<K> {
    fn new(entries: impl Iterator<Item = (u64, K)>) -> Self {
        let mut by_key: BTreeMap<K, Vec<u64>> = BTreeMap::new();
        let mut keys = BTreeMap::new();
        for (id, key) in entries {
            if keys.contains_key(&id) {
                continue;
            }
            by_key.entry(key.clone()).or_default().push(id);
            keys.insert(id, key);
        }
        Self {
            by_key,
            keys,
            taken: BTreeSet::new(),
        }
    }

    /// The local entity with the same ID and key, so a replayed or already
    /// merged remote entity keeps its ID.
    fn claim_same(&mut self, id: u64, key: &K, accept: impl Fn(u64) -> bool) -> bool {
        let same = self.keys.get(&id) == Some(key) && !self.taken.contains(&id) && accept(id);
        if same {
            self.taken.insert(id);
        }
        same
    }

    /// The local entity with the same ID, whatever its key.
    fn claim_id(&mut self, id: u64) -> bool {
        self.keys.contains_key(&id) && self.taken.insert(id)
    }

    /// The first unclaimed local entity with this key.
    fn claim(&mut self, key: &K, accept: impl Fn(u64) -> bool) -> Option<u64> {
        let id = self
            .by_key
            .get(key)?
            .iter()
            .copied()
            .find(|id| !self.taken.contains(id) && accept(*id))?;
        self.taken.insert(id);
        Some(id)
    }
}

type ItemKey = ((u8, u64), Option<String>, String, String);

/// What makes two items created on different devices the same item on a first
/// sync: a saved item by where it is saved and its URL, a Today tab by its
/// Space, URL, title and name.
fn item_key(item: &Item, placement: Placement) -> Option<ItemKey> {
    if is_saved(placement) {
        let url = item.canonical_url.clone()?;
        Some((
            placement_key(placement),
            Some(url),
            String::new(),
            String::new(),
        ))
    } else {
        Some((
            placement_key(placement),
            item.canonical_url.clone(),
            item.title.clone(),
            item.name.clone(),
        ))
    }
}

type FolderKey = (SpaceId, Option<FolderId>, String);

fn folder_key(space_id: SpaceId, parent_id: Option<FolderId>, name: &str) -> FolderKey {
    (space_id, parent_id, name.to_ascii_lowercase())
}

/// A copy of `remote` whose IDs no longer collide with different local
/// entities.
///
/// With a base, entities absent from it are new on each side and never match
/// by content: every remote ID a local entity also uses gets a fresh ID.
///
/// Without a base (first sync), a remote entity matches a local one when they
/// look the same: Spaces by Profile and name, saved items by placement and URL,
/// Today tabs by Space, URL, title and name, folders by Space, parent and name
/// unless both hold Pins and share none, and archived tabs by URL and Space. A
/// matched remote entity takes the local ID; every other remote ID that a
/// local entity uses gets a fresh ID.
///
/// With `edited`, for [`align`], an entity that kept its ID also matches after
/// an edit.
fn remap_remote(
    base: Option<&WorkspaceSnapshot>,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
    ids: &mut Allocator,
    report: &mut MergeReport,
    edited: bool,
) -> Result<WorkspaceSnapshot, WorkspaceError> {
    let mut remap = Remap::default();
    // Content matching is for first syncs only; see `merge_snapshots`.
    let matching = base.is_none();
    let base_spaces: BTreeSet<SpaceId> = base
        .map(|base| base.spaces.iter().map(|space| space.id).collect())
        .unwrap_or_default();
    let base_folders: BTreeSet<FolderId> = base
        .map(|base| base.folders.iter().map(|folder| folder.id).collect())
        .unwrap_or_default();
    let base_used: BTreeSet<ItemId> = base.map(used_item_ids).unwrap_or_default();
    let local_spaces: BTreeSet<SpaceId> = local.spaces.iter().map(|space| space.id).collect();
    let local_folders: BTreeSet<FolderId> = local.folders.iter().map(|folder| folder.id).collect();
    let local_used = used_item_ids(local);

    // Spaces: same-ID matches first, so a content match never steals them.
    let mut candidates = Candidates::new(
        local
            .spaces
            .iter()
            .filter(|space| matching && !base_spaces.contains(&space.id))
            .map(|space| (space.id, space_key(space))),
    );
    let fresh_spaces: Vec<&Space> = remote
        .spaces
        .iter()
        .filter(|space| !base_spaces.contains(&space.id))
        .collect();
    let mut resolved = BTreeSet::new();
    for space in &fresh_spaces {
        if candidates.claim_same(space.id, &space_key(space), |_| true) {
            resolved.insert(space.id);
        }
    }
    if edited {
        for space in &fresh_spaces {
            if !resolved.contains(&space.id)
                && let Some(local_id) = candidates.claim(&space_key(space), |_| true)
            {
                remap.spaces.insert(space.id, local_id);
                resolved.insert(space.id);
            }
        }
        // A renamed Space still holds a Pin it held before.
        let pins = |snapshot: &WorkspaceSnapshot| {
            let mut pins: BTreeMap<SpaceId, BTreeSet<String>> = BTreeMap::new();
            for item in &snapshot.items {
                if let (Placement::Pin { space_id }, Some(url)) =
                    (item.placement, &item.canonical_url)
                {
                    pins.entry(space_id).or_default().insert(url.clone());
                }
            }
            pins
        };
        let (ours, theirs) = (pins(local), pins(remote));
        for space in &fresh_spaces {
            let Some(theirs) = theirs.get(&space.id) else {
                continue;
            };
            if resolved.contains(&space.id) {
                continue;
            }
            let shares = |id: &SpaceId| ours.get(id).is_some_and(|ours| !ours.is_disjoint(theirs));
            let same = std::iter::once(space.id)
                .chain(local.spaces.iter().map(|space| space.id))
                .find(|id| shares(id) && candidates.claim_id(*id));
            if let Some(local_id) = same {
                remap.spaces.insert(space.id, local_id);
                resolved.insert(space.id);
            }
        }
    }
    for space in &fresh_spaces {
        if resolved.contains(&space.id) {
            continue;
        }
        if let Some(local_id) = candidates.claim(&space_key(space), |_| true) {
            remap.spaces.insert(space.id, local_id);
        } else if local_spaces.contains(&space.id) {
            let fresh = Allocator::take(&mut ids.space, "space")?;
            remap.spaces.insert(space.id, fresh);
        }
    }

    // Items, by their placement after the Space remap.
    let mut candidates = Candidates::new(local.items.iter().filter_map(|item| {
        if !matching || base_used.contains(&item.id) {
            return None;
        }
        Some((item.id, item_key(item, item.placement)?))
    }));
    let fresh_items: Vec<(&Item, Option<ItemKey>)> = remote
        .items
        .iter()
        .filter(|item| !base_used.contains(&item.id))
        .map(|item| (item, item_key(item, remap.placement(item.placement))))
        .collect();
    let mut resolved = BTreeSet::new();
    for (item, key) in &fresh_items {
        if key
            .as_ref()
            .is_some_and(|key| candidates.claim_same(item.id, key, |_| true))
        {
            resolved.insert(item.id);
        }
    }
    if edited {
        // An exact match goes first: two Spaces can hold a Pin of the same URL,
        // and the other device may number them the other way round.
        for (item, key) in &fresh_items {
            if !resolved.contains(&item.id)
                && let Some(local_id) = key.as_ref().and_then(|key| candidates.claim(key, |_| true))
            {
                remap.items.insert(item.id, local_id);
                resolved.insert(item.id);
            }
        }
        // A renamed or moved item still has its URL.
        let urls: BTreeMap<ItemId, &str> = local
            .items
            .iter()
            .filter_map(|item| Some((item.id, item.canonical_url.as_deref()?)))
            .collect();
        for (item, _) in &fresh_items {
            if !resolved.contains(&item.id)
                && item.canonical_url.is_some()
                && urls.get(&item.id).copied() == item.canonical_url.as_deref()
                && candidates.claim_id(item.id)
            {
                resolved.insert(item.id);
            }
        }
    }
    for (item, key) in &fresh_items {
        if resolved.contains(&item.id) {
            continue;
        }
        if let Some(local_id) = key.as_ref().and_then(|key| candidates.claim(key, |_| true)) {
            remap.items.insert(item.id, local_id);
        } else if local_used.contains(&item.id) {
            let fresh = Allocator::take(&mut ids.item, "item")?;
            remap.items.insert(item.id, fresh);
        }
    }

    // Archived tabs share the item ID namespace.
    let archived_key = |tab: &ArchivedTab, space_id: SpaceId| (tab.url.clone(), space_id);
    let mut candidates = Candidates::new(
        local
            .archived
            .iter()
            .filter(|tab| matching && !base_used.contains(&tab.id))
            .map(|tab| (tab.id, archived_key(tab, tab.space_id))),
    );
    let fresh_tabs: Vec<(&ArchivedTab, (String, SpaceId))> = remote
        .archived
        .iter()
        .filter(|tab| !base_used.contains(&tab.id))
        .map(|tab| (tab, archived_key(tab, remap.space(tab.space_id))))
        .collect();
    let mut resolved = BTreeSet::new();
    for (tab, key) in &fresh_tabs {
        if candidates.claim_same(tab.id, key, |_| true) {
            resolved.insert(tab.id);
        }
    }
    for (tab, key) in &fresh_tabs {
        if resolved.contains(&tab.id) {
            continue;
        }
        if let Some(local_id) = candidates.claim(key, |_| true) {
            remap.archived.insert(tab.id, local_id);
        } else if local_used.contains(&tab.id) {
            let fresh = Allocator::take(&mut ids.item, "item")?;
            remap.archived.insert(tab.id, fresh);
        }
    }

    // Folders, parents before children so a child's parent is already
    // remapped. Same-name folders match unless both hold Pins and share none,
    // so two distinct folders that happen to share a name stay apart.
    let local_contents: BTreeMap<FolderId, BTreeSet<ItemId>> = local
        .folders
        .iter()
        .map(|folder| (folder.id, folder.items.iter().copied().collect()))
        .collect();
    let mut candidates = Candidates::new(
        local
            .folders
            .iter()
            .filter(|folder| matching && !base_folders.contains(&folder.id))
            .map(|folder| {
                (
                    folder.id,
                    folder_key(folder.space_id, folder.parent_id, &folder.name),
                )
            }),
    );
    let mut by_depth: BTreeMap<usize, Vec<&Folder>> = BTreeMap::new();
    for folder in &remote.folders {
        if !base_folders.contains(&folder.id) {
            by_depth
                .entry(folder_depth_in(&remote.folders, folder.id))
                .or_default()
                .push(folder);
        }
    }
    for level in by_depth.values() {
        let keyed: Vec<(&Folder, FolderKey, BTreeSet<ItemId>)> = level
            .iter()
            .map(|folder| {
                let key = folder_key(
                    remap.space(folder.space_id),
                    folder.parent_id.map(|parent| remap.folder(parent)),
                    &folder.name,
                );
                let items = folder.items.iter().map(|id| remap.item(*id)).collect();
                (*folder, key, items)
            })
            .collect();
        let shares =
            |items: &BTreeSet<ItemId>, local_id: FolderId| match local_contents.get(&local_id) {
                Some(local_items) => {
                    local_items.is_empty() || items.is_empty() || !local_items.is_disjoint(items)
                }
                None => false,
            };
        let mut resolved = BTreeSet::new();
        for (folder, key, items) in &keyed {
            if candidates.claim_same(folder.id, key, |id| shares(items, id)) {
                resolved.insert(folder.id);
            }
        }
        if edited {
            // A renamed or moved folder still holds a Pin it held before.
            for (folder, _, items) in &keyed {
                let kept = local_contents
                    .get(&folder.id)
                    .is_some_and(|ours| !ours.is_disjoint(items));
                if !resolved.contains(&folder.id) && kept && candidates.claim_id(folder.id) {
                    resolved.insert(folder.id);
                }
            }
        }
        for (folder, key, items) in &keyed {
            if resolved.contains(&folder.id) {
                continue;
            }
            if let Some(local_id) = candidates.claim(key, |id| shares(items, id)) {
                remap.folders.insert(folder.id, local_id);
            } else if local_folders.contains(&folder.id) {
                let fresh = Allocator::take(&mut ids.folder, "folder")?;
                remap.folders.insert(folder.id, fresh);
            }
        }
    }

    report.remapped_spaces += count_changed(&remap.spaces);
    report.remapped_folders += count_changed(&remap.folders);
    report.remapped_items += count_changed(&remap.items) + count_changed(&remap.archived);

    let mut out = remote.clone();
    for space in &mut out.spaces {
        space.id = remap.space(space.id);
    }
    for item in &mut out.items {
        item.id = remap.item(item.id);
        item.placement = remap.placement(item.placement);
    }
    for folder in &mut out.folders {
        folder.id = remap.folder(folder.id);
        folder.space_id = remap.space(folder.space_id);
        folder.parent_id = folder.parent_id.map(|parent| remap.folder(parent));
        for item in &mut folder.items {
            *item = remap.item(*item);
        }
    }
    for split in &mut out.splits {
        split.left = remap.item(split.left);
        split.right = remap.item(split.right);
    }
    for tab in &mut out.archived {
        tab.id = remap.archived.get(&tab.id).copied().unwrap_or(tab.id);
        tab.space_id = remap.space(tab.space_id);
    }
    // Remote windows are device-local and never merged.
    out.windows.clear();
    Ok(out)
}

fn index_by<T, K: Ord>(entries: &[T], key: impl Fn(&T) -> K) -> BTreeMap<K, &T> {
    let mut map = BTreeMap::new();
    for entry in entries {
        map.entry(key(entry)).or_insert(entry);
    }
    map
}

/// Local order, then remote entries local lacks, in remote order.
fn union_order(local: impl Iterator<Item = u64>, remote: impl Iterator<Item = u64>) -> Vec<u64> {
    let mut seen = BTreeSet::new();
    local.chain(remote).filter(|id| seen.insert(*id)).collect()
}

/// The Pins that sit in a folder. The sidebar orders them by the folder's list.
fn foldered_pins(folders: &[Folder]) -> BTreeSet<ItemId> {
    folders
        .iter()
        .flat_map(|folder| folder.items.iter().copied())
        .collect()
}

/// IDs by the section that shows them, in order.
type Sections<S> = BTreeMap<S, Vec<u64>>;

fn sections<S: Ord>(entries: impl Iterator<Item = (S, u64)>) -> Sections<S> {
    let mut sections = Sections::new();
    for (section, id) in entries {
        sections.entry(section).or_default().push(id);
    }
    sections
}

/// Favorites by Profile and ungrouped Pins by Space.
fn item_sections(items: &[Item], folders: &[Folder]) -> Sections<(u8, u64)> {
    let foldered = foldered_pins(folders);
    let ordered = |item: &&Item| is_saved(item.placement) && !foldered.contains(&item.id);
    let entries = items.iter().filter(ordered);
    sections(entries.map(|item| (placement_key(item.placement), item.id)))
}

/// Folders by Space and parent.
fn folder_sections(folders: &[Folder]) -> Sections<(SpaceId, Option<FolderId>)> {
    let section = |folder: &Folder| (folder.space_id, folder.parent_id);
    sections(folders.iter().map(|folder| (section(folder), folder.id)))
}

/// Each folder's Pins.
fn pin_sections(folders: &[Folder]) -> Sections<FolderId> {
    folders
        .iter()
        .map(|folder| (folder.id, folder.items.clone()))
        .collect()
}

fn space_labels(spaces: &[Space]) -> BTreeMap<u64, [&str; 3]> {
    spaces
        .iter()
        .map(|space| (space.id, [space.name.as_str(), "", ""]))
        .collect()
}

fn folder_labels(folders: &[Folder]) -> BTreeMap<u64, [&str; 3]> {
    folders
        .iter()
        .map(|folder| (folder.id, [folder.name.as_str(), "", ""]))
        .collect()
}

fn item_labels(items: &[Item]) -> BTreeMap<u64, [&str; 3]> {
    items
        .iter()
        .map(|item| {
            let url = item.canonical_url.as_deref().unwrap_or_default();
            (item.id, [url, item.name.as_str(), item.title.as_str()])
        })
        .collect()
}

type Rank<'a> = (
    std::cmp::Reverse<usize>,
    Vec<Option<&'a [&'a str; 3]>>,
    &'a [u64],
);

/// Merges the order of one kind of entity, section by section.
struct OrderMerge<'a, S> {
    /// `None` on a first sync.
    base: Option<Sections<S>>,
    local: Sections<S>,
    remote: Sections<S>,
    /// What the user sees of each entity. IDs differ between devices, so only
    /// these can make both pick the same order.
    local_labels: BTreeMap<u64, [&'a str; 3]>,
    remote_labels: BTreeMap<u64, [&'a str; 3]>,
}

impl<S: Ord> OrderMerge<'_, S> {
    /// Puts `merged`, the IDs a merge left in `section`, in order.
    fn order(&self, picker: &mut Picker, section: &S, merged: &[u64]) -> Vec<u64> {
        let kept: BTreeSet<u64> = merged.iter().copied().collect();
        let list = |sections: &Sections<S>| -> Vec<u64> {
            let ids = sections.get(section).into_iter().flatten().copied();
            ids.filter(|id| kept.contains(id)).collect()
        };
        let (local, remote) = (list(&self.local), list(&self.remote));
        let conflict = common(&local, &remote) != common(&remote, &local);
        let same_order = self.base.as_ref().map(|base| {
            let base = list(base);
            [&local, &remote].map(|side| common(side, &base) == common(&base, side))
        });
        let remote_leads = match same_order {
            // One side reordered.
            Some([false, true]) => false,
            Some([true, false]) if !picker.diverged => true,
            Some(_) if !picker.diverged => {
                picker.conflicts += usize::from(conflict);
                false
            }
            _ => {
                picker.conflicts += usize::from(conflict);
                self.rank(section, &self.remote, &self.remote_labels)
                    < self.rank(section, &self.local, &self.local_labels)
            }
        };
        let (mut order, other) = if remote_leads {
            (remote, local)
        } else {
            (local, remote)
        };
        if self.base.is_some() {
            weave(&mut order, &other);
        }
        // On a first sync, what only the other device has comes last.
        union_order(
            order.into_iter(),
            other.into_iter().chain(merged.iter().copied()),
        )
    }

    /// Ranks one side's order of a section, the lowest first: the longer list,
    /// then by labels. Both devices rank the same two lists alike.
    fn rank<'b>(
        &self,
        section: &S,
        side: &'b Sections<S>,
        labels: &'b BTreeMap<u64, [&'b str; 3]>,
    ) -> Rank<'b> {
        let ids = side.get(section).map_or(&[][..], Vec::as_slice);
        let labels = ids.iter().map(|id| labels.get(id)).collect();
        (std::cmp::Reverse(ids.len()), labels, ids)
    }

    /// Puts `entries` in merged order. Each section keeps the places it has in
    /// the list, so an order that did not change leaves the list as it was.
    fn arrange<T: Clone>(
        &self,
        picker: &mut Picker,
        entries: &mut [T],
        id: impl Fn(&T) -> u64,
        merged: &Sections<S>,
    ) {
        let places: BTreeMap<u64, usize> = entries
            .iter()
            .enumerate()
            .map(|(place, entry)| (id(entry), place))
            .collect();
        let before = entries.to_vec();
        for (section, ids) in merged {
            let order = self.order(picker, section, ids);
            for (to, from) in ids.iter().zip(&order) {
                entries[places[to]] = before[places[from]].clone();
            }
        }
    }
}

/// The entries of `list` that `other` has too.
fn common(list: &[u64], other: &[u64]) -> Vec<u64> {
    let other: BTreeSet<u64> = other.iter().copied().collect();
    let shared = list.iter().copied().filter(|id| other.contains(id));
    shared.collect()
}

/// Adds what only `other` has to `order`, each entry after the one it follows in
/// `other`. Entries `order` alone has at that place stay ahead of it.
fn weave(order: &mut Vec<u64>, other: &[u64]) {
    let theirs: BTreeSet<u64> = other.iter().copied().collect();
    let mut placed: BTreeSet<u64> = order.iter().copied().collect();
    let mut previous = None;
    for &id in other {
        if placed.insert(id) {
            let after = previous.and_then(|previous| order.iter().position(|id| *id == previous));
            let mut at = after.map_or(0, |after| after + 1);
            while order.get(at).is_some_and(|id| !theirs.contains(id)) {
                at += 1;
            }
            order.insert(at, id);
        }
        previous = Some(id);
    }
}

fn placement_space(placement: Placement) -> Option<SpaceId> {
    match placement {
        Placement::Temporary { space_id } | Placement::Pin { space_id } => Some(space_id),
        Placement::Favorite { .. } => None,
    }
}

/// Any change since `base`, a visit included: a deleted item the other side
/// still used survives rather than vanishing under the user.
fn item_modified(base: &Item, side: &Item) -> bool {
    base != side
}

/// Any change since `base`, opening or closing included.
fn folder_modified(base: &Folder, side: &Folder) -> bool {
    base != side
}

/// Spaces holding items or folders that `side` added or edited since `base`,
/// so deleting such a Space on the other side would lose those edits.
fn touched_spaces(base: Option<&WorkspaceSnapshot>, side: &WorkspaceSnapshot) -> BTreeSet<SpaceId> {
    let mut touched = BTreeSet::new();
    let Some(base) = base else {
        return touched;
    };
    let base_items = index_by(&base.items, |item| item.id);
    let base_folders = index_by(&base.folders, |folder| folder.id);
    for item in &side.items {
        if base_items
            .get(&item.id)
            .is_none_or(|base| item_modified(base, item))
        {
            touched.extend(placement_space(item.placement));
        }
    }
    for folder in &side.folders {
        if base_folders
            .get(&folder.id)
            .is_none_or(|base| folder_modified(base, folder))
        {
            touched.insert(folder.space_id);
        }
    }
    touched
}

fn merge_space(picker: &mut Picker, base: Option<&Space>, local: &Space, remote: &Space) -> Space {
    if base.is_none() {
        // A first sync takes a theme whole, not a mix of two.
        let theme = |space: &Space| {
            let extras = (space.theme_color_2, space.theme_grain, space.theme_angle);
            (space.theme, extras)
        };
        let (theme, extras) = picker.pick(None, &theme(local), &theme(remote));
        return Space {
            id: local.id,
            profile_id: local.profile_id,
            // The names differ in case at most, and capitals sort first.
            name: (&local.name).min(&remote.name).clone(),
            icon: picker.pick(None, &local.icon, &remote.icon),
            theme,
            theme_color_2: extras.0,
            theme_grain: extras.1,
            theme_angle: extras.2,
            agent: picker.pick(None, &local.agent, &remote.agent),
        };
    }
    // Theme fields merge one by one, so one side's grain and the other's
    // angle both survive. Without a theme, the extras mean nothing.
    let theme = picker.pick::<Option<SpaceTheme>>(
        base.map(|base| &base.theme),
        &local.theme,
        &remote.theme,
    );
    let (theme_color_2, theme_grain, theme_angle) = if theme.is_none() {
        (None, 0, None)
    } else {
        (
            picker.pick(
                base.map(|base| &base.theme_color_2),
                &local.theme_color_2,
                &remote.theme_color_2,
            ),
            picker.pick(
                base.map(|base| &base.theme_grain),
                &local.theme_grain,
                &remote.theme_grain,
            ),
            picker.pick(
                base.map(|base| &base.theme_angle),
                &local.theme_angle,
                &remote.theme_angle,
            ),
        )
    };
    Space {
        id: local.id,
        profile_id: local.profile_id,
        name: picker.pick(base.map(|base| &base.name), &local.name, &remote.name),
        icon: picker.pick::<Option<SpaceIcon>>(
            base.map(|base| &base.icon),
            &local.icon,
            &remote.icon,
        ),
        theme,
        theme_color_2,
        theme_grain,
        theme_angle,
        agent: picker.pick(base.map(|base| &base.agent), &local.agent, &remote.agent),
    }
}

/// Whether an item with this placement may hold this URL.
fn valid_placed_url(placement: Placement, url: Option<&str>) -> bool {
    match (placement, url) {
        (Placement::Temporary { .. }, None) => true,
        (Placement::Pin { .. }, Some(url)) => validate_pin_url(url).is_ok(),
        (_, Some(url)) => validate_url(url).is_ok(),
        (_, None) => false,
    }
}

fn merge_item(picker: &mut Picker, base: Option<&Item>, local: &Item, remote: &Item) -> Item {
    // Placement and URL merge independently, so a move on one side and a URL
    // edit on the other both survive. When the pair is invalid (a saved item
    // without a URL, a bookmarklet Favorite), the nearest valid pair wins.
    let placement = picker.pick_section(
        base.map(|base| &base.placement),
        &local.placement,
        &remote.placement,
        |placement| placement_key(*placement),
    );
    let canonical_url = picker.pick(
        base.map(|base| &base.canonical_url),
        &local.canonical_url,
        &remote.canonical_url,
    );
    let candidates = [
        (placement, &canonical_url),
        (placement, &local.canonical_url),
        (placement, &remote.canonical_url),
        (local.placement, &local.canonical_url),
    ];
    let (index, (placement, canonical_url)) = candidates
        .into_iter()
        .enumerate()
        .find(|(_, (placement, url))| valid_placed_url(*placement, url.as_deref()))
        .unwrap_or((3, (local.placement, &local.canonical_url)));
    if index > 0 {
        picker.conflicts += 1;
    }
    let canonical_url = canonical_url.clone();
    Item {
        id: local.id,
        unread_badge_mode: picker.pick::<UnreadBadgeMode>(
            base.map(|base| &base.unread_badge_mode),
            &local.unread_badge_mode,
            &remote.unread_badge_mode,
        ),
        placement,
        canonical_url,
        title: picker.pick(base.map(|base| &base.title), &local.title, &remote.title),
        name: picker.pick(base.map(|base| &base.name), &local.name, &remote.name),
        last_viewed_secs: local.last_viewed_secs.max(remote.last_viewed_secs),
    }
}

fn merge_folder(
    picker: &mut Picker,
    base: Option<&Folder>,
    local: &Folder,
    remote: &Folder,
) -> Folder {
    Folder {
        id: local.id,
        space_id: picker.pick(
            base.map(|base| &base.space_id),
            &local.space_id,
            &remote.space_id,
        ),
        parent_id: picker.pick_section(
            base.map(|base| &base.parent_id),
            &local.parent_id,
            &remote.parent_id,
            |parent| *parent,
        ),
        name: picker.pick(base.map(|base| &base.name), &local.name, &remote.name),
        open: picker.pick(base.map(|base| &base.open), &local.open, &remote.open),
        // `assign_pins_to_folders` settles the rest.
        items: local.items.clone(),
    }
}

fn folder_holding(folders: &[Folder], item_id: ItemId) -> Option<FolderId> {
    folders
        .iter()
        .find(|folder| folder.items.contains(&item_id))
        .map(|folder| folder.id)
}

fn merge_remapped(
    base: Option<&WorkspaceSnapshot>,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
    ids: &mut Allocator,
    picker: &mut Picker,
) -> WorkspaceSnapshot {
    let empty = WorkspaceSnapshot {
        spaces: Vec::new(),
        items: Vec::new(),
        windows: Vec::new(),
        archived: Vec::new(),
        folders: Vec::new(),
        splits: Vec::new(),
        ..local.clone()
    };
    let base_or_empty = base.unwrap_or(&empty);

    // Spaces.
    let touched_local = touched_spaces(base, local);
    let touched_remote = touched_spaces(base, remote);
    let base_spaces = index_by(&base_or_empty.spaces, |space| space.id);
    let local_spaces = index_by(&local.spaces, |space| space.id);
    let remote_spaces = index_by(&remote.spaces, |space| space.id);
    let mut spaces = Vec::new();
    for id in union_order(
        local.spaces.iter().map(|space| space.id),
        remote.spaces.iter().map(|space| space.id),
    ) {
        let base_space = base_spaces.get(&id).copied();
        let merged = match (local_spaces.get(&id), remote_spaces.get(&id)) {
            (Some(local), Some(remote)) => Some(merge_space(picker, base_space, local, remote)),
            (Some(local), None) => picker.one_sided(
                base_space.is_some(),
                *local,
                base_space != Some(*local) || touched_local.contains(&id),
            ),
            (None, Some(remote)) => picker.one_sided(
                base_space.is_some(),
                *remote,
                base_space != Some(*remote) || touched_remote.contains(&id),
            ),
            (None, None) => None,
        };
        spaces.extend(merged);
    }
    if spaces.is_empty() {
        spaces.push(local.spaces[0].clone());
    }
    spaces.truncate(MAX_SPACES);
    let all = |spaces: &[Space]| sections(spaces.iter().map(|space| ((), space.id)));
    let space_order = OrderMerge {
        base: base.map(|base| all(&base.spaces)),
        local: all(&local.spaces),
        remote: all(&remote.spaces),
        local_labels: space_labels(&local.spaces),
        remote_labels: space_labels(&remote.spaces),
    };
    let merged = all(&spaces);
    space_order.arrange(picker, &mut spaces, |space| space.id, &merged);
    let mut agents = BTreeSet::new();
    for space in &mut spaces {
        if space.agent && !agents.insert(space.profile_id) {
            space.agent = false;
        }
    }
    let space_ids: BTreeSet<SpaceId> = spaces.iter().map(|space| space.id).collect();
    let fallback_space = spaces[0].id;

    // Items.
    let base_items = index_by(&base_or_empty.items, |item| item.id);
    let local_items = index_by(&local.items, |item| item.id);
    let remote_items = index_by(&remote.items, |item| item.id);
    let mut items = Vec::new();
    for id in union_order(
        local.items.iter().map(|item| item.id),
        remote.items.iter().map(|item| item.id),
    ) {
        let base_item = base_items.get(&id).copied();
        let merged = match (local_items.get(&id), remote_items.get(&id)) {
            (Some(local), Some(remote)) => Some(merge_item(picker, base_item, local, remote)),
            (Some(local), None) => picker.one_sided(
                base_item.is_some(),
                *local,
                base_item.is_some_and(|base| item_modified(base, local)),
            ),
            (None, Some(remote)) => picker.one_sided(
                base_item.is_some(),
                *remote,
                base_item.is_some_and(|base| item_modified(base, remote)),
            ),
            (None, None) => None,
        };
        items.extend(merged);
    }
    // Items of a Space that could not be kept move to the first Space.
    for item in &mut items {
        match &mut item.placement {
            Placement::Temporary { space_id } | Placement::Pin { space_id }
                if !space_ids.contains(space_id) =>
            {
                *space_id = fallback_space;
                picker.conflicts += 1;
            }
            _ => {}
        }
    }
    if items.len() > MAX_ITEMS {
        // Today tabs go before saved items, newest first.
        let mut excess = items.len() - MAX_ITEMS;
        let mut index = items.len();
        while excess > 0 && index > 0 {
            index -= 1;
            if !is_saved(items[index].placement) {
                items.remove(index);
                excess -= 1;
            }
        }
        items.truncate(MAX_ITEMS);
    }
    // A bookmarklet Pin can't live in the agent Space: the Space stops being
    // the agent Space rather than losing the Pin.
    for space in &mut spaces {
        if space.agent
            && items.iter().any(|item| {
                item.placement == Placement::Pin { space_id: space.id }
                    && item
                        .canonical_url
                        .as_deref()
                        .is_some_and(is_bookmarklet_url)
            })
        {
            space.agent = false;
            picker.conflicts += 1;
        }
    }

    // Folders.
    let base_folders = index_by(&base_or_empty.folders, |folder| folder.id);
    let local_folders = index_by(&local.folders, |folder| folder.id);
    let remote_folders = index_by(&remote.folders, |folder| folder.id);
    let mut folders = Vec::new();
    for id in union_order(
        local.folders.iter().map(|folder| folder.id),
        remote.folders.iter().map(|folder| folder.id),
    ) {
        let base_folder = base_folders.get(&id).copied();
        let merged = match (local_folders.get(&id), remote_folders.get(&id)) {
            (Some(local), Some(remote)) => Some(merge_folder(picker, base_folder, local, remote)),
            (Some(local), None) => picker.one_sided(
                base_folder.is_some(),
                *local,
                base_folder.is_some_and(|base| folder_modified(base, local)),
            ),
            (None, Some(remote)) => picker.one_sided(
                base_folder.is_some(),
                *remote,
                base_folder.is_some_and(|base| folder_modified(base, remote)),
            ),
            (None, None) => None,
        };
        folders.extend(merged);
    }
    folders.truncate(MAX_FOLDERS);
    for folder in &mut folders {
        if !space_ids.contains(&folder.space_id) {
            folder.space_id = fallback_space;
            folder.parent_id = None;
            picker.conflicts += 1;
        }
    }
    let folder_order = OrderMerge {
        base: base.map(|base| folder_sections(&base.folders)),
        local: folder_sections(&local.folders),
        remote: folder_sections(&remote.folders),
        local_labels: folder_labels(&local.folders),
        remote_labels: folder_labels(&remote.folders),
    };
    let merged = folder_sections(&folders);
    folder_order.arrange(picker, &mut folders, |folder| folder.id, &merged);
    assign_pins_to_folders(base, local, remote, &items, &mut folders, picker);
    repair_folder_tree(&mut folders);

    // Pins, now that each one's folder is settled.
    let pin_order = OrderMerge {
        base: base.map(|base| pin_sections(&base.folders)),
        local: pin_sections(&local.folders),
        remote: pin_sections(&remote.folders),
        local_labels: item_labels(&local.items),
        remote_labels: item_labels(&remote.items),
    };
    for folder in &mut folders {
        folder.items = pin_order.order(picker, &folder.id, &folder.items);
    }
    let item_order = OrderMerge {
        base: base.map(|base| item_sections(&base.items, &base.folders)),
        local: item_sections(&local.items, &local.folders),
        remote: item_sections(&remote.items, &remote.folders),
        local_labels: item_labels(&local.items),
        remote_labels: item_labels(&remote.items),
    };
    let merged = item_sections(&items, &folders);
    item_order.arrange(picker, &mut items, |item| item.id, &merged);

    // Splits: a pair either side ended since the base ends.
    let split_key = |split: &Split| (split.left, split.right);
    let base_splits: BTreeSet<(ItemId, ItemId)> =
        base_or_empty.splits.iter().map(split_key).collect();
    let local_splits: BTreeSet<(ItemId, ItemId)> = local.splits.iter().map(split_key).collect();
    let remote_splits: BTreeSet<(ItemId, ItemId)> = remote.splits.iter().map(split_key).collect();
    let item_index = index_by(&items, |item| item.id);
    let mut placed = BTreeSet::new();
    let mut splits = Vec::new();
    for split in local.splits.iter().chain(&remote.splits) {
        let key = split_key(split);
        let in_local = local_splits.contains(&key);
        let in_remote = remote_splits.contains(&key);
        let in_base = base_splits.contains(&key);
        let keep = (in_local && in_remote) || (!in_base && (in_local || in_remote));
        if !keep || splits.contains(split) {
            continue;
        }
        let (Some(left), Some(right)) = (item_index.get(&split.left), item_index.get(&split.right))
        else {
            continue;
        };
        let same_space = placement_space(left.placement).is_some()
            && placement_space(left.placement) == placement_space(right.placement);
        let both_pins = matches!(left.placement, Placement::Pin { .. })
            && matches!(right.placement, Placement::Pin { .. });
        if split.left != split.right
            && same_space
            && !both_pins
            && !placed.contains(&split.left)
            && !placed.contains(&split.right)
            && splits.len() < MAX_SPLITS
        {
            placed.insert(split.left);
            placed.insert(split.right);
            splits.push(*split);
        }
    }

    // Archived tabs: 3-way by ID, the newer close wins, oldest first.
    let base_archived = index_by(&base_or_empty.archived, |tab| tab.id);
    let local_archived = index_by(&local.archived, |tab| tab.id);
    let remote_archived = index_by(&remote.archived, |tab| tab.id);
    let live: BTreeSet<ItemId> = items.iter().map(|item| item.id).collect();
    let mut archived: Vec<ArchivedTab> = Vec::new();
    for id in union_order(
        local.archived.iter().map(|tab| tab.id),
        remote.archived.iter().map(|tab| tab.id),
    ) {
        if live.contains(&id) {
            continue;
        }
        let tab = match (local_archived.get(&id), remote_archived.get(&id)) {
            (Some(local), Some(remote)) => Some(if remote.archived_secs > local.archived_secs {
                *remote
            } else {
                *local
            }),
            // Reopened or expired on the other side since the base: gone,
            // unless this side archived it again or changed it since.
            (Some(tab), None) | (None, Some(tab)) => match base_archived.get(&id) {
                Some(base_tab) if base_tab == tab => None,
                Some(_) => {
                    picker.conflicts += 1;
                    Some(*tab)
                }
                None => Some(*tab),
            },
            (None, None) => None,
        };
        archived.extend(tab.cloned());
    }
    archived.sort_by_key(|tab| tab.archived_secs);
    let excess = archived.len().saturating_sub(MAX_ARCHIVED_TABS);
    archived.drain(..excess);

    // Device-local window state, repaired against the merged Spaces and items.
    let mut windows = local.windows.clone();
    for window in &mut windows {
        if !space_ids.contains(&window.space_id) {
            window.space_id = fallback_space;
        }
        if let Some(selected) = window.selected_item_id {
            let shown = item_index
                .get(&selected)
                .is_some_and(|item| visible(item.placement, window.space_id));
            if !shown {
                window.selected_item_id = None;
            }
        }
    }

    let archive_interval = picker.pick::<ArchiveInterval>(
        base.map(|base| &base.archive_interval),
        &local.archive_interval,
        &remote.archive_interval,
    );

    let past =
        |ids: &mut dyn Iterator<Item = u64>| ids.map(|id| id.saturating_add(1)).max().unwrap_or(1);
    let next_space_id = ids
        .space
        .max(past(&mut spaces.iter().map(|space| space.id)));
    let next_folder_id = ids
        .folder
        .max(past(&mut folders.iter().map(|folder| folder.id)));
    let next_item_id = ids.item.max(past(
        &mut items
            .iter()
            .map(|item| item.id)
            .chain(archived.iter().map(|tab| tab.id)),
    ));
    let next_window_id = ids
        .window
        .max(past(&mut windows.iter().map(|window| window.id)));

    WorkspaceSnapshot {
        version: SNAPSHOT_VERSION,
        profile_id: local.profile_id,
        spaces,
        items,
        windows,
        archived,
        open_secs: local.open_secs.max(remote.open_secs),
        archive_interval,
        folders,
        splits,
        quick_start_pending: local.quick_start_pending && remote.quick_start_pending,
        next_space_id,
        next_item_id,
        next_window_id,
        next_folder_id,
    }
}

/// Settles which folder each Pin sits in, 3-way like any other field, so a Pin
/// both sides filed differently lands in exactly one folder. Entries that are
/// not Pins of the folder's Space are dropped and show ungrouped.
fn assign_pins_to_folders(
    base: Option<&WorkspaceSnapshot>,
    local: &WorkspaceSnapshot,
    remote: &WorkspaceSnapshot,
    items: &[Item],
    folders: &mut [Folder],
    picker: &mut Picker,
) {
    let base_items: BTreeSet<ItemId> = base
        .map(|base| base.items.iter().map(|item| item.id).collect())
        .unwrap_or_default();
    let local_items: BTreeSet<ItemId> = local.items.iter().map(|item| item.id).collect();
    let remote_items: BTreeSet<ItemId> = remote.items.iter().map(|item| item.id).collect();
    let folder_spaces: BTreeMap<FolderId, SpaceId> = folders
        .iter()
        .map(|folder| (folder.id, folder.space_id))
        .collect();
    let folder_order: Vec<FolderId> = folders.iter().map(|folder| folder.id).collect();

    let mut owner: BTreeMap<ItemId, FolderId> = BTreeMap::new();
    for item in items {
        let Placement::Pin { space_id } = item.placement else {
            continue;
        };
        let local_owner = folder_holding(&local.folders, item.id);
        let remote_owner = folder_holding(&remote.folders, item.id);
        let chosen = match (
            local_items.contains(&item.id),
            remote_items.contains(&item.id),
        ) {
            (true, true) => {
                let base_owner = base
                    .filter(|_| base_items.contains(&item.id))
                    .map(|base| folder_holding(&base.folders, item.id));
                let one_changed = local_owner == remote_owner
                    || base_owner.is_some_and(|base_owner| {
                        local_owner == base_owner || remote_owner == base_owner
                    });
                match (local_owner, remote_owner) {
                    _ if one_changed => {
                        picker.pick(base_owner.as_ref(), &local_owner, &remote_owner)
                    }
                    // Filed into two folders: the first folder in merged order
                    // that can hold the Pin wins, whichever side filed it.
                    (Some(l), Some(r)) => {
                        picker.conflicts += 1;
                        folder_order
                            .iter()
                            .copied()
                            .find(|id| {
                                (*id == l || *id == r) && folder_spaces.get(id) == Some(&space_id)
                            })
                            .or(Some(l))
                    }
                    (l, r) if base_owner.is_none() => l.or(r),
                    _ => picker.pick(base_owner.as_ref(), &local_owner, &remote_owner),
                }
            }
            (true, false) => local_owner,
            (false, _) => remote_owner,
        };
        if let Some(folder) = chosen.filter(|folder| folder_spaces.get(folder) == Some(&space_id)) {
            owner.insert(item.id, folder);
        }
    }

    let mut placed = BTreeSet::new();
    for folder in folders.iter_mut() {
        folder
            .items
            .retain(|id| owner.get(id) == Some(&folder.id) && placed.insert(*id));
    }
    for item in items {
        if let Some(&folder_id) = owner.get(&item.id) {
            if placed.insert(item.id) {
                if let Some(folder) = folders.iter_mut().find(|folder| folder.id == folder_id) {
                    folder.items.push(item.id);
                }
            }
        }
    }
}

/// Promotes folders to top level when their parent is gone or in another
/// Space, when they sit in a cycle, or when they nest `MAX_FOLDER_DEPTH` deep.
fn repair_folder_tree(folders: &mut [Folder]) {
    let spaces: BTreeMap<FolderId, SpaceId> = folders
        .iter()
        .map(|folder| (folder.id, folder.space_id))
        .collect();
    for folder in folders.iter_mut() {
        if let Some(parent) = folder.parent_id {
            if parent == folder.id || spaces.get(&parent) != Some(&folder.space_id) {
                folder.parent_id = None;
            }
        }
    }
    for index in 0..folders.len() {
        let mut seen = BTreeSet::from([folders[index].id]);
        let mut current = folders[index].parent_id;
        while let Some(parent) = current {
            if !seen.insert(parent) {
                folders[index].parent_id = None;
                break;
            }
            current = folders
                .iter()
                .find(|folder| folder.id == parent)
                .and_then(|folder| folder.parent_id);
        }
    }
    for _ in 0..folders.len() {
        let mut promoted = false;
        for index in 0..folders.len() {
            if folder_depth_in(folders, folders[index].id) >= MAX_FOLDER_DEPTH {
                folders[index].parent_id = None;
                promoted = true;
            }
        }
        if !promoted {
            break;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{DEFAULT_PROFILE_ID, WindowState};

    fn space(id: SpaceId, name: &str) -> Space {
        Space {
            id,
            profile_id: DEFAULT_PROFILE_ID,
            name: name.to_string(),
            icon: None,
            theme: None,
            theme_color_2: None,
            theme_grain: 0,
            theme_angle: None,
            agent: false,
        }
    }

    fn pin(id: ItemId, space_id: SpaceId, url: &str) -> Item {
        Item {
            unread_badge_mode: UnreadBadgeMode::Count,
            id,
            placement: Placement::Pin { space_id },
            canonical_url: Some(url.to_string()),
            title: String::new(),
            name: String::new(),
            last_viewed_secs: 0,
        }
    }

    fn favorite(id: ItemId, url: &str) -> Item {
        Item {
            placement: Placement::Favorite {
                profile_id: DEFAULT_PROFILE_ID,
            },
            ..pin(id, 1, url)
        }
    }

    fn today(id: ItemId, space_id: SpaceId) -> Item {
        Item {
            placement: Placement::Temporary { space_id },
            canonical_url: None,
            ..pin(id, space_id, "https://unused.test/")
        }
    }

    fn folder(
        id: FolderId,
        space_id: SpaceId,
        parent_id: Option<FolderId>,
        name: &str,
        items: &[ItemId],
    ) -> Folder {
        Folder {
            id,
            space_id,
            parent_id,
            name: name.to_string(),
            open: true,
            items: items.to_vec(),
        }
    }

    /// A valid snapshot with the given content and counters just past it.
    fn snapshot(spaces: Vec<Space>, items: Vec<Item>, folders: Vec<Folder>) -> WorkspaceSnapshot {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.quick_start_pending = false;
        snapshot.windows[0].space_id = spaces[0].id;
        snapshot.next_space_id = spaces.iter().map(|s| s.id + 1).max().unwrap_or(1);
        snapshot.next_item_id = items.iter().map(|i| i.id + 1).max().unwrap_or(1);
        snapshot.next_folder_id = folders.iter().map(|f| f.id + 1).max().unwrap_or(1);
        snapshot.spaces = spaces;
        snapshot.items = items;
        snapshot.folders = folders;
        Workspace::from_snapshot(snapshot.clone()).expect("fixture loads");
        snapshot
    }

    fn merge(
        base: Option<&WorkspaceSnapshot>,
        local: &WorkspaceSnapshot,
        remote: &WorkspaceSnapshot,
    ) -> MergeOutcome {
        let outcome = merge_snapshots(base, local, remote).expect("merge succeeds");
        Workspace::from_snapshot(outcome.snapshot.clone()).expect("merged snapshot loads");
        outcome
    }

    fn item<'a>(snapshot: &'a WorkspaceSnapshot, url: &str) -> &'a Item {
        snapshot
            .items
            .iter()
            .find(|item| item.canonical_url.as_deref() == Some(url))
            .unwrap_or_else(|| panic!("{url} missing"))
    }

    fn folder_named<'a>(snapshot: &'a WorkspaceSnapshot, name: &str) -> &'a Folder {
        snapshot
            .folders
            .iter()
            .find(|folder| folder.name == name)
            .unwrap_or_else(|| panic!("folder {name} missing"))
    }

    fn base_snapshot() -> WorkspaceSnapshot {
        snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/"), today(2, 1)],
            vec![folder(1, 1, None, "Root", &[1])],
        )
    }

    #[test]
    fn colliding_offline_ids_remap_remote_and_cascade() {
        let base = base_snapshot();
        // Both devices create Space 2, a Pin 3 in it, folder 2 holding the Pin
        // with a nested folder 3, and a split of new Today tabs 4 and 5.
        let side = |name: &str, url: &str| {
            let mut s = base.clone();
            s.spaces.push(space(2, name));
            s.items.push(pin(3, 2, url));
            s.items.push(today(4, 2));
            s.items.push(today(5, 2));
            s.folders
                .push(folder(2, 2, None, &format!("{name} folder"), &[3]));
            s.folders
                .push(folder(3, 2, Some(2), &format!("{name} child"), &[]));
            s.splits.push(Split { left: 4, right: 5 });
            s.next_space_id = 3;
            s.next_item_id = 6;
            s.next_folder_id = 4;
            Workspace::from_snapshot(s.clone()).expect("side loads");
            s
        };
        let local = side("Work", "https://local.test/");
        let remote = side("Home", "https://remote.test/");

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(outcome.report.remapped_spaces, 1);
        assert_eq!(outcome.report.remapped_folders, 2);
        assert_eq!(outcome.report.remapped_items, 3);

        let names: Vec<&str> = merged.spaces.iter().map(|s| s.name.as_str()).collect();
        assert_eq!(names, [DEFAULT_SPACE_NAME, "Work", "Home"]);
        let home = merged.spaces.iter().find(|s| s.name == "Home").unwrap().id;
        assert_ne!(home, 2);

        let remote_pin = item(merged, "https://remote.test/");
        assert_eq!(remote_pin.placement, Placement::Pin { space_id: home });
        assert_eq!(item(merged, "https://local.test/").id, 3);
        assert_ne!(remote_pin.id, 3);

        let home_folder = folder_named(merged, "Home folder");
        assert_eq!(home_folder.space_id, home);
        assert_eq!(home_folder.items, [remote_pin.id]);
        assert_eq!(
            folder_named(merged, "Home child").parent_id,
            Some(home_folder.id)
        );
        assert_eq!(folder_named(merged, "Work folder").items, [3]);
        assert_eq!(folder_named(merged, "Work child").parent_id, Some(2));

        assert_eq!(merged.splits.len(), 2);
        assert_eq!(merged.splits[0], Split { left: 4, right: 5 });
        let remote_split = merged.splits[1];
        for id in [remote_split.left, remote_split.right] {
            let tab = merged.items.iter().find(|i| i.id == id).unwrap();
            assert_eq!(tab.placement, Placement::Temporary { space_id: home });
        }
        assert!(merged.next_item_id > remote_split.left.max(remote_split.right));
    }

    #[test]
    fn first_sync_dedupes_everyday_and_saved_items() {
        let local = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME), space(2, "Work")],
            vec![
                favorite(1, "https://mail.test/"),
                pin(2, 1, "https://a.test/"),
                pin(3, 2, "https://work.test/"),
            ],
            vec![folder(1, 1, None, "Reading", &[2])],
        );
        // The other device numbered things differently.
        let remote = snapshot(
            vec![space(1, "Home"), space(2, "everyday")],
            vec![
                pin(1, 2, "https://a.test/"),
                favorite(2, "https://mail.test/"),
                pin(3, 1, "https://home.test/"),
            ],
            vec![folder(1, 2, None, "reading", &[1])],
        );

        let outcome = merge(None, &local, &remote);
        let merged = &outcome.snapshot;
        let names: Vec<&str> = merged.spaces.iter().map(|s| s.name.as_str()).collect();
        assert_eq!(names, [DEFAULT_SPACE_NAME, "Work", "Home"]);
        let everyday_count = merged
            .spaces
            .iter()
            .filter(|s| s.name.eq_ignore_ascii_case(DEFAULT_SPACE_NAME))
            .count();
        assert_eq!(everyday_count, 1);

        let urls: Vec<&str> = merged
            .items
            .iter()
            .filter_map(|i| i.canonical_url.as_deref())
            .collect();
        assert_eq!(
            urls,
            [
                "https://mail.test/",
                "https://a.test/",
                "https://work.test/",
                "https://home.test/"
            ]
        );
        assert_eq!(item(merged, "https://a.test/").id, 2);
        assert_eq!(item(merged, "https://mail.test/").id, 1);
        let home = merged.spaces.iter().find(|s| s.name == "Home").unwrap().id;
        assert_eq!(
            item(merged, "https://home.test/").placement,
            Placement::Pin { space_id: home }
        );

        assert_eq!(merged.folders.len(), 1);
        assert_eq!(merged.folders[0].items, [2]);
    }

    fn styled(id: SpaceId, name: &str, icon: &str, color: Option<u32>) -> Space {
        Space {
            icon: Some(SpaceIcon::Named(icon.to_string())),
            theme: color.map(|color| SpaceTheme { color, opacity: 70 }),
            theme_grain: if color.is_some() { 20 } else { 0 },
            ..space(id, name)
        }
    }

    #[test]
    fn first_sync_never_merges_spaces_with_different_names() {
        const PINK: u32 = 0xff69b4;
        let side = |space: Space, url: &str| {
            let mut side = snapshot(
                vec![space],
                vec![pin(1, 1, "https://both.test/"), pin(2, 1, url), today(3, 1)],
                vec![folder(1, 1, None, "Reading", &[1, 2])],
            );
            side.windows[0].selected_item_id = Some(2);
            side
        };
        let mac = side(styled(1, "Personal", "dog", None), "https://mac.test/");
        let linux = side(styled(1, "Bit", "code", Some(PINK)), "https://linux.test/");

        for (local, remote) in [(&mac, &linux), (&linux, &mac)] {
            let outcome = merge(None, local, remote);
            let merged = &outcome.snapshot;
            assert_eq!(outcome.report.remapped_spaces, 1);
            assert_eq!(outcome.report.conflicts_resolved, 0);
            assert_eq!(merged.spaces.len(), 2);
            // In the same order on both devices.
            let names: Vec<&str> = merged.spaces.iter().map(|s| s.name.as_str()).collect();
            assert_eq!(names, ["Bit", "Personal"]);
            assert!(merged.spaces.contains(&local.spaces[0]));
            let added = merged.spaces.iter().find(|s| s.id != 1).unwrap();
            assert_ne!(added.id, 1);
            assert_eq!(
                *added,
                Space {
                    id: added.id,
                    ..remote.spaces[0].clone()
                }
            );
            assert_eq!(merged.windows, local.windows);

            // Every item and folder is still in the Space it came from.
            assert_eq!(merged.items.len(), 6);
            for (side, space_id) in [(local, 1), (remote, added.id)] {
                let url = side.items[1].canonical_url.as_deref().unwrap();
                assert_eq!(item(merged, url).placement, Placement::Pin { space_id });
                let tabs = merged
                    .items
                    .iter()
                    .filter(|item| item.placement == Placement::Temporary { space_id });
                assert_eq!(tabs.count(), 1);
                let folders: Vec<&Folder> = merged
                    .folders
                    .iter()
                    .filter(|folder| folder.space_id == space_id)
                    .collect();
                assert_eq!(folders.len(), 1);
                assert_eq!(folders[0].items.len(), 2);
                assert!(folders[0].items.contains(&item(merged, url).id));
            }
        }
    }

    #[test]
    fn first_sync_replaces_an_untouched_default_space() {
        let mut fresh = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![today(1, 1)],
            Vec::new(),
        );
        fresh.windows[0].selected_item_id = Some(1);
        let real = snapshot(
            vec![styled(1, "Personal", "dog", None)],
            vec![pin(1, 1, "https://a.test/")],
            Vec::new(),
        );
        for (local, remote) in [(&fresh, &real), (&real, &fresh)] {
            let merged = merge(None, local, remote).snapshot;
            assert_eq!(merged.spaces, real.spaces);
            assert_eq!(merged.windows, local.windows);
            // The open tab of the replaced Space is still there.
            assert_eq!(merged.items.len(), 2);
        }

        // Anything the user did to it keeps it.
        let mut themed = fresh.clone();
        themed.spaces[0] = styled(1, DEFAULT_SPACE_NAME, "star", None);
        let mut pinned = fresh.clone();
        pinned.items[0] = pin(1, 1, "https://mine.test/");
        let mut favored = fresh.clone();
        favored.items[0] = favorite(1, "https://mine.test/");
        let mut filed = fresh.clone();
        filed.folders.push(folder(1, 1, None, "Mine", &[]));
        filed.next_folder_id = 2;
        for mut touched in [themed, pinned, favored, filed] {
            touched.windows[0].selected_item_id = None;
            for (local, remote) in [(&touched, &real), (&real, &touched)] {
                let merged = merge(None, local, remote).snapshot;
                assert_eq!(merged.spaces.len(), 2);
            }
        }

        // Two real Spaces fill in for one default, and nothing doubles.
        let two = snapshot(
            vec![styled(4, "Work", "star", None), space(1, "Personal")],
            Vec::new(),
            Vec::new(),
        );
        for (local, remote) in [(&fresh, &two), (&two, &fresh)] {
            let spaces = merge(None, local, remote).snapshot.spaces;
            let mut names: Vec<&str> = spaces.iter().map(|s| s.name.as_str()).collect();
            names.sort_unstable();
            assert_eq!(names, ["Personal", "Work"]);
        }
    }

    #[test]
    fn first_sync_keeps_the_look_of_a_space_both_sides_have() {
        let plain = snapshot(vec![space(1, "Bit")], Vec::new(), Vec::new());
        let pink = snapshot(
            vec![styled(3, "bit", "code", Some(0xff69b4))],
            Vec::new(),
            Vec::new(),
        );
        let blue = snapshot(
            vec![styled(2, "Bit", "star", Some(0x0000ff))],
            Vec::new(),
            Vec::new(),
        );
        let look = |snapshot: &WorkspaceSnapshot| {
            assert_eq!(snapshot.spaces.len(), 1);
            Space {
                id: 0,
                name: String::new(),
                ..snapshot.spaces[0].clone()
            }
        };
        for (local, remote) in [(&plain, &pink), (&pink, &plain)] {
            assert_eq!(look(&merge(None, local, remote).snapshot), look(&pink));
        }
        // Two custom looks: both devices settle on the same one.
        assert_eq!(
            look(&merge(None, &pink, &blue).snapshot),
            look(&merge(None, &blue, &pink).snapshot)
        );
    }

    #[test]
    fn a_rename_since_the_base_still_goes_through() {
        let base = snapshot(
            vec![styled(1, "Personal", "dog", None)],
            vec![pin(1, 1, "https://a.test/")],
            Vec::new(),
        );
        let mut renamed = base.clone();
        renamed.spaces[0].name = String::from("Home");
        for (local, remote) in [(&base, &renamed), (&renamed, &base)] {
            let outcome = merge(Some(&base), local, remote);
            assert_eq!(outcome.snapshot.spaces, renamed.spaces);
            assert_eq!(outcome.snapshot.items, base.items);
            assert_eq!(outcome.report, MergeReport::default());
        }
    }

    #[test]
    fn delete_wins_over_unmodified_and_edit_wins_over_delete() {
        let base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME), space(2, "Work")],
            vec![
                pin(1, 1, "https://a.test/"),
                pin(2, 1, "https://b.test/"),
                pin(3, 2, "https://c.test/"),
            ],
            Vec::new(),
        );
        // Local deletes Pin 1 and Space 2 (with its Pin 3); remote leaves Pin 1
        // alone but renames Pin 2, which local also deleted, and edits Pin 3.
        let mut local = base.clone();
        local.items.clear();
        local.spaces.retain(|space| space.id != 2);
        let mut remote = base.clone();
        remote.items[1].name = String::from("Renamed");
        remote.items[2].title = String::from("Edited");

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert!(merged.items.iter().all(|i| i.id != 1), "delete wins");
        assert_eq!(item(merged, "https://b.test/").name, "Renamed");
        assert_eq!(item(merged, "https://c.test/").title, "Edited");
        // Space 2 survives because remote edited a Pin inside it.
        assert!(merged.spaces.iter().any(|s| s.id == 2));
        assert_eq!(outcome.report.conflicts_resolved, 3);

        // With no edit on the remote side, local's deletes all go through.
        let outcome = merge(Some(&base), &local, &base);
        assert!(outcome.snapshot.items.is_empty());
        assert_eq!(outcome.snapshot.spaces.len(), 1);
        assert_eq!(outcome.report.conflicts_resolved, 0);
    }

    #[test]
    fn concurrent_reparenting_cycle_is_broken() {
        let base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/")],
            vec![folder(1, 1, None, "A", &[1]), folder(2, 1, None, "B", &[])],
        );
        let mut local = base.clone();
        local.folders[0].parent_id = Some(2); // A into B
        let mut remote = base.clone();
        remote.folders[1].parent_id = Some(1); // B into A

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        let parent = |id| {
            merged
                .folders
                .iter()
                .find(|f| f.id == id)
                .unwrap()
                .parent_id
        };
        assert!(
            !(parent(1) == Some(2) && parent(2) == Some(1)),
            "cycle broken"
        );
        assert!(parent(1).is_none() || parent(2).is_none());
        assert_eq!(merged.folders.len(), 2);
        assert_eq!(folder_named(merged, "A").items, [1]);
    }

    #[test]
    fn pin_filed_into_two_folders_ends_in_one() {
        let base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/")],
            vec![folder(1, 1, None, "A", &[]), folder(2, 1, None, "B", &[])],
        );
        let mut local = base.clone();
        local.folders[0].items = vec![1];
        let mut remote = base.clone();
        remote.folders[1].items = vec![1];

        let outcome = merge(Some(&base), &local, &remote);
        let holders: Vec<&str> = outcome
            .snapshot
            .folders
            .iter()
            .filter(|f| f.items.contains(&1))
            .map(|f| f.name.as_str())
            .collect();
        assert_eq!(holders, ["A"]);
        assert!(outcome.report.conflicts_resolved >= 1);

        // Only remote moved it: remote's folder wins.
        let outcome = merge(Some(&base), &base, &remote);
        assert_eq!(folder_named(&outcome.snapshot, "B").items, [1]);
        assert!(folder_named(&outcome.snapshot, "A").items.is_empty());
    }

    #[test]
    fn local_windows_survive_and_repair_when_remote_deletes_their_space() {
        let base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME), space(2, "Work")],
            vec![pin(1, 2, "https://a.test/"), favorite(2, "https://f.test/")],
            Vec::new(),
        );
        let mut local = base.clone();
        local.windows = vec![
            WindowState {
                id: 1,
                space_id: 2,
                selected_item_id: Some(1),
            },
            WindowState {
                id: 3,
                space_id: 2,
                selected_item_id: Some(2),
            },
        ];
        local.next_window_id = 4;
        local.quick_start_pending = true;
        local.open_secs = 10;
        let mut remote = base.clone();
        remote.spaces.retain(|s| s.id != 2);
        remote.items.retain(|i| i.id != 1);
        remote.windows = vec![WindowState {
            id: 7,
            space_id: 1,
            selected_item_id: None,
        }];
        remote.next_window_id = 8;
        remote.open_secs = 99;

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(merged.spaces.len(), 1);
        assert_eq!(
            merged.windows,
            [
                WindowState {
                    id: 1,
                    space_id: 1,
                    selected_item_id: None,
                },
                WindowState {
                    id: 3,
                    space_id: 1,
                    selected_item_id: Some(2),
                },
            ]
        );
        assert_eq!(merged.next_window_id, 8);
        assert_eq!(merged.open_secs, 99);
        assert!(!merged.quick_start_pending);
    }

    #[test]
    fn scalar_fields_merge_three_way() {
        let base = base_snapshot();
        let mut local = base.clone();
        local.spaces[0].name = String::from("Local name");
        local.items[0].last_viewed_secs = 5;
        let mut remote = base.clone();
        remote.spaces[0].icon = Some(SpaceIcon::Named(String::from("star")));
        remote.items[0].title = String::from("Remote title");
        remote.items[0].last_viewed_secs = 9;
        remote.archive_interval = ArchiveInterval::Days7;

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(merged.spaces[0].name, "Local name");
        assert_eq!(
            merged.spaces[0].icon,
            Some(SpaceIcon::Named(String::from("star")))
        );
        assert_eq!(merged.items[0].title, "Remote title");
        assert_eq!(merged.items[0].last_viewed_secs, 9);
        assert_eq!(merged.archive_interval, ArchiveInterval::Days7);
        assert_eq!(outcome.report.conflicts_resolved, 0);

        // Both renamed: local wins and the conflict is counted.
        remote.spaces[0].name = String::from("Remote name");
        let outcome = merge(Some(&base), &local, &remote);
        assert_eq!(outcome.snapshot.spaces[0].name, "Local name");
        assert_eq!(outcome.report.conflicts_resolved, 1);
    }

    #[test]
    fn archived_tabs_merge_by_id_and_stay_bounded() {
        let mut base = base_snapshot();
        let tab = |id, secs| ArchivedTab {
            id,
            space_id: 1,
            url: format!("https://archived.test/{id}"),
            title: String::new(),
            archived_secs: secs,
        };
        base.archived = vec![tab(10, 1)];
        base.next_item_id = 11;
        let mut local = base.clone();
        local.archived = vec![tab(10, 5)];
        let mut remote = base.clone();
        remote.archived = vec![tab(10, 7), tab(11, 3)];
        remote.next_item_id = 12;

        let merged = merge(Some(&base), &local, &remote).snapshot;
        let entries: Vec<(ItemId, u64)> = merged
            .archived
            .iter()
            .map(|t| (t.id, t.archived_secs))
            .collect();
        assert_eq!(entries, [(11, 3), (10, 7)]);
    }

    #[test]
    fn rejects_version_and_profile_mismatch() {
        let base = base_snapshot();
        let mut other = base.clone();
        other.version = 2;
        assert_eq!(
            merge_snapshots(None, &base, &other),
            Err(WorkspaceError::UnsupportedSnapshotVersion(2))
        );
        let mut other = base.clone();
        other.profile_id = 2;
        assert!(matches!(
            merge_snapshots(None, &base, &other),
            Err(WorkspaceError::InvalidSnapshot(_))
        ));
    }

    #[test]
    fn merging_again_is_stable_and_never_panics() {
        let base = base_snapshot();
        let mut local = base.clone();
        local.spaces.push(space(2, "Work"));
        local.items.push(pin(3, 2, "https://local.test/"));
        local.folders.push(folder(2, 2, None, "L", &[3]));
        local.next_space_id = 3;
        local.next_item_id = 4;
        local.next_folder_id = 3;
        let mut remote = base.clone();
        remote.spaces.push(space(2, "Home"));
        remote.items.push(pin(3, 2, "https://remote.test/"));
        remote.items.retain(|i| i.id != 2);
        remote.folders.push(folder(2, 2, None, "R", &[3]));
        remote.next_space_id = 3;
        remote.next_item_id = 4;
        remote.next_folder_id = 3;

        let merged = merge(Some(&base), &local, &remote).snapshot;
        // Callers advance the base to the merged snapshot after each sync.
        let again = merge(Some(&merged), &merged, &merged);
        assert_eq!(again.snapshot, merged);
        assert_eq!(again.report, MergeReport::default());
        assert_eq!(merge(None, &merged, &merged).snapshot, merged);
    }

    #[test]
    fn replaying_colliding_offline_ids_is_idempotent() {
        let base = base_snapshot();
        let side = |name: &str, url: &str| {
            let mut s = base.clone();
            s.spaces.push(space(2, name));
            s.items.push(pin(3, 2, url));
            s.items.push(today(4, 2));
            s.items.push(today(5, 2));
            s.folders
                .push(folder(2, 2, None, &format!("{name} folder"), &[3]));
            s.folders
                .push(folder(3, 2, Some(2), &format!("{name} child"), &[]));
            s.splits.push(Split { left: 4, right: 5 });
            s.next_space_id = 3;
            s.next_item_id = 6;
            s.next_folder_id = 4;
            s
        };
        let local = side("Work", "https://local.test/");
        let remote = side("Home", "https://remote.test/");
        let merged = merge(Some(&base), &local, &remote).snapshot;
        // With the base advanced to the merged snapshot, syncing again is a no-op.
        let again = merge(Some(&merged), &merged, &merged);
        assert_eq!(again.snapshot, merged);
        assert_eq!(again.report, MergeReport::default());
    }

    #[test]
    fn offline_spaces_with_the_same_name_stay_distinct() {
        let base = base_snapshot();
        let side = |icon: &str, color: u32| {
            let mut s = base.clone();
            let mut work = space(2, "Work");
            work.icon = Some(SpaceIcon::Emoji(icon.to_string()));
            work.theme = Some(SpaceTheme { color, opacity: 50 });
            s.spaces.push(work);
            s.next_space_id = 3;
            Workspace::from_snapshot(s.clone()).expect("side loads");
            s
        };
        let local = side("💼", 0x112233);
        let remote = side("🏠", 0x445566);

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(outcome.report.remapped_spaces, 1);
        assert_eq!(outcome.report.conflicts_resolved, 0);
        let works: Vec<&Space> = merged.spaces.iter().filter(|s| s.name == "Work").collect();
        assert_eq!(works.len(), 2);
        assert_eq!(works[0].id, 2);
        assert_eq!(works[0].icon, local.spaces[1].icon);
        assert_eq!(works[0].theme, local.spaces[1].theme);
        assert_ne!(works[1].id, 2);
        assert_eq!(works[1].icon, remote.spaces[1].icon);
        assert_eq!(works[1].theme, remote.spaces[1].theme);
        assert_eq!(merge(Some(merged), merged, merged).snapshot, *merged);
    }

    #[test]
    fn first_sync_self_merge_keeps_today_tabs_once() {
        let mut news = today(3, 1);
        news.canonical_url = Some("https://news.test/".to_string());
        news.title = "News".to_string();
        let mut docs = today(4, 1);
        docs.canonical_url = Some("https://docs.test/".to_string());
        docs.title = "Docs".to_string();
        let snap = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/"), today(2, 1), news, docs],
            vec![folder(1, 1, None, "Root", &[1])],
        );
        let snap = Workspace::from_snapshot(snap).unwrap().snapshot();

        let outcome = merge(None, &snap, &snap);
        assert_eq!(outcome.snapshot, snap);
        assert_eq!(outcome.report, MergeReport::default());

        // Same Today tabs under different IDs on the other device still match.
        let mut renumbered = snap.clone();
        for item in &mut renumbered.items {
            if !is_saved(item.placement) {
                item.id += 10;
            }
        }
        renumbered.next_item_id += 10;
        let merged = merge(None, &snap, &renumbered).snapshot;
        let today_tabs = merged
            .items
            .iter()
            .filter(|i| !is_saved(i.placement))
            .count();
        assert_eq!(today_tabs, 3);
    }

    #[test]
    fn independent_field_edits_both_survive() {
        let mut base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME), space(2, "Work")],
            vec![pin(1, 1, "https://a.test/")],
            Vec::new(),
        );
        base.spaces[0].theme = Some(SpaceTheme {
            color: 0x112233,
            opacity: 80,
        });
        Workspace::from_snapshot(base.clone()).expect("base loads");
        let mut local = base.clone();
        local.items[0].placement = Placement::Pin { space_id: 2 };
        local.spaces[0].theme_grain = 20;
        let mut remote = base.clone();
        remote.items[0].canonical_url = Some(String::from("https://b.test/"));
        remote.spaces[0].theme_angle = Some(90);

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(merged.items[0].placement, Placement::Pin { space_id: 2 });
        assert_eq!(
            merged.items[0].canonical_url.as_deref(),
            Some("https://b.test/")
        );
        assert_eq!(merged.spaces[0].theme_grain, 20);
        assert_eq!(merged.spaces[0].theme_angle, Some(90));
        assert_eq!(outcome.report.conflicts_resolved, 0);

        // Clearing the theme on one side clears the other side's extras.
        let mut local = base.clone();
        local.spaces[0].theme = None;
        let outcome = merge(Some(&base), &local, &remote);
        let space = &outcome.snapshot.spaces[0];
        assert_eq!((space.theme, space.theme_angle), (None, None));

        // A saved item never ends up without a URL: unsaving on one side and
        // moving to a Favorite on the other keeps a valid saved URL.
        let mut local = base.clone();
        local.items[0].placement = Placement::Temporary { space_id: 1 };
        local.items[0].canonical_url = None;
        let mut remote = base.clone();
        remote.items[0].placement = Placement::Favorite {
            profile_id: DEFAULT_PROFILE_ID,
        };
        let outcome = merge(Some(&base), &local, &remote);
        let item = &outcome.snapshot.items[0];
        assert!(valid_placed_url(
            item.placement,
            item.canonical_url.as_deref()
        ));
    }

    #[test]
    fn visits_folder_toggles_and_rearchived_tabs_beat_deletes() {
        let mut base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/"), today(2, 1)],
            vec![folder(1, 1, None, "A", &[1])],
        );
        let tab = |secs| ArchivedTab {
            id: 9,
            space_id: 1,
            url: String::from("https://archived.test/"),
            title: String::new(),
            archived_secs: secs,
        };
        base.archived = vec![tab(1)];
        base.next_item_id = 10;
        Workspace::from_snapshot(base.clone()).expect("base loads");

        let mut local = base.clone();
        local.items.retain(|i| i.id != 2);
        local.folders.clear();
        local.archived.clear();
        let mut remote = base.clone();
        remote.items[1].last_viewed_secs = 42;
        remote.folders[0].open = false;
        remote.archived = vec![tab(5)];

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(
            merged
                .items
                .iter()
                .find(|i| i.id == 2)
                .unwrap()
                .last_viewed_secs,
            42
        );
        assert_eq!(merged.folders.len(), 1);
        assert!(!merged.folders[0].open);
        assert_eq!(merged.archived, [tab(5)]);
        assert_eq!(outcome.report.conflicts_resolved, 3);

        // Untouched on the other side, every delete goes through.
        let merged = merge(Some(&base), &local, &base).snapshot;
        assert!(merged.items.iter().all(|i| i.id != 2));
        assert!(merged.folders.is_empty());
        assert!(merged.archived.is_empty());
    }

    #[test]
    fn first_folder_in_merged_order_wins_either_way() {
        let base = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/")],
            vec![folder(1, 1, None, "A", &[]), folder(2, 1, None, "B", &[])],
        );
        let mut into_a = base.clone();
        into_a.folders[0].items = vec![1];
        let mut into_b = base.clone();
        into_b.folders[1].items = vec![1];
        for (local, remote) in [(&into_a, &into_b), (&into_b, &into_a)] {
            for base in [Some(&base), None] {
                let merged = merge(base, local, remote).snapshot;
                assert_eq!(folder_named(&merged, "A").items, [1]);
                assert!(folder_named(&merged, "B").items.is_empty());
            }
        }
    }

    #[test]
    fn first_sync_keeps_distinct_same_name_folders_apart() {
        let local = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://a.test/")],
            vec![folder(1, 1, None, "Read", &[1])],
        );
        let remote = snapshot(
            vec![space(1, DEFAULT_SPACE_NAME)],
            vec![pin(1, 1, "https://b.test/")],
            vec![folder(1, 1, None, "Read", &[1])],
        );
        let merged = merge(None, &local, &remote).snapshot;
        assert_eq!(merged.folders.len(), 2);
        let b = item(&merged, "https://b.test/").id;
        assert_eq!(merged.folders[0].items, [1]);
        assert_eq!(merged.folders[1].items, [b]);
    }

    #[test]
    fn concurrent_nesting_past_max_depth_is_flattened() {
        let count = MAX_FOLDER_DEPTH as u64 + 3;
        let folders: Vec<Folder> = (1..=count)
            .map(|id| folder(id, 1, None, &format!("F{id}"), &[]))
            .collect();
        let base = snapshot(vec![space(1, DEFAULT_SPACE_NAME)], Vec::new(), folders);
        let half = count / 2;
        let mut local = base.clone();
        for folder in &mut local.folders[1..half as usize] {
            folder.parent_id = Some(folder.id - 1);
        }
        let mut remote = base.clone();
        for folder in &mut remote.folders[half as usize..] {
            folder.parent_id = Some(folder.id - 1);
        }
        Workspace::from_snapshot(local.clone()).expect("local loads");
        Workspace::from_snapshot(remote.clone()).expect("remote loads");

        let merged = merge(Some(&base), &local, &remote).snapshot;
        assert_eq!(merged.folders.len(), count as usize);
        for folder in &merged.folders {
            assert!(folder_depth_in(&merged.folders, folder.id) < MAX_FOLDER_DEPTH);
        }
    }

    #[test]
    fn merged_collections_stay_within_limits() {
        let spaces: Vec<Space> = (1..=MAX_SPACES as u64)
            .map(|id| space(id, &format!("S{id}")))
            .collect();
        let base = snapshot(spaces, Vec::new(), Vec::new());
        let mut local = base.clone();
        local.spaces.pop();
        local.spaces.push(space(MAX_SPACES as u64 + 1, "Local"));
        local.next_space_id = MAX_SPACES as u64 + 2;
        let mut remote = base.clone();
        remote.spaces.pop();
        remote.spaces.push(space(MAX_SPACES as u64 + 1, "Remote"));
        remote.next_space_id = MAX_SPACES as u64 + 2;
        // The last base Space is edited on remote, so it survives local's
        // delete; together with both new Spaces that is one too many.
        remote.spaces.insert(0, base.spaces[MAX_SPACES - 1].clone());
        remote.spaces[0].name = String::from("Edited");
        remote.spaces.remove(2);
        Workspace::from_snapshot(remote.clone()).expect("remote loads");

        let merged = merge(Some(&base), &local, &remote).snapshot;
        assert_eq!(merged.spaces.len(), MAX_SPACES);
        assert!(merged.spaces.iter().any(|s| s.name == "Local"));
    }

    #[test]
    fn exhausted_allocator_errors_instead_of_panicking() {
        let base = base_snapshot();
        let mut local = base.clone();
        local.spaces.push(space(2, "Work"));
        local.next_space_id = u64::MAX;
        let mut remote = base.clone();
        remote.spaces.push(space(2, "Home"));
        remote.next_space_id = 3;
        assert_eq!(
            merge_snapshots(Some(&base), &local, &remote),
            Err(WorkspaceError::IdExhausted("space"))
        );
    }

    #[test]
    fn remote_item_colliding_with_local_archived_tab_is_remapped() {
        let base = base_snapshot();
        let mut local = base.clone();
        local.archived.push(ArchivedTab {
            id: 3,
            space_id: 1,
            url: String::from("https://closed.test/"),
            title: String::new(),
            archived_secs: 1,
        });
        local.next_item_id = 4;
        let mut remote = base.clone();
        remote.items.push(pin(3, 1, "https://new.test/"));
        remote.next_item_id = 4;

        let outcome = merge(Some(&base), &local, &remote);
        let merged = &outcome.snapshot;
        assert_eq!(outcome.report.remapped_items, 1);
        assert_eq!(merged.archived[0].id, 3);
        assert_ne!(item(merged, "https://new.test/").id, 3);
    }

    /// Favorites 1401 to 1410 with 1418 ninth, and Pins 1430 to 1432.
    fn ordered_snapshot() -> WorkspaceSnapshot {
        let mut items = vec![pin(1430, 1, "https://p1430.test/")];
        items.push(pin(1432, 1, "https://p1432.test/"));
        for id in (1401..=1408).chain([1418, 1410]) {
            items.push(favorite(id, &format!("https://f{id}.test/")));
        }
        items.push(pin(1431, 1, "https://p1431.test/"));
        items.extend((1..=6).map(|id| pin(id, 1, &format!("https://in{id}.test/"))));
        snapshot(
            vec![
                space(1, DEFAULT_SPACE_NAME),
                space(2, "Work"),
                space(3, "Play"),
            ],
            items,
            vec![
                folder(1, 1, None, "A", &[1, 2, 3]),
                folder(2, 1, None, "B", &[4, 5]),
                folder(3, 1, None, "C", &[6]),
            ],
        )
    }

    fn edit(
        snapshot: &WorkspaceSnapshot,
        change: impl FnOnce(&mut Workspace) -> Result<(), WorkspaceError>,
    ) -> WorkspaceSnapshot {
        let mut workspace = Workspace::from_snapshot(snapshot.clone()).expect("loads");
        change(&mut workspace).expect("edit applies");
        workspace.snapshot()
    }

    fn favorites(snapshot: &WorkspaceSnapshot) -> Vec<ItemId> {
        let section = (2, DEFAULT_PROFILE_ID);
        item_sections(&snapshot.items, &snapshot.folders)
            .remove(&section)
            .unwrap_or_default()
    }

    fn pins(snapshot: &WorkspaceSnapshot) -> Vec<ItemId> {
        item_sections(&snapshot.items, &snapshot.folders)
            .remove(&(1, 1))
            .unwrap_or_default()
    }

    /// Every order the user sees, by content rather than by ID.
    fn seen_order(snapshot: &WorkspaceSnapshot) -> Vec<Vec<String>> {
        let url = |id: &ItemId| {
            let item = snapshot.items.iter().find(|item| item.id == *id).unwrap();
            item.canonical_url.clone().unwrap()
        };
        let name = |space: &Space| space.name.clone();
        let mut seen = vec![snapshot.spaces.iter().map(name).collect::<Vec<_>>()];
        seen.push(favorites(snapshot).iter().map(url).collect());
        for space in &snapshot.spaces {
            let sections = item_sections(&snapshot.items, &snapshot.folders);
            let pins = sections.get(&(1, space.id)).into_iter().flatten();
            seen.push(pins.map(url).collect());
            for folder in snapshot.folders.iter().filter(|f| f.space_id == space.id) {
                seen.push(vec![folder.name.clone()]);
                seen.push(folder.items.iter().map(url).collect());
            }
        }
        seen
    }

    /// Syncs an edit made on A to B, whose list has its own Today tab, and back.
    /// Returns what B ends up with.
    fn sync_edit(base: &WorkspaceSnapshot, a: &WorkspaceSnapshot) -> WorkspaceSnapshot {
        assert!(!same_content(base, a), "the edit goes unnoticed");
        let outcome = merge(Some(base), base, a);
        assert_eq!(outcome.report, MergeReport::default());
        let b = outcome.snapshot;
        assert!(same_content(&b, a), "B has to write again");
        assert_eq!(seen_order(&b), seen_order(a));
        // A gets B's copy back, and B gets A's: nothing moves.
        assert_eq!(merge(Some(a), a, &b).snapshot, *a);
        assert_eq!(merge(Some(&b), &b, a).snapshot, b);
        // Seen from the device that edited, nothing changes either.
        assert_eq!(
            seen_order(&merge(Some(base), a, base).snapshot),
            seen_order(a)
        );
        b
    }

    #[test]
    fn a_favorite_reorder_reaches_the_other_device() {
        let mut base = ordered_snapshot();
        base.items[1].placement = base.items[2].placement;
        assert_eq!(favorites(&base)[0], 1432);
        let a = edit(&base, |w| w.move_item_before(1418, Some(1432)));
        let b = sync_edit(&base, &a);
        assert_eq!(favorites(&b)[..2], [1418, 1432]);
    }

    #[test]
    fn a_pin_moved_to_favorites_lands_in_the_same_slot() {
        let base = ordered_snapshot();
        assert_eq!(favorites(&base)[8], 1418);
        let placement = Placement::Favorite {
            profile_id: DEFAULT_PROFILE_ID,
        };
        let page = crate::ItemPage {
            item_id: 1432,
            page_url: None,
        };
        let a = edit(&base, |w| w.move_items_to_placement(placement, 9, &[page]));
        let b = sync_edit(&base, &a);
        assert_eq!(favorites(&b)[8..], [1418, 1432, 1410]);
        assert_eq!(pins(&b), [1430, 1431]);
    }

    #[test]
    fn every_reorder_reaches_the_other_device() {
        let base = ordered_snapshot();
        let b = sync_edit(
            &base,
            &edit(&base, |w| w.move_item_before(1431, Some(1430))),
        );
        assert_eq!(pins(&b), [1431, 1430, 1432]);
        let b = sync_edit(
            &base,
            &edit(&base, |w| w.move_pin_to_folder(3, Some(1), Some(1))),
        );
        assert_eq!(b.folders[0].items, [3, 1, 2]);
        // Into another folder, between two of its Pins.
        let b = sync_edit(
            &base,
            &edit(&base, |w| w.move_pin_to_folder(1, Some(2), Some(5))),
        );
        assert_eq!(b.folders[0].items, [2, 3]);
        assert_eq!(b.folders[1].items, [4, 1, 5]);
        let b = sync_edit(&base, &edit(&base, |w| w.move_folder_before(3, Some(1))));
        let order = |b: &WorkspaceSnapshot| b.folders.iter().map(|f| f.id).collect::<Vec<_>>();
        assert_eq!(order(&b), [3, 1, 2]);
        let b = sync_edit(&base, &edit(&base, |w| w.move_folder(3, Some(1), None)));
        assert_eq!(
            b.folders.iter().find(|f| f.id == 3).unwrap().parent_id,
            Some(1)
        );
        let b = sync_edit(&base, &edit(&base, |w| w.move_space_before(3, Some(1))));
        let order: Vec<_> = b.spaces.iter().map(|space| space.id).collect();
        assert_eq!(order, [3, 1, 2]);
    }

    #[test]
    fn a_reorder_keeps_what_the_other_side_added_by_its_neighbors() {
        let base = ordered_snapshot();
        let a = edit(&base, |w| w.move_item_before(1431, Some(1430)));
        let mut b = base.clone();
        b.items.push(pin(2000, 1, "https://new.test/"));
        b.next_item_id = 2001;
        let b = edit(&b, |w| w.move_item_before(2000, Some(1432)));
        assert_eq!(pins(&b), [1430, 2000, 1432, 1431]);
        for (local, remote) in [(&a, &b), (&b, &a)] {
            let outcome = merge(Some(&base), local, remote);
            assert_eq!(pins(&outcome.snapshot), [1431, 1430, 2000, 1432]);
            assert_eq!(outcome.report.conflicts_resolved, 0);
        }
        // Both add in one place: the local one first, each beside its neighbor.
        let mut c = base.clone();
        c.items.insert(1, pin(2001, 1, "https://other.test/"));
        c.next_item_id = 2002;
        let merged = merge(Some(&base), &c, &b).snapshot;
        assert_eq!(pins(&merged), [1430, 2001, 2000, 1432, 1431]);
    }

    #[test]
    fn concurrent_reorders_settle_on_the_side_that_merges() {
        let base = ordered_snapshot();
        let a = edit(&base, |w| w.move_item_before(1431, Some(1430)));
        let b = edit(&base, |w| w.move_item_before(1432, Some(1430)));
        let outcome = merge(Some(&base), &b, &a);
        assert_eq!(outcome.report.conflicts_resolved, 1);
        let b2 = outcome.snapshot;
        assert_eq!(pins(&b2), pins(&b));
        // A sees that write, made from its own, and takes it as it is.
        let a2 = merge(Some(&a), &a, &b2).snapshot;
        assert_eq!(pins(&a2), pins(&b));
        assert!(same_content(&a2, &b2));
        assert_eq!(merge(Some(&b2), &b2, &a2).snapshot, b2);

        // Writes that never saw each other: both pick the same order.
        let left = merge_diverged(&a, &a, &b).unwrap().snapshot;
        let right = merge_diverged(&b, &b, &a).unwrap().snapshot;
        assert_eq!(seen_order(&left), seen_order(&right));
        assert!(same_content(&left, &right));
    }

    #[test]
    fn a_first_sync_gives_both_devices_one_order() {
        let a = ordered_snapshot();
        // The other device numbers its own, orders its own and has its own.
        let mut b = snapshot(
            vec![space(7, "Music"), space(8, "work"), space(9, "Everyday")],
            vec![
                pin(1, 9, "https://in3.test/"),
                favorite(2, "https://f1405.test/"),
                pin(3, 9, "https://p1431.test/"),
                favorite(4, "https://only-b.test/"),
                pin(5, 9, "https://only-b.test/"),
                favorite(6, "https://f1401.test/"),
                pin(7, 9, "https://p1430.test/"),
                pin(8, 9, "https://in1.test/"),
            ],
            vec![
                folder(4, 9, None, "C", &[]),
                folder(5, 9, None, "A", &[1, 8]),
            ],
        );
        for longer in [false, true] {
            if longer {
                for id in 20..40 {
                    b.items
                        .push(favorite(id, &format!("https://more{id}.test/")));
                }
                b.next_item_id = 40;
            }
            let left = merge(None, &a, &b).snapshot;
            let right = merge(None, &b, &a).snapshot;
            assert_eq!(seen_order(&left), seen_order(&right));
            assert!(same_content(&left, &align(&left, &right).unwrap()));
            assert!(same_content(&right, &align(&right, &left).unwrap()));
            // Aligning keeps the other device's order.
            assert_eq!(seen_order(&align(&a, &b).unwrap()), seen_order(&b));
        }
    }

    #[test]
    fn same_content_ignores_what_no_one_ordered() {
        let mut a = ordered_snapshot();
        a.items.extend([today(3000, 1), today(3001, 1)]);
        a.next_item_id = 3002;
        let mut b = a.clone();
        // Today tabs swapped, and a Pin past a Favorite in the flat list.
        let last = b.items.len() - 1;
        b.items.swap(last, last - 1);
        b.items.swap(1, 2);
        b.items[last].last_viewed_secs = 9;
        b.open_secs = 10;
        b.windows.clear();
        b.next_item_id = 5000;
        assert_eq!(favorites(&a), favorites(&b));
        assert_eq!(pins(&a), pins(&b));
        assert!(same_content(&a, &b));
        // A closed Today tab still has to reach the mirror.
        b.items.pop();
        assert!(!same_content(&a, &b));
    }
}
