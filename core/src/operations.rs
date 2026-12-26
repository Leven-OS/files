// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Copy, move, delete: copy to temp name, delete only verified, never across a mount
use crate::history::Record;
use crate::trash::{TrashCans, InTrash};
use crate::most::{Kind, Phase, Choice};
use crate::titles;
use crate::job::Progress;
use rustix::fs::{self as rfs, AtFlags, Mode, OFlags, RenameFlags, CWD};
use rustix::io::Errno;
use std::ffi::OsStr;
use std::fs::Metadata;
use std::io::{ErrorKind, Read, Write};
use std::os::fd::{AsFd, OwnedFd};
use std::os::unix::fs::{DirBuilderExt, FileTypeExt, MetadataExt, OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};

const PIECE: usize = 8 << 20;

#[derive(Debug, Clone)]
pub struct Failure {
    pub kind: Kind,
    pub path: PathBuf,
    pub description: String,
}
impl Failure {
    pub fn fresh_one(kind: Kind, path: &Path) -> Self {
        Failure { kind, path: path.to_owned(), description: String::new() }
    }
    pub fn z(e: &std::io::Error, path: &Path) -> Self {
        Failure { kind: kind(e), path: path.to_owned(), description: e.to_string() }
    }
    fn fatal(&self) -> bool {
        matches!(self.kind, Kind::Spot | Kind::ReadOnly)
    }
}
pub fn kind(e: &std::io::Error) -> Kind {
    match e.raw_os_error().map(Errno::from_raw_os_error) {
        Some(Errno::ACCESS | Errno::PERM) => Kind::Access,
        Some(Errno::NOENT) => Kind::Missing,
        Some(Errno::EXIST | Errno::NOTEMPTY) => Kind::Exists,
        Some(Errno::NOSPC | Errno::DQUOT) => Kind::Spot,
        Some(Errno::ROFS) => Kind::ReadOnly,
        Some(Errno::NAMETOOLONG) => Kind::LongTitle,
        Some(Errno::BUSY | Errno::TXTBSY) => Kind::Busy,
        Some(Errno::NOTDIR) => Kind::NotFolder,
        _ => Kind::Others,
    }
}

#[derive(Debug)]
pub enum Stop {
    Cancelled,
    Failure(Failure),
}
impl From<Failure> for Stop {
    fn from(c: Failure) -> Self {
        Stop::Failure(c)
    }
}
pub type Resolved<T> = Result<T, Stop>;

