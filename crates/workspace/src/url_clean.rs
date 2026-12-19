//! Strips known marketing and click-tracking query parameters when copying a URL
//! ("Super Copy" / `Cmd+Shift+C`). Pure, dependency-free, and conservative:
//! non-HTTP(S) URLs, fragments, and unrecognized parameters stay intact.

/// Maximum URL length we will parse; longer inputs are returned unchanged.
const MAX_CLEAN_URL_BYTES: usize = 32 * 1024;

/// Tracking query parameter names (compared ASCII case-insensitively).
const EXACT_TRACKING_PARAMS: &[&str] = &[
    "fbclid",
    "gclid",
    "gbraid",
    "wbraid",
    "dclid",
    "msclkid",
    "twclid",
    "ttclid",
    "li_fat_id",
    "yclid",
    "mc_cid",
    "mc_eid",
    "igshid",
    "igsh",
    "si",
    "ref_src",
    "ref_url",
    "spm",
    "_hsenc",
    "_hsmi",
    "mkt_tok",
    "vero_id",
    "oly_enc_id",
    "oly_anon_id",
    "s_cid",
    "ncid",
    "wickedid",
    "rb_clickid",
    "sclid",
    "_openstat",
    "hsctatracking",
];

fn is_tracking_param(pair: &str) -> bool {
    let key = pair.split('=').next().unwrap_or("");
    if key.is_empty() {
        return false;
    }
    let lower = key.to_ascii_lowercase();
    if lower.starts_with("utm_") || lower.starts_with("mtm_") {
        return true;
    }
    EXACT_TRACKING_PARAMS.contains(&lower.as_str())
}

/// Returns `raw` with known tracking query parameters removed.
/// Leaves non-HTTP(S) URLs, non-tracking parameters, and `#fragment` untouched.
pub fn clean_url_for_copy(raw: &str) -> String {
    if raw.len() > MAX_CLEAN_URL_BYTES {
        return raw.to_string();
    }
    let lower_prefix = raw.get(..8).unwrap_or(raw).to_ascii_lowercase();
    if !lower_prefix.starts_with("http://") && !lower_prefix.starts_with("https://") {
        return raw.to_string();
    }

    let (without_frag, fragment) = match raw.find('#') {
        Some(idx) => (&raw[..idx], Some(&raw[idx..])),
        None => (raw, None),
    };

    let Some(q_idx) = without_frag.find('?') else {
        return raw.to_string();
    };

    let base = &without_frag[..q_idx];
    let query = &without_frag[q_idx + 1..];
    if query.is_empty() {
        return raw.to_string();
    }

    let mut kept = Vec::new();
    let mut removed_any = false;
    for pair in query.split('&') {
        if is_tracking_param(pair) {
            removed_any = true;
        } else if !pair.is_empty() {
            kept.push(pair);
        }
    }

    if !removed_any {
        return raw.to_string();
    }

    let mut out = String::with_capacity(raw.len());
    out.push_str(base);
    if !kept.is_empty() {
        out.push('?');
        out.push_str(&kept.join("&"));
    }
    if let Some(frag) = fragment {
        out.push_str(frag);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn strips_utm_and_click_ids_keeping_real_params_and_fragment() {
        assert_eq!(
            clean_url_for_copy(
                "https://example.com/post?utm_source=hn&id=42&fbclid=abc&UTM_MEDIUM=social#comments"
            ),
            "https://example.com/post?id=42#comments"
        );
    }

    #[test]
    fn drops_question_mark_when_all_params_are_tracking() {
        assert_eq!(
            clean_url_for_copy("https://youtu.be/abc123?si=xyz987&utm_campaign=launch"),
            "https://youtu.be/abc123"
        );
    }

    #[test]
    fn leaves_clean_urls_and_non_http_urls_unchanged() {
        assert_eq!(
            clean_url_for_copy("https://example.com/search?q=myarc&page=2"),
            "https://example.com/search?q=myarc&page=2"
        );
        assert_eq!(
            clean_url_for_copy("chrome://settings/?utm_source=test"),
            "chrome://settings/?utm_source=test"
        );
    }
}
