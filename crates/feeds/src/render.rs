//! Self-contained, themed HTML renderer for the built-in myArc Feed Viewer.
//!
//! Uses myArc's light and dark brand tokens (see `design.md`):
//! - Light: Ivory `#F5F2EC`, Ink `#182432`, secondary `#54616D`, blue `#034BF4`
//! - Dark: `#0B1420` page, Midnight `#101C2B` panels, Ivory headings, `#D2D9E1`
//!   text, `#B1BCC9` secondary, `#8FB1FF` links/focus

use crate::sanitize::escape_html;
use crate::store::normalize_item_id;
use crate::url::display_host;
use crate::{Feed, FeedKind};

/// Options controlling how the feed viewer page is rendered.
#[derive(Debug, Default, Clone)]
pub struct RenderOptions {
    /// When true, renders the Subscribe / Subscribed button.
    pub show_subscribe_slot: bool,
    /// Reflects whether this Profile is already subscribed to the feed.
    pub is_subscribed: bool,
    /// IDs of the items already read, as the store keeps them. Only a
    /// subscribed feed shows them, so a feed that isn't subscribed passes none.
    pub read_ids: Vec<String>,
    /// List only the unread posts. Only a subscribed feed has the toggle.
    pub unread_only: bool,
    /// Secret the browser mints for this load. The viewer's own buttons put
    /// it in each command fragment they send, so the browser can tell them
    /// from fragments a feed link or another page navigates to. Empty for
    /// previews outside the browser.
    pub command_token: String,
    /// Reflects the Profile pref that makes a post opened from the feed
    /// refuse its cookie banner. Drives the More menu item's pressed state.
    pub refuse_cookie_banners: bool,
}

/// Renders a parsed `Feed` into a self-contained HTML5 document with automatic
/// myArc light/dark theming, in-page filtering, copy-feed-URL, inline reading
/// for full-text feeds, Split View card clicks, and a raw XML/JSON source toggle.
pub fn render_viewer_html(feed: &Feed, raw_source: &str, options: &RenderOptions) -> String {
    let mut out = String::with_capacity(16 * 1024 + feed.items.len() * 512);
    let title_esc = escape_html(&feed.title);
    let kind_label = match feed.kind {
        FeedKind::Rss => "RSS",
        FeedKind::Atom => "Atom",
        FeedKind::JsonFeed => "JSON Feed",
    };

    out.push_str("<!doctype html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n");
    out.push_str("<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n");
    out.push_str("<meta name=\"color-scheme\" content=\"light dark\">\n");
    out.push_str(
        "<meta name=\"theme-color\" media=\"(prefers-color-scheme: light)\" content=\"#F5F2EC\">\n",
    );
    out.push_str(
        "<meta name=\"theme-color\" media=\"(prefers-color-scheme: dark)\" content=\"#0B1420\">\n",
    );
    out.push_str("<title>");
    out.push_str(&title_esc);
    out.push_str("</title>\n<style>\n");
    out.push_str(VIEWER_CSS);
    out.push_str("\n</style>\n<script>if(performance.getEntriesByType&&performance.getEntriesByType('navigation')[0]?.type==='reload')document.documentElement.classList.add('is-reload')</script>\n</head>\n<body>\n<div class=\"shell\" data-subscribed=\"");
    out.push_str(if options.is_subscribed {
        "true"
    } else {
        "false"
    });
    out.push_str("\" data-unread-only=\"");
    let unread_only = options.is_subscribed && options.unread_only;
    out.push_str(if unread_only { "true" } else { "false" });
    if !options.command_token.is_empty() {
        out.push_str("\" data-token=\"");
        out.push_str(&escape_html(&options.command_token));
    }
    out.push_str("\">\n");

    // Header: Back link above a hero glass masthead card
    out.push_str("<header class=\"feed-header\">\n");
    out.push_str("<div class=\"feed-back-row\" id=\"back-row\" hidden>\n");
    out.push_str("<button id=\"back-to-page\" class=\"btn-back\" type=\"button\">");
    out.push_str("<svg width=\"14\" height=\"14\" viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\" aria-hidden=\"true\"><path d=\"M10 3.5L5.5 8 10 12.5\"/></svg>");
    out.push_str("<span>Back to page</span></button>\n");
    out.push_str("</div>\n");

    out.push_str("<div class=\"hero-card\">\n");
    out.push_str("<div class=\"hero-top\">\n");
    out.push_str("<button id=\"rss-logo\" class=\"feed-logo\" type=\"button\" aria-label=\"Animate myArc RSS logo\" title=\"Click to animate\">\n");
    out.push_str("<span class=\"feed-logo-fallback\" aria-hidden=\"true\">");
    out.push_str(RSS_ICON_SVG);
    out.push_str("</span>\n");
    out.push_str("<canvas id=\"rss-logo-canvas\" aria-hidden=\"true\"></canvas>\n");
    out.push_str("</button>\n");

    out.push_str("<div class=\"feed-heading\">\n<h1>");
    out.push_str(&title_esc);
    out.push_str("</h1>\n");
    if let Some(subtitle) = &feed.subtitle {
        out.push_str("<p class=\"feed-subtitle\">");
        out.push_str(&escape_html(subtitle));
        out.push_str("</p>\n");
    }
    out.push_str("</div>\n");

    out.push_str("<div class=\"hero-actions\">\n");
    if options.show_subscribe_slot {
        if options.is_subscribed {
            out.push_str("<button id=\"subscribe-btn\" class=\"btn\" type=\"button\" aria-pressed=\"true\">Subscribed</button>\n");
        } else {
            out.push_str("<button id=\"subscribe-btn\" class=\"btn btn-primary\" type=\"button\" aria-pressed=\"false\">Subscribe</button>\n");
        }
    }
    out.push_str("<div class=\"menu-wrap\">\n");
    out.push_str("<button id=\"more-menu-btn\" class=\"btn btn-icon\" type=\"button\" aria-haspopup=\"menu\" aria-expanded=\"false\" aria-controls=\"more-menu\" aria-label=\"More feed actions\">");
    out.push_str("<svg width=\"16\" height=\"16\" viewBox=\"0 0 16 16\" fill=\"currentColor\" aria-hidden=\"true\"><circle cx=\"8\" cy=\"3.2\" r=\"1.35\"/><circle cx=\"8\" cy=\"8\" r=\"1.35\"/><circle cx=\"8\" cy=\"12.8\" r=\"1.35\"/></svg>");
    out.push_str("</button>\n");
    out.push_str("<div id=\"more-menu\" class=\"menu-popover\" role=\"menu\" hidden>\n");
    out.push_str("<button id=\"mark-all-read\" class=\"menu-item\" type=\"button\" role=\"menuitem\"><span class=\"menu-item-icon\" aria-hidden=\"true\">");
    out.push_str(CHECK_CHECK_ICON_SVG);
    out.push_str("</span><span class=\"menu-item-label\">Mark all as read</span></button>\n");
    if let Some(feed_url) = &feed.feed_url {
        out.push_str("<button id=\"copy-url\" class=\"menu-item\" type=\"button\" role=\"menuitem\" data-url=\"");
        out.push_str(&escape_html(feed_url));
        out.push_str("\"><span class=\"menu-item-icon\" aria-hidden=\"true\">");
        out.push_str(LINK_ICON_SVG);
        out.push_str("</span><span class=\"menu-item-label\">Copy feed URL</span></button>\n");
    }
    out.push_str("<button id=\"toggle-raw\" class=\"menu-item\" type=\"button\" role=\"menuitem\" aria-pressed=\"false\"><span class=\"menu-item-icon\" aria-hidden=\"true\">");
    out.push_str(CODE_ICON_SVG);
    out.push_str("</span><span class=\"menu-item-label\">Raw source</span></button>\n");
    out.push_str("<button id=\"toggle-cookies\" class=\"menu-item\" type=\"button\" role=\"menuitem\" aria-pressed=\"");
    out.push_str(if options.refuse_cookie_banners {
        "true"
    } else {
        "false"
    });
    out.push_str("\"><span class=\"menu-item-icon\" aria-hidden=\"true\">");
    out.push_str(COOKIE_ICON_SVG);
    out.push_str("</span><span class=\"menu-item-label\">Refuse cookie banners</span></button>\n");
    out.push_str("</div>\n</div>\n</div>\n</div>\n");

    // Footer strip inside the hero card: metadata left, search box with icon right
    out.push_str("<div class=\"hero-foot\">\n");
    out.push_str("<div class=\"feed-meta\">\n");
    out.push_str("<span>");
    out.push_str(kind_label);
    out.push_str("</span>\n");

    let count = feed.items.len();
    let count_label = if count == 1 {
        "1 post".to_string()
    } else if feed.truncated {
        format!("{count}+ posts")
    } else {
        format!("{count} posts")
    };
    out.push_str("<span class=\"meta-dot\" aria-hidden=\"true\">&middot;</span>\n");
    out.push_str("<span>");
    out.push_str(&count_label);
    out.push_str("</span>\n");

    if let Some(site_url) = &feed.site_url {
        let host = display_host(site_url).unwrap_or_else(|| site_url.clone());
        out.push_str("<span class=\"meta-dot\" aria-hidden=\"true\">&middot;</span>\n");
        out.push_str("<a class=\"site-link\" href=\"");
        out.push_str(&escape_html(site_url));
        out.push_str("\" rel=\"noopener noreferrer\">");
        out.push_str(&escape_html(&host));
        out.push_str("</a>\n");
    }
    if let Some(updated) = &feed.updated {
        out.push_str("<span class=\"meta-dot\" aria-hidden=\"true\">&middot;</span>\n");
        out.push_str("<span title=\"Updated ");
        out.push_str(&escape_html(updated));
        out.push_str(
            "\"><span aria-hidden=\"true\">&#10003;</span> <span class=\"sr-only\">Updated </span>",
        );
        out.push_str(&escape_html(&short_year(updated)));
        out.push_str("</span>\n");
    }
    out.push_str("</div>\n");

    out.push_str("<div class=\"filter-tools\">\n");
    out.push_str("<button id=\"unread-toggle\" class=\"unread-toggle\" type=\"button\" aria-label=\"Unread only\" aria-pressed=\"");
    out.push_str(if unread_only { "true" } else { "false" });
    out.push_str("\" title=\"");
    out.push_str(if unread_only {
        "Showing unread posts only"
    } else {
        "Showing all posts"
    });
    out.push_str("\">");
    out.push_str(EYE_ICON_SVG);
    out.push_str("</button>\n");
    out.push_str("<div class=\"filter-wrap\">\n");
    out.push_str("<svg class=\"filter-icon\" width=\"14\" height=\"14\" viewBox=\"0 0 16 16\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"1.6\" stroke-linecap=\"round\" stroke-linejoin=\"round\" aria-hidden=\"true\"><circle cx=\"7\" cy=\"7\" r=\"4.75\"/><path d=\"M10.6 10.6L14 14\"/></svg>\n");
    out.push_str("<input id=\"filter\" class=\"filter-input\" type=\"search\" placeholder=\"Filter posts\" aria-label=\"Filter posts\">\n");
    out.push_str("</div>\n</div>\n");
    out.push_str("</div>\n</div>\n");
    out.push_str("</header>\n");

    // Unobtrusive pill shown when a background fetch finds new posts while the
    // feed is already visible, instead of hard-reloading under the user.
    out.push_str("<div id=\"feed-updated-banner\" class=\"feed-updated-banner\" hidden><div class=\"feed-updated-inner\">");
    out.push_str("<button id=\"feed-updated-btn\" class=\"feed-updated-btn\" type=\"button\">");
    out.push_str("<span class=\"feed-updated-dot\" aria-hidden=\"true\"></span>");
    out.push_str("<span>New posts available &middot; Refresh</span></button></div></div>\n");

    // Main feed items list
    out.push_str("<main id=\"feed-view\">\n");
    if feed.items.is_empty() {
        out.push_str("<p class=\"empty\">This feed has no items yet.</p>\n");
    } else {
        out.push_str("<ol class=\"item-list\">\n");
        for item in &feed.items {
            let item_id = normalize_item_id(&item.id);
            let read = options.read_ids.contains(&item_id);
            let read_attrs = format!(
                " data-id=\"{}\" data-read=\"{read}\"",
                escape_html(&item_id)
            );
            if let Some(link) = &item.link {
                out.push_str("<li class=\"item item-clickable\" data-href=\"");
                out.push_str(&escape_html(link));
                out.push_str("\" data-open-mode=\"split\"");
            } else {
                out.push_str("<li class=\"item\"");
            }
            out.push_str(&read_attrs);
            out.push_str(">\n");
            out.push_str("<article>\n");
            out.push_str("<div class=\"item-head\">\n<div class=\"item-title-row\">\n<h2>");
            if let Some(link) = &item.link {
                out.push_str("<a class=\"item-link\" href=\"");
                out.push_str(&escape_html(link));
                out.push_str("\" rel=\"noopener noreferrer\">");
                out.push_str(&escape_html(&item.title));
                out.push_str("</a>");
            } else {
                out.push_str(&escape_html(&item.title));
            }
            out.push_str("</h2>\n");
            if item.link.is_some() {
                out.push_str(
                    "<span class=\"split-hint\" aria-hidden=\"true\" title=\"Open in Split View\">",
                );
                out.push_str(SPLIT_ICON_SVG);
                out.push_str("</span>\n");
            }
            out.push_str("</div>\n");

            if item.published_display.is_some() || item.author.is_some() {
                out.push_str("<div class=\"item-meta\">");
                if let Some(date) = &item.published_display {
                    out.push_str("<time>");
                    out.push_str(&escape_html(date));
                    out.push_str("</time>");
                }
                if let Some(author) = &item.author {
                    if item.published_display.is_some() {
                        out.push_str("<span class=\"sep\">&middot;</span>");
                    }
                    out.push_str("<span>");
                    out.push_str(&escape_html(author));
                    out.push_str("</span>");
                }
                out.push_str("</div>\n");
            }
            out.push_str("</div>\n");

            if let Some(content_html) = &item.content_html {
                out.push_str("<div class=\"item-content\" data-expanded=\"false\">\n");
                out.push_str("<div class=\"prose\">");
                out.push_str(content_html);
                out.push_str("</div>\n<div class=\"content-fade\" aria-hidden=\"true\"></div>\n");
                out.push_str("</div>\n<button class=\"expand-btn\" type=\"button\" aria-expanded=\"false\">Show more</button>\n");
            } else if let Some(summary) = &item.summary_text {
                out.push_str("<p class=\"item-summary\">");
                out.push_str(&escape_html(summary));
                out.push_str("</p>\n");
            }

            if !item.categories.is_empty() {
                out.push_str("<div class=\"tags\">");
                for cat in &item.categories {
                    out.push_str("<span class=\"tag\">");
                    out.push_str(&escape_html(cat));
                    out.push_str("</span>");
                }
                out.push_str("</div>\n");
            }

            out.push_str("<button class=\"read-toggle\" type=\"button\" aria-pressed=\"");
            out.push_str(if read { "true" } else { "false" });
            out.push_str("\" aria-label=\"");
            out.push_str(if read {
                "Mark as unread"
            } else {
                "Mark as read"
            });
            out.push_str("\">");
            out.push_str(CHECK_ICON_SVG);
            out.push_str("</button>\n");
            out.push_str("</article>\n</li>\n");
        }
        out.push_str("</ol>\n");
        out.push_str("<div class=\"empty caught-up\" id=\"no-unread\" hidden>");
        out.push_str("<button id=\"caught-up-art\" class=\"caught-up-art\" type=\"button\" aria-label=\"Animate the check mark\" title=\"Click to animate\">");
        out.push_str("<span class=\"caught-up-fallback\" aria-hidden=\"true\">");
        out.push_str(CAUGHT_UP_ART);
        out.push_str(
            "</span><canvas id=\"caught-up-canvas\" aria-hidden=\"true\"></canvas></button>",
        );
        out.push_str("<p class=\"caught-up-title\">All caught up</p>");
        out.push_str("<p class=\"caught-up-note\">No new posts in this feed.</p></div>\n");
    }
    out.push_str("</main>\n");

    // Raw source view (hidden by default)
    out.push_str("<section id=\"raw-view\" class=\"raw-view\" hidden>\n<pre><code>");
    out.push_str(&escape_html(raw_source));
    out.push_str("</code></pre>\n</section>\n");

    out.push_str("</div>\n<div id=\"read-status\" class=\"sr-only\" role=\"status\" aria-live=\"polite\"></div>\n<script>\n");
    out.push_str(VIEWER_JS);
    out.push_str("\n</script>\n</body>\n</html>\n");
    out
}

