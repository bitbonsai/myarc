//! Writes the workspace file so a crash or a killed process never leaves a
//! partial one in its place. The adapter encodes the file; this module only
//! moves bytes.
//!
//! A save writes the whole file to a new, uniquely named `<file>.<token>.tmp`
//! that only the user can read, keeps the current file as
//! `<file>.bak` and renames the temporary file over the current one. A rename
//! within a directory is atomic, so the file on disk is always one complete
//! generation, the old one or the new one. Once `write` returns, the bytes are
//! in the kernel: a process kill after that, even a SIGKILL, keeps them.
//!
//! `write` does not wait for the disk, which takes milliseconds on macOS. The
//! adapter calls `sync` afterwards off the UI thread to flush the file and its
//! directory. Until that returns, a power loss can lose the newest generation;
//! the adapter then falls back to the backup when the file fails to decode.
//!
//! A crash can leave a temporary file behind. No later save opens it; `sync`
//! removes it once it is an hour old.
//!
//! `set_aside` moves a file that failed to decode to `<file>.corrupt`, so a
//! later save cannot turn it into the backup and the user can still recover it.

use std::collections::hash_map::RandomState;
use std::ffi::OsString;
use std::fs::{self, File, OpenOptions};
use std::hash::{BuildHasher, Hasher};
use std::io::{self, ErrorKind, Write};
use std::path::{Path, PathBuf};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

const TEMP_SUFFIX: &str = ".tmp";

/// How old a temporary file must be before `sync` treats it as a crash's
/// leftover rather than another save in progress.
const STALE_TEMP_AGE: Duration = Duration::from_secs(60 * 60);

/// Length of a [`unique_token`].
const TOKEN_LEN: usize = 33;

pub(crate) fn sibling(path: &Path, suffix: &str) -> PathBuf {
    let mut name = OsString::from(path.as_os_str());
    name.push(suffix);
    PathBuf::from(name)
}

/// Where `write` keeps the generation before the current one.
pub fn backup_path(path: &Path) -> PathBuf {
    sibling(path, ".bak")
}

/// Where `set_aside` moves a file that failed to decode.
pub fn aside_path(path: &Path) -> PathBuf {
    sibling(path, ".corrupt")
}

/// A name part no other process picks: the time, so later tokens sort later,
/// then 64 random bits, both in fixed-width hex.
pub(crate) fn unique_token() -> String {
    let nanos = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |elapsed| elapsed.as_nanos() as u64);
    let random = RandomState::new().build_hasher().finish();
    format!("{nanos:016x}-{random:016x}")
}

/// Whether `text` has the exact shape [`unique_token`] writes.
pub(crate) fn is_token(text: &str) -> bool {
    text.len() == TOKEN_LEN
        && text.bytes().enumerate().all(|(index, byte)| match index {
            16 => byte == b'-',
            _ => matches!(byte, b'0'..=b'9' | b'a'..=b'f'),
        })
}

/// Creates `path` for writing, readable by the user alone. Fails when anything
/// is already there, a symlink included, so it never writes through one.
pub(crate) fn create_private(path: &Path) -> io::Result<File> {
    let mut options = OpenOptions::new();
    options.write(true).create_new(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.mode(0o600);
    }
    options.open(path)
}

/// Creates a uniquely named temporary file next to `path`.
fn create_temp(path: &Path) -> io::Result<(PathBuf, File)> {
    let temp = sibling(path, &format!(".{}{TEMP_SUFFIX}", unique_token()));
    let file = create_private(&temp)?;
    Ok((temp, file))
}

/// Writes `bytes` to a new temporary file next to `path`, ready to rename over
/// it, and flushes it to the disk when `durable`. Leaves nothing on failure.
pub(crate) fn write_temp(path: &Path, bytes: &[u8], durable: bool) -> io::Result<PathBuf> {
    let (temp, mut file) = create_temp(path)?;
    let written = file
        .write_all(bytes)
        .and_then(|()| if durable { file.sync_all() } else { Ok(()) });
    match written {
        Ok(()) => Ok(temp),
        Err(error) => {
            let _ = fs::remove_file(&temp);
            Err(error)
        }
    }
}

/// The directory holding `path`.
pub(crate) fn parent_dir(path: &Path) -> &Path {
    match path.parent() {
        Some(dir) if !dir.as_os_str().is_empty() => dir,
        _ => Path::new("."),
    }
}

/// Flushes the directory holding `path`, which makes renames in it durable.
/// Only Unix can open a directory to do so.
pub(crate) fn sync_dir(path: &Path) -> io::Result<()> {
    if cfg!(unix) {
        File::open(parent_dir(path))?.sync_all()?;
    }
    Ok(())
}

