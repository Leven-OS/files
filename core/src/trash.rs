// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Trash per freedesktop.org Trash 1.0; only renames on the same disk, never copies
use crate::most::Kind;
use crate::operations::{without_overwrite, kind, Failure};
use crate::{drives, titles};
use std::ffi::{OsStr, OsString};
use std::io::{ErrorKind, Write};
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::{DirBuilderExt, MetadataExt, OpenOptionsExt, PermissionsExt};
use std::path::{Component, Path, PathBuf};

pub struct TrashCans {
    home_trash: PathBuf,
    uid: u32,
    /// Tests only: these instead of the real mounted disks
    volumes: Option<Vec<PathBuf>>,
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct InTrash {
    pub file: PathBuf,
    pub info: PathBuf,
}
pub struct Stashed {
    pub kde: InTrash,
    pub original: Option<PathBuf>,
    pub erased: i64,
}

fn dev(c: &Path) -> std::io::Result<u64> {
    c.symlink_metadata().map(|m| m.dev())
}
fn encode(c: &Path) -> String {
    c.as_os_str().as_bytes().iter().map(|b| if b.is_ascii_alphanumeric() || b"/-_.~".contains(b) { (*b as char).to_string() } else { format!("%{b:02X}") }).collect()
}
fn decode(s: &[u8]) -> PathBuf {
    let (mut v, mut i) = (Vec::with_capacity(s.len()), 0);
    while i < s.len() {
        let z = if s[i] == b'%' { s.get(i + 1..i + 3).and_then(|h| std::str::from_utf8(h).ok()).and_then(|h| u8::from_str_radix(h, 16).ok()) } else { None };
        v.push(z.unwrap_or(s[i]));
        i += if z.is_some() { 3 } else { 1 };
    }
    PathBuf::from(OsString::from_vec(v))
}

fn ted() -> String {
    // SAFETY: localtime_r only writes into our struct
    let t = unsafe {
        let mut t: libc::tm = std::mem::zeroed();
        let s = libc::time(std::ptr::null_mut());
        libc::localtime_r(&s, &mut t);
        t
    };
    format!("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec)
}
fn time(s: &str) -> i64 {
    let c: Vec<i32> = s.split(['-', 'T', ':', ' ']).map_while(|x| x.trim().parse().ok()).collect();
    if c.len() < 6 {
        return 0;
    }
    // SAFETY: mktime reads and adjusts only our struct
    unsafe {
        let mut t: libc::tm = std::mem::zeroed();
        (t.tm_year, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, t.tm_isdst) = (c[0] - 1900, c[1] - 1, c[2], c[3], c[4], c[5], -1);
        libc::mktime(&mut t).max(0)
    }
}

impl TrashCans {
    pub fn from_environment() -> Self {
        let data = std::env::var_os("XDG_DATA_HOME").map(PathBuf::from).filter(|c| c.is_absolute()).unwrap_or_else(|| PathBuf::from(std::env::var_os("HOME").unwrap_or_else(|| "/".into())).join(".local/share"));
        TrashCans { home_trash: data.join("Trash"), uid: rustix::process::geteuid().as_raw(), volumes: None }
    }
    #[cfg(test)]
    pub fn test(home_trash: PathBuf, volumes: Vec<PathBuf>) -> Self {
        TrashCans { home_trash, uid: rustix::process::geteuid().as_raw(), volumes: Some(volumes) }
    }

    /// Our trash on a disk: a real folder we own, not a planted link
    fn usable(&self, k: &Path) -> bool {
        k.symlink_metadata().is_ok_and(|m| m.is_dir() && m.uid() == self.uid)
    }
    fn establish(k: &Path) -> std::io::Result<()> {
        for c in [k.join("files"), k.join("info")] {
            std::fs::DirBuilder::new().recursive(true).mode(0o700).create(c)?;
        }
        Ok(())
    }
    /// Trash dirs on a volume: shared .Trash (sticky bit only), else own .Trash-uid
    fn on_volume(&self, volume: &Path) -> [Option<PathBuf>; 2] {
        let common = volume.join(".Trash");
        let ok = common.symlink_metadata().is_ok_and(|m| m.is_dir() && m.permissions().mode() & 0o1000 != 0);
        [ok.then(|| common.join(self.uid.to_string())), Some(volume.join(format!(".Trash-{}", self.uid)))]
    }

    /// Trash on the item's disk and the disk root (none for the home trash)
    fn find(&self, entry: &Path) -> Result<(PathBuf, Option<PathBuf>), Kind> {
        let folder = entry.parent().ok_or(Kind::Unsupported)?.canonicalize().map_err(|e| kind(&e))?;
        let d = dev(&folder).map_err(|e| kind(&e))?;
        let home_device = self.home_trash.ancestors().find_map(|c| c.metadata().ok()).map(|m| m.dev());
        if home_device == Some(d) && Self::establish(&self.home_trash).is_ok() {
            return Ok((self.home_trash.clone(), None));
        }
        let volume = match &self.volumes {
            Some(s) => s.iter().find(|s| folder.starts_with(s)).cloned(),
            None => folder.ancestors().take_while(|c| dev(c).is_ok_and(|x| x == d)).last().map(Path::to_owned),
        }.ok_or(Kind::TrashUnavailable)?;
        for k in self.on_volume(&volume).into_iter().flatten() {
            if k.symlink_metadata().is_err() {
                let _ = std::fs::DirBuilder::new().mode(0o700).create(&k);
            }
            if self.usable(&k) && Self::establish(&k).is_ok() {
                return Ok((k, Some(volume)));
            }
        }
        Err(Kind::TrashUnavailable)
    }
    pub fn is_possible(&self, entry: &Path) -> bool {
        self.find(entry).is_ok()
    }

    pub fn stash(&self, entry: &Path) -> Result<InTrash, Failure> {
        self.stash_as(entry, entry)
    }
    pub fn stash_as(&self, file: &Path, original: &Path) -> Result<InTrash, Failure> {
        let ch = |d| Failure::fresh_one(d, original);
        let m = file.symlink_metadata().map_err(|e| Failure::z(&e, original))?;
        let (trash, volume) = self.find(file).map_err(ch)?;
        if m.is_dir() {
            if file.parent().is_some_and(|r| r.metadata().is_ok_and(|r| r.dev() != m.dev())) {
                return Err(ch(Kind::AttachedDisk));
            }
            if crate::operations::is_inside(&trash, &m) {
                return Err(ch(Kind::IntoItself));
            }
        }
        let name = original.file_name().ok_or_else(|| ch(Kind::Unsupported))?;
        let written_path = match &volume {
            None => original.to_owned(),
            Some(s) => {
                let folder = original.parent().unwrap_or(s).canonicalize().map_err(|e| Failure::z(&e, original))?.join(name);
                folder.strip_prefix(s).map(Path::to_owned).unwrap_or(folder)
            }
        };
        let text = format!("[Trash Info]\nPath={}\nDeletionDate={}\n", encode(&written_path), ted());
        for n in 1.. {
            let j = titles::for_trash(name, n);
            let mut i = j.clone();
            i.push(".trashinfo");
            let v = InTrash { file: trash.join("files").join(&j), info: trash.join("info").join(i) };
            // The info record first (reserves the name), then the file
            match std::fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(&v.info) {
                Err(e) if e.kind() == ErrorKind::AlreadyExists => continue,
                Err(e) => return Err(Failure::z(&e, original)),
                Ok(mut f) => if let Err(e) = f.write_all(text.as_bytes()) {
                    let _ = std::fs::remove_file(&v.info);
                    return Err(Failure::z(&e, original));
                }
            }
            match without_overwrite(file, &v.file) {
                Ok(()) => return Ok(v),
                Err(e) => {
                    let _ = std::fs::remove_file(&v.info);
                    if e.kind() != ErrorKind::AlreadyExists {
                        return Err(Failure::z(&e, original));
                    }
                }
            }
        }
        unreachable!()
    }

    fn all_items(&self) -> Vec<(PathBuf, Option<PathBuf>)> {
        let volumes = self.volumes.clone().unwrap_or_else(|| drives::attachment().into_iter().filter(|p| p.destination == Path::new("/") || drives::for_person(p) || p.sourceRef.starts_with("/dev/") || p.typ == "tmpfs").map(|p| p.destination).collect());
        let mut v = vec![(self.home_trash.clone(), None)];
        for s in volumes {
            for k in self.on_volume(&s).into_iter().flatten().filter(|k| self.usable(k)) {
                if !v.iter().any(|(x, _)| *x == k) {
                    v.push((k, Some(s.clone())));
                }
            }
        }
        v
    }
    pub fn contents(&self) -> Vec<Stashed> {
        self.all_items().iter().flat_map(|(k, volume)| {
            std::fs::read_dir(k.join("files")).into_iter().flatten().flatten().map(|z| self.record(&z.path(), volume.as_deref())).collect::<Vec<_>>()
        }).collect()
    }
    fn record(&self, file: &Path, volume: Option<&Path>) -> Stashed {
        let info = Self::info_for(file);
        let b = std::fs::read(&info).unwrap_or_default();
        let value = |k: &str| b.split(|z| *z == b'\n').find_map(|r| r.strip_prefix(k.as_bytes())).map(<[u8]>::trim_ascii);
        let original = value("Path=").map(decode).and_then(|c| match volume {
            _ if c.as_os_str().is_empty() => None,
            // A path leaving the volume would restore to an unexpected place
            _ if c.components().any(|d| d == Component::ParentDir) => None,
            Some(s) => Some(s.join(c)),
            None => c.is_absolute().then_some(c),
        });
        let erased = value("DeletionDate=").and_then(|d| std::str::from_utf8(d).ok()).map_or(0, time);
        Stashed { kde: InTrash { file: file.to_owned(), info }, original, erased }
    }
    fn info_for(file: &Path) -> PathBuf {
        let mut j = file.file_name().unwrap_or(OsStr::new("")).to_owned();
        j.push(".trashinfo");
        file.parent().and_then(Path::parent).unwrap_or(Path::new("/")).join("info").join(j)
    }
    pub fn find_stashed(&self, file: &Path) -> Option<Stashed> {
        let folder = file.parent().filter(|s| s.ends_with("files"))?;
        self.all_items().into_iter().find(|(k, _)| k.join("files") == folder).map(|(_, s)| self.record(file, s.as_deref()))
    }
}
