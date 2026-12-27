//! Where Folder Sync keeps its files: which folder is the default, and whether
//! a folder is safe to use.
//!
//! On macOS the default is a plain iCloud Drive folder, which needs no app on
//! another device and no entitlement. The iPadOS app reads its own iCloud
//! container instead, so a Mac that already has myArc files there keeps using
//! it. Linux has no default: the user picks a folder that Syncthing, Dropbox,
//! Nextcloud or the like keeps in sync.

#![forbid(unsafe_code)]

use std::fs;
use std::path::{Path, PathBuf};

use crate::icloud_mirror::{MirrorSyncError, PROFILES_DIR, refuse_symlink};
use crate::json_codec::FILE_NAME;

/// The iPadOS app's iCloud container, as its folder is named on disk.
const ICLOUD_CONTAINER_DIR: &str = "iCloud~dev~myarc~browser";
/// The folder Finder shows as iCloud Drive.
const ICLOUD_DRIVE_DIR: &str = "com~apple~CloudDocs";
/// Holds every iCloud container, inside `~/Library`.
const MOBILE_DOCUMENTS_DIR: &str = "Mobile Documents";
/// The default folder's name inside iCloud Drive.
const DEFAULT_DIR: &str = "myArc";

/// The folder used until the user picks one, or `None` off macOS or when
/// `HOME` is unset. It may not exist yet.
pub fn default_folder() -> Option<PathBuf> {
    if !cfg!(target_os = "macos") {
        return None;
    }
    let home = std::env::var_os("HOME").filter(|home| !home.is_empty())?;
    let library = PathBuf::from(home).join("Library");
    Some(default_in(&library.join(MOBILE_DOCUMENTS_DIR)))
}

fn default_in(mobile_documents: &Path) -> PathBuf {
    let container = mobile_documents
        .join(ICLOUD_CONTAINER_DIR)
        .join("Documents");
    let used = [PROFILES_DIR, FILE_NAME]
        .iter()
        .any(|name| fs::symlink_metadata(container.join(name)).is_ok());
    if used {
        container
    } else {
        mobile_documents.join(ICLOUD_DRIVE_DIR).join(DEFAULT_DIR)
    }
}

/// The folder to use when the user picks `path`. The iPadOS container keeps
/// its files in `Documents`, so picking the container itself means that.
pub fn normalize(path: &Path) -> PathBuf {
    let path: PathBuf = path.components().collect();
    if path.ends_with(ICLOUD_CONTAINER_DIR) {
        path.join("Documents")
    } else {
        path
    }
}

/// Whether `path` is inside iCloud's folders.
pub(crate) fn is_icloud(path: &Path) -> bool {
    path.components()
        .any(|part| part.as_os_str() == MOBILE_DOCUMENTS_DIR)
}

/// Checks that `folder` can be synced with. A missing folder is an error rather
/// than created, because an unmounted drive must not turn into a new, empty
/// folder. Only iCloud's own folders are created on first use.
pub fn check(folder: &Path) -> Result<(), MirrorSyncError> {
    if !folder.is_absolute() {
        return Err(MirrorSyncError::FolderNotAbsolute(folder.to_path_buf()));
    }
    refuse_symlink(folder)?;
    match fs::metadata(folder) {
        Ok(metadata) if metadata.is_dir() => return Ok(()),
        Ok(_) => {
            return Err(MirrorSyncError::Invalid {
                path: folder.to_path_buf(),
                reason: String::from("not a folder"),
            });
        }
        Err(_) => {}
    }
    if !is_icloud(folder) {
        return Err(MirrorSyncError::FolderMissing(folder.to_path_buf()));
    }
    let drive = folder
        .ancestors()
        .find(|dir| dir.file_name().is_some_and(|name| name == ICLOUD_DRIVE_DIR));
    match drive {
        Some(drive) if !drive.is_dir() => {
            Err(MirrorSyncError::ICloudUnavailable(drive.to_path_buf()))
        }
        Some(drive) if folder != drive.join(DEFAULT_DIR) => {
            Err(MirrorSyncError::FolderMissing(folder.to_path_buf()))
        }
        _ => Ok(()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicUsize, Ordering};

    struct Root(PathBuf);

    impl Root {
        fn new() -> Self {
            static NEXT: AtomicUsize = AtomicUsize::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let root =
                std::env::temp_dir().join(format!("myarc-sync-folder-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&root);
            fs::create_dir_all(&root).unwrap();
            Self(root)
        }
    }

    impl Drop for Root {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn plain_icloud_drive_is_the_default_until_the_ipad_container_is_in_use() {
        let root = Root::new();
        let mobile = root.0.join(MOBILE_DOCUMENTS_DIR);
        let plain = mobile.join("com~apple~CloudDocs/myArc");
        let container = mobile.join("iCloud~dev~myarc~browser/Documents");
        assert_eq!(default_in(&mobile), plain);
        // An empty container holds nothing to stay compatible with.
        fs::create_dir_all(&container).unwrap();
        assert_eq!(default_in(&mobile), plain);

        fs::write(container.join(FILE_NAME), b"{}").unwrap();
        assert_eq!(default_in(&mobile), container);
        fs::remove_file(container.join(FILE_NAME)).unwrap();
        fs::create_dir_all(container.join(PROFILES_DIR)).unwrap();
        assert_eq!(default_in(&mobile), container);
    }

    #[test]
    fn only_macos_has_a_default() {
        let default = default_folder();
        if cfg!(target_os = "macos") {
            assert!(is_icloud(&default.expect("HOME is set")));
        } else {
            assert_eq!(default, None);
        }
    }

    #[test]
    fn picking_the_ipad_container_means_its_documents() {
        let container = Path::new("/h/Library/Mobile Documents/iCloud~dev~myarc~browser");
        assert_eq!(normalize(container), container.join("Documents"));
        assert_eq!(
            normalize(&container.join("Documents")),
            container.join("Documents")
        );
        assert_eq!(normalize(Path::new("/h/Sync/")), Path::new("/h/Sync"));
    }

    #[test]
    fn a_missing_folder_is_an_error_unless_icloud_makes_it() {
        let root = Root::new();
        assert!(check(&root.0).is_ok());
        assert!(matches!(
            check(&root.0.join("unmounted")),
            Err(MirrorSyncError::FolderMissing(_))
        ));
        assert!(matches!(
            check(Path::new("Sync")),
            Err(MirrorSyncError::FolderNotAbsolute(_))
        ));
        fs::write(root.0.join("file"), b"").unwrap();
        assert!(matches!(
            check(&root.0.join("file")),
            Err(MirrorSyncError::Invalid { .. })
        ));

        let drive = root.0.join(MOBILE_DOCUMENTS_DIR).join(ICLOUD_DRIVE_DIR);
        assert!(matches!(
            check(&drive.join(DEFAULT_DIR)),
            Err(MirrorSyncError::ICloudUnavailable(_))
        ));
        fs::create_dir_all(&drive).unwrap();
        assert!(check(&drive.join(DEFAULT_DIR)).is_ok());
        assert!(matches!(
            check(&drive.join("Deleted")),
            Err(MirrorSyncError::FolderMissing(_))
        ));
    }

    #[cfg(unix)]
    #[test]
    fn a_symlinked_folder_is_refused() {
        let root = Root::new();
        let real = root.0.join("real");
        fs::create_dir_all(&real).unwrap();
        let link = root.0.join("link");
        std::os::unix::fs::symlink(&real, &link).unwrap();
        for path in [link.clone(), link.join("")] {
            assert!(matches!(check(&path), Err(MirrorSyncError::Symlink(_))));
        }
    }
}