pub(crate) trait HistoryPos<T> {
    fn u(self, path: &Path) -> Resolved<T>;
}
impl<T, E: Into<std::io::Error>> HistoryPos<T> for Result<T, E> {
    fn u(self, path: &Path) -> Resolved<T> {
        self.map_err(|e| Stop::Failure(Failure::z(&e.into(), path)))
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum ModeKind {
    Duplicate,
    Relocate,
}

/// How we know we delete exactly what was copied
struct Fingerprint {
    path: PathBuf,
    ino: u64,
    dev: u64,
    len: u64,
    change: (i64, i64),
    folder: bool,
}
impl Fingerprint {
    fn z(path: &Path, m: &Metadata) -> Self {
        Fingerprint { path: path.to_owned(), ino: m.ino(), dev: m.dev(), len: m.len(), change: (m.mtime(), m.mtime_nsec()), folder: m.is_dir() }
    }
    fn matches(&self, m: &Metadata) -> bool {
        self.ino == m.ino() && self.dev == m.dev() && (self.folder && m.is_dir() || self.len == m.len() && self.change == (m.mtime(), m.mtime_nsec()))
    }
}

pub(crate) struct Temporary(pub Option<PathBuf>);
impl Temporary {
    pub fn path(&self) -> &Path {
        self.0.as_deref().unwrap_or(Path::new(""))
    }
    pub fn done(mut self) {
        self.0 = None;
    }
}
impl Drop for Temporary {
    fn drop(&mut self) {
        if let Some(c) = &self.0 {
            let _ = erase_tree(c, &mut |_| Ok(()), &mut |_| ());
        }
    }
}

/// Is `co` the same folder as `kde` or above it? Compares real folders, not link paths
pub fn is_inside(kde: &Path, co: &Metadata) -> bool {
    kde.canonicalize().is_ok_and(|k| k.ancestors().any(|c| c.metadata().is_ok_and(|m| m.dev() == co.dev() && m.ino() == co.ino())))
}

pub fn same_disk(a: &[u8], b: &[u8]) -> bool {
    let d = |c: &[u8]| crate::path(c).symlink_metadata().map(|m| m.dev()).ok();
    d(a).is_some() && d(a) == d(b)
}

fn unsupported(e: Errno) -> bool {
    [Errno::INVAL, Errno::NOSYS, Errno::OPNOTSUPP, Errno::NOTTY].contains(&e)
}

pub fn without_overwrite(z: &Path, c: &Path) -> std::io::Result<()> {
    match rfs::renameat_with(CWD, z, CWD, c, RenameFlags::NOREPLACE) {
        Err(e) if unsupported(e) => {}
        v => return Ok(v?),
    }
    // Older and network disks cannot do it in one step; a hard link also fails on a taken name
    let m = z.symlink_metadata()?;
    if !m.is_dir() {
        match rfs::linkat(CWD, z, CWD, c, AtFlags::empty()) {
            Ok(()) => return std::fs::remove_file(z),
            Err(Errno::EXIST) => return Err(Errno::EXIST.into()),
            Err(Errno::XDEV) => return Err(Errno::XDEV.into()),
            Err(_) => {}
        }
    }
    if c.symlink_metadata().is_ok() {
        return Err(Errno::EXIST.into());
    }
    std::fs::rename(z, c)
}

pub fn erase_tree(path: &Path, pred: &mut dyn FnMut(&Path) -> Resolved<()>, error: &mut dyn FnMut(Option<Failure>)) -> Resolved<bool> {
    let m = path.symlink_metadata().u(path)?;
    let owner = path.parent().unwrap_or(Path::new("/"));
    if m.is_dir() && owner.metadata().is_ok_and(|r| r.dev() != m.dev()) {
        return Err(Failure::fresh_one(Kind::AttachedDisk, path).into());
    }
    let fd = rfs::open(owner, OFlags::PATH | OFlags::DIRECTORY | OFlags::CLOEXEC, Mode::empty()).u(path)?;
    erase_in(fd.as_fd(), path.file_name().unwrap_or_default(), path, m.dev(), pred, error)
}
/// Works with open directories, so a planted link cannot divert deletion
fn erase_in(owner: std::os::fd::BorrowedFd, name: &OsStr, path: &Path, dev: u64, pred: &mut dyn FnMut(&Path) -> Resolved<()>, error: &mut dyn FnMut(Option<Failure>)) -> Resolved<bool> {
    pred(path)?;
    let s = rfs::statat(owner, name, AtFlags::SYMLINK_NOFOLLOW).u(path)?;
    let folder = rfs::FileType::from_raw_mode(s.st_mode).is_dir();
    if folder && s.st_dev as u64 != dev {
        return Err(Failure::fresh_one(Kind::AttachedDisk, path).into());
    }
    let mut whole = true;
    if folder {
        let open_up = || rfs::openat(owner, name, OFlags::RDONLY | OFlags::DIRECTORY | OFlags::NOFOLLOW | OFlags::CLOEXEC, Mode::empty());
        // Our own read-only folder must not stop deletion
        if s.st_mode & 0o700 != 0o700 {
            let _ = rfs::chmodat(owner, name, Mode::from_raw_mode(s.st_mode & 0o7777 | 0o700), AtFlags::empty());
        }
        let fd = open_up().u(path)?;
        let names: Vec<_> = rfs::Dir::read_from(&fd).u(path)?.filter_map(Result::ok).map(|z| z.file_name().to_owned()).filter(|j| !matches!(j.to_bytes(), b"." | b"..")).collect();
        for j in names {
            let j = <OsStr as std::os::unix::ffi::OsStrExt>::from_bytes(j.to_bytes());
            match erase_in(fd.as_fd(), j, &path.join(j), dev, pred, error) {
                Ok(v) => whole &= v,
                Err(Stop::Cancelled) => return Err(Stop::Cancelled),
                Err(Stop::Failure(c)) => { whole = false; error(Some(c)) }
            }
        }
        if !whole {
            return Ok(false);
        }
    }
    rfs::unlinkat(owner, name, if folder { AtFlags::REMOVEDIR } else { AtFlags::empty() }).u(path)?;
    error(None);
    Ok(true)
}

fn transfer_properties(z: Option<&OwnedFd>, m: &Metadata, c: &OwnedFd) {
    if let Some(z) = z {
        let mut names = vec![0u8; 64 << 10];
        if let Ok(n) = rfs::flistxattr(z, &mut names[..]) {
            for j in names[..n].split(|b| *b == 0).filter(|j| j.starts_with(b"user.") || j.starts_with(b"system.posix_acl_")) {
                let mut h = vec![0u8; 64 << 10];
                let j = <OsStr as std::os::unix::ffi::OsStrExt>::from_bytes(j);
                if let Ok(n) = rfs::fgetxattr(z, j, &mut h[..]) {
                    let _ = rfs::fsetxattr(c, j, &h[..n], rfs::XattrFlags::empty());
                }
            }
        }
    }
    let _ = rfs::fchmod(c, Mode::from_raw_mode(m.mode() & 0o777));
    let _ = rfs::futimens(c, &timestamps(m));
}
fn timestamps(m: &Metadata) -> rfs::Timestamps {
    let t = |s, n| rfs::Timespec { tv_sec: s, tv_nsec: n as _ };
    rfs::Timestamps { last_access: t(m.atime(), m.atime_nsec()), last_modification: t(m.mtime(), m.mtime_nsec()) }
}

pub struct Workshop<'a> {
    pub p: &'a Progress,
    pub trash_cans: &'a TrashCans,
    pub record: Vec<Record>,
    pub always_file: Option<Choice>,
    pub always_folder: Option<Choice>,
    error_count: usize,
}

impl<'a> Workshop<'a> {
    pub fn fresh_one(p: &'a Progress, trash_cans: &'a TrashCans) -> Self {
        Workshop { p, trash_cans, record: vec![], always_file: None, always_folder: None, error_count: 0 }
    }
    pub fn error(&mut self, c: Failure) {
        self.error_count += 1;
        self.p.add_error(c);
    }
    pub fn further(&self) -> Resolved<()> {
        if self.p.is_cancelled() { Err(Stop::Cancelled) } else { Ok(()) }
    }
    pub fn tolerate(&mut self, v: Resolved<bool>) -> Resolved<bool> {
        match v {
            Err(Stop::Failure(c)) if !c.fatal() => { self.error(c); Ok(false) }
            v => v,
        }
    }

