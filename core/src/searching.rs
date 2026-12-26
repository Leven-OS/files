// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::most::{BasedOn, Entry};
use crate::{path, sorting, listing};
use std::collections::VecDeque;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

pub const MOST: usize = 5000;

#[derive(Default)]
struct Status {
    found: Mutex<Vec<Entry>>,
    done: AtomicBool,
    enough: AtomicBool,
}
pub struct Searching(Arc<Status>);

impl Drop for Searching {
    fn drop(&mut self) {
        self.0.enough.store(true, Ordering::Relaxed);
    }
}
impl Searching {
    pub fn results(&self, based_on: BasedOn, descending: bool) -> Vec<Entry> {
        let v = self.0.found.lock().unwrap().clone();
        sorting::sort(v, based_on, descending)
    }
    pub fn done(&self) -> bool {
        self.0.done.load(Ordering::Acquire)
    }
}

pub fn search(kde: &[u8], query: &str, dismissed: bool) -> Box<Searching> {
    let status = Arc::new(Status::default());
    let (s, root, query) = (status.clone(), path(kde), sorting::search_key(query));
    std::thread::spawn(move || {
        walk(&s, &root, &query, dismissed);
        s.done.store(true, Ordering::Release);
    });
    Box::new(Searching(status))
}

/// Breadth first so near results show first; does not enter folder links
fn walk(s: &Status, root: &Path, query: &str, dismissed: bool) {
    let mut queue = VecDeque::from([PathBuf::new()]);
    while let Some(pod) = queue.pop_front() {
        let Ok(r) = std::fs::read_dir(root.join(&pod)) else { continue };
        let mut newer = Vec::new();
        for z in r.flatten() {
            if s.enough.load(Ordering::Relaxed) {
                return;
            }
            let j = z.file_name();
            if !dismissed && j.as_encoded_bytes().first() == Some(&b'.') {
                continue;
            }
            let rel = pod.join(&j);
            if z.file_type().is_ok_and(|t| t.is_dir()) && !["/proc", "/sys", "/dev", "/run"].iter().any(|k| z.path() == Path::new(k)) {
                queue.push_back(rel.clone());
            }
            if sorting::search_key(&j.to_string_lossy()).contains(query) {
                newer.extend(listing::entry(&z.path(), crate::bytes(&rel), &j));
            }
        }
        let mut n = s.found.lock().unwrap();
        n.extend(newer);
        if n.len() >= MOST {
            n.truncate(MOST);
            return;
        }
    }
}
