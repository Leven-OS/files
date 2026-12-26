// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Archives via libarchive; we control writing: temp folder, no escaping paths, links last
use crate::most::{Kind, Phase, BasedOn, Entry, Listing};
use crate::{bytes, path, titles, sorting};
use crate::operations::{kind, Failure, Workshop, Temporary, HistoryPos, Stop, Resolved};
use std::collections::{BTreeMap, HashMap, HashSet};
use std::ffi::{c_char, c_int, c_uint, c_void, CStr, CString, OsStr, OsString};
use std::fs::{self, DirBuilder, File, OpenOptions};
use std::io::{Read, Write};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::{DirBuilderExt, MetadataExt, OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::OnceLock;
use std::time::{Duration, UNIX_EPOCH};

const PIECE: usize = 256 << 10;
const END: c_int = 1;
const WARNINGS: c_int = -20;
const AGAIN: c_int = -10;
const TYPE_MASK: c_uint = 0o170000;
const FOLDER: c_uint = 0o040000;
const FILE: c_uint = 0o100000;
const LINK: c_uint = 0o120000;

#[link(name = "archive")]
extern "C" {
    fn archive_read_new() -> *mut c_void;
    fn archive_read_free(a: *mut c_void) -> c_int;
    fn archive_read_support_filter_gzip(a: *mut c_void) -> c_int;
    fn archive_read_support_filter_bzip2(a: *mut c_void) -> c_int;
    fn archive_read_support_filter_xz(a: *mut c_void) -> c_int;
    fn archive_read_support_filter_zstd(a: *mut c_void) -> c_int;
    fn archive_read_support_format_zip(a: *mut c_void) -> c_int;
    fn archive_read_support_format_tar(a: *mut c_void) -> c_int;
    fn archive_read_support_format_7zip(a: *mut c_void) -> c_int;
    fn archive_read_support_format_rar(a: *mut c_void) -> c_int;
    fn archive_read_support_format_rar5(a: *mut c_void) -> c_int;
    fn archive_read_open_filename(a: *mut c_void, c: *const c_char, block: usize) -> c_int;
    fn archive_read_next_header(a: *mut c_void, e: *mut *mut c_void) -> c_int;
    fn archive_read_data(a: *mut c_void, b: *mut c_void, n: usize) -> isize;
    fn archive_filter_bytes(a: *mut c_void, n: c_int) -> i64;
    fn archive_errno(a: *mut c_void) -> c_int;
    fn archive_error_string(a: *mut c_void) -> *const c_char;
    fn archive_write_new() -> *mut c_void;
    fn archive_write_free(a: *mut c_void) -> c_int;
    fn archive_write_set_format_zip(a: *mut c_void) -> c_int;
    fn archive_write_set_format_option(a: *mut c_void, m: *const c_char, o: *const c_char, v: *const c_char) -> c_int;
    fn archive_write_open_filename(a: *mut c_void, c: *const c_char) -> c_int;
    fn archive_write_header(a: *mut c_void, e: *mut c_void) -> c_int;
    fn archive_write_data(a: *mut c_void, b: *const c_void, n: usize) -> isize;
    fn archive_write_close(a: *mut c_void) -> c_int;
    fn archive_read_add_passphrase(a: *mut c_void, h: *const c_char) -> c_int;
    fn archive_format(a: *mut c_void) -> c_int;
    fn archive_entry_new() -> *mut c_void;
    fn archive_entry_free(e: *mut c_void);
    fn archive_entry_pathname(e: *mut c_void) -> *const c_char;
    fn archive_entry_pathname_utf8(e: *mut c_void) -> *const c_char;
    fn archive_entry_symlink(e: *mut c_void) -> *const c_char;
    fn archive_entry_hardlink(e: *mut c_void) -> *const c_char;
    fn archive_entry_filetype(e: *mut c_void) -> c_uint;
    fn archive_entry_perm(e: *mut c_void) -> c_uint;
    fn archive_entry_mtime(e: *mut c_void) -> i64;
    fn archive_entry_size(e: *mut c_void) -> i64;
    fn archive_entry_mtime_is_set(e: *mut c_void) -> c_int;
    fn archive_entry_is_encrypted(e: *mut c_void) -> c_int;
    fn archive_entry_copy_pathname(e: *mut c_void, c: *const c_char);
    fn archive_entry_copy_symlink(e: *mut c_void, c: *const c_char);
    fn archive_entry_set_filetype(e: *mut c_void, t: c_uint);
    fn archive_entry_set_perm(e: *mut c_void, p: c_uint);
    fn archive_entry_set_size(e: *mut c_void, n: i64);
    fn archive_entry_set_mtime(e: *mut c_void, s: i64, ns: std::ffi::c_long);
}

const SUFFIXES: [&str; 13] = [".zip", ".7z", ".rar", ".tar", ".tar.gz", ".tgz", ".tar.xz", ".txz", ".tar.bz2", ".tbz2", ".tar.zst", ".tzst", ".cbz"];

pub fn is_archive(name: &[u8]) -> bool {
    let j = name.to_ascii_lowercase();
    SUFFIXES.iter().any(|p| j.len() > p.len() && j.ends_with(p.as_bytes()))
}

fn c_path(c: &Path) -> Resolved<CString> {
    CString::new(c.as_os_str().as_bytes()).map_err(|_| Failure::fresh_one(Kind::BadTitle, c).into())
}
unsafe fn text(t: *const c_char) -> Option<Vec<u8>> {
    (!t.is_null()).then(|| CStr::from_ptr(t).to_bytes().to_vec())
}
/// The system reports real disk errors, anything else means a broken archive
unsafe fn problem(a: *mut c_void, c: &Path) -> Failure {
    let description = text(archive_error_string(a)).map(|t| String::from_utf8_lossy(&t).into_owned()).unwrap_or_default();
    let d = match archive_errno(a) {
        n if n > 0 => kind(&std::io::Error::from_raw_os_error(n)),
        _ => Kind::Damaged,
    };
    Failure { kind: if d == Kind::Others { Kind::Damaged } else { d }, path: c.to_owned(), description }
}

/// Format group in archive_format, the only one with password support
const FORMAT_ZIP: c_int = 0x50000;

/// Upper half of CP852, used by Czech Windows Explorer for names in ZIPs
const CP852: &str = "ÇüéâäůćçłëŐőîŹÄĆÉĹĺôöĽľŚśÖÜŤťŁ×čáíóúĄąŽžĘę¬źČş«»░▒▓│┤ÁÂĚŞ╣║╗╝Żż┐└┴┬├─┼Ăă╚╔╩╦╠═╬¤đĐĎËďŇÍÎě┘┌█▄ŢŮ▀ÓßÔŃńňŠšŔÚŕŰýÝţ´\u{ad}˝˛ˇ˘§÷¸°¨˙űŘř■\u{a0}";

fn read_title(b: Vec<u8>) -> Vec<u8> {
    if std::str::from_utf8(&b).is_ok() {
        return b;
    }
    b.iter().map(|z| if *z < 128 { *z as char } else { CP852.chars().nth(*z as usize - 128).unwrap_or('_') }).collect::<String>().into_bytes()
}

/// Path inside the extraction folder; None = the name escapes or is invalid
fn inside(label: &[u8]) -> Option<PathBuf> {
    let mut v = PathBuf::new();
    for band in label.split(|z| *z == b'/').filter(|d| !d.is_empty() && *d != b".") {
        let d = OsStr::from_bytes(band);
        titles::over(d).ok()?;
        v.push(d);
    }
    (!v.as_os_str().is_empty()).then_some(v)
}
/// A link may only point inside the extracted folder
fn link_inward(kde: &Path, goal: &[u8]) -> bool {
    if goal.starts_with(b"/") {
        return false;
    }
    let mut depth = kde.components().count() as i64 - 1;
    goal.split(|z| *z == b'/').all(|d| {
        depth += match d { b"" | b"." => 0, b".." => -1, _ => 1 };
        depth >= 0
    })
}

/// The library converts names by locale, so set UTF-8 for our thread only
struct Utf8 { newer: libc::locale_t, prior: libc::locale_t }
impl Utf8 {
    fn turn_on() -> Self {
        unsafe {
            let newer = libc::newlocale(libc::LC_CTYPE_MASK, c"C.UTF-8".as_ptr(), std::ptr::null_mut());
            Utf8 { newer, prior: if newer.is_null() { newer } else { libc::uselocale(newer) } }
        }
    }
}
impl Drop for Utf8 {
    fn drop(&mut self) {
        if !self.newer.is_null() {
            unsafe {
                libc::uselocale(self.prior);
                libc::freelocale(self.newer);
            }
        }
    }
}

struct Reading(*mut c_void);
impl Drop for Reading {
    fn drop(&mut self) {
        unsafe { archive_read_free(self.0) };
    }
}
struct IsTyping(*mut c_void);
impl Drop for IsTyping {
    fn drop(&mut self) {
        unsafe { archive_write_free(self.0) };
    }
}
struct RecordEntry(*mut c_void);
impl Drop for RecordEntry {
    fn drop(&mut self) {
        unsafe { archive_entry_free(self.0) };
    }
}

fn open_up(z: &Path, secret: &str) -> Resolved<Reading> {
    let cz = c_path(z)?;
    unsafe {
        let a = Reading(archive_read_new());
        for turn_on in [archive_read_support_filter_gzip, archive_read_support_filter_bzip2, archive_read_support_filter_xz, archive_read_support_filter_zstd,
            archive_read_support_format_zip, archive_read_support_format_tar, archive_read_support_format_7zip, archive_read_support_format_rar, archive_read_support_format_rar5] {
            turn_on(a.0);
        }
        if let (false, Ok(h)) = (secret.is_empty(), CString::new(secret)) {
            archive_read_add_passphrase(a.0, h.as_ptr());
        }
        if archive_read_open_filename(a.0, cz.as_ptr(), PIECE) < WARNINGS {
            return Err(problem(a.0, z).into());
        }
        Ok(a)
    }
}
unsafe fn following(a: &Reading, z: &Path) -> Resolved<Option<*mut c_void>> {
    let mut e = std::ptr::null_mut();
    loop {
        match archive_read_next_header(a.0, &mut e) {
            END => return Ok(None),
            AGAIN => continue,
            n if n < WARNINGS => {
                let mut c = problem(a.0, z);
                // 7z and RAR can encrypt the file list too
                if c.description.to_ascii_lowercase().contains("encrypt") {
                    c.kind = Kind::Cipher;
                }
                return Err(c.into());
            }
            _ => return Ok(Some(e)),
        }
    }
}
unsafe fn record_title(e: *mut c_void) -> Vec<u8> {
    text(archive_entry_pathname(e)).or_else(|| text(archive_entry_pathname_utf8(e))).map(read_title).unwrap_or_default()
}

/// The window cannot show more items, such an archive can only be extracted whole
const MOST: usize = 300_000;
const MAX_DEPTH: usize = 100;

#[derive(Clone, Copy)]
struct Details { folder: bool, link: bool, extent: u64, changed: i64 }
struct Contents { folders: HashMap<PathBuf, BTreeMap<OsString, Details>>, error: Kind }
impl Contents {
    fn add(&mut self, c: &Path, u: Details) {
        let (Some(j), Some(kde)) = (c.file_name(), c.parent()) else { return };
        // Folders need not be listed separately, they follow from file names
        let mut s = kde;
        while !self.folders.contains_key(s) {
            self.folders.insert(s.to_owned(), BTreeMap::new());
            let (Some(j), Some(above)) = (s.file_name(), s.parent()) else { break };
            self.folders.entry(above.to_owned()).or_default().insert(j.to_owned(), Details { folder: true, link: false, extent: 0, changed: 0 });
            s = above;
        }
        if u.folder {
            self.folders.entry(c.to_owned()).or_default();
        }
        let d = self.folders.entry(kde.to_owned()).or_default();
        if !d.get(j).is_some_and(|x| x.folder && !u.folder) {
            d.insert(j.to_owned(), u);
        }
    }
}

pub struct Archive { path: PathBuf, enough: AtomicBool, contents: OnceLock<Contents> }

pub fn archive(c: &[u8]) -> Box<Archive> {
    Box::new(Archive { path: path(c), enough: AtomicBool::new(false), contents: OnceLock::new() })
}
impl Archive {
    pub fn cancel(&self) {
        self.enough.store(true, Ordering::Relaxed);
    }
    fn contents(&self) -> &Contents {
        self.contents.get_or_init(|| {
            let mut o = Contents { folders: HashMap::from([(PathBuf::new(), BTreeMap::new())]), error: Kind::NoneX };
            if let Err(Stop::Failure(c)) = self.read(&mut o) {
                o.error = c.kind;
            }
            o
        })
    }
    fn read(&self, o: &mut Contents) -> Resolved<()> {
        let _utf8 = Utf8::turn_on();
        let a = open_up(&self.path, "")?;
        let mut n = 0;
        unsafe {
            while let Some(e) = following(&a, &self.path)? {
                n += 1;
                if n > MOST || self.enough.load(Ordering::Relaxed) {
                    break;
                }
                let Some(c) = inside(&record_title(e)).filter(|c| c.components().count() <= MAX_DEPTH) else { continue };
                let typ = archive_entry_filetype(e) & TYPE_MASK;
                let folder = typ == FOLDER;
                o.add(&c, Details { folder, link: typ == LINK, extent: if folder { 0 } else { archive_entry_size(e).max(0) as u64 },
                    changed: if archive_entry_mtime_is_set(e) != 0 { archive_entry_mtime(e) } else { 0 } });
            }
        }
        Ok(())
    }
    pub fn listing(&self, inside: &[u8], dismissed: bool, based_on: BasedOn, descending: bool) -> Listing {
        let (o, kde) = (self.contents(), path(inside));
        let Some(d) = o.folders.get(&kde) else { return Listing { entries: vec![], error: Kind::Missing, write: false } };
        let v = d.iter().filter(|(j, _)| dismissed || !is_hidden(j)).map(|(j, u)| entry(Path::new(j), *u)).collect();
        Listing { entries: sorting::sort(v, based_on, descending), error: o.error, write: false }
    }
    pub fn count(&self, inside: &[u8], dismissed: bool) -> i64 {
        self.contents().folders.get(&path(inside)).map_or(-1, |d| d.keys().filter(|j| dismissed || !is_hidden(j)).count() as i64)
    }
    pub fn find(&self, inside: &[u8], query: &str, dismissed: bool, based_on: BasedOn, descending: bool) -> Vec<Entry> {
        let (kde, query) = (path(inside), sorting::search_key(query));
        let mut v = vec![];
        for (s, d) in &self.contents().folders {
            let Ok(rel) = s.strip_prefix(&kde) else { continue };
            if !dismissed && rel.iter().any(is_hidden) {
                continue;
            }
            v.extend(d.iter().filter(|(j, _)| (dismissed || !is_hidden(j)) && sorting::search_key(&j.to_string_lossy()).contains(&query)).map(|(j, u)| entry(&rel.join(j), *u)));
        }
        let mut v = sorting::sort(v, based_on, descending);
        v.truncate(crate::searching::MOST);
        v
    }
}
fn is_hidden(j: &OsStr) -> bool {
    j.as_bytes().first() == Some(&b'.')
}
fn entry(c: &Path, u: Details) -> Entry {
    let j = c.file_name().unwrap_or_default();
    Entry { name: bytes(c), view_display: titles::display(j), folder: u.folder, link: u.link, is_broken: false, concealed: is_hidden(j), extent: u.extent, changed: u.changed, original: vec![] }
}

type Selection = HashMap<PathBuf, OsString>;

impl Workshop<'_> {
    pub fn extract_selection(&mut self, z: &Path, secret: &str, co: &[PathBuf], destination: &Path) -> Resolved<bool> {
        self.further()?;
        self.p.label(z);
        // Same-named files from different folders each get their own name
        let (mut selection, mut names) = (Selection::new(), HashSet::new());
        for c in co {
            let Some(j) = c.file_name() else { continue };
            let name = std::iter::once(j.to_owned()).chain((2..).map(|n| titles::following(j, false, n))).find(|j| !names.contains(j)).unwrap_or_default();
            names.insert(name.clone());
            selection.insert(c.clone(), name);
        }
        let temporary = Temporary(Some(titles::temporary(destination)));
        fs::create_dir(temporary.path()).u(destination)?;
        let without_problems = self.extract_to(z, secret, temporary.path(), Some(&selection))?;
        let mut done_images: Vec<_> = fs::read_dir(temporary.path()).u(z)?.filter_map(Result::ok).map(|d| d.path()).collect();
        done_images.sort();
        if done_images.is_empty() && without_problems {
            return Err(Failure::fresh_one(Kind::Missing, co.first().map_or(z, |c| c)).into());
        }
        for h in &done_images {
            let mut goal = destination.join(h.file_name().unwrap_or_default());
            if goal.symlink_metadata().is_ok() {
                goal = titles::vacant(&goal, h.symlink_metadata().is_ok_and(|m| m.is_dir()));
            }
            let path = self.place(h, &goal, None)?;
            self.record.push(crate::history::Record::Created { path });
        }
        Ok(without_problems && !done_images.is_empty())
    }

    /// Extract next to the archive; several items get a folder named after it
    pub fn expand(&mut self, z: &Path, secret: &str) -> Resolved<bool> {
        self.further()?;
        self.p.label(z);
        let destination = z.parent().unwrap_or(Path::new("/"));
        let temporary = Temporary(Some(titles::temporary(destination)));
        fs::create_dir(temporary.path()).u(destination)?;
        let without_problems = self.extract_to(z, secret, temporary.path(), None)?;
        let contents: Vec<_> = fs::read_dir(temporary.path()).u(z)?.filter_map(Result::ok).collect();
        if contents.is_empty() {
            // Nothing worked and reasons are recorded, or the archive is empty
            return if without_problems { Err(Failure::fresh_one(Kind::Damaged, z).into()) } else { Ok(false) };
        }
        let (co, name, folder) = match &contents[..] {
            [single] => (single.path(), single.file_name(), single.path().symlink_metadata().is_ok_and(|m| m.is_dir())),
            _ => (temporary.path().to_owned(), titles::without_extension(z.file_name().unwrap_or_default()), true),
        };
        let mut goal = destination.join(name);
        if goal.symlink_metadata().is_ok() {
            goal = titles::vacant(&goal, folder);
        }
        let done_images = self.place(&co, &goal, None)?;
        if co == temporary.path() {
            temporary.done();
        }
        self.record.push(crate::history::Record::Created { path: done_images });
        Ok(without_problems)
    }

    fn extract_to(&mut self, z: &Path, secret: &str, destination: &Path, selection: Option<&Selection>) -> Resolved<bool> {
        let enqueue = |c: PathBuf| match selection {
            None => Some(c),
            Some(v) => c.ancestors().find_map(|p| v.get(p).map(|j| if p == c { PathBuf::from(j) } else { Path::new(j).join(c.strip_prefix(p).unwrap_or(&c)) })),
        };
        let _utf8 = Utf8::turn_on();
        let (mut links, mut without_problems, mut read_count) = (vec![], true, 0u64);
        let mut piece = vec![0u8; PIECE];
        // The pointers live only here; the entry is valid until the next next_header
        unsafe {
            let a = open_up(z, secret)?;
            loop {
                self.further()?;
                let Some(e) = following(&a, z)? else { break };
                let raw = record_title(e);
                let typ = archive_entry_filetype(e) & TYPE_MASK;
                let Some(label) = inside(&raw) else {
                    // "./" is a common tar entry for the folder itself
                    if selection.is_none() && (typ != FOLDER || raw.windows(2).any(|d| d == b"..")) {
                        without_problems = false;
                        self.error(Failure::fresh_one(Kind::BadTitle, Path::new(OsStr::from_bytes(&raw))));
                    }
                    continue;
                };
                let Some(label) = enqueue(label) else {
                    self.offset(a.0, &mut read_count);
                    continue;
                };
                let locked = archive_entry_is_encrypted(e) != 0;
                if locked && archive_format(a.0) & 0xff0000 != FORMAT_ZIP {
                    return Err(Failure::fresh_one(Kind::Cipher, z).into());
                }
                if locked && secret.is_empty() {
                    return Err(Failure::fresh_one(Kind::Secret, z).into());
                }
                self.p.label(&label);
                let goal = destination.join(&label);
                let mut folders = DirBuilder::new();
                folders.recursive(true).mode(0o755);
                let v = if typ == FOLDER {
                    folders.create(&goal).u(&label).map(|_| ())
                } else if let Err(e) = folders.create(goal.parent().unwrap_or(destination)) {
                    Err(Failure::z(&e, &label).into())
                } else if let Some(h) = text(archive_entry_hardlink(e)) {
                    match inside(&read_title(h)).and_then(&enqueue) {
                        Some(h) => fs::hard_link(destination.join(h), &goal).u(&label),
                        None => Err(Failure::fresh_one(Kind::Unsupported, &label).into()),
                    }
                } else if typ == LINK {
                    match text(archive_entry_symlink(e)) {
                        Some(t) if link_inward(&label, &t) => { links.push((label.clone(), t)); Ok(()) }
                        _ => Err(Failure::fresh_one(Kind::Unsupported, &label).into()),
                    }
                } else if typ == FILE || typ == 0 {
                    self.extract_file(a.0, e, &label, &goal, &mut piece, &mut read_count)
                } else {
                    Err(Failure::fresh_one(Kind::Unsupported, &label).into())
                };
                // A wrong password shows on reading, with old ZIP encryption only at the checksum
                if locked && matches!(&v, Err(Stop::Failure(c)) if c.kind == Kind::Damaged) {
                    return Err(Failure::fresh_one(Kind::Secret, z).into());
                }
                without_problems &= self.tolerate(v.map(|_| true))?;
                self.offset(a.0, &mut read_count);
            }
        }
        for (label, t) in links {
            let v = std::os::unix::fs::symlink(OsStr::from_bytes(&t), destination.join(&label)).u(&label);
            without_problems &= self.tolerate(v.map(|_| true))?;
        }
        Ok(without_problems)
    }

    /// Progress counts bytes read from the archive, content size is unknown in advance
    unsafe fn offset(&self, a: *mut c_void, read_count: &mut u64) {
        let ted = archive_filter_bytes(a, -1).max(0) as u64;
        self.p.add_up(ted.saturating_sub(*read_count), 0);
        *read_count = ted.max(*read_count);
    }

    unsafe fn extract_file(&mut self, a: *mut c_void, e: *mut c_void, label: &Path, goal: &Path, piece: &mut [u8], read_count: &mut u64) -> Resolved<()> {
        // A repeated name: the last one wins, as in other programs
        if goal.symlink_metadata().is_ok_and(|m| !m.is_dir()) {
            fs::remove_file(goal).u(label)?;
        }
        let permissions = match archive_entry_perm(e) & 0o777 { 0 => 0o644, p => p | 0o600 };
        let mut f = OpenOptions::new().write(true).create_new(true).mode(permissions).open(goal).u(label)?;
        loop {
            #[cfg(test)]
            self.p.test_step();
            self.further()?;
            let n = archive_read_data(a, piece.as_mut_ptr().cast(), piece.len());
            if n == AGAIN as isize {
                continue;
            }
            if n < 0 {
                let c = problem(a, label);
                drop(f);
                let _ = fs::remove_file(goal);
                return Err(c.into());
            }
            if n == 0 {
                break;
            }
            f.write_all(&piece[..n as usize]).u(label)?;
            self.offset(a, read_count);
        }
        if archive_entry_mtime_is_set(e) != 0 {
            if let Ok(s) = u64::try_from(archive_entry_mtime(e)) {
                let _ = f.set_modified(UNIX_EPOCH + Duration::from_secs(s));
            }
        }
        Ok(())
    }

    pub fn pack(&mut self, sources: &[PathBuf], goal: &Path) -> Resolved<bool> {
        let destination = goal.parent().unwrap_or(Path::new("/"));
        let temporary = Temporary(Some(titles::temporary(destination)));
        let cc = c_path(temporary.path())?;
        let _utf8 = Utf8::turn_on();
        let mut without_problems = true;
        unsafe {
            let a = IsTyping(archive_write_new());
            archive_write_set_format_zip(a.0);
            archive_write_set_format_option(a.0, c"zip".as_ptr(), c"hdrcharset".as_ptr(), c"UTF-8".as_ptr());
            if archive_write_open_filename(a.0, cc.as_ptr()) < WARNINGS {
                return Err(problem(a.0, destination).into());
            }
            let _ = fs::set_permissions(temporary.path(), fs::Permissions::from_mode(0o644 & !mask()));
            for z in sources {
                let v = self.pack_tree(a.0, z, Path::new(z.file_name().unwrap_or_default()));
                without_problems &= self.tolerate(v)?;
            }
            self.p.phase(Phase::Completion);
            if archive_write_close(a.0) < WARNINGS {
                return Err(problem(a.0, destination).into());
            }
        }
        let goal = if goal.symlink_metadata().is_ok() { titles::vacant(goal, false) } else { goal.to_owned() };
        let done_images = self.place(temporary.path(), &goal, None)?;
        temporary.done();
        self.record.push(crate::history::Record::Created { path: done_images });
        Ok(without_problems)
    }

    unsafe fn pack_tree(&mut self, a: *mut c_void, z: &Path, label: &Path) -> Resolved<bool> {
        self.further()?;
        self.p.label(z);
        let m = z.symlink_metadata().u(z)?;
        let e = RecordEntry(archive_entry_new());
        archive_entry_copy_pathname(e.0, c_path(label)?.as_ptr());
        archive_entry_set_perm(e.0, m.mode() & 0o777);
        archive_entry_set_mtime(e.0, m.mtime(), 0);
        archive_entry_set_size(e.0, 0);
        let header = |a, e| if archive_write_header(a, e) < WARNINGS { Err(Stop::from(problem(a, z))) } else { Ok(()) };
        self.p.add_up(0, 1);
        if m.is_dir() {
            archive_entry_set_filetype(e.0, FOLDER);
            let mut contents: Vec<_> = fs::read_dir(z).u(z)?.filter_map(Result::ok).map(|d| d.path()).collect();
            contents.sort();
            header(a, e.0)?;
            let mut whole = true;
            for d in contents {
                let v = self.pack_tree(a, &d, &label.join(d.file_name().unwrap_or_default()));
                whole &= self.tolerate(v)?;
            }
            return Ok(whole);
        }
        if m.is_symlink() {
            archive_entry_set_filetype(e.0, LINK);
            archive_entry_copy_symlink(e.0, c_path(&fs::read_link(z).u(z)?)?.as_ptr());
            return header(a, e.0).map(|_| true);
        }
        if !m.is_file() {
            return Err(Failure::fresh_one(Kind::Unsupported, z).into());
        }
        let mut f = File::open(z).u(z)?;
        archive_entry_set_filetype(e.0, FILE);
        archive_entry_set_size(e.0, m.len() as i64);
        header(a, e.0)?;
        let (mut piece, mut remaining) = (vec![0u8; PIECE.min(m.len() as usize + 1)], m.len());
        while remaining > 0 {
            #[cfg(test)]
            self.p.test_step();
            self.further()?;
            let n = f.read(&mut piece).u(z)?.min(remaining as usize);
            if n == 0 {
                break;
            }
            if archive_write_data(a, piece.as_ptr().cast(), n) < 0 {
                return Err(problem(a, z).into());
            }
            remaining -= n as u64;
            self.p.add_up(n as u64, 0);
        }
        // The file changed length while reading: it is not whole in the archive
        if remaining > 0 || f.metadata().u(z)?.len() != m.len() {
            return Err(Failure::fresh_one(Kind::ChangedDuring, z).into());
        }
        Ok(true)
    }
}

/// Umask is read from /proc because changing it affects other threads
fn mask() -> u32 {
    fs::read_to_string("/proc/self/status").ok().and_then(|s| s.lines().find_map(|r| r.strip_prefix("Umask:")).and_then(|m| u32::from_str_radix(m.trim(), 8).ok())).unwrap_or(0o022)
}