    pub fn compute(&mut self, sources: &[PathBuf], goal: Option<&Path>) -> Resolved<()> {
        let target_dev = goal.and_then(|c| c.metadata().ok()).map(|m| m.dev());
        let (mut pending_stack, mut byte_count, mut entry_count, mut taken) = (sources.to_vec(), 0, 0, 0);
        while let Some(c) = pending_stack.pop() {
            self.further()?;
            let Ok(m) = c.symlink_metadata() else { continue };
            entry_count += 1;
            if m.is_dir() {
                pending_stack.extend(std::fs::read_dir(&c).into_iter().flatten().flatten().map(|z| z.path()));
            } else if m.is_file() {
                byte_count += m.len();
                // A sparse file takes only what is really in it
                taken += m.len().min(m.blocks() * 512);
            }
            self.p.total(byte_count, entry_count);
        }
        if let (Some(c), Some(_)) = (goal, target_dev) {
            // Copies on these filesystems may share space with the original, unknown in advance
            const SHARES_EXTENTS: [i64; 4] = [0x9123_683e, 0x5846_5342, 0x2fc1_2fc1, 0xca45_1a4e];
            let shares_extents = rfs::statfs(c).is_ok_and(|s| SHARES_EXTENTS.contains(&(s.f_type as i64)));
            if !shares_extents && rfs::statvfs(c).is_ok_and(|s| s.f_blocks > 0 && s.f_bavail * s.f_frsize < taken) {
                return Err(Failure::fresh_one(Kind::Spot, c).into());
            }
        }
        Ok(())
    }

