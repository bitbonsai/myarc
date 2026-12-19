//! Deterministic, local-only Tidy Tabs: groups Today tabs in a Space into
//! named folders by topic or site when at least two tabs share a group.

use std::collections::BTreeMap;

use crate::{FolderId, ItemId, ItemPage, Placement, SpaceId, Workspace, WorkspaceError};

/// Outcome of a `Workspace::tidy_today_tabs` run.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct TidyResult {
    pub folders_created: usize,
    pub folders_reused: usize,
    pub tabs_grouped: usize,
}

fn extract_host(url: &str) -> Option<String> {
    let rest = url
        .strip_prefix("https://")
        .or_else(|| url.strip_prefix("http://"))?;
    let authority = rest.split(['/', '?', '#']).next()?;
    let host_port = authority.rsplit('@').next()?;
    let host = if let Some(stripped) = host_port.strip_prefix('[') {
        stripped.split(']').next()?
    } else {
        host_port.split(':').next()?
    };
    let lower = host.trim().to_ascii_lowercase();
    if lower.is_empty() { None } else { Some(lower) }
}

fn strip_www(host: &str) -> &str {
    host.strip_prefix("www.")
        .or_else(|| host.strip_prefix("m."))
        .unwrap_or(host)
}

fn domain_matches(host: &str, suffix: &str) -> bool {
    host == suffix || host.ends_with(&format!(".{suffix}"))
}

fn capitalize_label(label: &str) -> String {
    let mut chars = label.chars();
    match chars.next() {
        Some(first) => format!("{}{}", first.to_ascii_uppercase(), chars.as_str()),
        None => String::new(),
    }
}

/// Maps an HTTP(S) URL to a deterministic human-readable folder name.
pub fn classify_url_group(url: &str) -> Option<String> {
    let raw_host = extract_host(url)?;
    let host = strip_www(&raw_host);

    if host == "localhost" || host == "127.0.0.1" || host == "::1" {
        return Some(String::from("Local Dev"));
    }

    const CODE: &[&str] = &[
        "github.com",
        "gitlab.com",
        "bitbucket.org",
        "stackoverflow.com",
        "npmjs.com",
        "crates.io",
        "pypi.org",
        "codepen.io",
        "codesandbox.io",
        "linear.app",
        "vercel.com",
        "netlify.com",
        "cloudflare.com",
    ];
    if CODE.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Code"));
    }

    const DOCS: &[&str] = &[
        "developer.mozilla.org",
        "devdocs.io",
        "learn.microsoft.com",
        "developer.apple.com",
        "rust-lang.org",
        "wikipedia.org",
        "notion.so",
        "readthedocs.io",
        "docs.rs",
    ];
    if host.starts_with("docs.") || DOCS.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Docs"));
    }

    const MEDIA: &[&str] = &[
        "youtube.com",
        "youtu.be",
        "vimeo.com",
        "twitch.tv",
        "spotify.com",
        "music.apple.com",
        "soundcloud.com",
    ];
    if MEDIA.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Media"));
    }

    const READING: &[&str] = &[
        "reddit.com",
        "news.ycombinator.com",
        "x.com",
        "twitter.com",
        "bsky.app",
        "linkedin.com",
        "substack.com",
        "medium.com",
        "lobste.rs",
        "techcrunch.com",
        "theverge.com",
        "arstechnica.com",
    ];
    if READING.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Reading"));
    }

    const MAIL_CHAT: &[&str] = &[
        "mail.google.com",
        "calendar.google.com",
        "app.hey.com",
        "outlook.live.com",
        "outlook.office.com",
        "fastmail.com",
        "proton.me",
        "slack.com",
        "discord.com",
    ];
    if MAIL_CHAT.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Mail & Chat"));
    }

    const DESIGN: &[&str] = &[
        "figma.com",
        "dribbble.com",
        "behance.net",
        "canva.com",
        "framer.com",
        "miro.com",
    ];
    if DESIGN.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Design"));
    }

    const SHOPPING: &[&str] = &[
        "amazon.com",
        "amazon.nl",
        "amazon.de",
        "amazon.co.uk",
        "ebay.com",
        "etsy.com",
        "aliexpress.com",
        "bol.com",
        "ikea.com",
    ];
    if SHOPPING.iter().any(|d| domain_matches(host, d)) {
        return Some(String::from("Shopping"));
    }

    // Fallback: registrable domain label (e.g. `blog.stripe.com` -> `Stripe`).
    let parts: Vec<&str> = host.split('.').filter(|p| !p.is_empty()).collect();
    let base = match parts.as_slice() {
        [] => return None,
        [single] => *single,
        [.., prev, _tld] => *prev,
    };
    let clean: String = base
        .chars()
        .filter(|c| c.is_ascii_alphanumeric() || *c == '-')
        .collect();
    if clean.is_empty() {
        None
    } else {
        Some(capitalize_label(&clean))
    }
}

