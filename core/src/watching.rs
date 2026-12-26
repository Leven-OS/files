// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//! Watch one folder via inotify, no thread: the window waits on the descriptor
use rustix::fs::inotify::{self, CreateFlags, WatchFlags};
use std::mem::MaybeUninit;
use std::os::fd::{AsRawFd, OwnedFd};

pub struct Watcher(Option<OwnedFd>);

pub fn watch(c: &[u8]) -> Box<Watcher> {
    let fd = inotify::init(CreateFlags::CLOEXEC | CreateFlags::NONBLOCK).ok();
    // Writes are not watched, copying a large file would keep redrawing the folder
    let co = WatchFlags::CREATE | WatchFlags::DELETE | WatchFlags::MOVED_FROM | WatchFlags::MOVED_TO | WatchFlags::CLOSE_WRITE | WatchFlags::ATTRIB | WatchFlags::DELETE_SELF | WatchFlags::MOVE_SELF | WatchFlags::ONLYDIR;
    Box::new(Watcher(fd.filter(|fd| inotify::add_watch(fd, crate::path(c), co).is_ok())))
}

impl Watcher {
    /// -1 = the folder cannot be watched (network disk, limit reached)
    pub fn descriptor(&self) -> i32 {
        self.0.as_ref().map_or(-1, |f| f.as_raw_fd())
    }
    pub fn changed(&self) -> bool {
        let Some(fd) = &self.0 else { return false };
        let mut spot = [MaybeUninit::<u8>::uninit(); 8192];
        let mut r = inotify::Reader::new(fd, &mut spot);
        let mut yes = false;
        while let Ok(u) = r.next() {
            yes |= !u.file_name().is_some_and(|j| j.to_bytes().starts_with(crate::titles::TEMPORARY.as_bytes()));
        }
        yes
    }
}