    pub fn transfer(&mut self, z: &Path, goal: &Path, mode: ModeKind) -> Resolved<bool> {
        self.further()?;
        self.p.label(z);
        let mz = z.symlink_metadata().u(z)?;
        let target_folder = goal.parent().unwrap_or(Path::new("/"));
        if mz.is_dir() && is_inside(target_folder, &mz) {
            return Err(Failure::fresh_one(Kind::IntoItself, z).into());
        }
        let mut goal = goal.to_owned();
        let mut replace = None;
        if let Ok(mc) = goal.symlink_metadata() {
            let identical = z.file_name() == goal.file_name() && z.parent().and_then(|r| r.metadata().ok()).zip(target_folder.metadata().ok()).is_some_and(|(a, b)| a.dev() == b.dev() && a.ino() == b.ino());
            if identical {
                if mode == ModeKind::Relocate {
                    return Ok(true);
                }
                goal = titles::vacant(&goal, mz.is_dir());
            } else {
                let to_trash = self.trash_cans.is_possible(&goal);
                match self.ask(z, &goal, &mz, &mc, to_trash)? {
                    Choice::KeepBoth => goal = titles::vacant(&goal, mz.is_dir()),
                    Choice::Replace if mz.is_dir() && mc.is_dir() => return self.merge(z, &goal, mode),
                    Choice::Replace if !mz.is_dir() && !mc.is_dir() => replace = Some(to_trash),
                    _ => { self.p.add_tree(&mz); return Ok(false) }
                }
            }
        }
        if mode == ModeKind::Relocate {
            match self.place(z, &goal, replace) {
                Ok(destination) => {
                    self.p.add_up(mz.len(), 1);
                    self.record.push(Record::Relocated { origin: z.to_owned(), destination });
                    return Ok(true);
                }
                Err(Stop::Failure(c)) if c.description == ACROSS_DISKS => {}
                Err(e) => return Err(e),
            }
            // The source cannot be deleted: report before copying gigabytes
            let owner = z.parent().unwrap_or(Path::new("/"));
            rfs::access(owner, rfs::Access::WRITE_OK | rfs::Access::EXEC_OK).u(z)?;
        }
        let pred = self.error_count;
        let mut fingerprints = vec![];
        let temporary = Temporary(Some(titles::temporary(target_folder)));
        self.copy_over(z, temporary.path(), &mut fingerprints)?;
        if mode == ModeKind::Duplicate {
            let destination = self.place(temporary.path(), &goal, replace)?;
            temporary.done();
            self.record.push(Record::Created { path: destination });
            return Ok(self.error_count == pred);
        }
        // Move all or nothing: an incomplete copy is discarded, the source stays
        if self.error_count != pred {
            return Ok(false);
        }
        let fd = rfs::open(target_folder, OFlags::RDONLY | OFlags::DIRECTORY | OFlags::CLOEXEC, Mode::empty()).u(target_folder)?;
        rfs::syncfs(&fd).u(&goal)?;
        self.further()?;
        let destination = self.place(temporary.path(), &goal, replace)?;
        temporary.done();
        let _ = rfs::fsync(&fd);
        // No interruption from here, or half would be here and half there
        let mut erased = false;
        for o in &fingerprints {
            let v = match o.path.symlink_metadata() {
                Ok(m) if !o.matches(&m) => Err(Failure::fresh_one(Kind::ChangedDuring, &o.path)),
                Ok(m) => (if m.is_dir() { std::fs::remove_dir(&o.path) } else { std::fs::remove_file(&o.path) }).map_err(|e| {
                    let mut c = Failure::z(&e, &o.path);
                    if c.kind == Kind::Exists { c.kind = Kind::ChangedDuring }
                    c
                }),
                Err(e) if e.kind() == ErrorKind::NotFound => Ok(()),
                Err(e) => Err(Failure::z(&e, &o.path)),
            };
            match v {
                Ok(()) => erased = true,
                Err(c) => self.error(c),
            }
        }
        self.record.push(if erased { Record::Relocated { origin: z.to_owned(), destination } } else { Record::Created { path: destination } });
        Ok(self.error_count == pred)
    }

    fn merge(&mut self, z: &Path, c: &Path, mode: ModeKind) -> Resolved<bool> {
        let mut kids: Vec<_> = std::fs::read_dir(z).u(z)?.collect::<Result<Vec<_>, _>>().u(z)?.into_iter().map(|d| d.file_name()).collect();
        kids.sort();
        let mut everything = true;
        for d in kids {
            let v = self.transfer(&z.join(&d), &c.join(&d), mode);
            everything &= self.tolerate(v)?;
        }
        if mode == ModeKind::Relocate && everything {
            let permissions = z.symlink_metadata().map_or(0o755, |m| m.mode() & 0o777);
            if std::fs::remove_dir(z).is_ok() {
                self.record.push(Record::FolderVanished { path: z.to_owned(), permissions });
            }
        }
        Ok(everything)
    }