/// "28 Nov 2026" as "28 Nov 26", so the feed's last update takes little room.
fn short_year(date: &str) -> String {
    match date.rsplit_once(' ') {
        Some((head, year)) if year.len() == 4 && year.bytes().all(|b| b.is_ascii_digit()) => {
            format!("{head} {}", &year[2..])
        }
        _ => date.to_string(),
    }
}

const RSS_ICON_SVG: &str = r##"<svg viewBox="0 0 24 24" width="22" height="22" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 11a9 9 0 0 1 9 9"/><path d="M4 4a16 16 0 0 1 16 16"/><circle cx="5" cy="19" r="1.5" fill="currentColor" stroke="none"/></svg>"##;

const CHECK_ICON_SVG: &str = r##"<svg viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M3.5 8.5l3 3 6-7"/></svg>"##;

const EYE_ICON_SVG: &str = r##"<svg viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8s-2.4 4.5-6.5 4.5S1.5 8 1.5 8z"/><circle cx="8" cy="8" r="2"/><path class="eye-slash" d="M2.8 13.2L13.2 2.8"/></svg>"##;

const SPLIT_ICON_SVG: &str = r##"<svg viewBox="0 0 20 20" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><rect x="2.5" y="3.5" width="15" height="13" rx="2.5"/><line x1="10" y1="3.5" x2="10" y2="16.5"/></svg>"##;

const CHECK_CHECK_ICON_SVG: &str = r##"<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M18 6 7 17l-5-5"/><path d="m22 10-7.5 7.5L13 16"/></svg>"##;
const LINK_ICON_SVG: &str = r##"<svg viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M6.8 9.2a3.1 3.1 0 0 0 4.4 0l1.6-1.6a3.1 3.1 0 0 0-4.4-4.4l-.9.9"/><path d="M9.2 6.8a3.1 3.1 0 0 0-4.4 0L3.2 8.4a3.1 3.1 0 0 0 4.4 4.4l.9-.9"/></svg>"##;

const CODE_ICON_SVG: &str = r##"<svg viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M5.5 4.5L2 8l3.5 3.5"/><path d="M10.5 4.5L14 8l-3.5 3.5"/></svg>"##;

const COOKIE_ICON_SVG: &str = r##"<svg viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M13.5 8.5a5.5 5.5 0 1 1-6-6 2.3 2.3 0 0 0 2.7 2.7 2.3 2.3 0 0 0 3.3 3.3z"/><circle cx="6.2" cy="7.2" r="0.6" fill="currentColor" stroke="none"/><circle cx="8.8" cy="10.2" r="0.6" fill="currentColor" stroke="none"/><circle cx="5.8" cy="10.4" r="0.6" fill="currentColor" stroke="none"/></svg>"##;

/// The check above the empty unread-only list when WebGL2 can't draw the
/// glass one.
const CAUGHT_UP_ART: &str = r##"<svg viewBox="0 0 64 64" width="64" height="64" fill="none" stroke="currentColor" stroke-width="7" stroke-linecap="round" stroke-linejoin="round"><path d="M14 33l11 11 25-26"/></svg>"##;

