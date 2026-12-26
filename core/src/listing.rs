// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::most::{Kind, BasedOn, Entry, Listing};
use crate::{bytes, path, titles, operations, sorting, job::Core};
use std::ffi::OsStr;
use std::os::unix::fs::MetadataExt;
use std::path::Path;

pub fn entry(full_path: &Path, name: Vec<u8>, label: &OsStr) -> Option<Entry> {
    let m = full_path.symlink_metadata().ok()?;
    let link = m.file_type().is_symlink();
    let goal = if link { full_path.metadata().ok() } else { None };
    let is_broken = link && goal.is_none();
    let m = goal.unwrap_or(m);
    Some(Entry {
        name, view_display: titles::display(label), folder: m.is_dir(), link, is_broken,
        concealed: label.as_encoded_bytes().first() == Some(&b'.'),
        extent: if m.is_dir() { 0 } else { m.len() }, changed: m.mtime(), original: Vec::new(),
    })
}

pub fn listing(c: &[u8], dismissed: bool, based_on: BasedOn, descending: bool) -> Listing {
    let c = path(c);
    let write = rustix::fs::access(&c, rustix::fs::Access::WRITE_OK | rustix::fs::Access::EXEC_OK).is_ok();
    let result = match std::fs::read_dir(&c) {
        Err(e) => return Listing { entries: vec![], error: operations::kind(&e), write },
        Ok(r) => r.flatten().filter_map(|z| {
            let j = z.file_name();
            if !dismissed && j.as_encoded_bytes().first() == Some(&b'.') { return None }
            entry(&z.path(), j.as_encoded_bytes().to_vec(), &j)
        }).collect(),
    };
    Listing { entries: sorting::sort(result, based_on, descending), error: Kind::NoneX, write }
}

pub fn count(c: &[u8], dismissed: bool) -> i64 {
    std::fs::read_dir(path(c)).map(|r| r.flatten().filter(|z| dismissed || z.file_name().as_encoded_bytes().first() != Some(&b'.')).count() as i64).unwrap_or(-1)
}

pub fn trash_listing(core: &Core, based_on: BasedOn, descending: bool) -> Listing {
    let entries = core.trash_cans().contents().into_iter().filter_map(|o| {
        let label = o.original.as_deref().and_then(Path::file_name).or(o.kde.file.file_name())?.to_owned();
        let mut p = entry(&o.kde.file, bytes(&o.kde.file), &label)?;
        p.concealed = false;
        p.changed = o.erased;
        p.original = o.original.map(|c| bytes(&c)).unwrap_or_default();
        Some(p)
    }).collect();
    Listing { entries: sorting::sort(entries, based_on, descending), error: Kind::NoneX, write: false }
}
