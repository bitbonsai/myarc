//! Split View: two Today tabs of one Space shown side by side in one window,
//! drawn as one sidebar row, as in Arc.
//!
//! A split pairs two temporary items of the same Space, so both belong to the
//! same Profile. `left` is the pane on the left and the row shows it first.
//! An item sits in at most one split. Pins and Favorites can't join a split
//! yet, with one exception: a subscribed feed, a Pin in the Space's RSS
//! folder, may pair with one Today tab, the article opened from it. That
//! split's row sits at the feed's spot in the RSS folder, and the article has
//! no Today row while it lasts. Pinning a split is a later step. The split's
//! row drags within Today as one item (see `drag.rs`); a feed's row stays
//! in its folder.
//!
//! The browser owns the panes, their sizes and focus. This model keeps which
//! items form a split so the sidebar can draw one row and a restart brings the
//! pair back. Splits follow their items: closing, pinning, saving or moving
//! either tab to another Space ends the split and the other stays a normal
//! tab; so does the feed leaving its RSS folder. A loaded snapshot keeps every split it can and drops the rest, so a
//! damaged split never fails the workspace and never loses a tab.

use std::collections::BTreeSet;

use crate::{ItemId, MAX_ITEMS, Placement, SidebarSnapshot, SpaceId, Workspace, WorkspaceError};

/// Folder names that mark a Space's RSS folder, as the sidebar reads them.
const RSS_FOLDER_NAMES: [&str; 2] = ["RSS", "Feeds"];

/// Each split holds two items, so this many fit every item.
pub const MAX_SPLITS: usize = MAX_ITEMS / 2;

/// The share of the window Arc's Expand Current Split gives the focused pane.
pub const EXPANDED_SHARE: f64 = 0.8;

/// The split ratio, the first pane's share of the width, after Expand Current
/// Split with pane `focused` (0 first, 1 second) in front: the focused pane
/// takes `EXPANDED_SHARE`, and a second Expand of the same pane goes back to
/// even halves. A ratio that isn't a share between 0 and 1 counts as halves.
pub fn expand_ratio(ratio: f64, focused: usize) -> f64 {
    let ratio = if ratio.is_finite() && ratio > 0.0 && ratio < 1.0 {
        ratio
    } else {
        0.5
    };
    let target = if focused == 0 {
        EXPANDED_SHARE
    } else {
        1.0 - EXPANDED_SHARE
    };
    // The browser may clamp the panes to their minimum width, so anything at
    // or past the target in its direction counts as expanded.
    let expanded = if focused == 0 {
        ratio >= target - 0.01
    } else {
        ratio <= target + 0.01
    };
    if expanded { 0.5 } else { target }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Split {
    pub left: ItemId,
    pub right: ItemId,
}

/// The pane an item held in its split, so a closed pane can come back on the
/// same side.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SplitSide {
    Left,
    Right,
}

impl Split {
    pub fn contains(&self, item_id: ItemId) -> bool {
        self.left == item_id || self.right == item_id
    }

    /// The side `item_id` holds, or `None` when it isn't in this split.
    pub fn side_of(&self, item_id: ItemId) -> Option<SplitSide> {
        if self.left == item_id {
            Some(SplitSide::Left)
        } else if self.right == item_id {
            Some(SplitSide::Right)
        } else {
            None
        }
    }

    /// The other pane of `item_id`, which must be in this split.
    pub fn partner(&self, item_id: ItemId) -> ItemId {
        if self.left == item_id {
            self.right
        } else {
            self.left
        }
    }
}

impl SidebarSnapshot {
    /// The Today tabs New Split's pane offers, in sidebar order: every one of
    /// this Space's Today tabs in no split. Tabs whose page hasn't loaded yet
    /// count too, since they are Today tabs of this Space all the same.
    pub fn split_candidates(&self) -> Vec<ItemId> {
        self.temporary
            .iter()
            .map(|item| item.id)
            .filter(|&id| !self.splits.iter().any(|split| split.contains(id)))
            .collect()
    }
}

impl Workspace {
    /// Every split in workspace order.
    pub fn splits(&self) -> &[Split] {
        &self.state.splits
    }

    /// The split holding `item_id`, if any.
    pub fn split_of(&self, item_id: ItemId) -> Option<Split> {
        self.state
            .splits
            .iter()
            .find(|split| split.contains(item_id))
            .copied()
    }

    /// Shows `left` and `right` side by side. Both must be Today tabs of one
    /// Space and in no other split. The same pair again is a no-op; the same
    /// tabs in the other order swap the panes. `right` moves to just after
    /// `left` in the Space's Today order, where the split's row shows.
    /// Returns whether anything changed, so adapters can skip writes.
    pub fn create_split(&mut self, left: ItemId, right: ItemId) -> Result<bool, WorkspaceError> {
        let space = self.split_space(left)?;
        if self.split_space(right)? != space {
            return Err(WorkspaceError::SplitAcrossSpaces(right));
        }
        if left == right {
            return Err(WorkspaceError::SplitWithItself(left));
        }
        // A feed pairs with a Today tab, never with another Pin.
        if self.is_pin(left) && self.is_pin(right) {
            return Err(WorkspaceError::SplitNeedsTemporary(right));
        }
        let wanted = Split { left, right };
        match (self.split_of(left), self.split_of(right)) {
            (Some(split), Some(other)) if split == other => {
                if split == wanted {
                    return Ok(false);
                }
                // The other order: swap the panes in place.
                for split in &mut self.state.splits {
                    if split.contains(left) {
                        *split = wanted;
                    }
                }
                return Ok(true);
            }
            (Some(_), _) => return Err(WorkspaceError::AlreadySplit(left)),
            (_, Some(_)) => return Err(WorkspaceError::AlreadySplit(right)),
            (None, None) => {}
        }
        // Distinct items keep this below the item limit; the check only bounds it.
        crate::check_limit(self.state.splits.len(), MAX_SPLITS, "splits")?;
        self.place_right_after_left(wanted);
        self.state.splits.push(wanted);
        Ok(true)
    }

