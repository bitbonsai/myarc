//! Site Search rules: stock shortcuts, history-ranked prefix matching,
//! URL template validation/expansion and explicit-URL detection for the
//! command bar. Pure, dependency-free logic shared with C++ over the bridge.

pub const MAX_NAME_BYTES: usize = 64;
pub const MAX_SHORTCUT_BYTES: usize = 32;
pub const MAX_URL_TEMPLATE_BYTES: usize = 2048;
pub const MAX_QUERY_BYTES: usize = 2048;
pub const MAX_ENTRIES: usize = 64;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SiteSearchEntry {
    pub name: String,
    pub shortcut: String,
    pub url_template: String,
    pub color_rgb: u32,
}

/// The nine stock Site Search shortcuts shipped by default.
/// Users can edit, remove, or add to this list in Settings > Search.
pub fn stock_entries() -> Vec<SiteSearchEntry> {
    vec![
        SiteSearchEntry {
            name: "YouTube".into(),
            shortcut: "yt".into(),
            url_template: "https://www.youtube.com/results?search_query=%s".into(),
            color_rgb: 0xFF0000,
        },
        SiteSearchEntry {
            name: "Amazon".into(),
            shortcut: "amazon".into(),
            url_template: "https://www.amazon.com/s?k=%s".into(),
            color_rgb: 0xFF9900,
        },
        SiteSearchEntry {
            name: "Wikipedia".into(),
            shortcut: "wiki".into(),
            url_template: "https://en.wikipedia.org/w/index.php?search=%s".into(),
            color_rgb: 0x54595D,
        },
        SiteSearchEntry {
            name: "GitHub".into(),
            shortcut: "gh".into(),
            url_template: "https://github.com/search?q=%s".into(),
            color_rgb: 0x6E40C9,
        },
        SiteSearchEntry {
            name: "Spotify".into(),
            shortcut: "spotify".into(),
            url_template: "https://open.spotify.com/search/%s".into(),
            color_rgb: 0x1DB954,
        },
        SiteSearchEntry {
            name: "X".into(),
            shortcut: "x".into(),
            url_template: "https://x.com/search?q=%s".into(),
            color_rgb: 0x71767B,
        },
        SiteSearchEntry {
            name: "Reddit".into(),
            shortcut: "reddit".into(),
            url_template: "https://www.reddit.com/search/?q=%s".into(),
            color_rgb: 0xFF4500,
        },
        SiteSearchEntry {
            name: "Apple Music".into(),
            shortcut: "music".into(),
            url_template: "https://music.apple.com/search?term=%s".into(),
            color_rgb: 0xFA243C,
        },
        SiteSearchEntry {
            name: "Maps".into(),
            shortcut: "maps".into(),
            url_template: "https://www.google.com/maps/search/%s".into(),
            color_rgb: 0x34A853,
        },
    ]
}

/// Validates a Site Search entry before saving. Returns `Ok(())` or an
/// actionable error message for Settings.
pub fn validate_entry(name: &str, shortcut: &str, url_template: &str) -> Result<(), &'static str> {
    let name = name.trim();
    if name.is_empty() {
        return Err("Enter a site name.");
    }
    if name.len() > MAX_NAME_BYTES {
        return Err("Site name is too long.");
    }
    if name.chars().any(char::is_control) {
        return Err("Site name contains invalid characters.");
    }

    let shortcut = shortcut.trim();
    if shortcut.is_empty() {
        return Err("Enter a shortcut.");
    }
    if shortcut.len() > MAX_SHORTCUT_BYTES {
        return Err("Shortcut is too long.");
    }
    if shortcut
        .chars()
        .any(|c| c.is_whitespace() || c.is_control())
    {
        return Err("Shortcut cannot contain spaces.");
    }

    let url = url_template.trim();
    if url.is_empty() || url.len() > MAX_URL_TEMPLATE_BYTES {
        return Err("Enter a search URL.");
    }
    if url.chars().any(|c| c.is_whitespace() || c.is_control()) {
        return Err("Search URL cannot contain spaces.");
    }
    let lower = url.to_ascii_lowercase();
    if !(lower.starts_with("https://") || lower.starts_with("http://")) {
        return Err("Search URL must start with https:// or http://.");
    }
    if host_from_url(url).is_empty() {
        return Err("Search URL needs a host.");
    }
    if !url.contains("%s") {
        return Err("Include %s where the search query goes.");
    }
    Ok(())
}

/// Extracts the normalized host (lowercased, leading `www.` stripped, port
/// stripped) from an http(s) URL or bare host string.
pub fn normalize_host(raw: &str) -> String {
    let host = host_from_url(raw);
    let lower = host.to_ascii_lowercase();
    lower.strip_prefix("www.").unwrap_or(&lower).to_string()
}

