// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! File manager core without Qt; long work in threads; paths are bytes, not always text

mod archives;
mod drives;
mod searching;
mod history;
mod trash;
mod titles;
mod operations;
mod watching;
mod sorting;
mod job;
mod listing;
#[cfg(test)]
mod tests;

use archives::{archive, is_archive, Archive};
use drives::drives;
use searching::{search, Searching};
use watching::{watch, Watcher};
use job::{new_core, Core, Job};
use listing::{count, listing, trash_listing};

#[cxx::bridge(namespace = "core")]
pub(crate) mod most {
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum Kind {
        NoneX, Access, Missing, Exists, Spot, IntoItself, ReadOnly, LongTitle, BadTitle, AttachedDisk,
        Unsupported, ChangedDuring, TrashUnavailable, UnknownOrigin, Busy, NotFolder, Damaged, Secret, Cipher, Others,
    }
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum Choice { Skip, KeepBoth, Replace }
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum Work { Copying, Relocate, Trash, Erasing, Restoring, Emptying, Renaming, NewFolder, Extracting, Packing, Opening }
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum Phase { Preparation, Transfer, Completion }
    #[derive(Debug, Clone, Copy, PartialEq, Eq)]
    enum BasedOn { Label, Changed, Extent, Kind }

    #[derive(Debug, Clone, PartialEq, Eq)]
    struct PathBar { b: Vec<u8> }

    #[derive(Debug, Clone)]
    struct Fault { kind: Kind, path: Vec<u8>, description: String }

    #[derive(Debug, Clone)]
    struct Entry {
        /// Name; in search a path relative to the folder, in trash the full trashed path
        name: Vec<u8>,
        view_display: String,
        folder: bool,
        link: bool,
        is_broken: bool,
        concealed: bool,
        extent: u64,
        changed: i64,
        /// Trash only: original location, empty = unknown
        original: Vec<u8>,
    }
    struct Listing { entries: Vec<Entry>, error: Kind, write: bool }
    struct Disk { path: Vec<u8>, label: String, system: bool, is_vacant: u64, total: u64 }

    struct TaskStatus {
        work: Work,
        back: bool,
        phase: Phase,
        byte_count: u64,
        total_bytes: u64,
        entry_count: u64,
        total_entries: u64,
        label: String,
        done: bool,
        cancelled: bool,
        waiting: bool,
    }
    #[derive(Debug, Clone)]
    struct Conflict {
        label: String,
        folder: bool,
        /// Folders and files never replace each other, only skip or keep both
        can_replace: bool,
        /// The replaced file goes to trash, otherwise it is gone for good
        to_trash: bool,
        old_size: u64,
        old_changed: i64,
        new_size: u64,
        new_changed: i64,
    }
    struct Outcome { faults: Vec<Fault>, created_items: Vec<PathBar>, count: u64 }
    struct Step { je: bool, work: Work, count: u64 }

    extern "Rust" {
        fn listing(path: &[u8], dismissed: bool, based_on: BasedOn, descending: bool) -> Listing;
        fn count(path: &[u8], dismissed: bool) -> i64;
        fn drives() -> Vec<Disk>;
        fn is_archive(name: &[u8]) -> bool;
        fn search_key(text: &str) -> String;
        /// Name order of the list, for a row that is not on the disk yet
        fn precedes(a: &str, b: &str) -> bool;
        /// First name that is not taken
        fn vacant(path: &[u8]) -> Vec<u8>;

        /// Browsing an archive without extracting; inner paths have no leading slash, empty = root
        type Archive;
        fn archive(path: &[u8]) -> Box<Archive>;
        fn cancel(self: &Archive);
        fn listing(self: &Archive, inside: &[u8], dismissed: bool, based_on: BasedOn, descending: bool) -> Listing;
        fn count(self: &Archive, inside: &[u8], dismissed: bool) -> i64;
        fn find(self: &Archive, inside: &[u8], query: &str, dismissed: bool, based_on: BasedOn, descending: bool) -> Vec<Entry>;

        type Searching;
        fn search(path: &[u8], query: &str, dismissed: bool) -> Box<Searching>;
        fn results(self: &Searching, based_on: BasedOn, descending: bool) -> Vec<Entry>;
        fn done(self: &Searching) -> bool;

        type Watcher;
        fn watch(path: &[u8]) -> Box<Watcher>;
        fn descriptor(self: &Watcher) -> i32;
        fn changed(self: &Watcher) -> bool;

        type Core;
        fn new_core() -> Box<Core>;
        fn trash_listing(core: &Core, based_on: BasedOn, descending: bool) -> Listing;
        fn copy(self: &Core, sources: &Vec<PathBar>, goal: &[u8]) -> Box<Job>;
        fn relocate(self: &Core, sources: &Vec<PathBar>, goal: &[u8]) -> Box<Job>;
        fn to_trash(self: &Core, sources: &Vec<PathBar>) -> Box<Job>;
        fn erase(self: &Core, sources: &Vec<PathBar>) -> Box<Job>;
        fn restore(self: &Core, from_trash: &Vec<PathBar>) -> Box<Job>;
        fn empty_out(self: &Core) -> Box<Job>;
        fn rename(self: &Core, path: &[u8], name: &[u8]) -> Box<Job>;
        fn new_folder(self: &Core, kde: &[u8], name: &[u8]) -> Box<Job>;
        /// Extract each next to itself; empty password = none; Heslo error = missing or wrong
        fn expand(self: &Core, archives: &Vec<PathBar>, secret: &str) -> Box<Job>;
        /// Extract selected items into destination; for_opening = preview only, not in history
        fn extract_selection(self: &Core, archive: &[u8], co: &Vec<PathBar>, destination: &[u8], secret: &str, for_opening: bool) -> Box<Job>;
        fn pack(self: &Core, sources: &Vec<PathBar>, goal: &[u8]) -> Box<Job>;
        fn undo(self: &Core) -> Box<Job>;
        fn again(self: &Core) -> Box<Job>;
        fn can_undo(self: &Core) -> Step;
        fn can_redo(self: &Core) -> Step;
        /// Same disk? Decides whether dragging moves or copies
        fn same_disk(a: &[u8], b: &[u8]) -> bool;

        type Job;
        fn status(self: &Job) -> TaskStatus;
        fn conflict(self: &Job) -> Conflict;
        fn respond(self: &Job, option: Choice, for_all: bool);
        fn cancel(self: &Job);
        fn result(self: &Job) -> Outcome;
    }
}

use operations::same_disk;
use sorting::search_key;
fn precedes(a: &str, b: &str) -> bool {
    sorting::key(a) < sorting::key(b)
}
fn vacant(c: &[u8]) -> Vec<u8> {
    let c = path(c);
    if c.symlink_metadata().is_ok() { bytes(&titles::vacant(&c, false)) } else { bytes(&c) }
}

pub(crate) use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};

pub(crate) fn path(b: &[u8]) -> PathBuf {
    PathBuf::from(std::ffi::OsStr::from_bytes(b))
}
pub(crate) fn bytes(c: &Path) -> Vec<u8> {
    c.as_os_str().as_bytes().to_vec()
}