const VIEWER_CSS: &str = r#"
:root {
  --ivory: #F5F2EC;
  --ink: #182432;
  --midnight: #101C2B;
  --blue: #034BF4;
  --blue-hover: #033DD0;

  --page: var(--ivory);
  --panel: #FCFBF8;
  --panel-hover: #FFFFFF;
  --border: rgba(24, 36, 50, 0.09);
  --border-hover: rgba(3, 75, 244, 0.28);
  --heading: var(--ink);
  --text: var(--ink);
  --quiet: #54616D;
  --link-solid: var(--blue);
  --accent-soft: rgba(3, 75, 244, 0.1);
  --radius: 16px;
}
@media (prefers-color-scheme: dark) {
  :root {
    --page: #0B1420;
    --panel: var(--midnight);
    --panel-hover: #152438;
    --border: rgba(245, 242, 236, 0.09);
    --border-hover: rgba(143, 177, 255, 0.32);
    --heading: var(--ivory);
    --text: #D2D9E1;
    --quiet: #B1BCC9;
    --link-solid: #8FB1FF;
    --accent-soft: rgba(143, 177, 255, 0.14);
  }
}
* { box-sizing: border-box; }
/* The scrollbar stays, so the column doesn't jump sideways as the list grows
   and shrinks. */
html { overflow-y: scroll; }
body {
  margin: 0;
  background: var(--page);
  color: var(--text);
  font: 15px/1.6 'Outfit', -apple-system, BlinkMacSystemFont, 'SF Pro Text', system-ui, sans-serif;
  -webkit-font-smoothing: antialiased;
}
.shell {
  max-width: 760px;
  margin: 0 auto;
  padding: 40px 24px 72px;
  animation: feed-slide-in 320ms cubic-bezier(0.22, 1, 0.36, 1) both;
}
.is-reload .shell {
  animation: none;
}
.feed-updated-banner {
  display: grid;
  grid-template-rows: 0fr;
  margin-top: 0;
  margin-bottom: 0;
  opacity: 0;
  pointer-events: none;
  transition: grid-template-rows 240ms cubic-bezier(0.22, 1, 0.36, 1),
    margin-top 240ms cubic-bezier(0.22, 1, 0.36, 1),
    margin-bottom 240ms cubic-bezier(0.22, 1, 0.36, 1),
    opacity 180ms ease;
}
.feed-updated-banner.is-visible {
  grid-template-rows: 1fr;
  margin-top: -5px;
  margin-bottom: 9px;
  opacity: 1;
  pointer-events: auto;
}
.feed-updated-banner[hidden] { display: none; }
.feed-updated-inner {
  overflow: hidden;
  min-height: 0;
  display: flex;
  justify-content: center;
}
.feed-updated-btn {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  height: 32px;
  margin: 5px 6px;
  padding: 0 14px;
  border-radius: 999px;
  border: 1px solid var(--border-hover);
  background: var(--accent-soft);
  color: var(--link-solid);
  font: inherit;
  font-size: 13.5px;
  font-weight: 500;
  cursor: pointer;
  transform: translateY(-6px) scale(0.96);
  transition: background 150ms ease,
    transform 240ms cubic-bezier(0.22, 1, 0.36, 1);
}
.feed-updated-banner.is-visible .feed-updated-btn {
  transform: translateY(0) scale(1);
}
.feed-updated-banner.is-visible .feed-updated-btn:active {
  transform: translateY(0) scale(0.97);
}
.feed-updated-btn:hover {
  background: rgba(3, 75, 244, 0.16);
}
@media (prefers-color-scheme: dark) {
  .feed-updated-btn:hover {
    background: rgba(143, 177, 255, 0.22);
  }
}
.feed-updated-btn:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.feed-updated-dot {
  width: 7px;
  height: 7px;
  border-radius: 999px;
  background: currentColor;
}
@keyframes feed-slide-in {
  from {
    opacity: 0;
    transform: translateX(32px);
  }
  to {
    opacity: 1;
    transform: translateX(0);
  }
}
.feed-header {
  margin-bottom: 18px;
}
.feed-back-row {
  margin-bottom: 12px;
}
.feed-back-row[hidden] { display: none; }
.btn-back {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 2px 0;
  border: 0;
  background: transparent;
  color: var(--quiet);
  font: inherit;
  font-size: 14px;
  font-weight: 500;
  cursor: pointer;
  transition: color 150ms ease;
}
.btn-back:hover {
  color: var(--text);
}
.btn-back:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 3px;
  border-radius: 4px;
}
.hero-card {
  position: relative;
  border-radius: 16px;
  border: 1px solid rgba(255, 255, 255, 0.14);
  /* The glows fade along an eased curve in Oklab, and a faint noise tile
     dithers what 8-bit color would otherwise show as bands. */
  --glow: 0.14;
  --grain: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='160' height='160'%3E%3Cfilter id='n'%3E%3CfeTurbulence type='fractalNoise' baseFrequency='.85' numOctaves='2' stitchTiles='stitch'/%3E%3CfeColorMatrix values='0 0 0 0 1 0 0 0 0 1 0 0 0 0 1 0 0 0 .06 0'/%3E%3C/filter%3E%3Crect width='100%25' height='100%25' filter='url(%23n)'/%3E%3C/svg%3E");
  background:
    var(--grain),
    radial-gradient(280px 160px at 8% 12% in oklab, rgb(255 102 178 / calc(var(--glow) * 1)) 0%, rgb(255 102 178 / calc(var(--glow) * 0.91)) 10%, rgb(255 102 178 / calc(var(--glow) * 0.74)) 20%, rgb(255 102 178 / calc(var(--glow) * 0.55)) 30%, rgb(255 102 178 / calc(var(--glow) * 0.36)) 40%, rgb(255 102 178 / calc(var(--glow) * 0.19)) 50%, rgb(255 102 178 / calc(var(--glow) * 0.06)) 60%, rgb(255 102 178 / 0) 70%),
    radial-gradient(260px 160px at 26% 0% in oklab, rgb(47 166 255 / calc(var(--glow) * 1)) 0%, rgb(47 166 255 / calc(var(--glow) * 0.91)) 10%, rgb(47 166 255 / calc(var(--glow) * 0.74)) 20%, rgb(47 166 255 / calc(var(--glow) * 0.55)) 30%, rgb(47 166 255 / calc(var(--glow) * 0.36)) 40%, rgb(47 166 255 / calc(var(--glow) * 0.19)) 50%, rgb(47 166 255 / calc(var(--glow) * 0.06)) 60%, rgb(47 166 255 / 0) 72%),
    var(--panel);
}
@media (prefers-color-scheme: light) {
  .hero-card {
    border-color: var(--border);
    --glow: 0.10;
    --grain: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='160' height='160'%3E%3Cfilter id='n'%3E%3CfeTurbulence type='fractalNoise' baseFrequency='.85' numOctaves='2' stitchTiles='stitch'/%3E%3CfeColorMatrix values='0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 .06 0'/%3E%3C/filter%3E%3Crect width='100%25' height='100%25' filter='url(%23n)'/%3E%3C/svg%3E");
  }
}
.hero-top {
  display: flex;
  flex-wrap: wrap;
  align-items: flex-start;
  gap: 16px;
  padding: 20px 20px 18px;
}
.hero-actions {
  flex: none;
  display: flex;
  align-items: center;
  gap: 4px;
  margin-left: auto;
}
.hero-foot {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 10px 20px;
  border-top: 1px solid var(--border);
  border-radius: 0 0 15px 15px;
  background: rgba(0, 0, 0, 0.14);
}
@media (prefers-color-scheme: light) {
  .hero-foot {
    background: rgba(15, 23, 42, 0.025);
  }
}
.feed-logo {
  position: relative;
  width: 60px;
  height: 60px;
  padding: 0;
  border: 0;
  border-radius: 14px;
  background: transparent;
  flex-shrink: 0;
  cursor: pointer;
  display: inline-flex;
  align-items: center;
  justify-content: center;
}
.feed-logo:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.feed-logo-fallback {
  width: 48px;
  height: 48px;
  border-radius: 14px;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  background: var(--accent-soft);
  color: var(--link-solid);
}
.feed-logo.is-live .feed-logo-fallback {
  display: none;
}
.feed-logo canvas {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  display: block;
  pointer-events: none;
}
.feed-heading { min-width: 0; flex: 1 1 10rem; overflow-wrap: anywhere; }
h1 {
  margin: 0;
  color: var(--heading);
  font-size: 26px;
  line-height: 1.16;
  letter-spacing: -0.025em;
}
.feed-subtitle {
  margin: 6px 0 0;
  color: var(--quiet);
  font-size: 14.5px;
  line-height: 1.45;
}
.feed-meta {
  display: flex;
  flex-wrap: wrap;
  gap: 7px;
  align-items: center;
  font-size: 14px;
  color: var(--quiet);
}
.meta-dot {
  opacity: 0.45;
}
.site-link {
  color: var(--link-solid);
  opacity: 0.9;
  text-decoration: none;
}
.site-link:hover, .site-link:focus-visible {
  opacity: 1;
  text-decoration: underline;
  text-underline-offset: 0.2rem;
}
.filter-tools {
  display: flex;
  align-items: center;
  gap: 6px;
  flex: 1 1 156px;
  max-width: 256px;
}
.filter-wrap {
  position: relative;
  flex: 1 1 120px;
  max-width: 220px;
}
.unread-toggle { display: none; }
#mark-all-read { display: none; }
.shell[data-subscribed="true"] #mark-all-read { display: flex; }
.shell[data-subscribed="true"] .unread-toggle {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex: none;
  width: 30px;
  height: 30px;
  padding: 0;
  border-radius: 7px;
  border: 1px solid rgba(255, 255, 255, 0.09);
  background: rgba(0, 0, 0, 0.28);
  color: var(--quiet);
  cursor: pointer;
  transition: background 150ms ease, color 150ms ease;
}
@media (prefers-color-scheme: light) {
  .shell[data-subscribed="true"] .unread-toggle {
    border-color: rgba(15, 23, 42, 0.10);
    background: rgba(15, 23, 42, 0.04);
  }
}
.shell[data-subscribed="true"] .unread-toggle:hover { color: var(--text); }
.shell[data-subscribed="true"] .unread-toggle[aria-pressed="true"] {
  color: var(--link-solid);
  background: var(--accent-soft);
}
.shell[data-subscribed="true"] .unread-toggle:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.eye-slash { display: none; }
.unread-toggle[aria-pressed="true"] .eye-slash { display: inline; }
.filter-icon {
  position: absolute;
  left: 10px;
  top: 50%;
  transform: translateY(-50%);
  color: var(--quiet);
  pointer-events: none;
}
.filter-input {
  width: 100%;
  box-sizing: border-box;
  height: 30px;
  padding: 0 10px 0 30px;
  border-radius: 7px;
  border: 1px solid rgba(255, 255, 255, 0.09);
  background: rgba(0, 0, 0, 0.28);
  color: var(--text);
  font: inherit;
  font-size: 14px;
}
@media (prefers-color-scheme: light) {
  .filter-input {
    border-color: rgba(15, 23, 42, 0.10);
    background: rgba(15, 23, 42, 0.04);
  }
}
@media (max-width: 560px) {
  .filter-tools {
    flex-basis: 100%;
    max-width: none;
  }
  .filter-wrap {
    max-width: none;
  }
}
.filter-input::placeholder { color: var(--quiet); opacity: 0.75; }
.filter-input:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  height: 30px;
  min-width: 72px;
  padding: 0 13px;
  border-radius: 7px;
  border: 1px solid rgba(255, 255, 255, 0.16);
  background: rgba(255, 255, 255, 0.09);
  color: var(--text);
  font: inherit;
  font-size: 14px;
  font-weight: 500;
  cursor: pointer;
  transition: background 150ms ease, border-color 150ms ease, transform 180ms ease-out;
}
@media (prefers-color-scheme: light) {
  .btn {
    border-color: var(--border);
    background: var(--panel);
  }
}
.btn:hover { background: var(--panel-hover); border-color: var(--border-hover); }
.btn:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.btn[aria-pressed="true"] {
  border-color: var(--link-solid);
  color: var(--link-solid);
}
.btn-primary {
  background: #0A84FF;
  border-color: rgba(255, 255, 255, 0.22);
  color: #FFFFFF;
  font-weight: 600;
}
.btn-primary:hover {
  background: #1B90FF;
  border-color: rgba(255, 255, 255, 0.28);
}
.btn-icon {
  min-width: 32px;
  width: 32px;
  height: 32px;
  padding: 0;
  border-color: transparent;
  background: transparent;
  color: var(--quiet);
}
.btn-icon:hover {
  border-color: transparent;
  background: rgba(255, 255, 255, 0.08);
  color: var(--text);
}
@media (prefers-color-scheme: light) {
  .btn-icon {
    border-color: transparent;
    background: transparent;
  }
  .btn-icon:hover {
    border-color: transparent;
    background: rgba(15, 23, 42, 0.06);
  }
}
.menu-wrap {
  position: relative;
  flex: none;
}
.menu-popover {
  position: absolute;
  top: calc(100% + 6px);
  right: 0;
  z-index: 20;
  min-width: 216px;
  padding: 6px;
  border-radius: 12px;
  border: 1px solid rgba(255, 255, 255, 0.20);
  background: rgba(24, 24, 29, 0.88);
  backdrop-filter: blur(28px) saturate(160%);
  -webkit-backdrop-filter: blur(28px) saturate(160%);
  box-shadow: 0 14px 36px rgba(0, 0, 0, 0.45);
  display: flex;
  flex-direction: column;
  gap: 2px;
}
.menu-popover[hidden] { display: none; }
@media (prefers-color-scheme: light) {
  .menu-popover {
    border-color: rgba(0, 0, 0, 0.14);
    background: rgba(250, 250, 253, 0.90);
    box-shadow: 0 12px 30px rgba(0, 0, 0, 0.14);
  }
}
.menu-item {
  display: flex;
  align-items: center;
  justify-content: flex-start;
  gap: 9px;
  width: 100%;
  min-height: 34px;
  padding: 0 12px;
  border: 0;
  border-radius: 7px;
  background: transparent;
  color: var(--text);
  font: inherit;
  font-size: 14px;
  font-weight: 500;
  text-align: left;
  white-space: nowrap;
  cursor: pointer;
}
.menu-item-icon {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 16px;
  height: 16px;
  flex: none;
  opacity: 0.8;
}
.menu-item[aria-pressed="true"] .menu-item-icon {
  opacity: 1;
}
.menu-item:hover, .menu-item:focus-visible {
  background: rgba(255, 255, 255, 0.10);
  outline: none;
}
@media (prefers-color-scheme: light) {
  .menu-item:hover, .menu-item:focus-visible {
    background: rgba(0, 0, 0, 0.06);
  }
}
.menu-item[aria-pressed="true"] {
  color: var(--link-solid);
}
@media (hover: hover) and (pointer: fine) {
  .btn-primary:hover { transform: scale(1.02); }
}
.item-list {
  list-style: none;
  margin: 0;
  padding: 0;
  display: flex;
  flex-direction: column;
  gap: 12px;
}
.item {
  background: var(--panel);
  border: 1px solid var(--border);
  border-radius: var(--radius);
  padding: 18px 20px;
  transition: background 150ms ease, border-color 150ms ease, opacity 150ms ease,
    height 220ms ease, margin-top 220ms ease, padding 220ms ease, border-width 220ms ease;
}
/* A card on its way out of, or into, an unread-only list. */
.item.leaving {
  height: 0;
  margin-top: -12px;
  padding-top: 0;
  padding-bottom: 0;
  border-width: 0;
  overflow: hidden;
  pointer-events: none;
  opacity: 0 !important;
}
.empty:not([hidden]) { animation: feed-fade-in 220ms ease both; }
@keyframes feed-fade-in {
  from { opacity: 0; }
  to { opacity: 1; }
}
.sr-only {
  position: absolute;
  width: 1px;
  height: 1px;
  margin: -1px;
  padding: 0;
  overflow: hidden;
  clip-path: inset(50%);
  white-space: nowrap;
}
.item-clickable { cursor: pointer; }
.item-clickable:hover {
  background: var(--panel-hover);
  border-color: var(--border-hover);
}
.item-head {
  display: flex;
  flex-direction: column;
  gap: 4px;
}
.item-title-row {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 12px;
}
.item h2 {
  margin: 0;
  color: var(--heading);
  font-size: 17px;
  line-height: 1.35;
  font-weight: 600;
  letter-spacing: -0.01em;
}
.item h2 a {
  color: inherit;
  text-decoration: none;
}
.item-clickable:hover h2 a,
.item h2 a:focus-visible {
  color: var(--link-solid);
}
.item h2 a:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 3px;
  border-radius: 4px;
}
.split-hint {
  flex-shrink: 0;
  margin-top: 3px;
  color: var(--quiet);
  opacity: 0;
  transition: opacity 150ms ease, color 150ms ease;
}
.item-clickable:hover .split-hint,
.item-clickable:focus-within .split-hint {
  opacity: 0.85;
  color: var(--link-solid);
}
.item { position: relative; }
.item-list { transition: opacity 140ms ease; }
.item-list.swapping { opacity: 0; }
.read-toggle { display: none; }
.shell[data-subscribed="true"] .read-toggle {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  position: absolute;
  top: 15px;
  right: 10px;
  width: 28px;
  height: 28px;
  padding: 0;
  border: 0;
  border-radius: 8px;
  background: transparent;
  color: var(--quiet);
  cursor: pointer;
  opacity: 0;
  transition: opacity 150ms ease, background 150ms ease, color 150ms ease;
}
.shell[data-subscribed="true"] .item:hover .read-toggle,
.shell[data-subscribed="true"] .item:focus-within .read-toggle,
.shell[data-subscribed="true"] .read-toggle:focus-visible {
  opacity: 1;
}
.shell[data-subscribed="true"] .read-toggle:hover {
  background: var(--accent-soft);
  color: var(--text);
}
.shell[data-subscribed="true"] .read-toggle[aria-pressed="true"] {
  color: var(--link-solid);
}
.shell[data-subscribed="true"] .read-toggle:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.shell[data-subscribed="true"] .item .item-title-row { padding-right: 28px; }
.shell[data-subscribed="true"] .item[data-read="true"]:not(:hover):not(:focus-within) {
  opacity: 0.55;
}
/* A read post has nothing left to mark, so its card shows no button, and the
   split icon moves into the button's place. */
