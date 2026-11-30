use myarc_workspace::*;

const S1: SpaceId = TEST_SPACE_ID;
const P1: ProfileId = DEFAULT_PROFILE_ID;
const W1: WindowId = DEFAULT_WINDOW_ID;
const URL: &str = "https://example.test/saved";

fn pin(workspace: &mut Workspace) -> ItemId {
    let id = workspace.add_temporary_item(S1).unwrap();
    workspace
        .set_placement(id, Placement::Pin { space_id: S1 }, Some(URL))
        .unwrap();
    id
}

fn today(workspace: &mut Workspace, count: usize) -> Vec<ItemId> {
    (0..count)
        .map(|_| workspace.add_temporary_item(S1).unwrap())
        .collect()
}

fn selected(workspace: &Workspace) -> Option<ItemId> {
    workspace.sidebar_snapshot(W1).unwrap().selected_item_id
}

#[test]
fn closing_a_today_tab_selects_the_one_below_it() {
    let mut workspace = Workspace::default();
    pin(&mut workspace);
    let ids = today(&mut workspace, 3);
    workspace.select_item(W1, ids[1]).unwrap();
    workspace.live_tab_closed(ids[1]).unwrap();
    assert_eq!(selected(&workspace), Some(ids[2]));
}

#[test]
fn closing_the_last_today_tab_in_the_list_selects_the_one_above_it() {
    let mut workspace = Workspace::default();
    pin(&mut workspace);
    let ids = today(&mut workspace, 2);
    workspace.select_item(W1, ids[1]).unwrap();
    workspace
        .archive_closed_tab(ids[1], "https://example.test/a", "A", 1)
        .unwrap();
    assert_eq!(selected(&workspace), Some(ids[0]));
}

#[test]
fn closing_the_only_today_tab_selects_no_pin_or_favorite() {
    let mut workspace = Workspace::default();
    pin(&mut workspace);
    let favorite = pin(&mut workspace);
    workspace
        .set_placement(favorite, Placement::Favorite { profile_id: P1 }, None)
        .unwrap();
    let ids = today(&mut workspace, 1);
    workspace.select_item(W1, ids[0]).unwrap();
    workspace.live_tab_closed(ids[0]).unwrap();
    assert_eq!(selected(&workspace), None);
}

#[test]
fn closing_a_pin_page_keeps_the_pin_and_selects_nothing() {
    let mut workspace = Workspace::default();
    let first = pin(&mut workspace);
    let second = pin(&mut workspace);
    today(&mut workspace, 1);
    workspace.select_item(W1, second).unwrap();
    workspace.live_tab_closed(second).unwrap();
    assert_eq!(selected(&workspace), None);
    assert!(
        workspace
            .snapshot()
            .items
            .iter()
            .any(|item| item.id == second)
    );
    workspace.select_item(W1, first).unwrap();
    workspace
        .archive_closed_tab(first, "https://example.test/saved", "Saved", 1)
        .unwrap();
    assert_eq!(selected(&workspace), None);
}

#[test]
fn closing_a_feed_split_post_selects_its_feed() {
    let mut workspace = Workspace::default();
    let feed = pin(&mut workspace);
    let folder = workspace.create_folder(S1, "RSS").unwrap();
    workspace
        .move_pin_to_folder(feed, Some(folder), None)
        .unwrap();
    let ids = today(&mut workspace, 2);
    assert_eq!(workspace.create_split(feed, ids[0]), Ok(true));
    workspace.select_item(W1, ids[0]).unwrap();
    workspace.live_tab_closed(ids[0]).unwrap();
    assert_eq!(selected(&workspace), Some(feed));
}