    /// Move item into place; nahradit: None = no, Some(true) = old to trash, Some(false) = gone
    pub fn place(&mut self, z: &Path, goal: &Path, replace: Option<bool>) -> Resolved<PathBuf> {
        let na = |e: std::io::Error| -> Stop {
            let mut c = Failure::z(&e, goal);
            if e.raw_os_error() == Some(Errno::XDEV.raw_os_error()) { c.description = ACROSS_DISKS.into() }
            c.into()
        };
        let Some(to_trash) = replace else {
            let mut destination = goal.to_owned();
            loop {
                match without_overwrite(z, &destination) {
                    Ok(()) => return Ok(destination),
                    // The name was taken just now: put it next to it
                    Err(e) if e.kind() == ErrorKind::AlreadyExists => destination = titles::vacant(&destination, z.is_dir()),
                    Err(e) => return Err(na(e)),
                }
            }
        };
        match rfs::renameat_with(CWD, z, CWD, goal, RenameFlags::EXCHANGE) {
            Ok(()) if to_trash => match self.trash_cans.stash_as(z, goal) {
                Ok(v) => self.record.push(Record::ToTrash { original: goal.to_owned(), v }),
                Err(c) => {
                    // Trash was promised and failed: restore the original state
                    let _ = rfs::renameat_with(CWD, z, CWD, goal, RenameFlags::EXCHANGE);
                    return Err(c.into());
                }
            },
            Ok(()) => std::fs::remove_file(z).u(goal)?,
            Err(e) if unsupported(e) && to_trash => {
                let v = self.trash_cans.stash(goal)?;
                if let Err(e) = without_overwrite(z, goal) {
                    if without_overwrite(&v.file, goal).is_ok() { let _ = std::fs::remove_file(&v.info); }
                    return Err(na(e));
                }
                self.record.push(Record::ToTrash { original: goal.to_owned(), v });
            }
            Err(e) if unsupported(e) => std::fs::rename(z, goal).map_err(na)?,
            Err(e) => return Err(na(e.into())),
        }
        Ok(goal.to_owned())
    }

    fn ask(&mut self, z: &Path, goal: &Path, mz: &Metadata, mc: &Metadata, to_trash: bool) -> Resolved<Choice> {
        let folders = mz.is_dir() && mc.is_dir();
        let can_replace = mz.is_dir() == mc.is_dir();
        let always = if folders { &mut self.always_folder } else { &mut self.always_file };
        // "Replace all" does not apply where a file would replace a folder, ask again
        if let Some(v) = always.filter(|v| *v != Choice::Replace || can_replace) {
            return Ok(v);
        }
        let s = crate::most::Conflict {
            label: titles::display(goal.file_name().or(z.file_name()).unwrap_or_default()), folder: folders, can_replace, to_trash,
            old_size: mc.len(), old_changed: mc.mtime(), new_size: mz.len(), new_changed: mz.mtime(),
        };
        let (v, all_items) = self.p.wait_for_reply(s).ok_or(Stop::Cancelled)?;
        if all_items {
            *always = Some(v);
        }
        Ok(v)
    }

    fn copy_over(&mut self, z: &Path, c: &Path, fingerprints: &mut Vec<Fingerprint>) -> Resolved<bool> {
        self.further()?;
        self.p.label(z);
        let m = z.symlink_metadata().u(z)?;
        let t = m.file_type();
        if t.is_file() {
            return self.copy_file(z, c, fingerprints).map(|()| true);
        }
        if t.is_symlink() {
            std::os::unix::fs::symlink(std::fs::read_link(z).u(z)?, c).u(z)?;
            let _ = rfs::utimensat(CWD, c, &timestamps(&m), AtFlags::SYMLINK_NOFOLLOW);
        } else if t.is_dir() {
            std::fs::DirBuilder::new().mode(0o700).create(c).u(z)?;
            let mut whole = true;
            for d in std::fs::read_dir(z).u(z)? {
                let d = d.u(z)?.file_name();
                let v = self.copy_over(&z.join(&d), &c.join(&d), fingerprints);
                whole &= self.tolerate(v)?;
            }
            let open_up = |k: &Path| rfs::open(k, OFlags::RDONLY | OFlags::DIRECTORY | OFlags::NOFOLLOW | OFlags::CLOEXEC, Mode::empty());
            if let Ok(fd) = open_up(c) {
                transfer_properties(open_up(z).ok().as_ref(), &m, &fd);
            }
            fingerprints.push(Fingerprint::z(z, &m));
            self.p.add_up(0, 1);
            return Ok(whole);
        } else if t.is_fifo() {
            rfs::mknodat(CWD, c, rfs::FileType::Fifo, Mode::from_raw_mode(m.mode() & 0o777), 0).u(z)?;
        } else {
            return Err(Failure::fresh_one(Kind::Unsupported, z).into());
        }
        fingerprints.push(Fingerprint::z(z, &m));
        self.p.add_up(0, 1);
        Ok(true)
    }