fn host_from_url(raw: &str) -> &str {
    let trimmed = raw.trim();
    let after_scheme = trimmed
        .find("://")
        .map(|i| &trimmed[i + 3..])
        .unwrap_or(trimmed);
    let authority = after_scheme.split(['/', '?', '#']).next().unwrap_or("");
    // Strip optional userinfo and port (skip bracketed IPv6 ports cleanly).
    let host_port = authority
        .rsplit_once('@')
        .map(|(_, h)| h)
        .unwrap_or(authority);
    if host_port.starts_with('[') {
        host_port
            .find(']')
            .map(|end| &host_port[..=end])
            .unwrap_or("")
    } else {
        host_port.split(':').next().unwrap_or("")
    }
}

fn hosts_match(entry_host: &str, history_host: &str) -> bool {
    if entry_host.is_empty() || history_host.is_empty() {
        return false;
    }
    if entry_host == history_host {
        return true;
    }
    // Match subdomains against base domain (e.g. m.youtube.com <-> youtube.com,
    // en.wikipedia.org <-> wikipedia.org).
    fn strip_sub(h: &str) -> &str {
        let mut parts = h.rsplit('.');
        match (parts.next(), parts.next()) {
            (Some(tld), Some(dom)) => {
                let len = dom.len() + 1 + tld.len();
                &h[h.len().saturating_sub(len)..]
            }
            _ => h,
        }
    }
    let a = strip_sub(entry_host);
    let b = strip_sub(history_host);
    !a.is_empty() && a == b
}

/// Matches a typed command-bar prefix (before pressing Tab) to a Site Search
/// entry. `history_hosts` are hosts from the user's current autocomplete
/// history/URL matches in rank order (most relevant first).
///
/// Ranking order:
/// 1. Exact shortcut match (history-visited breaks ties).
/// 2. Prefix match on shortcut, site name, or host:
///    - Entries whose host appears in `history_hosts` rank first (by earliest
///      history position), so typing "you" + Tab selects YouTube when visited,
///      and typing "a" + Tab picks whichever of Amazon / Apple Music is in
///      history.
///    - Otherwise shortcut prefix beats name/host prefix, then list order.
pub fn match_site(
    query: &str,
    entries: &[SiteSearchEntry],
    history_hosts: &[&str],
) -> Option<usize> {
    let q = query.trim();
    if q.is_empty()
        || q.len() > MAX_NAME_BYTES
        || q.chars().any(|c| c.is_whitespace() || c.is_control())
    {
        return None;
    }
    let q_lower = q.to_lowercase();
    let norm_history: Vec<String> = history_hosts
        .iter()
        .map(|h| normalize_host(h))
        .filter(|h| !h.is_empty())
        .collect();

    // Tuple: (tier, history_rank, sub_tier, index) — smaller is better.
    // tier 0 = exact shortcut match
    // tier 1 = prefix match with history hit
    // tier 2 = prefix match without history hit
    let mut best: Option<(u8, usize, u8, usize)> = None;

    for (index, entry) in entries.iter().enumerate() {
        let shortcut = entry.shortcut.trim().to_lowercase();
        let name = entry.name.trim().to_lowercase();
        let host = normalize_host(&entry.url_template);

        let exact_shortcut = !shortcut.is_empty() && shortcut == q_lower;
        let shortcut_prefix = !shortcut.is_empty() && shortcut.starts_with(&q_lower);
        let name_prefix = !name.is_empty() && name.starts_with(&q_lower);
        let host_prefix = !host.is_empty() && host.starts_with(&q_lower);
        // Keep "twitter" working for X.
        let alias_prefix = host == "x.com" && "twitter".starts_with(&q_lower);

        if !(exact_shortcut || shortcut_prefix || name_prefix || host_prefix || alias_prefix) {
            continue;
        }

        let history_rank = norm_history
            .iter()
            .position(|h| hosts_match(&host, h))
            .unwrap_or(usize::MAX);

        let (tier, sub_tier) = if exact_shortcut {
            (0, 0)
        } else if history_rank != usize::MAX {
            (1, if shortcut_prefix { 0 } else { 1 })
        } else {
            (2, if shortcut_prefix { 0 } else { 1 })
        };

        let key = (tier, history_rank, sub_tier, index);
        if best.is_none_or(|b| key < b) {
            best = Some(key);
        }
    }

    best.map(|(_, _, _, idx)| idx)
}

/// Substitutes `%s` in `url_template` with the percent-encoded `query`.
pub fn build_search_url(url_template: &str, query: &str) -> Option<String> {
    let url = url_template.trim();
    let q = query.trim();
    if url.is_empty()
        || url.len() > MAX_URL_TEMPLATE_BYTES
        || q.is_empty()
        || q.len() > MAX_QUERY_BYTES
    {
        return None;
    }
    let pos = url.find("%s")?;
    let encoded = percent_encode(q);
    let mut out = String::with_capacity(url.len() + encoded.len());
    out.push_str(&url[..pos]);
    out.push_str(&encoded);
    out.push_str(&url[pos + 2..]);
    Some(out)
}

