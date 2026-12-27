//! Lightweight RFC 2822 and ISO 8601 / RFC 3339 date formatting for feeds.

const MONTHS: [&str; 12] = [
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
];

/// Parses common RSS (RFC 2822) and Atom/JSON Feed (ISO 8601) dates into a
/// clean display string such as `23 Nov 2026`. Falls back to a trimmed slice
/// of the raw input if the format is unrecognized.
pub fn format_display_date(raw: &str) -> Option<String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    if let Some((y, m, d)) = parse_day(trimmed) {
        let month_name = MONTHS[(m - 1) as usize];
        return Some(format!("{d} {month_name} {y}"));
    }
    let clean: String = trimmed.chars().take(48).collect();
    Some(clean)
}

/// The calendar day of a feed date as `(year, month, day)`, which sorts oldest
/// first. None when the format is unrecognized.
pub(crate) fn parse_day(raw: &str) -> Option<(u16, u8, u8)> {
    let trimmed = raw.trim();
    parse_iso8601_date(trimmed).or_else(|| parse_rfc2822_date(trimmed))
}

/// Parses `YYYY-MM-DD...` (ISO 8601 / RFC 3339).
fn parse_iso8601_date(s: &str) -> Option<(u16, u8, u8)> {
    let bytes = s.as_bytes();
    if bytes.len() < 10 || bytes[4] != b'-' || bytes[7] != b'-' {
        return None;
    }
    let y = parse_digits(&bytes[0..4])?;
    let m = u8::try_from(parse_digits(&bytes[5..7])?).ok()?;
    let d = u8::try_from(parse_digits(&bytes[8..10])?).ok()?;
    if (1900..=2999).contains(&y) && (1..=12).contains(&m) && (1..=31).contains(&d) {
        Some((y, m, d))
    } else {
        None
    }
}

/// Parses `[Day,] DD Mon YYYY ...` (RFC 2822 / RFC 822).
fn parse_rfc2822_date(s: &str) -> Option<(u16, u8, u8)> {
    let after_comma = match s.find(',') {
        Some(idx) => s[idx + 1..].trim_start(),
        None => s,
    };
    let mut parts = after_comma.split_whitespace();
    let day_str = parts.next()?;
    let month_str = parts.next()?;
    let year_str = parts.next()?;

    let d: u8 = day_str.parse().ok()?;
    let m = parse_month_name(month_str)?;
    let mut y: u16 = year_str.parse().ok()?;
    if y < 100 {
        y += if y >= 70 { 1900 } else { 2000 };
    }
    if (1900..=2999).contains(&y) && (1..=31).contains(&d) {
        Some((y, m, d))
    } else {
        None
    }
}

fn parse_month_name(s: &str) -> Option<u8> {
    let prefix = s.as_bytes().get(..3)?;
    MONTHS
        .iter()
        .position(|name| prefix.eq_ignore_ascii_case(name.as_bytes()))
        .map(|idx| (idx + 1) as u8)
}

/// Parses a byte slice of ASCII digits. Refuses anything else, so a slice that
/// lands inside a multi-byte character never reaches `parse`.
fn parse_digits(bytes: &[u8]) -> Option<u16> {
    if !bytes.iter().all(u8::is_ascii_digit) {
        return None;
    }
    std::str::from_utf8(bytes).ok()?.parse().ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn formats_rfc2822_dates() {
        assert_eq!(
            format_display_date("Mon, 23 Nov 2026 00:00:00 GMT").as_deref(),
            Some("23 Nov 2026")
        );
        assert_eq!(
            format_display_date("5 Oct 2026 12:30:00 +0200").as_deref(),
            Some("5 Oct 2026")
        );
    }

    #[test]
    fn formats_iso8601_dates() {
        assert_eq!(
            format_display_date("2026-11-23T14:30:00Z").as_deref(),
            Some("23 Nov 2026")
        );
        assert_eq!(
            format_display_date("2025-02-19").as_deref(),
            Some("19 Feb 2025")
        );
    }

    #[test]
    fn malformed_multibyte_dates_fall_back_without_panicking() {
        // The byte at offset 8 is not ASCII and offset 9 lands inside `€`.
        assert_eq!(
            format_display_date("2026-11-a€").as_deref(),
            Some("2026-11-a€")
        );
        // A month name whose first three bytes split a character.
        assert_eq!(
            format_display_date("1 a€ 2026").as_deref(),
            Some("1 a€ 2026")
        );
        assert_eq!(
            format_display_date("5 €€ 2026").as_deref(),
            Some("5 €€ 2026")
        );
    }
}
