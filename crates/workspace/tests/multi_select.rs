//! Arc's multi-selection sidebar actions that file or move several rows at once.

use myarc_workspace::*;

const S1: SpaceId = TEST_SPACE_ID;
const P1: ProfileId = DEFAULT_PROFILE_ID;

fn pin(workspace: &mut Workspace, space: SpaceId, url: &str) -> ItemId {
    let id = workspace.add_temporary_item(space).unwrap();
    workspace
        .set_placement(id, Placement::Pin { space_id: space }, Some(url))
        .unwrap();
    id
}

fn today(workspace: &mut Workspace, space: SpaceId, count: usize) -> Vec<ItemId> {
    (0..count)
        .map(|_| workspace.add_temporary_item(space).unwrap())
        .collect()
}

fn folder(workspace: &Workspace, id: FolderId) -> Folder {
    workspace
        .folders()
        .iter()
        .find(|folder| folder.id == id)
        .cloned()
        .unwrap()
}

fn in_placement(workspace: &Workspace, placement: Placement) -> Vec<ItemId> {
    workspace
        .snapshot()
        .items
        .iter()
        .filter(|item| item.placement == placement)
        .map(|item| item.id)
        .collect()
}

fn round_trip(workspace: &Workspace) -> Workspace {
    Workspace::from_snapshot(workspace.snapshot()).unwrap()
}

#[test]
fn new_folder_with_items_pins_today_tabs_and_keeps_the_order_given() {
    let mut workspace = Workspace::default();
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let [first, second] = today(&mut workspace, S1, 2)[..] else {
        unreachable!()
    };
    let folder_id = workspace
        .new_folder_with_items(
            S1,
            "Reading",
            &[
                ItemPage {
                    item_id: second,
                    page_url: Some("https://example.test/second"),
                },
                ItemPage {
                    item_id: saved,
                    page_url: None,
                },
                ItemPage {
                    item_id: first,
                    page_url: Some("https://example.test/first"),
                },
            ],
        )
        .unwrap();

    let made = folder(&workspace, folder_id);
    assert_eq!(made.name, "Reading");
    assert_eq!(made.space_id, S1);
    assert_eq!(made.items, vec![second, saved, first]);
    assert!(made.open);
    let items = workspace.snapshot().items;
    for (id, url) in [
        (second, "https://example.test/second"),
        (saved, "https://example.test/saved"),
        (first, "https://example.test/first"),
    ] {
        let item = items.iter().find(|item| item.id == id).unwrap();
        assert_eq!(item.placement, Placement::Pin { space_id: S1 });
        assert_eq!(item.canonical_url.as_deref(), Some(url));
    }
    assert_eq!(round_trip(&workspace).snapshot(), workspace.snapshot());
}

#[test]
fn new_folder_with_items_rejects_another_spaces_tab_without_changing_anything() {
    let mut workspace = Workspace::default();
    let work = workspace.create_space(P1, "Work").unwrap();
    let elsewhere = pin(&mut workspace, work, "https://example.test/work");
    let mine = pin(&mut workspace, S1, "https://example.test/mine");
    let before = workspace.snapshot();
    assert_eq!(
        workspace
            .new_folder_with_items(
                S1,
                "Mixed",
                &[
                    ItemPage {
                        item_id: mine,
                        page_url: None,
                    },
                    ItemPage {
                        item_id: elsewhere,
                        page_url: None,
                    },
                ],
            )
            .unwrap_err(),
        WorkspaceError::DifferentSection(elsewhere)
    );
    assert_eq!(workspace.snapshot(), before);
    assert!(workspace.folders().is_empty());
}

#[test]
fn new_folder_with_items_needs_a_page_for_a_today_tab() {
    let mut workspace = Workspace::default();
    let tab = today(&mut workspace, S1, 1)[0];
    let before = workspace.snapshot();
    assert_eq!(
        workspace
            .new_folder_with_items(
                S1,
                "Reading",
                &[ItemPage {
                    item_id: tab,
                    page_url: None,
                }],
            )
            .unwrap_err(),
        WorkspaceError::CanonicalUrlRequired
    );
    assert_eq!(workspace.snapshot(), before);
    assert_eq!(
        workspace
            .new_folder_with_items(
                S1,
                "Reading",
                &[ItemPage {
                    item_id: tab,
                    page_url: Some("chrome://newtab"),
                }],
            )
            .unwrap_err(),
        WorkspaceError::InvalidUrl
    );
    assert_eq!(workspace.snapshot(), before);
}

#[test]
fn new_folder_with_items_rejects_a_split_tab_and_a_repeated_one() {
    let mut workspace = Workspace::default();
    let [left, right] = today(&mut workspace, S1, 2)[..] else {
        unreachable!()
    };
    workspace.create_split(left, right).unwrap();
    let page = Some("https://example.test/a");
    assert_eq!(
        workspace
            .new_folder_with_items(
                S1,
                "Reading",
                &[ItemPage {
                    item_id: left,
                    page_url: page,
                }],
            )
            .unwrap_err(),
        WorkspaceError::SplitNotPinnable(left)
    );
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let before = workspace.snapshot();
    assert_eq!(
        workspace
            .new_folder_with_items(
                S1,
                "Reading",
                &[
                    ItemPage {
                        item_id: saved,
                        page_url: None,
                    },
                    ItemPage {
                        item_id: saved,
                        page_url: None,
                    },
                ],
            )
            .unwrap_err(),
        WorkspaceError::DuplicateItem(saved)
    );
    assert_eq!(workspace.snapshot(), before);
}

