//! Pure-Rust page-title unread badge parser for Favorite tiles and sidebar rows.
//!
//! Page titles are untrusted input from arbitrary web pages: parsing is bounded
//! to a fixed prefix and suffix window, UTF-8 safe, allocation-free, and never
//! panics.

/// Maximum UTF-8 bytes inspected from the start or end of a page title.
const MAX_INSPECTED_BYTES: usize = 512;

/// Maximum length of the text inside `(...)` or `[...]` for a count token.
const MAX_COUNT_TOKEN_BYTES: usize = 12;

/// Upper clamp for parsed unread counts.
const MAX_BADGE_COUNT: u32 = 999;

/// Common separators between a page section title and a site/account suffix.
const SITE_SEPARATORS: &[&str] = &[" - ", " – ", " — ", " | ", " · ", " : "];

/// Leading unread dot markers used by web apps when no numeric count is shown.
const DOT_PREFIXES: &[&str] = &["• ", "● ", "▪ ", "* ", "🔴 ", "🔵 ", "(*) ", "(•) "];

/// Unread indicator extracted from a page title.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TitleBadge {
    None,
    Dot,
    Count(u32),
}

/// Extract an unread badge (count or dot) from an untrusted page `title`.
pub fn parse_title_badge(title: &str) -> TitleBadge {
    if title.len() <= MAX_INSPECTED_BYTES {
        let trimmed = title.trim();
        if trimmed.is_empty() {
            return TitleBadge::None;
        }
        if let Some(count) =
            parse_leading_count(trimmed).or_else(|| parse_trailing_count(trimmed, true))
        {
            return TitleBadge::Count(count);
        }
        if parse_leading_dot(trimmed) {
            return TitleBadge::Dot;
        }
        return TitleBadge::None;
    }

    let head = title[..floor_char_boundary(title, MAX_INSPECTED_BYTES)].trim();
    if let Some(count) = parse_leading_count(head) {
        return TitleBadge::Count(count);
    }
    if let Some(count) = parse_trailing_count(head, false) {
        return TitleBadge::Count(count);
    }
    let tail_start = ceil_char_boundary(title, title.len() - MAX_INSPECTED_BYTES);
    let tail = title[tail_start..].trim();
    if let Some(count) = parse_trailing_count(tail, true) {
        return TitleBadge::Count(count);
    }
    if parse_leading_dot(head) {
        return TitleBadge::Dot;
    }
    TitleBadge::None
}

/// Format an unread count for display on a badge pill.
///
/// Returns `count.to_string()` for `1..=99`, `"99+"` for `>= 100`, and an empty
/// string for `0`.
pub fn format_badge_count(count: u32) -> String {
    match count {
        0 => String::new(),
        1..=99 => count.to_string(),
        _ => String::from("99+"),
    }
}

fn floor_char_boundary(s: &str, max_bytes: usize) -> usize {
    if max_bytes >= s.len() {
        return s.len();
    }
    let mut idx = max_bytes;
    while idx > 0 && !s.is_char_boundary(idx) {
        idx -= 1;
    }
    idx
}

fn ceil_char_boundary(s: &str, min_bytes: usize) -> usize {
    if min_bytes >= s.len() {
        return s.len();
    }
    let mut idx = min_bytes;
    while idx < s.len() && !s.is_char_boundary(idx) {
        idx += 1;
    }
    idx
}

fn parse_leading_count(s: &str) -> Option<u32> {
    let (close, rest) = if let Some(rest) = s.strip_prefix('(') {
        (')', rest)
    } else if let Some(rest) = s.strip_prefix('[') {
        (']', rest)
    } else {
        return None;
    };

    let close_pos = rest.find(close)?;
    let inner = &rest[..close_pos];
    let after = &rest[close_pos + close.len_utf8()..];
    if !after.starts_with(char::is_whitespace) || after.trim().is_empty() {
        return None;
    }
    parse_count_token(inner)
}

fn find_next_separator(s: &str) -> Option<(usize, usize)> {
    let mut best: Option<(usize, usize)> = None;
    for sep in SITE_SEPARATORS {
        if let Some(pos) = s.find(sep) {
            if best.is_none_or(|(best_pos, _)| pos < best_pos) {
                best = Some((pos, sep.len()));
            }
        }
    }
    best
}

fn parse_trailing_count(s: &str, include_final: bool) -> Option<u32> {
    let mut rest = s;
    loop {
        match find_next_separator(rest) {
            Some((pos, sep_len)) => {
                if let Some(count) = parse_segment_trailing_count(rest[..pos].trim()) {
                    return Some(count);
                }
                rest = &rest[pos + sep_len..];
            }
            None => {
                if include_final {
                    return parse_segment_trailing_count(rest.trim());
                }
                return None;
            }
        }
    }
}