.shell[data-subscribed="true"] .item[data-read="true"] .read-toggle { display: none; }
.shell[data-subscribed="true"] .item[data-read="true"] .item-title-row { padding-right: 0; }
@media (hover: none) {
  .shell[data-subscribed="true"] .read-toggle { opacity: 1; }
}
.item-meta {
  font-size: 12.5px;
  color: var(--quiet);
  display: flex;
  gap: 6px;
  align-items: center;
}
.item-summary {
  margin: 8px 0 0;
  color: var(--quiet);
  font-size: 14.5px;
  line-height: 1.55;
}
.tags {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
  margin-top: 10px;
}
.tag {
  font-size: 11.5px;
  padding: 2px 9px;
  border-radius: 999px;
  border: 1px solid var(--border);
  color: var(--quiet);
}
.item-content {
  position: relative;
  margin-top: 10px;
  max-height: 152px;
  overflow: hidden;
  --card-bg: var(--panel);
}
.item-clickable:hover .item-content {
  --card-bg: var(--panel-hover);
}
.item-content[data-expanded="true"],
.item-content[data-fits="true"] {
  max-height: none;
  overflow: visible;
}
.content-fade {
  position: absolute;
  left: 0;
  right: 0;
  bottom: 0;
  height: 64px;
  pointer-events: none;
  background: linear-gradient(to bottom, transparent, var(--card-bg) 88%);
}
.item-content[data-expanded="true"] .content-fade,
.item-content[data-fits="true"] .content-fade {
  display: none;
}
.expand-btn {
  margin-top: 10px;
  display: inline-flex;
  align-items: center;
  padding: 5px 12px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--accent-soft);
  color: var(--link-solid);
  font: inherit;
  font-size: 12.5px;
  font-weight: 500;
  cursor: pointer;
  transition: background 150ms ease, border-color 150ms ease;
}
/* display above would otherwise beat the hidden attribute the script sets on
   an item whose content already fits. */