    fn copy_file(&mut self, z: &Path, c: &Path, fingerprints: &mut Vec<Fingerprint>) -> Resolved<()> {
        // NONBLOCK: if the file became a pipe meanwhile, open would wait forever
        let mut fz = std::fs::OpenOptions::new().read(true).custom_flags((OFlags::NOFOLLOW | OFlags::NONBLOCK).bits() as i32).open(z).u(z)?;
        let m = fz.metadata().u(z)?;
        if !m.is_file() {
            return Err(Failure::fresh_one(Kind::ChangedDuring, z).into());
        }
        let mut fc = std::fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(c).u(z)?;
        let v = self.contents(&mut fz, &mut fc, m.len(), z);
        // A source written during copy would give a mixed copy
        let v = v.and_then(|()| {
            let po = fz.metadata().u(z)?;
            if Fingerprint::z(z, &m).matches(&po) && fc.metadata().u(z)?.len() == m.len() { Ok(()) } else { Err(Failure::fresh_one(Kind::ChangedDuring, z).into()) }
        });
        if let Err(e) = v {
            drop(fc);
            let _ = std::fs::remove_file(c);
            return Err(e);
        }
        transfer_properties(Some(&OwnedFd::from(fz)), &m, &OwnedFd::from(fc));
        fingerprints.push(Fingerprint::z(z, &m));
        self.p.add_up(0, 1);
        Ok(())
    }

    fn contents(&mut self, z: &mut std::fs::File, c: &mut std::fs::File, len: u64, path: &Path) -> Resolved<()> {
        if len > 0 && rfs::ioctl_ficlone(&*c, &*z).is_ok() {
            self.p.add_up(len, 0);
            return Ok(());
        }
        let mut pos = 0u64;
        let mut in_kernel = true;
        while pos < len {
            // Skip holes (disk images) and keep them as holes
            let od = match rfs::seek(&*z, rfs::SeekFrom::Data(pos)) {
                Ok(o) => o.min(len),
                Err(Errno::NXIO) => len,
                Err(_) => pos,
            };
            self.p.add_up(od - pos, 0);
            pos = od;
            if pos >= len {
                break;
            }
            let end = rfs::seek(&*z, rfs::SeekFrom::Hole(pos)).ok().filter(|k| *k > pos).unwrap_or(len).min(len);
            rfs::seek(&*z, rfs::SeekFrom::Start(pos)).u(path)?;
            rfs::seek(&*c, rfs::SeekFrom::Start(pos)).u(path)?;
            let mut spot = vec![];
            while pos < end {
                self.further()?;
                let piece = ((end - pos) as usize).min(PIECE);
                let n = if in_kernel {
                    match rfs::copy_file_range(&*z, None, &*c, None, piece) {
                        Ok(n) if n > 0 => n,
                        Err(Errno::NOSPC) => return Err(Failure::fresh_one(Kind::Spot, path).into()),
                        Err(Errno::INTR) => continue,
                        // Some filesystems cannot do it or claim zero; try plain reads
                        _ => { in_kernel = false; continue }
                    }
                } else {
                    spot.resize(1 << 20, 0);
                    let k = piece.min(spot.len());
                    let n = match z.read(&mut spot[..k]) {
                        Err(e) if e.kind() == ErrorKind::Interrupted => continue,
                        v => v.u(path)?,
                    };
                    if n == 0 {
                        return Err(Failure::fresh_one(Kind::ChangedDuring, path).into());
                    }
                    c.write_all(&spot[..n]).u(path)?;
                    n
                };
                pos += n as u64;
                self.p.add_up(n as u64, 0);
                #[cfg(test)]
                self.p.test_step();
            }
        }
        c.set_len(len).u(path)
    }