/// Replaces the file at `path` with `bytes` in one atomic rename, keeping the
/// current file as the backup. On error the current file is unchanged.
pub fn write(path: &Path, bytes: &[u8]) -> io::Result<()> {
    let temp = write_temp(path, bytes, false)?;
    keep_backup(path);
    fs::rename(&temp, path).inspect_err(|_| {
        let _ = fs::remove_file(&temp);
    })
}

/// Links the current file as the backup, through a temporary name so the
/// backup is never half-replaced and the current file never goes missing. A
/// file system without hard links gets a copy. The backup is a convenience:
/// failing to make one does not fail the save.
fn keep_backup(path: &Path) {
    let staged = sibling(path, &format!(".{}{TEMP_SUFFIX}", unique_token()));
    let made = match fs::hard_link(path, &staged) {
        Ok(()) => Ok(()),
        Err(error) if matches!(error.kind(), ErrorKind::NotFound | ErrorKind::AlreadyExists) => {
            return;
        }
        Err(_) => copy_private(path, &staged),
    };
    let _ = made.and_then(|()| fs::rename(&staged, backup_path(path)));
    // Also after a rename that worked: when the backup already is a link to
    // the current file, as after a crash right here, POSIX leaves both names.
    let _ = fs::remove_file(&staged);
}

fn copy_private(from: &Path, to: &Path) -> io::Result<()> {
    let mut source = File::open(from)?;
    io::copy(&mut source, &mut create_private(to)?).map(|_| ())
}

/// Removes temporary files that crashed saves of `path` left behind. Leftovers
/// only waste space, so failing to remove one is not an error.
fn remove_stale_temps(path: &Path) {
    let Some(name) = path.file_name().and_then(|name| name.to_str()) else {
        return;
    };
    let Ok(entries) = fs::read_dir(parent_dir(path)) else {
        return;
    };
    for entry in entries.flatten() {
        let file_name = entry.file_name();
        let is_temp = file_name
            .to_str()
            .and_then(|file| file.strip_prefix(name)?.strip_prefix('.'))
            .and_then(|rest| rest.strip_suffix(TEMP_SUFFIX))
            .is_some_and(is_token);
        // A staged backup is a link, so its age is the workspace file's.
        // Removing one early only skips that save's backup.
        let stale = is_temp
            && entry
                .metadata()
                .and_then(|metadata| metadata.modified())
                .is_ok_and(|at| at.elapsed().is_ok_and(|age| age >= STALE_TEMP_AGE));
        if stale {
            let _ = fs::remove_file(entry.path());
        }
    }
}

/// Flushes the file at `path` and its directory to the disk, then removes what
/// crashed saves left behind. Slow: call it off the UI thread.
pub fn sync(path: &Path) -> io::Result<()> {
    File::open(path)?.sync_all()?;
    sync_dir(path)?;
    remove_stale_temps(path);
    Ok(())
}

