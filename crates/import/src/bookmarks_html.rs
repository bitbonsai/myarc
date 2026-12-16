//! Writes workspaces' Favorites and Pins as a Netscape bookmarks file, the
//! `<!DOCTYPE NETSCAPE-Bookmark-file-1>` HTML that every browser imports.
//!
//! For each Profile, the file has a "Favorites" folder holding the Profile's
//! Favorites, then one folder per Space named after it. With several Profiles
//! each one's folders go inside a folder named after the Profile. A Space's folder lists its
//! ungrouped Pins first and then its sidebar folders, each as a nested folder
//! with its Pins, as the sidebar shows them. Everything keeps workspace order.
//! Profiles, Favorites, Spaces and sidebar folders with nothing to list are
//! left out, so an empty Agent Space adds no clutter.
//!
//! Each bookmark is titled with the item's Rename name, else its page title,
//! else the short label the sidebar shows for its URL, such as
//! `docs.example.test/start`; the full URL stays in `HREF`. Items without a saved URL are skipped. Titles, folder names
//! and URLs are HTML-escaped, and control characters in them become spaces so
//! one entry stays on one line. The output only grows with the workspace,
//! which the workspace's own limits bound.

use std::fmt::Write as _;

use myarc_workspace::url_label::url_label;
use myarc_workspace::{Item, Placement, Space, SpaceId, WorkspaceSnapshot};

const HEADER: &str = "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n\
<!-- This is an automatically generated file.\n     \
It will be read and overwritten.\n     \
DO NOT EDIT! -->\n\
<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n\
<TITLE>Bookmarks</TITLE>\n\
<H1>Bookmarks</H1>\n";

/// Name of the folder that holds the Profile's Favorites.
pub const FAVORITES_FOLDER: &str = "Favorites";

/// Default file name for the save panel.
pub const DEFAULT_FILE_NAME: &str = "myArc Bookmarks.html";

/// Safe default file name for exporting a single Space, e.g. `"Work.html"`.
pub fn space_file_name(space_name: &str, extension: &str) -> String {
    let mut base = String::with_capacity(space_name.len());
    for c in space_name.chars() {
        if c == '/' || c == '\\' || c == ':' || c.is_control() {
            base.push('-');
        } else {
            base.push(c);
        }
    }
    let trimmed = base.trim().trim_start_matches('.');
    let stem = if trimmed.is_empty() { "Space" } else { trimmed };
    let ext = extension.trim_start_matches('.');
    if ext.is_empty() {
        stem.to_owned()
    } else {
        format!("{stem}.{ext}")
    }
}

/// The whole bookmarks file for one Profile's `snapshot`.
pub fn write(snapshot: &WorkspaceSnapshot) -> String {
    write_profiles(&[("", snapshot)])
}

/// Netscape bookmarks HTML file for a single Space's Pins and folders.
/// Returns `None` if `space_id` does not exist in `snapshot`.
pub fn write_space(snapshot: &WorkspaceSnapshot, space_id: SpaceId) -> Option<String> {
    let space = snapshot.spaces.iter().find(|space| space.id == space_id)?;
    let section = space_section(snapshot, space);
    let mut out = String::from(HEADER);
    out.push_str("<DL><p>\n");
    write_sections(&mut out, 1, &[section]);
    out.push_str("</DL><p>\n");
    Some(out)
}

/// Portable JSON export for a single Space's Pins and folders.
/// Returns `None` if `space_id` does not exist in `snapshot`.
pub fn write_space_json(snapshot: &WorkspaceSnapshot, space_id: SpaceId) -> Option<String> {
    let space = snapshot.spaces.iter().find(|space| space.id == space_id)?;
    let section = space_section(snapshot, space);
    let mut out = String::new();
    out.push_str("{\n");
    out.push_str("  \"version\": 1,\n");
    out.push_str("  \"space\": {\n");
    let _ = writeln!(out, "    \"name\": {},", json_string(section.name));
    out.push_str("    \"pins\": [");
    if !section.items.is_empty() {
        out.push('\n');
        for (idx, item) in section.items.iter().enumerate() {
            if let Some(url) = url_of(item) {
                let title = item_title(item, url);
                let comma = if idx + 1 < section.items.len() {
                    ","
                } else {
                    ""
                };
                let _ = writeln!(
                    out,
                    "      {{ \"title\": {}, \"url\": {} }}{comma}",
                    json_string(&title),
                    json_string(url)
                );
            }
        }
        out.push_str("    ");
    }
    out.push_str("],\n");
    out.push_str("    \"folders\": [");
    if !section.folders.is_empty() {
        out.push('\n');
        write_json_folders(&mut out, &section.folders, 3);
        out.push_str("    ");
    }
    out.push_str("]\n");
    out.push_str("  }\n");
    out.push_str("}\n");
    Some(out)
}