.expand-btn[hidden] {
  display: none;
}
.expand-btn:hover {
  border-color: var(--border-hover);
}
.expand-btn:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.prose {
  font-size: 14.5px;
  line-height: 1.65;
  color: var(--text);
  overflow-wrap: anywhere;
}
.prose > :first-child { margin-top: 0; }
.prose > :last-child { margin-bottom: 0; }
.prose img { max-width: 100%; height: auto; border-radius: 10px; }
.prose pre {
  padding: 12px;
  border-radius: 10px;
  background: var(--page);
  overflow-x: auto;
  font-size: 13px;
}
.prose a {
  color: var(--link-solid);
  text-underline-offset: 0.125rem;
}
.raw-view pre {
  margin: 0;
  padding: 18px;
  border-radius: var(--radius);
  border: 1px solid var(--border);
  background: var(--panel);
  color: var(--text);
  overflow-x: auto;
  font: 12.5px/1.55 ui-monospace, SFMono-Regular, Menlo, monospace;
  white-space: pre-wrap;
  word-break: break-word;
}
.empty { color: var(--quiet); text-align: center; padding: 48px 0; }
.caught-up { padding: 64px 0; }
.caught-up-art {
  position: relative;
  width: 112px;
  height: 112px;
  margin: 0 auto 12px;
  padding: 0;
  border: 0;
  border-radius: 20px;
  background: transparent;
  color: var(--link-solid);
  cursor: pointer;
  display: flex;
  align-items: center;
  justify-content: center;
}
.caught-up-art:focus-visible {
  outline: 0.1875rem solid var(--link-solid);
  outline-offset: 2px;
}
.caught-up-art.is-live .caught-up-fallback { display: none; }
.caught-up-art canvas {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  display: block;
  pointer-events: none;
}
.caught-up-title { margin: 0; color: var(--text); font-size: 17px; font-weight: 600; }
.caught-up-note { margin: 4px 0 0; }
@media (prefers-reduced-motion: reduce) {
  .shell, .empty:not([hidden]) { animation: none; }
  .btn, .item, .split-hint, .read-toggle, .unread-toggle, .feed-updated-banner, .feed-updated-btn { transition: none; }
  .btn-primary:hover { transform: none; }
}
/* After a click or tap, nothing but a text field keeps a focus ring. The
   ring returns with the next key press, so keyboard users always see it. */
html[data-pointer] :focus-visible:not(input, textarea) {
  outline: none !important;
}
"#;

const VIEWER_JS: &str = r#"
// Marks the page while the pointer is in use, so the CSS can drop focus rings
// that a click leaves behind. Any plain key press brings them back.
document.addEventListener('pointerdown', () => { document.documentElement.dataset.pointer = '1' }, true)
document.addEventListener('keydown', (event) => {
  if (!event.metaKey && !event.ctrlKey && !event.altKey) delete document.documentElement.dataset.pointer
}, true)
const filterInput = document.getElementById('filter')
const feedView = document.getElementById('feed-view')
const rawView = document.getElementById('raw-view')
const toggleRaw = document.getElementById('toggle-raw')
const toggleCookies = document.getElementById('toggle-cookies')
const markAllRead = document.getElementById('mark-all-read')
const copyUrl = document.getElementById('copy-url')
const subscribeBtn = document.getElementById('subscribe-btn')
const shell = document.querySelector('.shell')
const readStatus = document.getElementById('read-status')

const showRead = (card, read) => {
  card.dataset.read = String(read)
  const toggle = card.querySelector('.read-toggle')
  if (!toggle) return
  toggle.setAttribute('aria-pressed', String(read))
  toggle.setAttribute('aria-label', read ? 'Mark as unread' : 'Mark as read')
}

// The browser hears about a change through a same-document fragment, the way
// Subscribe does, and the fragment is dropped again at once.
// Each command carries the token the browser put on the shell for this load.
const command = (message) => '#myarc-' + (shell.dataset.token || '') + '-' + message
const tellBrowser = (message) => {
  if (window.location.protocol === 'file:') return
  const base = window.location.pathname + window.location.search
  window.location.replace(base + command(message))
  history.replaceState(null, '', base)
}

for (const toggle of document.querySelectorAll('.read-toggle')) {
  toggle.addEventListener('click', (event) => {
    event.stopPropagation()
    const card = toggle.closest('.item')
    // Only unread posts show the button. One click marks the post read and
    // clears its card from the list, as an inbox does. Focus moves to the
    // next card's button so the keyboard keeps its place.
    if (card.dataset.read === 'true') return
    showRead(card, true)
    if (card.dataset.id) tellBrowser('read:' + encodeURIComponent(card.dataset.id))
    const title = card.querySelector('h2')
    if (readStatus) readStatus.textContent = 'Marked as read: ' + (title ? title.textContent : '')
    if (card !== openCard) {
      card._dismissed = true
      const rows = filterRows.filter((row) => !row.hidden && !row.classList.contains('leaving'))
      const at = rows.indexOf(card)
      const next = rows[at + 1] || rows[at - 1]
      const nextToggle = next && next.querySelector('.read-toggle')
      if (nextToggle) nextToggle.focus()
      applyFilters()
    }
  })
}

if (subscribeBtn) {
  subscribeBtn.addEventListener('click', () => {
    const subscribed = subscribeBtn.getAttribute('aria-pressed') === 'true'
    const next = !subscribed
    subscribeBtn.setAttribute('aria-pressed', String(next))
    subscribeBtn.textContent = next ? 'Subscribed' : 'Subscribe'
    subscribeBtn.classList.toggle('btn-primary', !next)
    shell.dataset.subscribed = String(next)
    // Unsubscribing drops the feed's read marks, so a new subscription starts unread.
    if (!next) for (const card of document.querySelectorAll('.item')) showRead(card, false)
    applyFilters()
    if (window.location.protocol !== 'file:') {
      window.location.hash = command(next ? 'subscribe' : 'unsubscribe')
      history.replaceState(null, '', window.location.pathname + window.location.search)
    }
  })
}

const openArticleInSplit = (url) => {
  if (window.location.protocol === 'file:') {
    window.open(url, '_blank', 'noopener,noreferrer')
    return
  }
  window.location.assign(url)
}

// The text filter and the unread-only eye work together. Posts read while the
// list is in view stay until the next change here or until the list comes
// back into view, so a card never vanishes under the pointer.
const unreadToggle = document.getElementById('unread-toggle')
const noUnread = document.getElementById('no-unread')
const filterRows = Array.from(document.querySelectorAll('.item'))
// The card whose post the split beside the list shows. It stays listed while
// that split shows it, whatever else refilters the list.
let openCard = null
const reduceMotion = matchMedia('(prefers-reduced-motion: reduce)')
// A card fades out and its height closes before it is hidden, and opens again
// the other way, so nothing jumps. The page's first pass skips this.
const setRowHidden = (row, hide, animate) => {
  if (row._end) {
    row.removeEventListener('transitionend', row._end)
    row._end = null
  }
  if (!animate || reduceMotion.matches) {
    row.hidden = hide
    row.classList.remove('leaving')
    row.style.height = ''
    return
  }
  const onEnd = (event) => {
    if (event.target !== row || event.propertyName !== 'height') return
    row.removeEventListener('transitionend', onEnd)
    row._end = null
    row.style.height = ''
    if (hide) {
      row.hidden = true
      row.classList.remove('leaving')
    }
  }
  if (hide) {
    if (row.hidden) return
    row.style.height = row.offsetHeight + 'px'
    row.getBoundingClientRect()
    row.classList.add('leaving')
    row.style.height = '0px'
  } else {
    if (row.hidden) {
      row.hidden = false
      row.classList.add('leaving')
      row.style.height = '0px'
    } else if (!row.classList.contains('leaving')) {
      return
    }
    row.getBoundingClientRect()
    row.classList.remove('leaving')
    row.style.height = row.scrollHeight + 'px'
  }
  row._end = onEnd
  row.addEventListener('transitionend', onEnd)
}
// When many cards change at once, closing each one's height redoes the page
// layout every frame and stutters. The list fades out, changes and fades back
// in instead; a few cards still close one by one.
const itemList = document.querySelector('.item-list')
// The empty state's check, once mounted at the end of the script.
let caughtUp = null
const FEW_CHANGES = 6
let swapTimer = 0
const applyFilters = (animate = true) => {
  const q = filterInput ? filterInput.value.trim().toLowerCase() : ''
  const unreadOnly = shell.dataset.subscribed === 'true' && shell.dataset.unreadOnly === 'true'
  const wanted = filterRows.map((row) => {
    const hiddenAsRead = (unreadOnly || row._dismissed) && row.dataset.read === 'true' && row !== openCard
    return (!q || row.textContent.toLowerCase().includes(q)) && !hiddenAsRead
  })
  const changes = filterRows.filter((row, i) =>
    wanted[i] === (row.hidden || row.classList.contains('leaving'))).length
  if (animate && itemList && !reduceMotion.matches && changes > FEW_CHANGES) {
    clearTimeout(swapTimer)
    itemList.classList.add('swapping')
    swapTimer = setTimeout(() => {
      applyFilters(false)
      requestAnimationFrame(() => itemList.classList.remove('swapping'))
    }, 140)
    return
  }
  let shown = 0
  filterRows.forEach((row, i) => {
    setRowHidden(row, !wanted[i], animate)
    if (wanted[i]) shown++
  })
  if (noUnread) {
    const empty = unreadOnly && shown === 0
    if (empty && noUnread.hidden && caughtUp) caughtUp.start()
    noUnread.hidden = !empty
  }
}
if (filterInput) filterInput.addEventListener('input', () => applyFilters())
// The list comes back into view: the browser says its tab shows again after
// another tab or Space, or the post's pane closed beside it, or the page
// returns from the back-forward cache. Posts read meanwhile leave an
// unread-only list now. No timer, and nothing moves while the list stays in
// view. The page can't tell a return from the split flicker that opening a
// post causes, so the browser decides.
window.addEventListener('pageshow', (event) => {
  if (event.persisted) applyFilters()
})
document.addEventListener('myarc-list-in-view', () => applyFilters())
// The post's pane closed or another page replaced the split: the post no
// longer holds its card in the list.
document.addEventListener('myarc-post-closed', () => {
  openCard = null
  applyFilters()
})
if (unreadToggle) {
  unreadToggle.addEventListener('click', () => {
    const next = shell.dataset.unreadOnly !== 'true'
    shell.dataset.unreadOnly = String(next)
    // Showing all posts brings back the ones just marked read.
    if (!next) for (const row of filterRows) row._dismissed = false
    unreadToggle.setAttribute('aria-pressed', String(next))
    unreadToggle.title = next ? 'Showing unread posts only' : 'Showing all posts'
    tellBrowser('only-unread:' + (next ? '1' : '0'))
    applyFilters()
    if (readStatus) readStatus.textContent = next ? 'Showing unread posts only' : 'Showing all posts'
  })
}
applyFilters(false)