#[test]
fn new_folder_with_items_names_follow_the_folder_rules() {
    let mut workspace = Workspace::default();
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let before = workspace.snapshot();
    assert_eq!(
        workspace
            .new_folder_with_items(
                99,
                "Lost",
                &[ItemPage {
                    item_id: saved,
                    page_url: None,
                }],
            )
            .unwrap_err(),
        WorkspaceError::UnknownSpace(99)
    );
    assert_eq!(
        workspace
            .new_folder_with_items(
                S1,
                "  ",
                &[ItemPage {
                    item_id: saved,
                    page_url: None,
                }],
            )
            .unwrap_err()
            .to_string(),
        "Enter a folder name"
    );
    assert_eq!(workspace.snapshot(), before);
}

#[test]
fn move_items_to_space_moves_both_kinds_in_order() {
    let mut workspace = Workspace::default();
    let work = workspace.create_space(P1, "Work").unwrap();
    let saved = pin(&mut workspace, work, "https://example.test/work");
    let [first, second] = today(&mut workspace, S1, 2)[..] else {
        unreachable!()
    };
    let moved = pin(&mut workspace, S1, "https://example.test/moved");
    workspace
        .move_items_to_space(work, &[moved, saved, second, first])
        .unwrap();

    assert_eq!(
        in_placement(&workspace, Placement::Pin { space_id: work }),
        vec![saved, moved]
    );
    assert_eq!(
        in_placement(&workspace, Placement::Temporary { space_id: work }),
        vec![second, first]
    );
    assert_eq!(
        in_placement(&workspace, Placement::Pin { space_id: S1 }),
        Vec::<ItemId>::new()
    );
    let items = workspace.snapshot().items;
    let url = items.iter().find(|item| item.id == moved).unwrap();
    assert_eq!(
        url.canonical_url.as_deref(),
        Some("https://example.test/moved")
    );
    assert_eq!(round_trip(&workspace).snapshot(), workspace.snapshot());
}

#[test]
fn move_items_to_space_takes_pins_out_of_their_folders() {
    let mut workspace = Workspace::default();
    let work = workspace.create_space(P1, "Work").unwrap();
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let folder_id = workspace.create_folder(S1, "Reading").unwrap();
    workspace
        .move_pin_to_folder(saved, Some(folder_id), None)
        .unwrap();
    workspace.move_items_to_space(work, &[saved]).unwrap();
    assert!(folder(&workspace, folder_id).items.is_empty());
}

#[test]
fn move_items_to_space_leaves_everything_on_a_rejected_item() {
    let mut workspace = Workspace::default();
    let work = workspace.create_space(P1, "Work").unwrap();
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let favorite = pin(&mut workspace, S1, "https://example.test/favorite");
    workspace
        .set_placement(favorite, Placement::Favorite { profile_id: P1 }, None)
        .unwrap();
    let before = workspace.snapshot();
    assert_eq!(
        workspace
            .move_items_to_space(work, &[saved, favorite])
            .unwrap_err(),
        WorkspaceError::ItemNotVisible(favorite)
    );
    assert_eq!(workspace.snapshot(), before);
    assert_eq!(
        workspace.move_items_to_space(99, &[saved]).unwrap_err(),
        WorkspaceError::UnknownSpace(99)
    );
    assert_eq!(
        workspace
            .move_items_to_space(work, &[saved, 4242])
            .unwrap_err(),
        WorkspaceError::UnknownItem(4242)
    );
    assert_eq!(
        workspace
            .move_items_to_space(work, &[saved, saved])
            .unwrap_err(),
        WorkspaceError::DuplicateItem(saved)
    );
    assert_eq!(workspace.snapshot(), before);
}

#[test]
fn move_items_to_space_leaves_rows_already_there_where_they_are() {
    let mut workspace = Workspace::default();
    let work = workspace.create_space(P1, "Work").unwrap();
    let saved = pin(&mut workspace, work, "https://example.test/work");
    let tab = today(&mut workspace, work, 1)[0];
    let before = workspace.snapshot();
    workspace.move_items_to_space(work, &[saved, tab]).unwrap();
    assert_eq!(workspace.snapshot(), before);
}

#[test]
fn move_items_to_folder_pins_today_tabs_in_the_order_given() {
    let mut workspace = Workspace::default();
    let folder_id = workspace.create_folder(S1, "Reading").unwrap();
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let tab = today(&mut workspace, S1, 1)[0];
    workspace
        .move_items_to_folder(
            folder_id,
            &[
                ItemPage {
                    item_id: tab,
                    page_url: Some("https://example.test/tab"),
                },
                ItemPage {
                    item_id: saved,
                    page_url: None,
                },
            ],
        )
        .unwrap();
    assert_eq!(folder(&workspace, folder_id).items, vec![tab, saved]);
    let items = workspace.snapshot().items;
    let item = items.iter().find(|item| item.id == tab).unwrap();
    assert_eq!(item.placement, Placement::Pin { space_id: S1 });
    assert_eq!(
        item.canonical_url.as_deref(),
        Some("https://example.test/tab")
    );
    assert_eq!(round_trip(&workspace).snapshot(), workspace.snapshot());
}