fn write_json_folders(out: &mut String, folders: &[FolderNode<'_>], indent_level: usize) {
    let pad = "  ".repeat(indent_level);
    let inner = "  ".repeat(indent_level + 1);
    let item_pad = "  ".repeat(indent_level + 2);
    for (f_idx, folder) in folders.iter().enumerate() {
        let _ = writeln!(out, "{pad}{{");
        let _ = writeln!(out, "{inner}\"name\": {},", json_string(folder.name));
        let _ = write!(out, "{inner}\"pins\": [");
        if !folder.items.is_empty() {
            out.push('\n');
            for (i_idx, item) in folder.items.iter().enumerate() {
                if let Some(url) = url_of(item) {
                    let title = item_title(item, url);
                    let comma = if i_idx + 1 < folder.items.len() {
                        ","
                    } else {
                        ""
                    };
                    let _ = writeln!(
                        out,
                        "{item_pad}{{ \"title\": {}, \"url\": {} }}{comma}",
                        json_string(&title),
                        json_string(url)
                    );
                }
            }
            out.push_str(&inner);
        }
        if folder.children.is_empty() {
            out.push_str("]\n");
        } else {
            out.push_str("],\n");
            let _ = writeln!(out, "{inner}\"folders\": [");
            write_json_folders(out, &folder.children, indent_level + 2);
            let _ = writeln!(out, "{inner}]");
        }
        let f_comma = if f_idx + 1 < folders.len() { "," } else { "" };
        let _ = writeln!(out, "{pad}}}{f_comma}");
    }
}

/// The whole bookmarks file for several Profiles, each a `(name, snapshot)`
/// pair in display order. Each Profile with something to list gets a
/// top-level folder named after it, holding its Favorites and then its
/// Spaces. When only one Profile has anything to list, its folders sit at the
/// top level as `write` puts them.
pub fn write_profiles(profiles: &[(&str, &WorkspaceSnapshot)]) -> String {
    let listed: Vec<(&str, Vec<Section>)> = profiles
        .iter()
        .map(|(name, snapshot)| (*name, sections(snapshot)))
        .filter(|(_, sections)| !sections.is_empty())
        .collect();
    let mut out = String::from(HEADER);
    out.push_str("<DL><p>\n");
    if let [(_, sections)] = listed.as_slice() {
        write_sections(&mut out, 1, sections);
    } else {
        for (name, sections) in &listed {
            open_folder(&mut out, 1, name);
            write_sections(&mut out, 2, sections);
            close_folder(&mut out, 1);
        }
    }
    out.push_str("</DL><p>\n");
    out
}

/// A folder node in the export tree, with its own bookmarks and child folders.
struct FolderNode<'a> {
    name: &'a str,
    items: Vec<&'a Item>,
    children: Vec<FolderNode<'a>>,
}

/// A top-level folder of one Profile: Favorites or a Space, with its loose
/// bookmarks and then its sidebar folders.
struct Section<'a> {
    name: &'a str,
    items: Vec<&'a Item>,
    folders: Vec<FolderNode<'a>>,
}

/// The Profile's Favorites, then each Space, leaving out empty ones.
fn sections(snapshot: &WorkspaceSnapshot) -> Vec<Section<'_>> {
    let mut sections = Vec::new();
    let favorites: Vec<&Item> = snapshot
        .items
        .iter()
        .filter(|item| matches!(item.placement, Placement::Favorite { .. }))
        .filter(|item| url_of(item).is_some())
        .collect();
    if !favorites.is_empty() {
        sections.push(Section {
            name: FAVORITES_FOLDER,
            items: favorites,
            folders: Vec::new(),
        });
    }
    for space in &snapshot.spaces {
        let section = space_section(snapshot, space);
        if !section.items.is_empty() || !section.folders.is_empty() {
            sections.push(section);
        }
    }
    sections
}