    /// Undo close: puts `item_id`, a reopened tab, back into a split with
    /// `partner`, on the `side` it held before it closed. A post goes back
    /// beside its feed the same way. The pair comes back only while it still
    /// can: the partner still exists, neither tab is in another split, and
    /// both may form a split (see `create_split`). Otherwise the reopened
    /// tab stays a normal tab and this returns `Ok(false)`, so a stale hint
    /// never fails the reopen. `Ok(true)` means the split is back.
    pub fn reopen_split(
        &mut self,
        item_id: ItemId,
        partner: ItemId,
        side: SplitSide,
    ) -> Result<bool, WorkspaceError> {
        self.item(item_id)?;
        if partner == item_id
            || self.item(partner).is_err()
            || self.split_of(item_id).is_some()
            || self.split_of(partner).is_some()
        {
            return Ok(false);
        }
        let (left, right) = match side {
            SplitSide::Left => (item_id, partner),
            SplitSide::Right => (partner, item_id),
        };
        if !self.split_holds(Split { left, right }) {
            return Ok(false);
        }
        self.create_split(left, right)
    }

    /// The item a split's row stands for, its left tab, or `item_id` itself
    /// when it isn't in a split.
    pub(crate) fn split_row(&self, item_id: ItemId) -> ItemId {
        self.split_of(item_id).map_or(item_id, |split| split.left)
    }

    /// Moves a split's row before `before`, a split row or Today tab of its
    /// Space, or to the end of Today. Both tabs move together, left then right,
    /// as Arc moves a split as one item.
    pub(crate) fn move_split_before(
        &mut self,
        split: Split,
        before: Option<ItemId>,
    ) -> Result<(), WorkspaceError> {
        if before == Some(split.left) {
            return Ok(());
        }
        self.move_item_before(split.left, before)?;
        self.place_right_after_left(split);
        Ok(())
    }

    /// Puts `split.right` just after `split.left` in workspace order, where the
    /// split's row shows.
    fn place_right_after_left(&mut self, split: Split) {
        // A feed's row stays in its folder, so nothing moves.
        if self.is_pin(split.left) || self.is_pin(split.right) {
            return;
        }
        let items = &mut self.state.items;
        if let Some(from) = items.iter().position(|item| item.id == split.right) {
            let item = items.remove(from);
            let to = items
                .iter()
                .position(|item| item.id == split.left)
                .map_or(items.len(), |at| at + 1);
            items.insert(to, item);
        }
    }

    /// Ends the split holding `item_id`, as Arc's Separate All Tabs does. Both
    /// tabs stay open as normal Today tabs in their current order. Returns the
    /// split that ended, or `None` when the item wasn't in one.
    pub fn separate_split(&mut self, item_id: ItemId) -> Result<Option<Split>, WorkspaceError> {
        self.item(item_id)?;
        let split = self.split_of(item_id);
        if split.is_some() {
            self.state.splits.retain(|split| !split.contains(item_id));
            self.separated_feed = self.feed_split_of_pair(split);
        }
        Ok(split)
    }

    /// `split` when one of its items is a feed, which the pair's ending
    /// leaves for a closing post to find.
    fn feed_split_of_pair(&self, split: Option<Split>) -> Option<Split> {
        split.filter(|split| self.is_pin(split.left) || self.is_pin(split.right))
    }

    /// Swaps the panes of the split holding `item_id`, as Arc's Move Left and
    /// Move Right do. The split's row keeps its place in Today and now shows
    /// the other tab first. Returns the swapped split, or `None` when the item
    /// wasn't in one.
    pub fn swap_split(&mut self, item_id: ItemId) -> Result<Option<Split>, WorkspaceError> {
        self.item(item_id)?;
        let Some(split) = self.split_of(item_id) else {
            return Ok(None);
        };
        let swapped = Split {
            left: split.right,
            right: split.left,
        };
        for each in &mut self.state.splits {
            if *each == split {
                *each = swapped;
            }
        }
        self.place_right_after_left(swapped);
        Ok(Some(swapped))
    }

    /// The Space of a Today tab or of a feed, a Pin in that Space's RSS
    /// folder, or why the item can't join a split.
    fn split_space(&self, item_id: ItemId) -> Result<SpaceId, WorkspaceError> {
        match self.item(item_id)?.placement {
            Placement::Temporary { space_id } => Ok(space_id),
            Placement::Pin { space_id } if self.in_rss_folder(item_id, space_id) => Ok(space_id),
            Placement::Pin { .. } | Placement::Favorite { .. } => {
                Err(WorkspaceError::SplitNeedsTemporary(item_id))
            }
        }
    }

    /// Whether `item_id`, a Pin of `space_id`, sits in one of its RSS folders.
    fn in_rss_folder(&self, item_id: ItemId, space_id: SpaceId) -> bool {
        self.state.folders.iter().any(|folder| {
            folder.space_id == space_id
                && folder.items.contains(&item_id)
                && RSS_FOLDER_NAMES
                    .iter()
                    .any(|name| folder.name.eq_ignore_ascii_case(name))
        })
    }

    fn is_pin(&self, item_id: ItemId) -> bool {
        self.item(item_id)
            .is_ok_and(|item| matches!(item.placement, Placement::Pin { .. }))
    }