for (const card of document.querySelectorAll('.item-clickable')) {
  card.addEventListener('click', (event) => {
    if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey || event.button !== 0) {
      return
    }
    if (event.target.closest('.expand-btn, .prose a, button')) {
      return
    }
    const url = card.dataset.href
    if (!url) return
    event.preventDefault()
    // The browser marks the post read as it opens; show it here too, and keep
    // the card listed while the split shows its post.
    openCard = card
    if (shell.dataset.subscribed === 'true') showRead(card, true)
    openArticleInSplit(url)
  })
}

for (const btn of document.querySelectorAll('.expand-btn')) {
  const box = btn.previousElementSibling
  if (!box || !box.classList.contains('item-content')) continue
  if (box.scrollHeight <= box.clientHeight + 8) {
    box.dataset.fits = 'true'
    btn.hidden = true
    continue
  }
  btn.addEventListener('click', (event) => {
    event.stopPropagation()
    const expanded = box.dataset.expanded === 'true'
    box.dataset.expanded = String(!expanded)
    btn.setAttribute('aria-expanded', String(!expanded))
    btn.textContent = expanded ? 'Show more' : 'Show less'
  })
}

const backRow = document.getElementById('back-row')
const backBtn = document.getElementById('back-to-page')
if (backRow && backBtn && window.history.length > 1) {
  backRow.hidden = false
  backBtn.addEventListener('click', () => {
    window.location.hash = command('feed-back')
  })
}

const feedUpdatedBanner = document.getElementById('feed-updated-banner')
const feedUpdatedBtn = document.getElementById('feed-updated-btn')
if (feedUpdatedBanner && feedUpdatedBtn) {
  let reloadingFeed = false
  const showFeedUpdated = () => {
    if (reloadingFeed) return
    if (!feedUpdatedBanner.hidden && feedUpdatedBanner.classList.contains('is-visible')) return
    feedUpdatedBanner.hidden = false
    if (!reduceMotion.matches) feedUpdatedBanner.getBoundingClientRect()
    feedUpdatedBanner.classList.add('is-visible')
  }
  const finishReload = () => {
    feedUpdatedBanner.hidden = true
    window.location.reload()
  }
  document.addEventListener('myarc-feed-updated', showFeedUpdated)
  feedUpdatedBtn.addEventListener('click', () => {
    if (reloadingFeed) return
    reloadingFeed = true
    if (reduceMotion.matches) {
      feedUpdatedBanner.classList.remove('is-visible')
      finishReload()
      return
    }
    let done = false
    const onEnd = (event) => {
      if (event && (event.target !== feedUpdatedBanner || event.propertyName !== 'grid-template-rows')) return
      if (done) return
      done = true
      clearTimeout(fallback)
      feedUpdatedBanner.removeEventListener('transitionend', onEnd)
      finishReload()
    }
    const fallback = setTimeout(() => onEnd(null), 280)
    feedUpdatedBanner.addEventListener('transitionend', onEnd)
    feedUpdatedBanner.classList.remove('is-visible')
  })
}

const moreMenuBtn = document.getElementById('more-menu-btn')
const moreMenu = document.getElementById('more-menu')
const closeMoreMenu = () => {
  if (!moreMenu || !moreMenuBtn) return
  moreMenu.hidden = true
  moreMenuBtn.setAttribute('aria-expanded', 'false')
}

if (moreMenuBtn && moreMenu) {
  moreMenuBtn.addEventListener('click', (event) => {
    event.stopPropagation()
    const nextOpen = moreMenu.hidden
    moreMenu.hidden = !nextOpen
    moreMenuBtn.setAttribute('aria-expanded', String(nextOpen))
  })
  document.addEventListener('click', (event) => {
    if (!moreMenu.hidden && !moreMenu.contains(event.target) && event.target !== moreMenuBtn) {
      closeMoreMenu()
    }
  })
  document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && !moreMenu.hidden) {
      closeMoreMenu()
      moreMenuBtn.focus()
    }
  })
}

if (toggleRaw && feedView && rawView) {
  toggleRaw.addEventListener('click', () => {
    const showingRaw = !rawView.hidden
    rawView.hidden = showingRaw
    feedView.hidden = !showingRaw
    toggleRaw.setAttribute('aria-pressed', String(!showingRaw))
    closeMoreMenu()
  })
}

if (markAllRead) {
  markAllRead.addEventListener('click', () => {
    for (const card of document.querySelectorAll('.item')) {
      if (card.dataset.read !== 'true') showRead(card, true)
    }
    tellBrowser('mark-all-read')
    if (readStatus) readStatus.textContent = 'Marked all as read'
    applyFilters()
    closeMoreMenu()
  })
}

if (toggleCookies) {
  toggleCookies.addEventListener('click', () => {
    const next = toggleCookies.getAttribute('aria-pressed') !== 'true'
    toggleCookies.setAttribute('aria-pressed', String(next))
    tellBrowser('refuse-cookies:' + (next ? '1' : '0'))
    closeMoreMenu()
  })
}

if (copyUrl) {
  copyUrl.addEventListener('click', async () => {
    const url = copyUrl.dataset.url || window.location.href
    const label = copyUrl.querySelector('.menu-item-label') || copyUrl
    try {
      if (window.location.protocol === 'file:') {
        await navigator.clipboard.writeText(url)
      } else {
        tellBrowser('copy-url')
      }
      const prev = label.textContent
      label.textContent = 'Copied'
      setTimeout(() => {
        label.textContent = prev
        closeMoreMenu()
      }, 900)
    } catch {
      label.textContent = 'Copy failed'
    }
  })
}

// Glass tubes and spheres drawn with WebGL2, shared by the header's RSS mark
// and the caught-up check. A part draws only up to `reveal` along its length.
const vAdd = (a, b, s = 1) => [a[0] + b[0] * s, a[1] + b[1] * s, a[2] + b[2] * s]
const vSub = (a, b) => vAdd(a, b, -1)
const vNorm = (a) => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0] / l, a[1] / l, a[2] / l] }
const vCross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
const brandPal = [[1, .40, .70], [.90, .36, .86], [.70, .36, .98], [.46, .40, 1], [.28, .52, 1], [.12, .72, 1], [.35, .84, .98], [.75, .90, 1]]

const glassTube = (pts, a, b, closed, scales, face, pal, kind, tmin = 0, tmax = 1) => {
  const rings = [], n = pts.length
  const frame = (i) => {
    const p0 = pts[closed ? (i + n - 1) % n : Math.max(0, i - 1)]
    const p1 = pts[closed ? (i + 1) % n : Math.min(n - 1, i + 1)]
    const t = vNorm(vSub(p1, p0)), B = vNorm(vCross(t, face)), N = vCross(B, t)
    return {
      t, B, N, c: pts[i],
      a: a * (scales?.[i]?.[0] ?? 1),
      b: b * (scales?.[i]?.[1] ?? 1),
      s: 1, k: 0,
      u: tmin + (tmax - tmin) * (i / Math.max(1, n - 1)),
    }
  }
  const cap = (i, sign, u) => Array.from({ length: 10 }, (_, j) => {
    const f = frame(i), q = (j + 1) * Math.PI / 20
    return { ...f, u, c: vAdd(f.c, f.t, sign * f.a * Math.sin(q)), s: Math.cos(q), k: sign * Math.sin(q) }
  })
  if (!closed) rings.push(...cap(0, -1, tmin).reverse())
  for (let i = 0; i < n + (closed ? 1 : 0); i++) rings.push(frame(i % n))
  if (!closed) rings.push(...cap(n - 1, 1, tmax))
  const v = [], idx = []
  rings.forEach((r, i) => {
    for (let j = 0; j <= 36; j++) {
      const q = j * Math.PI / 18, cs = Math.cos(q), sn = Math.sin(q)
      const p = vAdd(vAdd(r.c, r.N, r.a * cs * r.s), r.B, r.b * sn * r.s)
      const nr = vNorm(vAdd(vNorm(vAdd(r.N.map((x) => x * r.b * cs), r.B, r.a * sn)).map((x) => x * Math.sqrt(1 - r.k * r.k)), r.t, r.k))
      v.push(...p, ...nr, r.u)
      if (i < rings.length - 1 && j < 36) {
        const k = i * 37 + j
        idx.push(k, k + 1, k + 37, k + 37, k + 1, k + 38)
      }
    }
  })
  return { v, idx, pal, kind }
}

const glassSphere = (c, r, pal, kind, t = .05) => {
  const v = [], idx = []
  for (let i = 0; i <= 28; i++) for (let j = 0; j <= 40; j++) {
    const a = i * Math.PI / 28, b = j * Math.PI / 20
    const n = [Math.sin(a) * Math.cos(b), Math.cos(a), Math.sin(a) * Math.sin(b)]
    v.push(...vAdd(c, n, r), ...n, t)
    if (i < 28 && j < 40) {
      const k = i * 41 + j
      idx.push(k, k + 1, k + 41, k + 41, k + 1, k + 42)
    }
  }
  return { v, idx, pal, kind }
}

const arcPoints = (radius, start, end, cx, cy, z, segments = 72) =>
  Array.from({ length: segments + 1 }, (_, i) => {
    const t = start + (end - start) * (i / segments)
    return [cx + radius * Math.cos(t), cy + radius * Math.sin(t), z]
  })