fn space_section<'a>(snapshot: &'a WorkspaceSnapshot, space: &'a Space) -> Section<'a> {
    let pins: Vec<&Item> = snapshot
        .items
        .iter()
        .filter(|item| item.placement == Placement::Pin { space_id: space.id })
        .filter(|item| url_of(item).is_some())
        .collect();
    let space_folders: Vec<&myarc_workspace::Folder> = snapshot
        .folders
        .iter()
        .filter(|folder| folder.space_id == space.id)
        .collect();
    let folders = build_folder_nodes(&space_folders, None, &pins, 0);
    let items: Vec<&Item> = pins
        .iter()
        .filter(|item| {
            !space_folders
                .iter()
                .any(|folder| folder.items.contains(&item.id))
        })
        .copied()
        .collect();
    Section {
        name: &space.name,
        items,
        folders,
    }
}

fn build_folder_nodes<'a>(
    space_folders: &[&'a myarc_workspace::Folder],
    parent_id: Option<myarc_workspace::FolderId>,
    pins: &[&'a Item],
    depth: usize,
) -> Vec<FolderNode<'a>> {
    if depth >= myarc_workspace::MAX_FOLDER_DEPTH {
        return Vec::new();
    }
    space_folders
        .iter()
        .filter(|folder| folder.parent_id == parent_id)
        .filter_map(|folder| {
            let items: Vec<&Item> = folder
                .items
                .iter()
                .filter_map(|id| pins.iter().find(|item| item.id == *id).copied())
                .collect();
            let children = build_folder_nodes(space_folders, Some(folder.id), pins, depth + 1);
            if items.is_empty() && children.is_empty() {
                return None;
            }
            Some(FolderNode {
                name: folder.name.as_str(),
                items,
                children,
            })
        })
        .collect()
}