fn parse_segment_trailing_count(segment: &str) -> Option<u32> {
    let (open, without_close) = if let Some(prefix) = segment.strip_suffix(')') {
        ('(', prefix)
    } else if let Some(prefix) = segment.strip_suffix(']') {
        ('[', prefix)
    } else {
        return None;
    };

    let open_pos = without_close.rfind(open)?;
    let before = &without_close[..open_pos];
    if !before.ends_with(char::is_whitespace) || before.trim().is_empty() {
        return None;
    }
    let inner = &without_close[open_pos + open.len_utf8()..];
    parse_count_token(inner)
}

fn parse_count_token(token: &str) -> Option<u32> {
    if token.is_empty() || token.len() > MAX_COUNT_TOKEN_BYTES {
        return None;
    }
    let (digits_part, has_plus) = match token.strip_suffix('+') {
        Some(prefix) => (prefix, true),
        None => (token, false),
    };
    if digits_part.is_empty() {
        return None;
    }

    let has_comma = digits_part.contains(',');
    let mut value: u64 = 0;
    if has_comma {
        let mut groups = digits_part.split(',');
        let first = groups.next()?;
        if first.is_empty() || first.len() > 3 || !first.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        for b in first.bytes() {
            value = value.saturating_mul(10).saturating_add(u64::from(b - b'0'));
        }
        for group in groups {
            if group.len() != 3 || !group.bytes().all(|b| b.is_ascii_digit()) {
                return None;
            }
            for b in group.bytes() {
                value = value.saturating_mul(10).saturating_add(u64::from(b - b'0'));
            }
        }
    } else {
        if !digits_part.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        for b in digits_part.bytes() {
            value = value.saturating_mul(10).saturating_add(u64::from(b - b'0'));
        }
    }

    if value == 0 {
        return None;
    }
    if !has_plus && !has_comma && (1900..=2099).contains(&value) {
        return None;
    }
    Some(value.min(u64::from(MAX_BADGE_COUNT)) as u32)
}

fn parse_leading_dot(s: &str) -> bool {
    DOT_PREFIXES.iter().any(|prefix| {
        s.strip_prefix(prefix)
            .is_some_and(|rest| !rest.trim().is_empty())
    })
}

#[cfg(test)]
mod tests {
    use super::{TitleBadge, format_badge_count, parse_title_badge};

    #[test]
    fn parses_gmail_titles() {
        assert_eq!(
            parse_title_badge("Inbox (3) - user@example.com - Gmail"),
            TitleBadge::Count(3)
        );
        assert_eq!(
            parse_title_badge("Inbox (1,234) - user@example.com - Gmail"),
            TitleBadge::Count(999)
        );
        assert_eq!(parse_title_badge("(99+) Gmail"), TitleBadge::Count(99));
        assert_eq!(
            parse_title_badge("Inbox - user@example.com - Gmail"),
            TitleBadge::None
        );
    }