/// Moves the file at `path` to `aside_path`, replacing an older one there,
/// and returns where it went.
pub fn set_aside(path: &Path) -> io::Result<PathBuf> {
    let aside = aside_path(path);
    fs::rename(path, &aside)?;
    Ok(aside)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicUsize, Ordering};

    struct Dir(PathBuf);

    impl Dir {
        fn new() -> Self {
            static NEXT: AtomicUsize = AtomicUsize::new(0);
            let n = NEXT.fetch_add(1, Ordering::Relaxed);
            let dir = std::env::temp_dir().join(format!("myarc-store-{}-{n}", std::process::id()));
            let _ = fs::remove_dir_all(&dir);
            fs::create_dir_all(&dir).unwrap();
            Self(dir)
        }

        fn file(&self) -> PathBuf {
            self.0.join("myarc-workspace-v1.json")
        }

        fn names(&self) -> Vec<String> {
            let mut names: Vec<String> = fs::read_dir(&self.0)
                .unwrap()
                .map(|entry| entry.unwrap().file_name().into_string().unwrap())
                .collect();
            names.sort();
            names
        }
    }

    impl Drop for Dir {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn a_first_write_creates_the_file_without_a_backup() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"one").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"one");
        assert_eq!(dir.names(), ["myarc-workspace-v1.json"]);
    }

    #[test]
    fn each_write_keeps_the_previous_generation_as_the_backup() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"one").unwrap();
        write(&file, b"two").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"two");
        assert_eq!(fs::read(backup_path(&file)).unwrap(), b"one");
        write(&file, b"three").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"three");
        assert_eq!(fs::read(backup_path(&file)).unwrap(), b"two");
        assert_eq!(
            dir.names(),
            ["myarc-workspace-v1.json", "myarc-workspace-v1.json.bak"]
        );
    }

    #[test]
    fn a_torn_temporary_file_from_a_crash_never_replaces_the_file() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"{\"good\":true}").unwrap();
        // A crash mid-write leaves half a temporary file behind. The current
        // file is untouched, and the next save uses a file of its own.
        let (torn, mut half) = create_temp(&file).unwrap();
        half.write_all(b"{\"go").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"{\"good\":true}");
        write(&file, b"{\"good\":2}").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"{\"good\":2}");
        assert_eq!(fs::read(&torn).unwrap(), b"{\"go");
        // A fresh one could be another save's; an old one is a leftover.
        sync(&file).unwrap();
        assert!(torn.exists());
        half.set_modified(SystemTime::now() - 2 * STALE_TEMP_AGE)
            .unwrap();
        let unrelated = sibling(&file, ".notes.tmp");
        let old = File::create(&unrelated).unwrap();
        old.set_modified(SystemTime::now() - 2 * STALE_TEMP_AGE)
            .unwrap();
        sync(&file).unwrap();
        assert!(!torn.exists());
        assert!(unrelated.exists());
        assert_eq!(fs::read(&file).unwrap(), b"{\"good\":2}");
    }

    #[cfg(unix)]
    #[test]
    fn planted_links_at_the_old_temporary_names_are_not_followed() {
        use std::os::unix::fs::{PermissionsExt, symlink};
        let dir = Dir::new();
        let file = dir.file();
        let victim = dir.0.join("victim");
        fs::write(&victim, b"precious").unwrap();
        symlink(&victim, sibling(&file, ".tmp")).unwrap();
        symlink(&victim, sibling(&file, ".bak.tmp")).unwrap();
        write(&file, b"one").unwrap();
        write(&file, b"two").unwrap();
        assert_eq!(fs::read(&victim).unwrap(), b"precious");
        assert_eq!(fs::read(&file).unwrap(), b"two");
        for path in [&file, &backup_path(&file)] {
            let mode = fs::metadata(path).unwrap().permissions().mode();
            assert_eq!(mode & 0o777, 0o600);
        }
        assert_eq!(
            create_private(&sibling(&file, ".tmp")).unwrap_err().kind(),
            ErrorKind::AlreadyExists
        );
    }

    #[cfg(unix)]
    #[test]
    fn a_failed_write_leaves_the_file_and_backup_unchanged() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"one").unwrap();
        write(&file, b"two").unwrap();
        // A directory that takes no new files makes the write fail, as a full
        // disk would.
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&dir.0, fs::Permissions::from_mode(0o500)).unwrap();
        let result = write(&file, b"three");
        fs::set_permissions(&dir.0, fs::Permissions::from_mode(0o700)).unwrap();
        assert!(result.is_err());
        assert_eq!(fs::read(&file).unwrap(), b"two");
        assert_eq!(fs::read(backup_path(&file)).unwrap(), b"one");
    }

    #[test]
    fn the_file_is_never_missing_while_a_backup_is_made() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"one").unwrap();
        // A crash after the backup and before the last rename leaves the
        // backup as a second link to the current file.
        keep_backup(&file);
        keep_backup(&file);
        write(&file, b"two").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"two");
        assert_eq!(fs::read(backup_path(&file)).unwrap(), b"one");
        assert_eq!(
            dir.names(),
            ["myarc-workspace-v1.json", "myarc-workspace-v1.json.bak"]
        );
    }

    #[test]
    fn sync_flushes_the_file_and_its_directory() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"one").unwrap();
        sync(&file).unwrap();
        assert_eq!(
            sync(&dir.0.join("missing")).unwrap_err().kind(),
            ErrorKind::NotFound
        );
    }

    #[test]
    fn a_damaged_file_set_aside_keeps_the_backup_for_the_next_save() {
        let dir = Dir::new();
        let file = dir.file();
        write(&file, b"good").unwrap();
        write(&file, b"newer").unwrap();
        // Power loss tore the newest generation; the loader reads the backup
        // and sets the damaged file aside.
        fs::write(&file, b"ne").unwrap();
        let aside = set_aside(&file).unwrap();
        assert_eq!(aside, aside_path(&file));
        assert_eq!(fs::read(&aside).unwrap(), b"ne");
        assert!(!file.exists());
        // The next save starts the file again and leaves the good backup.
        write(&file, b"restored").unwrap();
        assert_eq!(fs::read(&file).unwrap(), b"restored");
        assert_eq!(fs::read(backup_path(&file)).unwrap(), b"good");
    }
}