    /// Whether the two items may still form a split: both in one Space, and at
    /// most one of them a feed.
    fn split_holds(&self, split: Split) -> bool {
        let left = self.split_space(split.left);
        left.is_ok()
            && left == self.split_space(split.right)
            && !(self.is_pin(split.left) && self.is_pin(split.right))
    }

    /// The split whose feed is `item_id`, a Pin, if it has one.
    pub fn feed_split_of(&self, item_id: ItemId) -> Option<Split> {
        self.split_of(item_id)
            .filter(|split| self.is_pin(split.left) || self.is_pin(split.right))
    }

    /// Drops splits whose items are gone, no longer Today tabs or feeds, or now
    /// in different Spaces. Every mutation that moves or removes items calls it.
    pub(crate) fn prune_splits(&mut self) {
        let keep: Vec<Split> = self
            .state
            .splits
            .iter()
            .copied()
            .filter(|&split| self.split_holds(split))
            .collect();
        self.state.splits = keep;
    }

    /// A loaded snapshot's splits, cut down to what is valid: a split of an
    /// item with itself, of items that aren't Today tabs of one Space, or with
    /// an item already in an earlier split goes, and only the first
    /// `MAX_SPLITS` stay.
    pub(crate) fn sanitize_splits(&mut self) {
        self.state.splits.truncate(MAX_SPLITS);
        let mut placed = BTreeSet::new();
        self.state.splits.retain(|split| {
            split.left != split.right && placed.insert(split.left) && placed.insert(split.right)
        });
        self.prune_splits();
    }
}

#[cfg(test)]
mod expand_tests {
    use super::{EXPANDED_SHARE, expand_ratio};

    #[test]
    fn expand_gives_the_focused_pane_most_of_the_window_then_halves() {
        assert_eq!(expand_ratio(0.5, 0), EXPANDED_SHARE);
        assert_eq!(expand_ratio(0.5, 1), 1.0 - EXPANDED_SHARE);
        assert_eq!(expand_ratio(EXPANDED_SHARE, 0), 0.5);
        assert_eq!(expand_ratio(1.0 - EXPANDED_SHARE, 1), 0.5);
        // The other pane expanded: this one takes over.
        assert_eq!(expand_ratio(EXPANDED_SHARE, 1), 1.0 - EXPANDED_SHARE);
        // A dragged divider counts as not expanded until past the target.
        assert_eq!(expand_ratio(0.65, 0), EXPANDED_SHARE);
        assert_eq!(expand_ratio(0.9, 0), 0.5);
        assert_eq!(expand_ratio(0.795, 0), 0.5);
    }

    #[test]
    fn odd_ratios_count_as_halves() {
        for ratio in [f64::NAN, f64::INFINITY, -1.0, 0.0, 1.0, 3.0] {
            assert_eq!(expand_ratio(ratio, 0), EXPANDED_SHARE);
            assert_eq!(expand_ratio(ratio, 1), 1.0 - EXPANDED_SHARE);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{DEFAULT_PROFILE_ID, DEFAULT_SPACE_ID, DEFAULT_WINDOW_ID, DropTarget};

    const URL: &str = "https://example.test/";

    fn today(workspace: &mut Workspace, count: usize) -> Vec<ItemId> {
        (0..count)
            .map(|_| workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap())
            .collect()
    }

    fn order(workspace: &Workspace) -> Vec<ItemId> {
        workspace.items().iter().map(|item| item.id).collect()
    }

    #[test]
    fn create_pairs_two_today_tabs_and_moves_the_right_one_beside_the_left() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 3);
        assert_eq!(workspace.create_split(ids[0], ids[2]), Ok(true));
        assert_eq!(
            workspace.splits(),
            &[Split {
                left: ids[0],
                right: ids[2]
            }]
        );
        assert_eq!(order(&workspace), vec![ids[0], ids[2], ids[1]]);
        assert_eq!(workspace.split_of(ids[2]).unwrap().partner(ids[2]), ids[0]);
        assert_eq!(workspace.split_of(ids[1]), None);
    }