impl Workspace {
    /// Groups Today tabs in `space_id` that share a topic or site (2+ tabs per
    /// group) into top-level folders, reusing matching folder names when they
    /// already exist. Tabs in a split or without an HTTP(S) URL are skipped.
    pub fn tidy_today_tabs(
        &mut self,
        space_id: SpaceId,
        pages: &[ItemPage<'_>],
    ) -> Result<TidyResult, WorkspaceError> {
        self.space(space_id)?;

        let mut live_urls: BTreeMap<ItemId, &str> = BTreeMap::new();
        for page in pages {
            if let Some(url) = page.page_url {
                live_urls.insert(page.item_id, url);
            }
        }

        // Collect Today items in `space_id` that aren't part of a split.
        let mut groups: BTreeMap<String, Vec<(ItemId, String)>> = BTreeMap::new();
        for item in self.items() {
            if item.placement != (Placement::Temporary { space_id }) {
                continue;
            }
            if self.split_of(item.id).is_some() {
                continue;
            }
            let url = live_urls
                .get(&item.id)
                .copied()
                .or(item.canonical_url.as_deref());
            let Some(url) = url else { continue };
            let Some(group) = classify_url_group(url) else {
                continue;
            };
            groups
                .entry(group)
                .or_default()
                .push((item.id, url.to_string()));
        }

        let mut result = TidyResult::default();
        for (group_name, members) in groups {
            if members.len() < 2 {
                continue;
            }
            let existing: Option<FolderId> = self
                .folders()
                .iter()
                .find(|f| {
                    f.space_id == space_id
                        && f.parent_id.is_none()
                        && f.name.eq_ignore_ascii_case(&group_name)
                })
                .map(|f| f.id);

            let folder_id = match existing {
                Some(id) => {
                    result.folders_reused += 1;
                    id
                }
                None => {
                    result.folders_created += 1;
                    self.create_folder(space_id, &group_name)?
                }
            };

            let item_pages: Vec<ItemPage<'_>> = members
                .iter()
                .map(|(id, url)| ItemPage {
                    item_id: *id,
                    page_url: Some(url.as_str()),
                })
                .collect();
            self.move_items_to_folder(folder_id, &item_pages)?;
            result.tabs_grouped += members.len();
        }

        Ok(result)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::TEST_SPACE_ID;

    #[test]
    fn groups_two_or_more_today_tabs_by_topic_and_leaves_singletons() {
        let mut ws = Workspace::default();
        let space = TEST_SPACE_ID;
        let gh1 = ws.add_temporary_item(space).unwrap();
        let gh2 = ws.add_temporary_item(space).unwrap();
        let yt1 = ws.add_temporary_item(space).unwrap();
        let yt2 = ws.add_temporary_item(space).unwrap();
        let solo = ws.add_temporary_item(space).unwrap();

        let pages = [
            ItemPage {
                item_id: gh1,
                page_url: Some("https://github.com/bitbonsai/myarc"),
            },
            ItemPage {
                item_id: gh2,
                page_url: Some("https://crates.io/crates/serde"),
            },
            ItemPage {
                item_id: yt1,
                page_url: Some("https://www.youtube.com/watch?v=1"),
            },
            ItemPage {
                item_id: yt2,
                page_url: Some("https://youtu.be/2"),
            },
            ItemPage {
                item_id: solo,
                page_url: Some("https://example.org/alone"),
            },
        ];

        let res = ws.tidy_today_tabs(space, &pages).unwrap();
        assert_eq!(res.folders_created, 2);
        assert_eq!(res.tabs_grouped, 4);

        // Solo tab remains a Today (temporary) tab.
        assert_eq!(
            ws.item(solo).unwrap().placement,
            Placement::Temporary { space_id: space }
        );
        assert!(ws.folder_of(solo).is_none());

        // Grouped tabs are now inside their topic folders.
        let code_folder = ws.folder_of(gh1).unwrap();
        assert_eq!(ws.folder_of(gh2), Some(code_folder));
        assert_eq!(
            ws.folders()
                .iter()
                .find(|f| f.id == code_folder)
                .unwrap()
                .name,
            "Code"
        );
    }

    #[test]
    fn reuses_existing_folder_with_matching_name() {
        let mut ws = Workspace::default();
        let space = TEST_SPACE_ID;
        let existing = ws.create_folder(space, "code").unwrap();
        let a = ws.add_temporary_item(space).unwrap();
        let b = ws.add_temporary_item(space).unwrap();
        let pages = [
            ItemPage {
                item_id: a,
                page_url: Some("https://github.com/a"),
            },
            ItemPage {
                item_id: b,
                page_url: Some("https://gitlab.com/b"),
            },
        ];

        let res = ws.tidy_today_tabs(space, &pages).unwrap();
        assert_eq!(res.folders_created, 0);
        assert_eq!(res.folders_reused, 1);
        assert_eq!(res.tabs_grouped, 2);
        assert_eq!(ws.folder_of(a), Some(existing));
        assert_eq!(ws.folder_of(b), Some(existing));
    }
}
