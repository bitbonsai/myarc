//! Where a command's stdout output goes: the terminal, or a file named with
//! `-o <path>`. A file write refuses to replace an existing file unless
//! `--force` is given, never follows a symlink at the path, and replaces the
//! file atomically so a failed write leaves the old one intact.

use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::fs::OpenOptionsExt;
use std::path::{Path, PathBuf};

use crate::write_line;

/// A file a command writes its full stdout output to.
#[derive(Clone, Debug)]
pub struct Target {
    path: PathBuf,
    force: bool,
}

impl Target {
    /// Checks the path before the command does its work: an existing file is
    /// refused unless `force` is set, and an existing directory is never a
    /// target. A path whose parent is missing passes here and fails on write.
    pub fn new(path: PathBuf, force: bool) -> Result<Self, String> {
        if path.as_os_str().is_empty() {
            return Err(String::from("-o needs a file path"));
        }
        let target = Self { path, force };
        match fs::symlink_metadata(&target.path) {
            Ok(meta) if meta.is_dir() => Err(format!(
                "{} is a directory; -o needs a file path",
                target.path.display()
            )),
            Ok(_) if !force => Err(target.exists_message()),
            Ok(_) => Ok(target),
            Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(target),
            Err(error) => Err(target.describe(&error)),
        }
    }

    pub fn path(&self) -> &Path {
        &self.path
    }

    /// Writes `bytes` through a new temporary file in the target's directory.
    /// Without `force` a hard link claims the path only if nothing is there;
    /// with it a rename replaces whatever directory entry is there. Neither
    /// follows a symlink at the path.
    pub fn write(&self, bytes: &[u8]) -> Result<(), String> {
        let dir = self
            .path
            .parent()
            .filter(|dir| !dir.as_os_str().is_empty())
            .unwrap_or(Path::new("."));
        let suffix = random_suffix().map_err(|error| error.to_string())?;
        let temp = dir.join(format!(".myarc-output-{suffix}.tmp"));
        let written = (|| {
            let mut file = OpenOptions::new()
                .write(true)
                .create_new(true)
                .mode(0o600)
                .open(&temp)?;
            file.write_all(bytes)?;
            file.sync_all()?;
            if self.force {
                fs::rename(&temp, &self.path)
            } else {
                fs::hard_link(&temp, &self.path)
            }
        })();
        let _ = fs::remove_file(&temp);
        written.map_err(|error| self.describe(&error))
    }

    fn exists_message(&self) -> String {
        format!(
            "{} already exists; pass --force to overwrite it or pick another path",
            self.path.display()
        )
    }

    fn describe(&self, error: &io::Error) -> String {
        let path = self.path.display();
        match error.kind() {
            io::ErrorKind::AlreadyExists => self.exists_message(),
            io::ErrorKind::NotFound => {
                format!("can't write {path}: {error}; create the directory first")
            }
            io::ErrorKind::PermissionDenied => {
                format!("can't write {path}: permission denied; pick a writable directory")
            }
            io::ErrorKind::IsADirectory => {
                format!("{path} is a directory; -o needs a file path")
            }
            _ => format!("can't write {path}: {error}"),
        }
    }
}

/// Sixteen random hex digits, so another process can't guess a temporary
/// file's name and plant something there first.
pub fn random_suffix() -> io::Result<String> {
    let mut bytes = [0u8; 8];
    fs::File::open("/dev/urandom")?.read_exact(&mut bytes)?;
    Ok(bytes.iter().map(|byte| format!("{byte:02x}")).collect())
}

/// Collects a command's stdout output for `-o`, or writes it straight to the
/// terminal. Diagnostics always go to stderr either way.
pub struct Sink {
    target: Option<Target>,
    buffer: String,
}

impl Sink {
    pub fn new(target: Option<Target>) -> Self {
        Self {
            target,
            buffer: String::new(),
        }
    }