const GLASS_VS = '#version 300 es\n' +
  'in vec3 p,n;in float u;uniform mat3 rot;uniform float scale;out vec3 P,N,O;out float U;' +
  'void main(){O=p;U=u;P=rot*(p*scale);N=rot*n;float d=5.-P.z;gl_Position=vec4(P.xy*2.85,(d-3.)/6.*d,d);}'
const GLASS_FS = '#version 300 es\nprecision highp float;\n' +
  'in vec3 P,N,O;in float U;uniform vec3 pal[8];uniform float kind;uniform float alphaMul;uniform float reveal;out vec4 outColor;' +
  'vec3 palSample(float t){t=clamp(t,0.,1.)*7.;int i=int(min(floor(t),6.));return mix(pal[i],pal[i+1],smoothstep(0.,1.,t-float(i)));}' +
  'void main(){' +
  '  if(U>reveal)discard;' +
  '  vec3 base=palSample(U);' +
  '  vec3 n=normalize(N),v=normalize(vec3(0,0,5)-P),L=normalize(vec3(-.45,.8,.65));' +
  '  float nv=max(dot(n,v),0.),d=dot(n,L)*.5+.5,fr=pow(1.-nv,2.2);' +
  '  vec3 col=base*(.56+.58*d*d);' +
  '  col=mix(col,base*base*1.1,(1.-d)*.35);' +
  '  col=mix(col,mix(base,vec3(1),.74),fr*.64);' +
  '  col+=pow(max(dot(n,normalize(L+v)),0.),28.)*.16;' +
  '  if(kind>.5){' +
  '    float edge=pow(1.-abs(dot(n,v)),2.4);' +
  '    float spec=pow(max(dot(n,normalize(L+v)),0.),56.);' +
  '    vec3 glass=mix(base,vec3(.98,.985,1.),.34+edge*.22);' +
  '    outColor=vec4(glass+spec*.35, clamp(alphaMul*(.20+edge*.42+spec*.24),0.,.96));' +
  '  } else {' +
  '    outColor=vec4(col,1.);' +
  '  }' +
  '}'


const glassScene = (canvas, objects) => {
  const gl = canvas.getContext('webgl2', { alpha: true, antialias: true, preserveDrawingBuffer: true })
  if (!gl) return null

  const program = gl.createProgram()
  for (const [type, src] of [[gl.VERTEX_SHADER, GLASS_VS], [gl.FRAGMENT_SHADER, GLASS_FS]]) {
    const s = gl.createShader(type)
    gl.shaderSource(s, src)
    gl.compileShader(s)
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) return null
    gl.attachShader(program, s)
  }
  gl.linkProgram(program)
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) return null
  gl.useProgram(program)

  const meshes = objects.map((m) => {
    const vao = gl.createVertexArray()
    gl.bindVertexArray(vao)
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer())
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(m.v), gl.STATIC_DRAW)
    for (const [name, size, off] of [['p', 3, 0], ['n', 3, 12], ['u', 1, 24]]) {
      const loc = gl.getAttribLocation(program, name)
      gl.enableVertexAttribArray(loc)
      gl.vertexAttribPointer(loc, size, gl.FLOAT, false, 28, off)
    }
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, gl.createBuffer())
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, new Uint16Array(m.idx), gl.STATIC_DRAW)
    return { ...m, vao }
  })

  const ux = gl.getUniformLocation(program, 'rot')
  const us = gl.getUniformLocation(program, 'scale')
  const up = gl.getUniformLocation(program, 'pal[0]')
  const uk = gl.getUniformLocation(program, 'kind')
  const ua = gl.getUniformLocation(program, 'alphaMul')
  const ur = gl.getUniformLocation(program, 'reveal')
  const palData = new Float32Array(brandPal.flat())

  const render = ({ x = 0, y = 0, scale = 1, reveal = 2 } = {}) => {
    const dpr = Math.min((devicePixelRatio || 1) * 2, 4)
    const size = Math.round(canvas.clientWidth * dpr)
    if (!size) return
    if (canvas.width !== size || canvas.height !== size) canvas.width = canvas.height = size
    gl.viewport(0, 0, size, size)
    gl.clearColor(0, 0, 0, 0)
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT)
    gl.enable(gl.DEPTH_TEST)
    const c = Math.cos(y), s = Math.sin(y), a = Math.cos(x), b = Math.sin(x)
    gl.useProgram(program)
    gl.uniformMatrix3fv(ux, false, [c, b * s, -a * s, 0, a, b, s, -b * c, a * c])
    gl.uniform1f(us, scale)
    gl.uniform3fv(up, palData)
    gl.uniform1f(ua, .90)
    gl.uniform1f(ur, reveal)
    gl.enable(gl.BLEND)
    gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ONE, gl.ONE_MINUS_SRC_ALPHA)
    gl.depthMask(false)
    gl.enable(gl.CULL_FACE)
    for (const m of meshes) {
      gl.uniform1f(uk, m.kind)
      gl.bindVertexArray(m.vao)
      gl.cullFace(gl.FRONT)
      gl.drawElements(gl.TRIANGLES, m.idx.length, gl.UNSIGNED_SHORT, 0)
      gl.cullFace(gl.BACK)
      gl.drawElements(gl.TRIANGLES, m.idx.length, gl.UNSIGNED_SHORT, 0)
    }
    gl.disable(gl.CULL_FACE)
    gl.depthMask(true)
  }

  return render
}

const mountRssLogo = (button, canvas) => {
  const center = [-.55, -.58, 0]
  const render = glassScene(canvas, [
    glassSphere(center, .24, brandPal, 1, .02),
    glassTube(arcPoints(.76, 0, Math.PI / 2, center[0], center[1], 0, 64), .18, .18, false, null, [0, 0, 1], brandPal, 1, .12, .55),
    glassTube(arcPoints(1.42, 0, Math.PI / 2, center[0], center[1], 0, 72), .20, .20, false, null, [0, 0, 1], brandPal, 1, .36, 1.0),
  ])
  if (!render) return null
  const still = matchMedia('(prefers-reduced-motion: reduce)').matches
  const pose = { x: 0, y: 0, scale: 1 }
  let raf = 0, anim = null, mode = 0
  const draw = () => render(pose)

  const easeOutBack = (t) => 1 + 2.1 * Math.pow(t - 1, 3) + 1.1 * Math.pow(t - 1, 2)
  const easeInOut = (t) => t < .5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2

  const tick = (now) => {
    raf = 0
    if (!anim) return
    const p = Math.min((now - anim.t0) / anim.dur, 1)
    if (anim.kind === 0) {
      pose.y = Math.PI * 2 * easeOutBack(p)
      pose.x = .28 * Math.sin(Math.PI * p)
      pose.scale = 1 + .08 * Math.sin(Math.PI * p)
    } else {
      pose.y = -Math.PI * 2 * easeInOut(p)
      pose.x = Math.PI * 2 * easeInOut(p) * .25 * Math.sin(Math.PI * p)
      pose.scale = 1 + .12 * Math.sin(Math.PI * 2 * p) * (1 - p)
    }
    draw()
    if (p < 1) {
      raf = requestAnimationFrame(tick)
    } else {
      anim = null
      pose.x = 0
      pose.y = 0
      pose.scale = 1
      draw()
    }
  }

  const play = () => {
    if (still) return
    anim = { kind: mode++ % 2, t0: performance.now(), dur: 980 }
    if (!raf) raf = requestAnimationFrame(tick)
  }

  button.addEventListener('click', play)
  new ResizeObserver(draw).observe(canvas)
  draw()
  return { play }
}

// The check as one tube: a short stroke down, a rounded corner, a long stroke
// up, sampled evenly so it draws at an even speed.
const checkPoints = () => {
  const a = [-.95, .02], c = [-.32, -.62], b = [1.02, .78], r = .34
  const lerp = (p, q, t) => [p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t]
  const p1 = lerp(c, a, r / Math.hypot(a[0] - c[0], a[1] - c[1]))
  const p2 = lerp(c, b, r / Math.hypot(b[0] - c[0], b[1] - c[1]))
  const pts = []
  const push = (p) => pts.push([(p[0] - .035) * 1.2, (p[1] - .08) * 1.2, 0])
  const line = (p, q) => {
    const n = Math.max(1, Math.round(Math.hypot(q[0] - p[0], q[1] - p[1]) / .03))
    for (let i = 0; i < n; i++) push(lerp(p, q, i / n))
  }
  line(a, p1)
  for (let i = 0; i < 16; i++) {
    const t = i / 16
    push(lerp(lerp(p1, c, t), lerp(c, p2, t), t))
  }
  line(p2, b)
  push(b)
  return pts
}

// The caught-up check floats while the empty list shows. Each click plays the
// next of three moves: a spin, a pop, a flip.
const mountCaughtUp = (button, canvas) => {
  const render = glassScene(canvas, [
    glassTube(checkPoints(), .2, .2, false, null, [0, 0, 1], brandPal, 1, 0, 1),
  ])
  if (!render) return null
  const still = matchMedia('(prefers-reduced-motion: reduce)').matches
  const pose = { x: 0, y: 0, scale: 1, reveal: 2 }
  const easeOut = (t) => 1 - Math.pow(1 - t, 3)
  const easeOutBack = (t) => 1 + 2.1 * Math.pow(t - 1, 3) + 1.1 * Math.pow(t - 1, 2)
  let raf = 0, anim = null, mode = 0, floatFrom = 0

  const tick = (now) => {
    raf = 0
    // Stop while the empty state is hidden; start() wakes it again.
    if (!canvas.clientWidth) return
    const f = (now - floatFrom) / 1000
    // A small tilt and a slow bob.
    pose.x = .06 * Math.sin(f * 1.3)
    pose.y = .12 * Math.sin(f * .9)
    pose.scale = 1
    canvas.style.transform = `translateY(${(-4 * Math.sin(f * 1.6)).toFixed(2)}px)`
    pose.reveal = 2
    if (anim) {
      const p = Math.min((now - anim.t0) / anim.dur, 1)
      if (anim.kind === 'pop') {
        pose.scale = 1 + .18 * Math.sin(Math.PI * p) * (1 - p * .4)
        pose.x += .25 * Math.sin(Math.PI * 2 * p) * (1 - p)
      } else if (anim.kind === 'spin') {
        pose.y += Math.PI * 2 * easeOutBack(p)
      } else {
        pose.x += Math.PI * 2 * easeOut(p)
        pose.scale = 1 + .2 * Math.sin(Math.PI * p)
      }
      if (p >= 1) anim = null
    }
    render(pose)
    raf = requestAnimationFrame(tick)
  }

  const run = (kind, dur) => {
    if (still) {
      render(pose)
      return
    }
    anim = { kind, t0: performance.now(), dur }
    if (!raf) raf = requestAnimationFrame(tick)
  }
  const start = () => {
    floatFrom = performance.now()
    if (still) {
      render(pose)
      return
    }
    if (!raf) raf = requestAnimationFrame(tick)
  }
  const moves = [['spin', 1000], ['pop', 700], ['flip', 900]]
  button.addEventListener('click', () => run(...moves[mode++ % moves.length]))
  new ResizeObserver(() => render(pose)).observe(canvas)
  return { start }
}