    #[test]
    fn the_same_pair_is_a_no_op_and_the_reverse_swaps_panes() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        workspace.create_split(ids[0], ids[1]).unwrap();
        assert_eq!(workspace.create_split(ids[0], ids[1]), Ok(false));
        assert_eq!(workspace.create_split(ids[1], ids[0]), Ok(true));
        assert_eq!(
            workspace.splits(),
            &[Split {
                left: ids[1],
                right: ids[0]
            }]
        );
    }

    #[test]
    fn refuses_tabs_already_split_pinned_or_alone() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 4);
        workspace.create_split(ids[0], ids[1]).unwrap();
        assert_eq!(
            workspace.create_split(ids[2], ids[1]),
            Err(WorkspaceError::AlreadySplit(ids[1]))
        );
        assert_eq!(
            workspace.create_split(ids[0], ids[2]),
            Err(WorkspaceError::AlreadySplit(ids[0]))
        );
        assert_eq!(
            workspace.create_split(ids[2], ids[2]),
            Err(WorkspaceError::SplitWithItself(ids[2]))
        );
        workspace
            .set_placement(
                ids[3],
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        assert_eq!(
            workspace.create_split(ids[2], ids[3]),
            Err(WorkspaceError::SplitNeedsTemporary(ids[3]))
        );
        assert_eq!(
            workspace.create_split(ids[2], 99),
            Err(WorkspaceError::UnknownItem(99))
        );
        assert_eq!(workspace.splits().len(), 1);
    }

    #[test]
    fn refuses_tabs_of_another_space() {
        // Each Space has one Profile, so this also refuses another Profile's tab.
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let here = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
        let there = workspace.add_temporary_item(other).unwrap();
        assert_eq!(
            workspace.create_split(here, there),
            Err(WorkspaceError::SplitAcrossSpaces(there))
        );
        assert!(workspace.splits().is_empty());
    }

    #[test]
    fn separate_keeps_both_tabs_as_normal_rows() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let split = Split {
            left: ids[0],
            right: ids[1],
        };
        workspace.create_split(ids[0], ids[1]).unwrap();
        assert_eq!(workspace.separate_split(ids[1]), Ok(Some(split)));
        assert!(workspace.splits().is_empty());
        assert_eq!(order(&workspace), ids);
        assert_eq!(workspace.separate_split(ids[1]), Ok(None));
        assert_eq!(
            workspace.separate_split(99),
            Err(WorkspaceError::UnknownItem(99))
        );
    }

    #[test]
    fn swap_trades_the_panes_and_keeps_the_row_in_place() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 4);
        workspace.create_split(ids[1], ids[2]).unwrap();
        let swapped = Split {
            left: ids[2],
            right: ids[1],
        };
        assert_eq!(workspace.swap_split(ids[1]), Ok(Some(swapped)));
        assert_eq!(workspace.splits(), &[swapped]);
        assert_eq!(order(&workspace), vec![ids[0], ids[2], ids[1], ids[3]]);
        // Either pane swaps back.
        assert_eq!(
            workspace.swap_split(ids[1]),
            Ok(Some(Split {
                left: ids[1],
                right: ids[2]
            }))
        );
        assert_eq!(order(&workspace), ids);
        workspace.swap_split(ids[2]).unwrap();
        let restored = Workspace::from_snapshot(workspace.snapshot()).unwrap();
        assert_eq!(restored.splits(), &[swapped]);
        assert_eq!(restored, workspace);
    }

    #[test]
    fn swap_leaves_an_unsplit_tab_alone() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let before = workspace.snapshot();
        assert_eq!(workspace.swap_split(ids[0]), Ok(None));
        assert_eq!(workspace.snapshot(), before);
        assert_eq!(
            workspace.swap_split(99),
            Err(WorkspaceError::UnknownItem(99))
        );
    }

    #[test]
    fn closing_pinning_or_moving_a_pane_ends_the_split() {
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let ids = today(&mut workspace, 6);

        workspace.create_split(ids[0], ids[1]).unwrap();
        workspace.live_tab_closed(ids[0]).unwrap();
        assert!(workspace.splits().is_empty());
        assert!(workspace.items().iter().any(|item| item.id == ids[1]));

        workspace.create_split(ids[2], ids[3]).unwrap();
        workspace
            .set_placement(
                ids[2],
                Placement::Favorite {
                    profile_id: DEFAULT_PROFILE_ID,
                },
                Some(URL),
            )
            .unwrap();
        assert!(workspace.splits().is_empty());

        workspace.create_split(ids[4], ids[5]).unwrap();
        workspace
            .set_placement(ids[5], Placement::Temporary { space_id: other }, None)
            .unwrap();
        assert!(workspace.splits().is_empty());
    }

    fn drop_today(workspace: &mut Workspace, item: ItemId, before: Option<ItemId>) {
        workspace
            .drop_item(DEFAULT_WINDOW_ID, item, DropTarget::Today { before }, None)
            .unwrap();
    }

    #[test]
    fn a_dragged_split_row_moves_both_tabs_together_within_today() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 4);
        workspace.create_split(ids[0], ids[1]).unwrap();
        let split = workspace.split_of(ids[0]).unwrap();

        drop_today(&mut workspace, ids[0], Some(ids[3]));
        assert_eq!(order(&workspace), vec![ids[2], ids[0], ids[1], ids[3]]);
        drop_today(&mut workspace, ids[0], None);
        assert_eq!(order(&workspace), vec![ids[2], ids[3], ids[0], ids[1]]);
        drop_today(&mut workspace, ids[0], Some(ids[2]));
        assert_eq!(order(&workspace), vec![ids[0], ids[1], ids[2], ids[3]]);
        // Dropping the row on itself, from either pane, changes nothing.
        drop_today(&mut workspace, ids[1], Some(ids[1]));
        drop_today(&mut workspace, ids[0], Some(ids[0]));
        assert_eq!(order(&workspace), ids);
        assert_eq!(workspace.splits(), &[split]);
    }

    #[test]
    fn a_tab_dropped_on_a_split_lands_above_its_row() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 3);
        workspace.create_split(ids[0], ids[1]).unwrap();
        drop_today(&mut workspace, ids[2], Some(ids[1]));
        assert_eq!(order(&workspace), vec![ids[2], ids[0], ids[1]]);
        assert_eq!(workspace.splits().len(), 1);
    }

    #[test]
    fn a_split_row_refuses_pins_and_folders() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 3);
        workspace
            .set_placement(
                ids[2],
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        let folder = workspace
            .create_folder(DEFAULT_SPACE_ID, "Reading")
            .unwrap();
        workspace.create_split(ids[0], ids[1]).unwrap();
        let before = workspace.snapshot();
        for target in [
            DropTarget::Pins { before: None },
            DropTarget::Pins {
                before: Some(ids[2]),
            },
            DropTarget::Folder {
                folder,
                before: None,
            },
        ] {
            assert_eq!(
                workspace.drop_item(DEFAULT_WINDOW_ID, ids[1], target, Some(URL)),
                Err(WorkspaceError::SplitNotPinnable(ids[1]))
            );
        }
        assert_eq!(workspace.snapshot(), before);
    }

    #[test]
    fn deleting_the_space_drops_its_splits() {
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let left = workspace.add_temporary_item(other).unwrap();
        let right = workspace.add_temporary_item(other).unwrap();
        workspace.create_split(left, right).unwrap();
        workspace.delete_space(other, None).unwrap();
        assert!(workspace.splits().is_empty());
    }

    #[test]
    fn sidebar_lists_only_the_current_spaces_splits() {
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let ids = today(&mut workspace, 2);
        let away = [
            workspace.add_temporary_item(other).unwrap(),
            workspace.add_temporary_item(other).unwrap(),
        ];
        workspace.create_split(ids[0], ids[1]).unwrap();
        workspace.create_split(away[0], away[1]).unwrap();
        let sidebar = workspace.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        assert_eq!(
            sidebar.splits,
            vec![Split {
                left: ids[0],
                right: ids[1]
            }]
        );
    }

    #[test]
    fn new_split_offers_every_today_tab_of_this_space_in_no_split() {
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let ids = today(&mut workspace, 5);
        workspace.add_temporary_item(other).unwrap();
        workspace
            .set_placement(
                ids[4],
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        workspace.create_split(ids[0], ids[1]).unwrap();
        // None of these rows has a live page; Rust doesn't know or care.
        let sidebar = workspace.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        assert_eq!(sidebar.split_candidates(), vec![ids[2], ids[3]]);
    }

    #[test]
    fn splits_survive_a_snapshot_round_trip() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        workspace.create_split(ids[1], ids[0]).unwrap();
        let restored = Workspace::from_snapshot(workspace.snapshot()).unwrap();
        assert_eq!(restored.splits(), workspace.splits());
        assert_eq!(restored, workspace);
    }

    #[test]
    fn a_loaded_snapshot_drops_bad_splits_and_keeps_every_tab() {
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let ids = today(&mut workspace, 5);
        let away = workspace.add_temporary_item(other).unwrap();
        workspace
            .set_placement(
                ids[4],
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        let mut snapshot = workspace.snapshot();
        let pair = |left, right| Split { left, right };
        snapshot.splits = vec![
            pair(ids[0], ids[1]),
            // Repeats an item of the first split.
            pair(ids[1], ids[2]),
            pair(ids[2], ids[2]),
            pair(ids[2], away),
            pair(ids[3], ids[4]),
            pair(ids[3], 999),
        ];
        let restored = Workspace::from_snapshot(snapshot).unwrap();
        assert_eq!(restored.splits(), &[pair(ids[0], ids[1])]);
        assert_eq!(restored.items().len(), 6);
    }

    #[test]
    fn a_loaded_snapshot_keeps_a_repeated_split_once() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let mut snapshot = workspace.snapshot();
        let split = Split {
            left: ids[0],
            right: ids[1],
        };
        snapshot.splits = vec![split; MAX_SPLITS + 5];
        let restored = Workspace::from_snapshot(snapshot).unwrap();
        assert_eq!(restored.splits(), &[split]);
    }

    /// A Pin in a new folder called `folder_name`, as subscribing to a feed
    /// leaves it.
    fn feed_pin(workspace: &mut Workspace, folder_name: &str) -> ItemId {
        let pin = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
        workspace
            .set_placement(
                pin,
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        let folder = match workspace
            .folders()
            .iter()
            .find(|folder| folder.name == folder_name)
        {
            Some(folder) => folder.id,
            None => workspace
                .create_folder(DEFAULT_SPACE_ID, folder_name)
                .unwrap(),
        };
        workspace
            .move_pin_to_folder(pin, Some(folder), None)
            .unwrap();
        pin
    }

    #[test]
    fn a_feed_in_the_rss_folder_splits_with_a_today_tab_without_moving_anything() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 3);
        let feed = feed_pin(&mut workspace, "RSS");
        let before = order(&workspace);
        let split = Split {
            left: feed,
            right: ids[1],
        };
        assert_eq!(workspace.create_split(feed, ids[1]), Ok(true));
        assert_eq!(workspace.create_split(feed, ids[1]), Ok(false));
        assert_eq!(workspace.splits(), &[split]);
        assert_eq!(workspace.feed_split_of(feed), Some(split));
        assert_eq!(workspace.feed_split_of(ids[1]), Some(split));
        assert_eq!(workspace.feed_split_of(ids[0]), None);
        // The feed keeps its spot in the folder and the article its place in Today.
        assert_eq!(order(&workspace), before);
        assert_eq!(workspace.folders()[0].items, vec![feed]);
        // Neither the feed nor the article is offered to New Split.
        let sidebar = workspace.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        assert_eq!(sidebar.splits, vec![split]);
        assert_eq!(sidebar.split_candidates(), vec![ids[0], ids[2]]);
    }

    #[test]
    fn the_article_may_come_first_and_the_folder_may_be_called_feeds() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 1);
        let feed = feed_pin(&mut workspace, "feeds");
        assert_eq!(workspace.create_split(ids[0], feed), Ok(true));
        assert_eq!(workspace.feed_split_of(feed).unwrap().left, ids[0]);
    }

    #[test]
    fn only_a_feed_and_a_today_tab_pair_up() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        let other_feed = feed_pin(&mut workspace, "RSS");
        let reading = feed_pin(&mut workspace, "Reading");
        let ungrouped = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
        workspace
            .set_placement(
                ungrouped,
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        let favorite = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
        workspace
            .set_placement(
                favorite,
                Placement::Favorite {
                    profile_id: DEFAULT_PROFILE_ID,
                },
                Some(URL),
            )
            .unwrap();
        for pin in [reading, ungrouped, favorite] {
            assert_eq!(
                workspace.create_split(pin, ids[0]),
                Err(WorkspaceError::SplitNeedsTemporary(pin))
            );
        }
        assert_eq!(
            workspace.create_split(feed, other_feed),
            Err(WorkspaceError::SplitNeedsTemporary(other_feed))
        );
        assert_eq!(
            workspace.create_split(feed, feed),
            Err(WorkspaceError::SplitWithItself(feed))
        );
        // A feed already split with one article takes no second one.
        workspace.create_split(feed, ids[0]).unwrap();
        assert_eq!(
            workspace.create_split(feed, ids[1]),
            Err(WorkspaceError::AlreadySplit(feed))
        );
        assert_eq!(workspace.splits().len(), 1);
    }

    #[test]
    fn a_feed_of_another_space_cannot_join() {
        let mut workspace = Workspace::default();
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let feed = feed_pin(&mut workspace, "RSS");
        let away = workspace.add_temporary_item(other).unwrap();
        assert_eq!(
            workspace.create_split(feed, away),
            Err(WorkspaceError::SplitAcrossSpaces(away))
        );
    }

    #[test]
    fn separating_returns_the_article_to_today_and_the_feed_stays_in_its_folder() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[1]).unwrap();
        let split = workspace.split_of(feed).unwrap();
        assert_eq!(workspace.separate_split(ids[1]), Ok(Some(split)));
        assert!(workspace.splits().is_empty());
        let sidebar = workspace.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        let today_ids: Vec<ItemId> = sidebar.temporary.iter().map(|item| item.id).collect();
        assert_eq!(today_ids, ids);
        assert_eq!(sidebar.folders[0].items, vec![feed]);
    }

    #[test]
    fn closing_the_article_leaves_the_feed_where_it_was() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 1);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        workspace.live_tab_closed(ids[0]).unwrap();
        assert!(workspace.splits().is_empty());
        assert_eq!(workspace.folders()[0].items, vec![feed]);
        assert_eq!(workspace.folder_of(feed), Some(workspace.folders()[0].id));
    }

    #[test]
    fn the_split_ends_when_the_feed_leaves_its_rss_folder() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 3);
        let feed = feed_pin(&mut workspace, "RSS");

        // Taken out of the folder.
        workspace.create_split(feed, ids[0]).unwrap();
        workspace.move_pin_to_folder(feed, None, None).unwrap();
        assert!(workspace.splits().is_empty());

        // Moved to another folder.
        let reading = workspace
            .create_folder(DEFAULT_SPACE_ID, "Reading")
            .unwrap();
        let rss = workspace.folders()[0].id;
        workspace.move_pin_to_folder(feed, Some(rss), None).unwrap();
        workspace.create_split(feed, ids[1]).unwrap();
        workspace
            .move_pin_to_folder(feed, Some(reading), None)
            .unwrap();
        assert!(workspace.splits().is_empty());

        // The folder renamed.
        workspace.move_pin_to_folder(feed, Some(rss), None).unwrap();
        workspace.create_split(feed, ids[2]).unwrap();
        workspace.rename_folder(rss, "Reading list").unwrap();
        assert!(workspace.splits().is_empty());
    }

    #[test]
    fn a_feed_dragged_to_today_leaves_a_plain_split_of_two_today_tabs() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        drop_today(&mut workspace, feed, Some(ids[1]));
        assert_eq!(workspace.splits().len(), 1);
        assert_eq!(workspace.feed_split_of(feed), None);
        let sidebar = workspace.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        assert_eq!(sidebar.temporary.len(), 3);
        assert_eq!(sidebar.splits.len(), 1);
    }

    #[test]
    fn a_feed_split_row_keeps_its_split_inside_the_folder_but_the_article_stays_put() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 1);
        let feed = feed_pin(&mut workspace, "RSS");
        let second = feed_pin(&mut workspace, "RSS");
        let rss = workspace.folders()[0].id;
        workspace.create_split(feed, ids[0]).unwrap();
        // The article has no Today row to drag.
        assert_eq!(
            workspace.drop_item(
                DEFAULT_WINDOW_ID,
                ids[0],
                DropTarget::Today { before: None },
                None
            ),
            Err(WorkspaceError::NotDraggable(ids[0]))
        );
        // The feed reorders within its folder and keeps its article.
        workspace
            .drop_item(
                DEFAULT_WINDOW_ID,
                second,
                DropTarget::Folder {
                    folder: rss,
                    before: Some(feed),
                },
                None,
            )
            .unwrap();
        assert_eq!(workspace.folders()[0].items, vec![second, feed]);
        assert!(workspace.feed_split_of(feed).is_some());
    }

    #[test]
    fn swapping_a_feed_split_trades_the_panes_and_moves_no_row() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[1]).unwrap();
        let before = order(&workspace);
        assert_eq!(
            workspace.swap_split(feed),
            Ok(Some(Split {
                left: ids[1],
                right: feed
            }))
        );
        assert_eq!(order(&workspace), before);
        assert!(workspace.feed_split_of(feed).is_some());
    }

    #[test]
    fn a_feed_split_survives_a_restart() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[1]).unwrap();
        let restored = Workspace::from_snapshot(workspace.snapshot()).unwrap();
        assert_eq!(restored.splits(), workspace.splits());
        assert_eq!(restored.feed_split_of(feed), workspace.feed_split_of(feed));
        assert_eq!(restored, workspace);
        // It restores in the sidebar too, and the article is still no candidate.
        let sidebar = restored.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        assert_eq!(sidebar.splits.len(), 1);
        assert_eq!(sidebar.split_candidates(), vec![ids[0]]);
    }

    #[test]
    fn a_loaded_snapshot_drops_a_feed_split_whose_folder_is_not_rss() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        let mut snapshot = workspace.snapshot();
        snapshot.folders[0].name = String::from("Reading");
        let restored = Workspace::from_snapshot(snapshot).unwrap();
        assert!(restored.splits().is_empty());
        assert_eq!(restored.items().len(), 3);
    }

    #[test]
    fn a_loaded_snapshot_keeps_the_feed_split_and_drops_a_second_one_on_the_same_feed() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        let mut snapshot = workspace.snapshot();
        let first = snapshot.splits[0];
        snapshot.splits.push(Split {
            left: feed,
            right: ids[1],
        });
        let restored = Workspace::from_snapshot(snapshot).unwrap();
        assert_eq!(restored.splits(), &[first]);
    }

    fn selected(workspace: &Workspace) -> Option<ItemId> {
        workspace
            .sidebar_snapshot(DEFAULT_WINDOW_ID)
            .unwrap()
            .selected_item_id
    }

    #[test]
    fn closing_the_post_on_screen_keeps_its_feed_selected() {
        for archive in [false, true] {
            let mut workspace = Workspace::default();
            // A Pin ahead of the feed, which the window would otherwise pick.
            let first = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
            workspace
                .set_placement(
                    first,
                    Placement::Pin {
                        space_id: DEFAULT_SPACE_ID,
                    },
                    Some(URL),
                )
                .unwrap();
            let feed = feed_pin(&mut workspace, "RSS");
            let post = today(&mut workspace, 1)[0];
            workspace.create_split(feed, post).unwrap();
            workspace.select_item(DEFAULT_WINDOW_ID, post).unwrap();
            if archive {
                workspace.archive_closed_tab(post, URL, "Post", 10).unwrap();
            } else {
                workspace.live_tab_closed(post).unwrap();
            }
            assert!(workspace.splits().is_empty());
            assert_eq!(selected(&workspace), Some(feed), "archive: {archive}");
            assert_eq!(workspace.folders()[0].items, vec![feed]);
        }
    }

    #[test]
    fn closing_the_post_off_screen_leaves_the_selection_alone() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 1);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, feed).unwrap();
        workspace.live_tab_closed(ids[0]).unwrap();
        assert_eq!(selected(&workspace), Some(feed));
        // Another Today tab on screen stays on screen.
        let other = today(&mut workspace, 2);
        workspace.create_split(feed, other[0]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, other[1]).unwrap();
        workspace.live_tab_closed(other[0]).unwrap();
        assert_eq!(selected(&workspace), Some(other[1]));
    }

    #[test]
    fn separating_a_feed_split_keeps_the_selection() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 1);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, feed).unwrap();
        workspace.separate_split(ids[0]).unwrap();
        assert_eq!(selected(&workspace), Some(feed));
        workspace.create_split(feed, ids[0]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, ids[0]).unwrap();
        workspace.separate_split(feed).unwrap();
        assert_eq!(selected(&workspace), Some(ids[0]));
    }

    #[test]
    fn closing_a_pane_of_a_plain_split_clears_selection_for_adapter_mru() {
        // Only a feed's post hands the selection to its partner; a plain pane
        // clears selection so the native adapter picks from MRU history.
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        workspace.create_split(ids[0], ids[1]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, ids[1]).unwrap();
        workspace.live_tab_closed(ids[1]).unwrap();
        assert_eq!(selected(&workspace), None);
    }

    #[test]
    fn closing_a_pane_ends_the_split_before_the_tab_and_the_feed_still_wins() {
        // The browser removes the pane from its split, which separates the pair
        // here, and only then closes the post's tab.
        for archive in [false, true] {
            let mut workspace = Workspace::default();
            let first = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
            workspace
                .set_placement(
                    first,
                    Placement::Pin {
                        space_id: DEFAULT_SPACE_ID,
                    },
                    Some(URL),
                )
                .unwrap();
            let feed = feed_pin(&mut workspace, "RSS");
            let post = today(&mut workspace, 1)[0];
            workspace.create_split(feed, post).unwrap();
            workspace.select_item(DEFAULT_WINDOW_ID, post).unwrap();
            workspace.separate_split(post).unwrap();
            workspace.separate_split(feed).unwrap();
            assert_eq!(selected(&workspace), Some(post));
            if archive {
                workspace.archive_closed_tab(post, URL, "Post", 10).unwrap();
            } else {
                workspace.live_tab_closed(post).unwrap();
            }
            assert_eq!(selected(&workspace), Some(feed), "archive: {archive}");
        }
    }

    #[test]
    fn a_separated_feed_split_is_forgotten_once_the_selection_moves() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        let feed = feed_pin(&mut workspace, "RSS");
        workspace.create_split(feed, ids[0]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, ids[0]).unwrap();
        workspace.separate_split(ids[0]).unwrap();
        // The selection moves to an unrelated tab, so closing the post later
        // finds no feed to hand it to and clears selection for adapter MRU.
        workspace.select_item(DEFAULT_WINDOW_ID, ids[1]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, ids[0]).unwrap();
        workspace.live_tab_closed(ids[0]).unwrap();
        assert_eq!(selected(&workspace), None);
        // Selecting the pair's own items keeps it.
        workspace.create_split(feed, ids[1]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, ids[1]).unwrap();
        workspace.separate_split(ids[1]).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, feed).unwrap();
        workspace.select_item(DEFAULT_WINDOW_ID, ids[1]).unwrap();
        workspace.live_tab_closed(ids[1]).unwrap();
        assert_eq!(selected(&workspace), Some(feed));
    }
    #[test]
    fn side_of_names_the_pane_an_item_holds() {
        let split = Split { left: 1, right: 2 };
        assert_eq!(split.side_of(1), Some(SplitSide::Left));
        assert_eq!(split.side_of(2), Some(SplitSide::Right));
        assert_eq!(split.side_of(3), None);
    }

    #[test]
    fn a_reopened_pane_goes_back_into_its_split_on_the_same_side() {
        for side in [SplitSide::Left, SplitSide::Right] {
            let mut workspace = Workspace::default();
            let ids = today(&mut workspace, 3);
            workspace.create_split(ids[0], ids[1]).unwrap();
            // The pane on `side` closes, and Undo reopens it as a new tab.
            let (closed, partner) = match side {
                SplitSide::Left => (ids[0], ids[1]),
                SplitSide::Right => (ids[1], ids[0]),
            };
            workspace.separate_split(closed).unwrap();
            workspace.live_tab_closed(closed).unwrap();
            let reopened = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
            assert_eq!(workspace.reopen_split(reopened, partner, side), Ok(true));
            let split = workspace.split_of(reopened).unwrap();
            assert_eq!(split.side_of(reopened), Some(side), "side: {side:?}");
            assert_eq!(split.partner(reopened), partner);
            // The row shows the pair together, left then right.
            let order = order(&workspace);
            let left = order.iter().position(|&id| id == split.left).unwrap();
            assert_eq!(order[left + 1], split.right);
            // It survives a restart like any split.
            let restored = Workspace::from_snapshot(workspace.snapshot()).unwrap();
            assert_eq!(restored.splits(), workspace.splits());
        }
    }

    #[test]
    fn a_reopened_post_goes_back_beside_its_feed_under_rss() {
        let mut workspace = Workspace::default();
        let feed = feed_pin(&mut workspace, "RSS");
        let post = today(&mut workspace, 1)[0];
        workspace.create_split(feed, post).unwrap();
        workspace.separate_split(post).unwrap();
        workspace.archive_closed_tab(post, URL, "Post", 10).unwrap();
        let reopened = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
        assert_eq!(
            workspace.reopen_split(reopened, feed, SplitSide::Right),
            Ok(true)
        );
        assert_eq!(
            workspace.feed_split_of(feed),
            Some(Split {
                left: feed,
                right: reopened
            })
        );
        // The feed's row stays in its folder and the post has no Today row.
        assert_eq!(workspace.folders()[0].items, vec![feed]);
        let sidebar = workspace.sidebar_snapshot(DEFAULT_WINDOW_ID).unwrap();
        assert_eq!(sidebar.splits.len(), 1);
        assert!(sidebar.split_candidates().is_empty());
    }

    #[test]
    fn a_reopened_feed_goes_back_beside_its_post() {
        // The feed's pane closed instead: its Pin stays and reopens.
        let mut workspace = Workspace::default();
        let feed = feed_pin(&mut workspace, "RSS");
        let post = today(&mut workspace, 1)[0];
        workspace.create_split(post, feed).unwrap();
        workspace.separate_split(feed).unwrap();
        assert_eq!(
            workspace.reopen_split(feed, post, SplitSide::Right),
            Ok(true)
        );
        assert_eq!(
            workspace.split_of(feed),
            Some(Split {
                left: post,
                right: feed
            })
        );
    }

    #[test]
    fn a_reopened_pane_stays_alone_when_its_split_cannot_come_back() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 4);
        let reopened = ids[0];

        // The partner closed too.
        workspace.live_tab_closed(ids[1]).unwrap();
        assert_eq!(
            workspace.reopen_split(reopened, ids[1], SplitSide::Left),
            Ok(false)
        );
        // The partner joined another split meanwhile.
        workspace.create_split(ids[2], ids[3]).unwrap();
        assert_eq!(
            workspace.reopen_split(reopened, ids[2], SplitSide::Left),
            Ok(false)
        );
        // The partner was pinned, so the pair is no longer allowed.
        let pinned = workspace.add_temporary_item(DEFAULT_SPACE_ID).unwrap();
        workspace
            .set_placement(
                pinned,
                Placement::Pin {
                    space_id: DEFAULT_SPACE_ID,
                },
                Some(URL),
            )
            .unwrap();
        assert_eq!(
            workspace.reopen_split(reopened, pinned, SplitSide::Right),
            Ok(false)
        );
        // The partner moved to another Space.
        let other = workspace.create_space(DEFAULT_PROFILE_ID, "Work").unwrap();
        let there = workspace.add_temporary_item(other).unwrap();
        assert_eq!(
            workspace.reopen_split(reopened, there, SplitSide::Right),
            Ok(false)
        );
        // Itself, or a partner id that never existed.
        assert_eq!(
            workspace.reopen_split(reopened, reopened, SplitSide::Left),
            Ok(false)
        );
        assert_eq!(
            workspace.reopen_split(reopened, 99, SplitSide::Left),
            Ok(false)
        );
        assert_eq!(workspace.splits().len(), 1);
        assert_eq!(workspace.split_of(reopened), None);
        // An unknown reopened tab is an error.
        assert_eq!(
            workspace.reopen_split(99, ids[2], SplitSide::Left),
            Err(WorkspaceError::UnknownItem(99))
        );
    }

    #[test]
    fn a_reopened_pane_already_back_in_its_split_is_a_no_op() {
        let mut workspace = Workspace::default();
        let ids = today(&mut workspace, 2);
        workspace.create_split(ids[0], ids[1]).unwrap();
        assert_eq!(
            workspace.reopen_split(ids[1], ids[0], SplitSide::Right),
            Ok(false)
        );
        assert_eq!(
            workspace.splits(),
            &[Split {
                left: ids[0],
                right: ids[1]
            }]
        );
    }
}