    pub fn to_trash(&mut self, c: &Path) -> Resolved<bool> {
        self.further()?;
        self.p.label(c);
        let v = self.trash_cans.stash(c)?;
        self.p.add_up(0, 1);
        self.record.push(Record::ToTrash { original: c.to_owned(), v });
        Ok(true)
    }

    pub fn restore(&mut self, v: &InTrash, destination: &Path) -> Resolved<bool> {
        if v.file.symlink_metadata().is_err() {
            return Err(Failure::fresh_one(Kind::Missing, destination).into());
        }
        if let Some(r) = destination.parent() {
            std::fs::create_dir_all(r).u(destination)?;
        }
        let od = self.record.len();
        let done = self.transfer(&v.file, destination, ModeKind::Relocate)?;
        // Undo from trash is a new trashing, not a move back
        for z in &mut self.record[od..] {
            if let Record::Relocated { destination, .. } = z {
                *z = Record::Created { path: destination.clone() };
            }
        }
        self.record.retain(|z| !matches!(z, Record::FolderVanished { path, .. } if path.starts_with(&v.file)));
        if v.file.symlink_metadata().is_err() {
            let _ = std::fs::remove_file(&v.info);
        }
        Ok(done)
    }

    pub fn erase(&mut self, c: &Path) -> Resolved<bool> {
        let p = self.p;
        let stashed = self.trash_cans.find_stashed(c);
        let mut errors = vec![];
        let v = erase_tree(c, &mut |k| { p.label(k); if p.is_cancelled() { Err(Stop::Cancelled) } else { Ok(()) } }, &mut |ch| match ch { Some(ch) => errors.push(ch), None => p.add_up(0, 1) });
        errors.into_iter().for_each(|c| self.error(c));
        // Remove the trash record after the file, so an interrupted rest stays restorable
        if let (Ok(true), Some(o)) = (&v, stashed) {
            let _ = std::fs::remove_file(o.kde.info);
        }
        v
    }

    pub fn new_folder(&mut self, c: &Path) -> Resolved<bool> {
        std::fs::create_dir(c).u(c)?;
        self.record.push(Record::Created { path: c.to_owned() });
        Ok(true)
    }

    pub fn rename(&mut self, c: &Path, name: &OsStr) -> Resolved<bool> {
        titles::over(name).map_err(|d| Failure::fresh_one(d, c))?;
        let destination = c.with_file_name(name);
        if destination == c {
            return Ok(true);
        }
        match without_overwrite(c, &destination) {
            // Case-insensitive disk: "a" to "A" is still the same file
            Err(e) if e.kind() == ErrorKind::AlreadyExists && c.symlink_metadata().ok().zip(destination.symlink_metadata().ok()).is_some_and(|(a, b)| a.ino() == b.ino() && a.dev() == b.dev() && a.nlink() == 1) => std::fs::rename(c, &destination),
            v => v,
        }.u(&destination)?;
        self.record.push(Record::Relocated { origin: c.to_owned(), destination });
        Ok(true)
    }

    /// Flush to disk what is still in memory (flash drive pulled right after copy)
    pub fn flush(&self, folder: &Path) {
        self.p.phase(Phase::Completion);
        if let Ok(fd) = rfs::open(folder, OFlags::RDONLY | OFlags::DIRECTORY | OFlags::CLOEXEC, Mode::empty()) {
            let _ = rfs::syncfs(&fd);
        }
    }

    pub fn undo(&mut self, z: &Record) -> Resolved<bool> {
        match z {
            Record::Created { path } => {
                let m = path.symlink_metadata().u(path)?;
                if m.is_dir() && std::fs::remove_dir(path).is_ok() {
                    self.record.push(Record::FolderVanished { path: path.clone(), permissions: m.mode() & 0o777 });
                    return Ok(true);
                }
                self.to_trash(path)
            }
            Record::Relocated { origin, destination } => {
                if let Some(r) = origin.parent() {
                    std::fs::create_dir_all(r).u(origin)?;
                }
                self.transfer(destination, origin, ModeKind::Relocate)
            }
            Record::ToTrash { original, v } => self.restore(v, original),
            Record::FolderVanished { path, permissions } => {
                std::fs::create_dir(path).u(path)?;
                let _ = std::fs::set_permissions(path, PermissionsExt::from_mode(*permissions));
                self.record.push(Record::Created { path: path.clone() });
                Ok(true)
            }
        }
    }
}
const ACROSS_DISKS: &str = "EXDEV";