const caughtUpBtn = document.getElementById('caught-up-art')
const caughtUpCanvas = document.getElementById('caught-up-canvas')
if (caughtUpBtn && caughtUpCanvas) {
  try {
    caughtUp = mountCaughtUp(caughtUpBtn, caughtUpCanvas)
    if (caughtUp) {
      caughtUpBtn.classList.add('is-live')
      if (noUnread && !noUnread.hidden) caughtUp.start()
    }
  } catch {
    // Keep the SVG check when WebGL2 is unavailable.
  }
}

const logoBtn = document.getElementById('rss-logo')
const logoCanvas = document.getElementById('rss-logo-canvas')
if (logoBtn && logoCanvas) {
  try {
    if (mountRssLogo(logoBtn, logoCanvas)) logoBtn.classList.add('is-live')
  } catch {
    // Keep SVG fallback when WebGL2 is unavailable.
  }
}
"#;

#[cfg(test)]
mod tests {
    use super::*;
    use crate::parse_feed;

    const RSS: &str = r#"<rss version="2.0"><channel><title>Blog</title><item><guid>p1</guid><title>One</title><link>https://example.test/1</link></item><item><guid>p"2</guid><title>Two</title><link>https://example.test/2</link></item><item><guid>p3</guid><title>Three</title></item></channel></rss>"#;

    fn render(options: &RenderOptions) -> String {
        let feed = parse_feed(RSS.as_bytes(), Some("https://example.test/rss")).unwrap();
        render_viewer_html(&feed, RSS, options)
    }

    #[test]
    fn read_items_render_pressed_with_a_mark_as_unread_label() {
        let html = render(&RenderOptions {
            show_subscribe_slot: true,
            is_subscribed: true,
            read_ids: vec!["p1".into(), "p\"2".into()],
            unread_only: false,
            command_token: String::new(),
            refuse_cookie_banners: false,
        });
        assert!(
            html.contains(
                "<div class=\"shell\" data-subscribed=\"true\" data-unread-only=\"false\">"
            )
        );
        assert!(html.contains("data-id=\"p1\" data-read=\"true\""));
        // The ID is escaped in the attribute, and matched before escaping.
        assert!(html.contains("data-id=\"p&quot;2\" data-read=\"true\""));
        assert!(html.contains("data-id=\"p3\" data-read=\"false\""));
        assert_eq!(
            html.matches("aria-pressed=\"true\" aria-label=\"Mark as unread\"")
                .count(),
            2
        );
        assert_eq!(
            html.matches("aria-pressed=\"false\" aria-label=\"Mark as read\"")
                .count(),
            1
        );
        assert!(html.contains("id=\"read-status\" class=\"sr-only\" role=\"status\""));
    }

    #[test]
    fn the_last_update_shows_a_tick_and_a_two_digit_year() {
        let atom = r#"<feed xmlns="http://www.w3.org/2005/Atom"><title>Blog</title><updated>2026-11-28T12:00:00Z</updated><entry><id>a</id><title>One</title></entry></feed>"#;
        let feed = parse_feed(atom.as_bytes(), None).unwrap();
        let html = render_viewer_html(&feed, atom, &RenderOptions::default());
        assert!(html.contains("<span title=\"Updated 28 Nov 2026\">"));
        assert!(
            html.contains(
                "&#10003;</span> <span class=\"sr-only\">Updated </span>28 Nov 26</span>"
            )
        );
        assert_eq!(short_year("28 Nov 2026"), "28 Nov 26");
        assert_eq!(short_year("soon"), "soon");
        assert_eq!(short_year("Nov 20x6"), "Nov 20x6");
    }

    #[test]
    fn the_command_token_goes_on_the_shell_and_into_every_command() {
        let html = render(&RenderOptions {
            command_token: "0123abcd".into(),
            ..RenderOptions::default()
        });
        assert!(html.contains("data-unread-only=\"false\" data-token=\"0123abcd\">"));
        assert!(html.contains("'#myarc-' + (shell.dataset.token || '') + '-' + message"));
        assert!(!html.contains("'#myarc-subscribe'"));
        assert!(!html.contains("'myarc-feed-back'"));
    }

    #[test]
    fn unsubscribed_feeds_start_every_item_unread() {
        let html = render(&RenderOptions::default());
        assert!(html.contains(
            "<div class=\"shell\" data-subscribed=\"false\" data-unread-only=\"false\">"
        ));
        assert_eq!(html.matches("data-read=\"false\">").count(), 3);
        assert!(!html.contains("data-read=\"true\">"));
    }

    #[test]
    fn the_eye_toggle_shows_for_subscribed_feeds_and_starts_as_stored() {
        let html = render(&RenderOptions {
            show_subscribe_slot: true,
            is_subscribed: true,
            unread_only: true,
            ..RenderOptions::default()
        });
        assert!(html.contains("data-unread-only=\"true\""));
        assert!(html.contains(
            "aria-label=\"Unread only\" aria-pressed=\"true\" title=\"Showing unread posts only\""
        ));
        assert!(html.contains("id=\"no-unread\" hidden"));
        let html = render(&RenderOptions {
            show_subscribe_slot: true,
            is_subscribed: true,
            ..RenderOptions::default()
        });
        assert!(html.contains("data-unread-only=\"false\""));
        assert!(html.contains("aria-pressed=\"false\" title=\"Showing all posts\""));
        // A feed that isn't subscribed has no read state, so no unread-only list.
        let html = render(&RenderOptions {
            unread_only: true,
            ..RenderOptions::default()
        });
        assert!(html.contains("data-unread-only=\"false\""));
    }

    #[test]
    fn the_more_menu_holds_a_cookie_banner_toggle_that_starts_as_stored() {
        let html = render(&RenderOptions {
            refuse_cookie_banners: true,
            ..RenderOptions::default()
        });
        assert!(html.contains("id=\"toggle-cookies\""));
        assert!(html.contains(
            "aria-pressed=\"true\"><span class=\"menu-item-icon\" aria-hidden=\"true\">"
        ));
        assert!(
            html.contains("<span class=\"menu-item-label\">Refuse cookie banners</span></button>")
        );
        assert!(html.contains("tellBrowser('refuse-cookies:' + (next ? '1' : '0'))"));
        let html = render(&RenderOptions::default());
        assert!(html.contains(
            "aria-pressed=\"false\"><span class=\"menu-item-icon\" aria-hidden=\"true\">"
        ));
    }

    #[test]
    fn the_more_menu_rows_have_decorative_icons_and_do_not_wrap() {
        let html = render(&RenderOptions::default());
        assert_eq!(
            html.matches("<span class=\"menu-item-icon\" aria-hidden=\"true\">")
                .count(),
            4
        );
        assert!(html.contains("<span class=\"menu-item-label\">Mark all as read</span>"));
        assert!(html.contains("<span class=\"menu-item-label\">Copy feed URL</span>"));
        assert!(html.contains("<span class=\"menu-item-label\">Raw source</span>"));
        assert!(html.contains("<span class=\"menu-item-label\">Refuse cookie banners</span>"));
        assert!(html.contains("white-space: nowrap;"));
    }

    #[test]
    fn an_unread_only_list_refilters_when_it_comes_back_into_view() {
        let html = render(&RenderOptions::default());
        assert!(html.contains("window.addEventListener('pageshow'"));
        assert!(
            html.contains("document.addEventListener('myarc-list-in-view', () => applyFilters())")
        );
        // No timer drives it.
        assert!(!html.contains("setInterval"));
    }

    #[test]
    fn leaving_cards_fade_and_close_instead_of_vanishing() {
        let html = render(&RenderOptions::default());
        assert!(html.contains(".item.leaving {"));
        assert!(html.contains("height 220ms ease"));
        assert!(html.contains("'transitionend'"));
        // The page's own first pass hides at once.
        assert!(html.contains("applyFilters(false)"));
        assert!(html.contains("reduceMotion.matches"));
    }

    #[test]
    fn the_post_open_beside_the_list_holds_its_card() {
        let html = render(&RenderOptions::default());
        assert!(html.contains("let openCard = null"));
        assert!(html.contains("row !== openCard"));
        assert!(html.contains("openCard = card"));
        // Only the browser's word that the pane closed lets it go.
        assert!(html.contains("document.addEventListener('myarc-post-closed'"));
    }

    #[test]
    fn reloads_suppress_slide_in_and_updates_show_refresh_pill() {
        let html = render(&RenderOptions::default());
        assert!(html.contains(".is-reload .shell {"));
        assert!(html.contains("type==='reload'"));
        assert!(html.contains("id=\"feed-updated-banner\""));
        assert!(html.contains(".feed-updated-banner.is-visible {"));
        assert!(html.contains("grid-template-rows 240ms cubic-bezier(0.22, 1, 0.36, 1)"));
        assert!(html.contains("document.addEventListener('myarc-feed-updated'"));
    }
}