    /// Writes one line of output, to the terminal or into the buffer.
    pub fn line(&mut self, text: &str) -> bool {
        if self.target.is_some() {
            self.buffer.push_str(text);
            self.buffer.push('\n');
            true
        } else {
            write_line(&mut io::stdout(), text)
        }
    }

    /// Writes one diagnostic line to stderr.
    pub fn error(&mut self, text: &str) -> bool {
        write_line(&mut io::stderr(), text)
    }

    /// Writes the buffered output to the file and prints one confirmation
    /// line, or does nothing when the output went to the terminal. A failed
    /// write prints an actionable error and leaves any existing file intact.
    pub fn finish(self, name: &str) -> bool {
        let Some(target) = self.target else {
            return true;
        };
        match target.write(self.buffer.as_bytes()) {
            Ok(()) => write_line(
                &mut io::stdout(),
                &format!(
                    "ok {name} {} ({} bytes)",
                    target.path().display(),
                    self.buffer.len()
                ),
            ),
            Err(message) => {
                write_line(&mut io::stderr(), &format!("myarc: {message}"));
                false
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use std::os::unix::fs::PermissionsExt;

    use super::*;

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("myarc-output-{}-{name}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn an_existing_file_needs_force() {
        let dir = temp_dir("exists");
        let path = dir.join("out.txt");
        fs::write(&path, "keep").unwrap();
        let error = Target::new(path.clone(), false).unwrap_err();
        assert!(error.contains("already exists"), "{error}");
        assert!(error.contains("--force"), "{error}");
        Target::new(path.clone(), true)
            .unwrap()
            .write(b"new")
            .unwrap();
        assert_eq!(fs::read_to_string(&path).unwrap(), "new");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_symlink_is_replaced_never_followed() {
        let dir = temp_dir("symlink");
        let victim = dir.join("victim");
        fs::write(&victim, "precious").unwrap();
        let path = dir.join("out.txt");
        std::os::unix::fs::symlink(&victim, &path).unwrap();
        assert!(
            Target::new(path.clone(), false)
                .unwrap_err()
                .contains("--force")
        );
        Target::new(path.clone(), true)
            .unwrap()
            .write(b"new")
            .unwrap();
        assert_eq!(fs::read_to_string(&victim).unwrap(), "precious");
        assert!(
            !fs::symlink_metadata(&path)
                .unwrap()
                .file_type()
                .is_symlink()
        );
        assert_eq!(fs::read_to_string(&path).unwrap(), "new");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_directory_is_not_a_target() {
        let dir = temp_dir("directory");
        let error = Target::new(dir.clone(), true).unwrap_err();
        assert!(error.contains("is a directory"), "{error}");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn write_failures_name_the_cause() {
        let dir = temp_dir("missing");
        let path = dir.join("gone").join("out.txt");
        let target = Target::new(path, false).unwrap();
        let error = target.write(b"x").unwrap_err();
        assert!(error.contains("create the directory first"), "{error}");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn an_unwritable_directory_is_refused() {
        let dir = temp_dir("locked");
        fs::set_permissions(&dir, fs::Permissions::from_mode(0o500)).unwrap();
        let target = Target::new(dir.join("out.txt"), false).unwrap();
        let error = target.write(b"x").unwrap_err();
        assert!(error.contains("permission denied"), "{error}");
        fs::set_permissions(&dir, fs::Permissions::from_mode(0o700)).unwrap();
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_sink_buffers_lines_and_writes_them_once() {
        let dir = temp_dir("sink");
        let path = dir.join("out.txt");
        let mut sink = Sink::new(Target::new(path.clone(), false).ok());
        assert!(sink.line("first"));
        assert!(sink.line("second"));
        assert!(sink.finish("page.text"));
        assert_eq!(fs::read(&path).unwrap(), b"first\nsecond\n");
        assert_eq!(
            fs::metadata(&path).unwrap().permissions().mode() & 0o777,
            0o600
        );
        let _ = fs::remove_dir_all(&dir);
    }
}