fn percent_encode(input: &str) -> String {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    let mut out = String::with_capacity(input.len() * 2);
    for &b in input.as_bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push('%');
            out.push(HEX[(b >> 4) as usize] as char);
            out.push(HEX[(b & 0x0F) as usize] as char);
        }
    }
    out
}

/// True when `input` is an explicit navigable URL with an `http://`,
/// `https://`, or `chrome://` scheme and a non-empty host, with no whitespace
/// or control characters. Used so pressing Enter on a typed URL like
/// `https://natyawolff.com` never falls through to a search engine.
pub fn is_explicit_url(input: &str) -> bool {
    let trimmed = input.trim();
    if trimmed.is_empty() || trimmed.len() > 4096 {
        return false;
    }
    if trimmed.chars().any(|c| c.is_whitespace() || c.is_control()) {
        return false;
    }
    let lower = trimmed.to_ascii_lowercase();
    let rest = if let Some(r) = lower.strip_prefix("https://") {
        r
    } else if let Some(r) = lower.strip_prefix("http://") {
        r
    } else if let Some(r) = lower.strip_prefix("chrome://") {
        r
    } else {
        return false;
    };
    let host = rest.split(['/', '?', '#']).next().unwrap_or("");
    !host.is_empty()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stock_entries_are_all_valid() {
        let entries = stock_entries();
        assert_eq!(entries.len(), 9);
        for e in &entries {
            assert_eq!(
                validate_entry(&e.name, &e.shortcut, &e.url_template),
                Ok(()),
                "invalid stock entry: {}",
                e.name
            );
        }
    }

    #[test]
    fn match_exact_shortcut_and_prefix() {
        let entries = stock_entries();
        assert_eq!(match_site("yt", &entries, &[]), Some(0));
        assert_eq!(match_site("you", &entries, &[]), Some(0));
        assert_eq!(match_site("YOU", &entries, &[]), Some(0));
        assert_eq!(match_site("gh", &entries, &[]), Some(3));
        assert_eq!(match_site("git", &entries, &[]), Some(3));
        assert_eq!(match_site("red", &entries, &[]), Some(6));
        assert_eq!(match_site("app", &entries, &[]), Some(7));
        assert_eq!(match_site("map", &entries, &[]), Some(8));
        assert_eq!(match_site("twit", &entries, &[]), Some(5));
        assert_eq!(match_site("hello world", &entries, &[]), None);
        assert_eq!(match_site("", &entries, &[]), None);
    }

    #[test]
    fn history_ranks_ambiguous_prefix() {
        let entries = stock_entries();
        // "a" matches Amazon (index 1) and Apple Music (index 7).
        // Without history, Amazon wins (shortcut prefix + earlier).
        assert_eq!(match_site("a", &entries, &[]), Some(1));
        // When Apple Music is in history, Apple Music wins.
        assert_eq!(
            match_site("a", &entries, &["https://music.apple.com/us/browse"]),
            Some(7)
        );
        // Typing "you" with youtube.com in history still picks YouTube.
        assert_eq!(match_site("you", &entries, &["www.youtube.com"]), Some(0));
    }

    #[test]
    fn build_search_url_encodes_query() {
        let url = build_search_url(
            "https://www.youtube.com/results?search_query=%s",
            "lofi hip hop & beats",
        );
        assert_eq!(
            url.as_deref(),
            Some("https://www.youtube.com/results?search_query=lofi%20hip%20hop%20%26%20beats")
        );
        assert_eq!(build_search_url("https://example.com/?q=%s", "   "), None);
    }

    #[test]
    fn validation_rejects_bad_entries() {
        assert!(validate_entry("", "yt", "https://youtube.com/?q=%s").is_err());
        assert!(validate_entry("YT", "y t", "https://youtube.com/?q=%s").is_err());
        assert!(validate_entry("YT", "yt", "javascript:%s").is_err());
        assert!(validate_entry("YT", "yt", "https://youtube.com/search").is_err());
        assert!(validate_entry("YT", "yt", "https://youtube.com/?q=%s").is_ok());
    }

    #[test]
    fn explicit_url_detection() {
        assert!(is_explicit_url("https://natyawolff.com"));
        assert!(is_explicit_url("  https://natyawolff.com/work?a=1 "));
        assert!(is_explicit_url("http://localhost:8000"));
        assert!(is_explicit_url("chrome://settings"));
        assert!(!is_explicit_url("https://"));
        assert!(!is_explicit_url("https://natyawolff.com foo"));
        assert!(!is_explicit_url("natyawolff.com"));
        assert!(!is_explicit_url("javascript:alert(1)"));
    }
}