#[test]
fn move_items_to_folder_appends_multiple_selected_links_in_order() {
    let mut workspace = Workspace::default();
    let folder_id = workspace.create_folder(S1, "Projects").unwrap();
    let existing = pin(&mut workspace, S1, "https://example.test/existing");
    workspace
        .move_items_to_folder(
            folder_id,
            &[ItemPage {
                item_id: existing,
                page_url: None,
            }],
        )
        .unwrap();
    let tabs = today(&mut workspace, S1, 3);
    let selection = selection::Selection::from_parts(&tabs, Some(tabs[0]));
    let targets = selection.menu_targets(tabs[1]);
    assert_eq!(targets, tabs);
    let pages: Vec<ItemPage<'_>> = targets
        .iter()
        .enumerate()
        .map(|(i, &id)| ItemPage {
            item_id: id,
            page_url: Some(match i {
                0 => "https://example.test/one",
                1 => "https://example.test/two",
                _ => "https://example.test/three",
            }),
        })
        .collect();
    workspace.move_items_to_folder(folder_id, &pages).unwrap();
    assert_eq!(
        folder(&workspace, folder_id).items,
        vec![existing, tabs[0], tabs[1], tabs[2]]
    );
}

#[test]
fn move_items_to_folder_rejects_a_tab_from_another_space() {
    let mut workspace = Workspace::default();
    let work = workspace.create_space(P1, "Work").unwrap();
    let folder_id = workspace.create_folder(S1, "Reading").unwrap();
    let saved = pin(&mut workspace, S1, "https://example.test/saved");
    let elsewhere = pin(&mut workspace, work, "https://example.test/work");
    let before = workspace.snapshot();
    assert_eq!(
        workspace
            .move_items_to_folder(
                folder_id,
                &[
                    ItemPage {
                        item_id: saved,
                        page_url: None,
                    },
                    ItemPage {
                        item_id: elsewhere,
                        page_url: None,
                    },
                ],
            )
            .unwrap_err(),
        WorkspaceError::DifferentSection(elsewhere)
    );
    assert_eq!(workspace.snapshot(), before);
    assert_eq!(
        workspace
            .move_items_to_folder(
                4242,
                &[ItemPage {
                    item_id: saved,
                    page_url: None,
                }],
            )
            .unwrap_err(),
        WorkspaceError::UnknownFolder(4242)
    );
    assert!(folder(&workspace, folder_id).items.is_empty());
}

#[test]
fn moving_into_a_closed_folder_opens_its_ancestor_chain() {
    let mut workspace = Workspace::default();
    let parent = workspace.create_folder(S1, "Parent").unwrap();
    let child = workspace
        .create_folder_in(S1, Some(parent), "Child")
        .unwrap();
    workspace.set_folder_open(child, false).unwrap();
    workspace.set_folder_open(parent, false).unwrap();
    let tab = today(&mut workspace, S1, 1)[0];
    workspace
        .move_items_to_folder(
            child,
            &[ItemPage {
                item_id: tab,
                page_url: Some("https://example.test/nested"),
            }],
        )
        .unwrap();
    assert!(folder(&workspace, parent).open);
    assert!(folder(&workspace, child).open);
    assert_eq!(folder(&workspace, child).items, vec![tab]);
}

#[test]
fn remove_items_from_folders_is_atomic_and_rejects_non_pins() {
    let mut workspace = Workspace::default();
    let f1 = workspace.create_folder(S1, "One").unwrap();
    let f2 = workspace.create_folder(S1, "Two").unwrap();
    let p1 = pin(&mut workspace, S1, "https://example.test/1");
    let p2 = pin(&mut workspace, S1, "https://example.test/2");
    let tab = today(&mut workspace, S1, 1)[0];
    workspace.move_pin_to_folder(p1, Some(f1), None).unwrap();
    workspace.move_pin_to_folder(p2, Some(f2), None).unwrap();

    let before = workspace.snapshot();
    assert_eq!(
        workspace.remove_items_from_folders(&[p1, tab]).unwrap_err(),
        WorkspaceError::NotPinned(tab)
    );
    assert_eq!(workspace.snapshot(), before);
    assert_eq!(
        workspace.remove_items_from_folders(&[p1, p1]).unwrap_err(),
        WorkspaceError::DuplicateItem(p1)
    );
    assert_eq!(workspace.snapshot(), before);

    workspace.remove_items_from_folders(&[p1, p2]).unwrap();
    assert!(folder(&workspace, f1).items.is_empty());
    assert!(folder(&workspace, f2).items.is_empty());
    assert_eq!(workspace.folder_of(p1), None);
    assert_eq!(workspace.folder_of(p2), None);
}