    #[test]
    fn parses_slack_titles() {
        assert_eq!(parse_title_badge("• Slack"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("* Slack | #general"), TitleBadge::Dot);
        assert_eq!(
            parse_title_badge("Slack | general (5)"),
            TitleBadge::Count(5)
        );
        assert_eq!(
            parse_title_badge("(3) Slack | general"),
            TitleBadge::Count(3)
        );
        assert_eq!(parse_title_badge("Slack | general"), TitleBadge::None);
    }

    #[test]
    fn parses_github_titles() {
        assert_eq!(parse_title_badge("(2) Notifications"), TitleBadge::Count(2));
        assert_eq!(parse_title_badge("Notifications [4]"), TitleBadge::Count(4));
        assert_eq!(
            parse_title_badge("[12] Notifications"),
            TitleBadge::Count(12)
        );
        assert_eq!(parse_title_badge("• GitHub"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("Notifications"), TitleBadge::None);
    }

    #[test]
    fn parses_discord_and_whatsapp_titles() {
        assert_eq!(
            parse_title_badge("(4) Discord | #general | Server"),
            TitleBadge::Count(4)
        );
        assert_eq!(
            parse_title_badge("• Discord | #general | Server"),
            TitleBadge::Dot
        );
        assert_eq!(parse_title_badge("(7) WhatsApp"), TitleBadge::Count(7));
        assert_eq!(parse_title_badge("WhatsApp"), TitleBadge::None);
    }

    #[test]
    fn parses_linear_outlook_fastmail_and_element_titles() {
        assert_eq!(
            parse_title_badge("(12) Inbox – Linear"),
            TitleBadge::Count(12)
        );
        assert_eq!(
            parse_title_badge("Inbox (6) — Linear"),
            TitleBadge::Count(6)
        );
        assert_eq!(
            parse_title_badge("Inbox (8) - User - Outlook"),
            TitleBadge::Count(8)
        );
        assert_eq!(
            parse_title_badge("Inbox (5) · Fastmail"),
            TitleBadge::Count(5)
        );
        assert_eq!(
            parse_title_badge("(1,234) Mail : Fastmail"),
            TitleBadge::Count(999)
        );
        assert_eq!(parse_title_badge("* Element"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("(*) Element"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("(•) Element"), TitleBadge::Dot);
        assert_eq!(
            parse_title_badge("[3] Element | #room"),
            TitleBadge::Count(3)
        );
    }

    #[test]
    fn parses_all_dot_indicators_and_prefers_counts() {
        assert_eq!(parse_title_badge("• Unread"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("● Unread"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("▪ Unread"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("* Unread"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("🔴 Live Chat"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("🔵 Messages"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("(*) Chat"), TitleBadge::Dot);
        assert_eq!(parse_title_badge("(•) Chat"), TitleBadge::Dot);
        assert_eq!(
            parse_title_badge("• Slack | general (3)"),
            TitleBadge::Count(3)
        );
    }

    #[test]
    fn clamps_large_counts_and_allows_year_with_plus_or_comma() {
        assert_eq!(parse_title_badge("(999) Mail"), TitleBadge::Count(999));
        assert_eq!(parse_title_badge("(1000) Mail"), TitleBadge::Count(999));
        assert_eq!(parse_title_badge("(2026+) Mail"), TitleBadge::Count(999));
        assert_eq!(parse_title_badge("(2,026) Mail"), TitleBadge::Count(999));
        assert_eq!(parse_title_badge("(1899) Mail"), TitleBadge::Count(999));
        assert_eq!(parse_title_badge("(2100) Mail"), TitleBadge::Count(999));
    }

    #[test]
    fn ignores_false_positives() {
        assert_eq!(parse_title_badge("(2026) Annual Report"), TitleBadge::None);
        assert_eq!(parse_title_badge("Roadmap (2026)"), TitleBadge::None);
        assert_eq!(parse_title_badge("Archive (1900) - Docs"), TitleBadge::None);
        assert_eq!(parse_title_badge("Future (2099) - Docs"), TitleBadge::None);
        assert_eq!(parse_title_badge("(0) Inbox"), TitleBadge::None);
        assert_eq!(parse_title_badge("Inbox (0) - Mail"), TitleBadge::None);
        assert_eq!(parse_title_badge("(0+) Inbox"), TitleBadge::None);
        assert_eq!(parse_title_badge("Slide (1/3) - Deck"), TitleBadge::None);
        assert_eq!(parse_title_badge("Release (v2) - GitHub"), TitleBadge::None);
        assert_eq!(parse_title_badge("Top (10) tips"), TitleBadge::None);
        assert_eq!(parse_title_badge("Top (10) tips - Blog"), TitleBadge::None);
        assert_eq!(parse_title_badge("Coords (1,2)"), TitleBadge::None);
        assert_eq!(parse_title_badge("func(3) - Docs"), TitleBadge::None);
        assert_eq!(parse_title_badge("(3)"), TitleBadge::None);
        assert_eq!(parse_title_badge("• "), TitleBadge::None);
        assert_eq!(parse_title_badge("*bold*"), TitleBadge::None);
    }

    #[test]
    fn handles_empty_whitespace_multibyte_and_huge_titles() {
        assert_eq!(parse_title_badge(""), TitleBadge::None);
        assert_eq!(parse_title_badge("   \t\n  "), TitleBadge::None);
        assert_eq!(parse_title_badge("  (3) Inbox  "), TitleBadge::Count(3));
        assert_eq!(parse_title_badge("  • 日本語タイトル  "), TitleBadge::Dot);
        assert_eq!(
            parse_title_badge("受信トレイ (4) - メール"),
            TitleBadge::Count(4)
        );

        let huge_prefix_count = format!("(7) {}", "é".repeat(5000));
        assert_eq!(parse_title_badge(&huge_prefix_count), TitleBadge::Count(7));

        let huge_middle_sep = format!("Inbox (9) - {}", "😀".repeat(5000));
        assert_eq!(parse_title_badge(&huge_middle_sep), TitleBadge::Count(9));

        let huge_suffix_count = format!("{} (11)", "中".repeat(5000));
        assert_eq!(parse_title_badge(&huge_suffix_count), TitleBadge::Count(11));

        // A false positive sitting right on the head truncation boundary must not trigger.
        let boundary_fp = format!("{} (10) tips {}", "a".repeat(506), "b".repeat(5000));
        assert_eq!(parse_title_badge(&boundary_fp), TitleBadge::None);

        let huge_spaces = " ".repeat(100_000);
        assert_eq!(parse_title_badge(&huge_spaces), TitleBadge::None);
    }

    #[test]
    fn formats_badge_counts() {
        assert_eq!(format_badge_count(0), "");
        assert_eq!(format_badge_count(1), "1");
        assert_eq!(format_badge_count(42), "42");
        assert_eq!(format_badge_count(99), "99");
        assert_eq!(format_badge_count(100), "99+");
        assert_eq!(format_badge_count(999), "99+");
        assert_eq!(format_badge_count(u32::MAX), "99+");
    }
}
