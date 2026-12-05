//! Air Traffic Control (CONV-01): pure URL routing rules for links opened by other apps.
//! Holds no state and never touches live windows or Profiles.
//!
//! Callers pass canonical URL specs from Chromium's URL parser; this module performs
//! bounded, case-insensitive ASCII matching and falls back cleanly when a target Space
//! no longer exists.

/// Maximum number of Air Traffic Control rules evaluated.
pub const MAX_ATC_RULES: usize = 128;
/// Maximum UTF-8 byte length of a single rule pattern.
pub const MAX_ATC_PATTERN_BYTES: usize = 512;
/// Maximum UTF-8 byte length of a Profile directory name.
pub const MAX_ATC_PROFILE_DIR_BYTES: usize = 255;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum MatchKind {
    #[default]
    Contains,
    StartsWith,
    EndsWith,
    Equals,
}

impl MatchKind {
    pub const fn as_str(self) -> &'static str {
        match self {
            Self::Contains => "contains",
            Self::StartsWith => "starts_with",
            Self::EndsWith => "ends_with",
            Self::Equals => "equals",
        }
    }

    pub fn parse(value: &str) -> Option<Self> {
        match value {
            "contains" => Some(Self::Contains),
            "starts_with" => Some(Self::StartsWith),
            "ends_with" => Some(Self::EndsWith),
            "equals" => Some(Self::Equals),
            _ => None,
        }
    }
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub enum RouteTarget {
    #[default]
    LittleArc,
    MostRecentSpace,
    Space {
        profile_dir: String,
        space_id: u64,
    },
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RouteRule {
    pub match_kind: MatchKind,
    pub pattern: String,
    pub target: RouteTarget,
}

fn is_web(scheme: &str) -> bool {
    scheme.eq_ignore_ascii_case("http") || scheme.eq_ignore_ascii_case("https")
}

fn strip_web_scheme(url: &str) -> &str {
    if url.len() >= 8 && url[..8].eq_ignore_ascii_case("https://") {
        &url[8..]
    } else if url.len() >= 7 && url[..7].eq_ignore_ascii_case("http://") {
        &url[7..]
    } else {
        url
    }
}

fn pattern_has_scheme(pattern: &str) -> bool {
    pattern.contains("://")
}

fn matches_rule(url: &str, match_kind: MatchKind, raw_pattern: &str) -> bool {
    let pattern = raw_pattern.trim();
    if pattern.is_empty() || pattern.len() > MAX_ATC_PATTERN_BYTES {
        return false;
    }
    let url_lower = url.to_ascii_lowercase();
    let pat_lower = pattern.to_ascii_lowercase();
    match match_kind {
        MatchKind::Contains => url_lower.contains(&pat_lower),
        MatchKind::StartsWith => {
            if pattern_has_scheme(&pat_lower) {
                url_lower.starts_with(&pat_lower)
            } else {
                url_lower.starts_with(&pat_lower)
                    || strip_web_scheme(&url_lower).starts_with(&pat_lower)
            }
        }
        MatchKind::EndsWith => {
            let trimmed_url = url_lower.trim_end_matches('/');
            let trimmed_pat = pat_lower.trim_end_matches('/');
            url_lower.ends_with(&pat_lower)
                || (!trimmed_pat.is_empty() && trimmed_url.ends_with(trimmed_pat))
        }
        MatchKind::Equals => {
            if pattern_has_scheme(&pat_lower) {
                url_lower == pat_lower
                    || url_lower.trim_end_matches('/') == pat_lower.trim_end_matches('/')
            } else {
                let no_scheme = strip_web_scheme(&url_lower);
                no_scheme == pat_lower
                    || no_scheme.trim_end_matches('/') == pat_lower.trim_end_matches('/')
            }
        }
    }
}

fn target_is_valid(target: &RouteTarget) -> bool {
    match target {
        RouteTarget::LittleArc | RouteTarget::MostRecentSpace => true,
        RouteTarget::Space {
            profile_dir,
            space_id,
        } => {
            !profile_dir.is_empty()
                && profile_dir.len() <= MAX_ATC_PROFILE_DIR_BYTES
                && *space_id != 0
        }
    }
}

/// Evaluates Air Traffic Control rules for an external link. Returns `None` for non-web
/// or empty URLs (caller leaves them to default tab handling). First matching rule wins;
/// otherwise returns `default_target`.
pub fn evaluate_route(
    scheme: &str,
    url: &str,
    rules: &[RouteRule],
    default_target: &RouteTarget,
) -> Option<RouteTarget> {
    if !is_web(scheme) || url.is_empty() {
        return None;
    }
    for rule in rules.iter().take(MAX_ATC_RULES) {
        if target_is_valid(&rule.target) && matches_rule(url, rule.match_kind, &rule.pattern) {
            return Some(rule.target.clone());
        }
    }
    if target_is_valid(default_target) {
        Some(default_target.clone())
    } else {
        Some(RouteTarget::MostRecentSpace)
    }
}

/// Validates a resolved target against the currently known non-agent Spaces.
/// If a targeted Space or Profile was deleted, falls back to `MostRecentSpace`.
pub fn resolve_target(target: &RouteTarget, valid_spaces: &[(&str, u64)]) -> RouteTarget {
    match target {
        RouteTarget::LittleArc => RouteTarget::LittleArc,
        RouteTarget::MostRecentSpace => RouteTarget::MostRecentSpace,
        RouteTarget::Space {
            profile_dir,
            space_id,
        } => {
            if valid_spaces
                .iter()
                .any(|(dir, id)| *dir == profile_dir.as_str() && *id == *space_id)
            {
                target.clone()
            } else {
                RouteTarget::MostRecentSpace
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn space(profile_dir: &str, space_id: u64) -> RouteTarget {
        RouteTarget::Space {
            profile_dir: profile_dir.to_owned(),
            space_id,
        }
    }

    fn rule(match_kind: MatchKind, pattern: &str, target: RouteTarget) -> RouteRule {
        RouteRule {
            match_kind,
            pattern: pattern.to_owned(),
            target,
        }
    }

    #[test]
    fn first_matching_rule_wins() {
        let rules = [
            rule(
                MatchKind::Contains,
                "meet.google.com",
                space("Profile 1", 2),
            ),
            rule(
                MatchKind::Contains,
                "google.com",
                RouteTarget::MostRecentSpace,
            ),
        ];
        assert_eq!(
            evaluate_route(
                "https",
                "https://meet.google.com/abc-defg-hij",
                &rules,
                &RouteTarget::LittleArc,
            ),
            Some(space("Profile 1", 2))
        );
        assert_eq!(
            evaluate_route(
                "https",
                "https://docs.google.com/doc/1",
                &rules,
                &RouteTarget::LittleArc,
            ),
            Some(RouteTarget::MostRecentSpace)
        );
    }

    #[test]
    fn matcher_kinds_are_case_insensitive_and_scheme_friendly() {
        let starts = [rule(
            MatchKind::StartsWith,
            "GitHub.com/bitbonsai",
            space("Default", 3),
        )];
        assert_eq!(
            evaluate_route(
                "https",
                "https://github.com/bitbonsai/myarc",
                &starts,
                &RouteTarget::LittleArc,
            ),
            Some(space("Default", 3))
        );
        assert_eq!(
            evaluate_route(
                "https",
                "https://example.com/github.com/bitbonsai",
                &starts,
                &RouteTarget::LittleArc,
            ),
            Some(RouteTarget::LittleArc)
        );

        let ends = [rule(
            MatchKind::EndsWith,
            ".pdf",
            RouteTarget::MostRecentSpace,
        )];
        assert_eq!(
            evaluate_route(
                "https",
                "https://example.com/SPEC.PDF",
                &ends,
                &RouteTarget::LittleArc,
            ),
            Some(RouteTarget::MostRecentSpace)
        );

        let equals = [rule(MatchKind::Equals, "linear.app", space("Profile 2", 4))];
        assert_eq!(
            evaluate_route(
                "https",
                "https://linear.app/",
                &equals,
                &RouteTarget::LittleArc,
            ),
            Some(space("Profile 2", 4))
        );
        assert_eq!(
            evaluate_route(
                "https",
                "https://linear.app/issue/1",
                &equals,
                &RouteTarget::LittleArc,
            ),
            Some(RouteTarget::LittleArc)
        );
    }

    #[test]
    fn empty_oversized_and_invalid_rules_are_skipped() {
        let huge = "a".repeat(MAX_ATC_PATTERN_BYTES + 1);
        let rules = [
            rule(MatchKind::Contains, "   ", RouteTarget::MostRecentSpace),
            rule(MatchKind::Contains, &huge, RouteTarget::MostRecentSpace),
            rule(MatchKind::Contains, "example.com", space("", 1)),
            rule(MatchKind::Contains, "example.com", space("Default", 0)),
        ];
        assert_eq!(
            evaluate_route(
                "https",
                "https://example.com/",
                &rules,
                &RouteTarget::LittleArc,
            ),
            Some(RouteTarget::LittleArc)
        );
    }

    #[test]
    fn non_web_schemes_return_none() {
        let rules = [rule(MatchKind::Contains, "foo", RouteTarget::LittleArc)];
        for scheme in ["mailto", "file", "chrome", "about", ""] {
            assert_eq!(
                evaluate_route(scheme, "foo://bar", &rules, &RouteTarget::LittleArc),
                None
            );
        }
    }

    #[test]
    fn rule_evaluation_stops_at_max_rules() {
        let mut rules: Vec<RouteRule> = (0..MAX_ATC_RULES)
            .map(|i| {
                rule(
                    MatchKind::Contains,
                    &format!("nomatch-{i}.test"),
                    RouteTarget::MostRecentSpace,
                )
            })
            .collect();
        rules.push(rule(
            MatchKind::Contains,
            "example.com",
            space("Default", 5),
        ));
        assert_eq!(
            evaluate_route(
                "https",
                "https://example.com/",
                &rules,
                &RouteTarget::LittleArc,
            ),
            Some(RouteTarget::LittleArc)
        );
    }

    #[test]
    fn resolve_target_falls_back_when_space_was_deleted() {
        let valid = [("Default", 1u64), ("Profile 1", 2u64)];
        assert_eq!(
            resolve_target(&space("Profile 1", 2), &valid),
            space("Profile 1", 2)
        );
        assert_eq!(
            resolve_target(&space("Profile 1", 99), &valid),
            RouteTarget::MostRecentSpace
        );
        assert_eq!(
            resolve_target(&RouteTarget::LittleArc, &valid),
            RouteTarget::LittleArc
        );
    }
}
