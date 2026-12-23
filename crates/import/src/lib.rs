#![forbid(unsafe_code)]

//! Readers for exports from other browsers and the mapping into the workspace
//! model. Readers turn untrusted bytes into a typed report; the mapping previews
//! and writes that report into a `myarc_workspace::Workspace`. Neither opens tabs
//! or fetches URLs. `bookmarks_html` goes the other way and writes Favorites and
//! Pins as a bookmarks file other browsers import. The only dependency is
//! `myarc-workspace` and `serde_json`.

pub mod arc_markdown;
pub mod arc_report;
#[cfg(feature = "arc-sidebar")]
pub mod arc_sidebar;
pub mod arc_workspace;
#[cfg(feature = "arc-sidebar")]
pub mod backup_export;
pub mod bookmarks_html;
pub mod browsers;
#[cfg(feature = "dia")]
pub mod dia;
pub mod firefox;
pub mod netscape_bookmarks;
pub mod safari;