fn write_sections(out: &mut String, depth: usize, sections: &[Section<'_>]) {
    for section in sections {
        open_folder(out, depth, section.name);
        for item in &section.items {
            bookmark(out, depth + 1, item);
        }
        write_folder_nodes(out, depth + 1, &section.folders);
        close_folder(out, depth);
    }
}

fn write_folder_nodes(out: &mut String, depth: usize, folders: &[FolderNode<'_>]) {
    for folder in folders {
        open_folder(out, depth, folder.name);
        for item in &folder.items {
            bookmark(out, depth + 1, item);
        }
        write_folder_nodes(out, depth + 1, &folder.children);
        close_folder(out, depth);
    }
}

fn url_of(item: &Item) -> Option<&str> {
    item.canonical_url.as_deref().filter(|url| !url.is_empty())
}

fn indent(out: &mut String, depth: usize) {
    for _ in 0..depth {
        out.push_str("    ");
    }
}

fn open_folder(out: &mut String, depth: usize, name: &str) {
    indent(out, depth);
    let _ = writeln!(out, "<DT><H3>{}</H3>", escape(name));
    indent(out, depth);
    out.push_str("<DL><p>\n");
}

fn close_folder(out: &mut String, depth: usize) {
    indent(out, depth);
    out.push_str("</DL><p>\n");
}

fn item_title(item: &Item, url: &str) -> String {
    [item.name.as_str(), item.title.as_str()]
        .into_iter()
        .find(|text| !text.trim().is_empty())
        .map_or_else(|| url_label(url), str::to_owned)
}

fn bookmark(out: &mut String, depth: usize, item: &Item) {
    let Some(url) = url_of(item) else {
        return;
    };
    let title = item_title(item, url);
    indent(out, depth);
    let _ = writeln!(
        out,
        "<DT><A HREF=\"{}\">{}</A>",
        escape(url),
        escape(&title)
    );
}

/// JSON-escapes and quotes `text` per RFC 8259.
fn json_string(text: &str) -> String {
    let mut out = String::with_capacity(text.len() + 2);
    out.push('"');
    for c in text.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\u{08}' => out.push_str("\\b"),
            '\u{0C}' => out.push_str("\\f"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => {
                let _ = write!(out, "\\u{:04x}", c as u32);
            }
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

/// HTML-escapes `text` for an attribute or element body.
fn escape(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for c in text.chars() {
        match c {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            '\'' => out.push_str("&#39;"),
            c if c.is_control() => out.push(' '),
            c => out.push(c),
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use myarc_workspace::{Folder, Space, Workspace};

    use super::*;

    fn space(id: u64, name: &str) -> Space {
        Space {
            id,
            profile_id: 1,
            name: name.into(),
            icon: None,
            theme: None,
            theme_color_2: None,
            theme_grain: 0,
            theme_angle: None,
            agent: false,
        }
    }

    fn item(id: u64, placement: Placement, url: &str, title: &str) -> Item {
        Item {
            id,
            placement,
            canonical_url: Some(url.into()),
            title: title.into(),
            name: String::new(),
            unread_badge_mode: Default::default(),
            last_viewed_secs: 0,
        }
    }

    fn pin(id: u64, space_id: u64, url: &str, title: &str) -> Item {
        item(id, Placement::Pin { space_id }, url, title)
    }

    fn favorite(id: u64, url: &str, title: &str) -> Item {
        item(id, Placement::Favorite { profile_id: 1 }, url, title)
    }

    fn folder(id: u64, space_id: u64, name: &str, items: &[u64]) -> Folder {
        Folder {
            id,
            space_id,
            parent_id: None,
            name: name.into(),
            open: true,
            items: items.to_vec(),
        }
    }

    fn body(html: &str) -> &str {
        html.strip_prefix(HEADER).expect("header")
    }

    #[test]
    fn empty_workspace_writes_an_empty_list() {
        let html = write(&Workspace::default().snapshot());
        assert!(html.starts_with("<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"));
        assert_eq!(body(&html), "<DL><p>\n</DL><p>\n");
    }

    #[test]
    fn favorites_come_first_then_each_space_with_folders_after_loose_pins() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "Work"), space(2, "Home")];
        snapshot.items = vec![
            pin(10, 2, "https://home.example/", "Home"),
            pin(1, 1, "https://a.example/", "A"),
            favorite(2, "https://mail.example/", "Mail"),
            pin(3, 1, "https://b.example/", "B"),
            pin(4, 1, "https://c.example/", "C"),
            pin(5, 1, "https://d.example/", "D"),
            favorite(6, "https://cal.example/", "Calendar"),
        ];
        snapshot.folders = vec![folder(1, 1, "Docs", &[5, 3]), folder(2, 1, "Empty", &[])];
        assert_eq!(
            body(&write(&snapshot)),
            "<DL><p>
    <DT><H3>Favorites</H3>
    <DL><p>
        <DT><A HREF=\"https://mail.example/\">Mail</A>
        <DT><A HREF=\"https://cal.example/\">Calendar</A>
    </DL><p>
    <DT><H3>Work</H3>
    <DL><p>
        <DT><A HREF=\"https://a.example/\">A</A>
        <DT><A HREF=\"https://c.example/\">C</A>
        <DT><H3>Docs</H3>
        <DL><p>
            <DT><A HREF=\"https://d.example/\">D</A>
            <DT><A HREF=\"https://b.example/\">B</A>
        </DL><p>
    </DL><p>
    <DT><H3>Home</H3>
    <DL><p>
        <DT><A HREF=\"https://home.example/\">Home</A>
    </DL><p>
</DL><p>
"
        );
    }

    #[test]
    fn spaces_without_pins_and_temporary_tabs_are_left_out() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "Everyday"), space(2, "Agent"), space(3, "Kept")];
        snapshot.items = vec![
            item(
                1,
                Placement::Temporary { space_id: 1 },
                "https://today.example/",
                "Today",
            ),
            pin(2, 3, "https://kept.example/", "Kept"),
        ];
        snapshot.folders = vec![folder(1, 2, "Nothing", &[])];
        let html = write(&snapshot);
        assert!(!html.contains("Everyday"));
        assert!(!html.contains("Agent"));
        assert!(!html.contains("Favorites"));
        assert!(!html.contains("today.example"));
        assert!(html.contains("<DT><H3>Kept</H3>"));
    }

    #[test]
    fn several_profiles_each_get_a_folder_with_favorites_first() {
        let mut work = Workspace::default().snapshot();
        work.spaces = vec![space(1, "Projects")];
        work.items = vec![
            pin(1, 1, "https://repo.example/", "Repo"),
            favorite(2, "https://mail.example/", "Mail"),
        ];
        let empty = Workspace::default().snapshot();
        let mut home = Workspace::default().snapshot();
        home.spaces = vec![space(1, "Reading")];
        home.items = vec![pin(1, 1, "https://news.example/", "News")];
        assert_eq!(
            body(&write_profiles(&[
                ("Work & Co", &work),
                ("Empty", &empty),
                ("Home", &home)
            ])),
            "<DL><p>
    <DT><H3>Work &amp; Co</H3>
    <DL><p>
        <DT><H3>Favorites</H3>
        <DL><p>
            <DT><A HREF=\"https://mail.example/\">Mail</A>
        </DL><p>
        <DT><H3>Projects</H3>
        <DL><p>
            <DT><A HREF=\"https://repo.example/\">Repo</A>
        </DL><p>
    </DL><p>
    <DT><H3>Home</H3>
    <DL><p>
        <DT><H3>Reading</H3>
        <DL><p>
            <DT><A HREF=\"https://news.example/\">News</A>
        </DL><p>
    </DL><p>
</DL><p>
"
        );
    }

    #[test]
    fn one_profile_with_anything_to_list_skips_the_profile_level() {
        let mut work = Workspace::default().snapshot();
        work.spaces = vec![space(1, "Projects")];
        work.items = vec![pin(1, 1, "https://repo.example/", "Repo")];
        let empty = Workspace::default().snapshot();
        let flat = write(&work);
        assert_eq!(write_profiles(&[("Work", &work)]), flat);
        assert_eq!(write_profiles(&[("Empty", &empty), ("Work", &work)]), flat);
        assert!(!flat.contains("Work"));
        assert_eq!(
            body(&write_profiles(&[("Empty", &empty)])),
            "<DL><p>\n</DL><p>\n"
        );
        assert_eq!(body(&write_profiles(&[])), "<DL><p>\n</DL><p>\n");
    }

    #[test]
    fn titles_fall_back_from_name_to_title_to_the_sidebar_label() {
        let mut snapshot = Workspace::default().snapshot();
        let mut renamed = favorite(1, "https://a.example/", "Page title");
        renamed.name = "My name".into();
        let mut no_url = favorite(4, "", "Gone");
        no_url.canonical_url = None;
        snapshot.items = vec![
            renamed,
            favorite(2, "https://b.example/", "Page title"),
            favorite(3, "https://c.example/", "  "),
            favorite(5, "https://www.d.example/start/?a=1", ""),
            no_url,
        ];
        let html = write(&snapshot);
        assert!(html.contains("<A HREF=\"https://a.example/\">My name</A>"));
        assert!(html.contains("<A HREF=\"https://b.example/\">Page title</A>"));
        assert!(html.contains("<A HREF=\"https://c.example/\">c.example</A>"));
        assert!(html.contains("<A HREF=\"https://www.d.example/start/?a=1\">d.example/start</A>"));
        assert!(!html.contains("Gone"));
    }

    #[test]
    fn titles_urls_and_names_are_escaped() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "R&D <team>")];
        snapshot.items = vec![
            pin(
                1,
                1,
                "https://x.example/?a=1&b=\"2\"",
                "<script>alert('x')</script>\nnext",
            ),
            pin(2, 1, "https://y.example/", "Y"),
        ];
        snapshot.folders = vec![folder(1, 1, "\"Q&A\"", &[2])];
        let html = write(&snapshot);
        assert!(html.contains("<DT><H3>R&amp;D &lt;team&gt;</H3>"));
        assert!(html.contains(
            "<A HREF=\"https://x.example/?a=1&amp;b=&quot;2&quot;\">\
             &lt;script&gt;alert(&#39;x&#39;)&lt;/script&gt; next</A>"
        ));
        assert!(html.contains("<DT><H3>&quot;Q&amp;A&quot;</H3>"));
        assert!(!html.contains("<script>"));
    }

    #[test]
    fn folder_entries_that_are_not_pins_of_the_space_are_skipped() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "One"), space(2, "Two")];
        snapshot.items = vec![
            pin(1, 1, "https://one.example/", "One"),
            pin(2, 2, "https://two.example/", "Two"),
        ];
        // A damaged folder naming another Space's Pin and a missing item.
        snapshot.folders = vec![folder(1, 1, "Mixed", &[2, 99, 1])];
        let html = write(&snapshot);
        assert_eq!(html.matches("https://two.example/").count(), 1);
        assert!(html.contains(
            "        <DT><H3>Mixed</H3>
        <DL><p>
            <DT><A HREF=\"https://one.example/\">One</A>
        </DL><p>
"
        ));
    }

    #[test]
    fn write_space_exports_only_the_requested_space_as_html() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "Work"), space(2, "Home")];
        snapshot.items = vec![
            favorite(1, "https://fav.example/", "Fav"),
            pin(2, 1, "https://a.example/", "A"),
            pin(3, 1, "https://b.example/", "B"),
            pin(4, 2, "https://home.example/", "Home"),
            item(
                5,
                Placement::Temporary { space_id: 1 },
                "https://today.example/",
                "Today",
            ),
        ];
        snapshot.folders = vec![folder(1, 1, "Docs", &[3])];

        let html = write_space(&snapshot, 1).expect("Work space");
        assert_eq!(
            body(&html),
            "<DL><p>
    <DT><H3>Work</H3>
    <DL><p>
        <DT><A HREF=\"https://a.example/\">A</A>
        <DT><H3>Docs</H3>
        <DL><p>
            <DT><A HREF=\"https://b.example/\">B</A>
        </DL><p>
    </DL><p>
</DL><p>
"
        );
        assert!(write_space(&snapshot, 99).is_none());
    }

    #[test]
    fn write_space_json_exports_valid_json_with_pins_and_folders() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "R&D \"Lab\""), space(2, "Other")];
        let mut renamed = pin(1, 1, "https://a.example/?x=1", "Original");
        renamed.name = "Custom\nName".into();
        snapshot.items = vec![
            renamed,
            pin(2, 1, "https://b.example/", "Beta\\Path"),
            pin(3, 2, "https://other.example/", "Other"),
        ];
        snapshot.folders = vec![folder(1, 1, "Specs", &[2])];

        let json = write_space_json(&snapshot, 1).expect("R&D space");
        assert!(write_space_json(&snapshot, 99).is_none());

        #[cfg(feature = "arc-sidebar")]
        {
            let value: serde_json::Value = serde_json::from_str(&json).expect("valid JSON");
            assert_eq!(value["version"], 1);
            assert_eq!(value["space"]["name"], "R&D \"Lab\"");
            assert_eq!(value["space"]["pins"].as_array().unwrap().len(), 1);
            assert_eq!(value["space"]["pins"][0]["title"], "Custom\nName");
            assert_eq!(value["space"]["pins"][0]["url"], "https://a.example/?x=1");
            assert_eq!(value["space"]["folders"].as_array().unwrap().len(), 1);
            assert_eq!(value["space"]["folders"][0]["name"], "Specs");
            assert_eq!(
                value["space"]["folders"][0]["pins"][0]["title"],
                "Beta\\Path"
            );
            assert_eq!(
                value["space"]["folders"][0]["pins"][0]["url"],
                "https://b.example/"
            );
        }
    }

    #[test]
    fn space_file_name_sanitizes_unsafe_characters() {
        assert_eq!(space_file_name("Work", "html"), "Work.html");
        assert_eq!(space_file_name("R&D / Ops:1", "html"), "R&D - Ops-1.html");
        assert_eq!(space_file_name("...   ", "json"), "Space.json");
        assert_eq!(space_file_name("", "html"), "Space.html");
    }

    #[test]
    fn nested_folders_export_recursively_in_html_and_json() {
        let mut snapshot = Workspace::default().snapshot();
        snapshot.spaces = vec![space(1, "Work")];
        snapshot.items = vec![
            pin(1, 1, "https://a.example/", "A"),
            pin(2, 1, "https://b.example/", "B"),
        ];
        let mut child = folder(2, 1, "Sub", &[2]);
        child.parent_id = Some(1);
        snapshot.folders = vec![folder(1, 1, "Parent", &[1]), child];

        let html = write_space(&snapshot, 1).expect("Work");
        assert_eq!(
            body(&html),
            "<DL><p>
    <DT><H3>Work</H3>
    <DL><p>
        <DT><H3>Parent</H3>
        <DL><p>
            <DT><A HREF=\"https://a.example/\">A</A>
            <DT><H3>Sub</H3>
            <DL><p>
                <DT><A HREF=\"https://b.example/\">B</A>
            </DL><p>
        </DL><p>
    </DL><p>
</DL><p>
"
        );

        #[cfg(feature = "arc-sidebar")]
        {
            let json = write_space_json(&snapshot, 1).expect("Work json");
            let value: serde_json::Value = serde_json::from_str(&json).expect("valid JSON");
            assert_eq!(value["space"]["folders"][0]["name"], "Parent");
            assert_eq!(value["space"]["folders"][0]["folders"][0]["name"], "Sub");
            assert_eq!(
                value["space"]["folders"][0]["folders"][0]["pins"][0]["url"],
                "https://b.example/"
            );
        }
    }
}
