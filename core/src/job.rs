// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::history::{latest, History, Destination, Write, Record};
use crate::trash::TrashCans;
use crate::most::{PathBar, Kind, Phase, Step, Work, TaskStatus, Conflict, Outcome, Choice, Fault};
use crate::operations::{Failure, Workshop, ModeKind, Stop, Resolved};
use crate::{bytes, path, titles};
use std::ffi::OsStr;
use std::fs::Metadata;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::MetadataExt;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering::Relaxed};
use std::sync::{Arc, Condvar, Mutex};

const MAX_ERRORS: usize = 200;

#[derive(Default)]
struct InnerContent {
    label: String,
    completion: bool,
    conflict: Option<Conflict>,
    answer: Option<(Choice, bool)>,
    errors: Vec<Failure>,
    created_items: Vec<PathBuf>,
    count: u64,
    done: bool,
}
#[derive(Default)]
pub struct Progress {
    cancel_button: AtomicBool,
    byte_count: AtomicU64,
    total_bytes: AtomicU64,
    entry_count: AtomicU64,
    total_entries: AtomicU64,
    v: Mutex<InnerContent>,
    bell: Condvar,
    #[cfg(test)]
    pub cancel_after: AtomicU64,
}
impl Progress {
    #[cfg(test)]
    pub fn test(po: u64) -> Self {
        Progress { cancel_after: po.into(), ..Default::default() }
    }
    pub fn is_cancelled(&self) -> bool {
        self.cancel_button.load(Relaxed)
    }
    pub fn cancel(&self) {
        self.cancel_button.store(true, Relaxed);
        let _v = self.v.lock().unwrap();
        self.bell.notify_all();
    }
    pub fn add_up(&self, byte_count: u64, entry_count: u64) {
        self.byte_count.fetch_add(byte_count, Relaxed);
        self.entry_count.fetch_add(entry_count, Relaxed);
    }
    pub fn add_tree(&self, m: &Metadata) {
        self.add_up(if m.is_dir() { 0 } else { m.size() }, 1);
    }
    pub fn total(&self, byte_count: u64, entry_count: u64) {
        self.total_bytes.store(byte_count, Relaxed);
        self.total_entries.store(entry_count, Relaxed);
    }
    pub fn label(&self, c: &Path) {
        let n = titles::display(c.file_name().unwrap_or_default());
        self.v.lock().unwrap().label = n;
    }
    pub fn phase(&self, f: Phase) {
        self.v.lock().unwrap().completion = f == Phase::Completion;
    }
    pub fn add_error(&self, c: Failure) {
        let mut v = self.v.lock().unwrap();
        if v.errors.len() < MAX_ERRORS {
            v.errors.push(c);
        }
    }
    pub fn wait_for_reply(&self, s: Conflict) -> Option<(Choice, bool)> {
        let mut v = self.v.lock().unwrap();
        v.answer = None;
        v.conflict = Some(s);
        while v.answer.is_none() && !self.is_cancelled() {
            v = self.bell.wait(v).unwrap();
        }
        v.conflict = None;
        v.answer.take()
    }
    #[cfg(test)]
    pub fn test_step(&self) {
        if self.cancel_after.load(Relaxed) > 0 && self.cancel_after.fetch_sub(1, Relaxed) == 1 {
            self.cancel_button.store(true, Relaxed);
        }
    }
}

pub struct Job {
    pub p: Arc<Progress>,
    work: Work,
    back: bool,
}
impl Job {
    pub fn status(&self) -> TaskStatus {
        let (total, total_entries) = (self.p.total_bytes.load(Relaxed), self.p.total_entries.load(Relaxed));
        let (byte_count, entry_count) = (self.p.byte_count.load(Relaxed), self.p.entry_count.load(Relaxed));
        let v = self.p.v.lock().unwrap();
        TaskStatus {
            work: self.work, back: self.back, label: v.label.clone(), done: v.done, cancelled: self.p.is_cancelled(), waiting: v.conflict.is_some() && v.answer.is_none() && !self.p.is_cancelled(),
            phase: if v.completion { Phase::Completion } else if byte_count + entry_count > 0 { Phase::Transfer } else { Phase::Preparation },
            byte_count: byte_count.min(total), total_bytes: total, entry_count: entry_count.min(total_entries), total_entries,
        }
    }
    pub fn conflict(&self) -> Conflict {
        self.p.v.lock().unwrap().conflict.clone().unwrap_or(Conflict { label: String::new(), folder: false, can_replace: false, to_trash: false, old_size: 0, old_changed: 0, new_size: 0, new_changed: 0 })
    }
    pub fn respond(&self, option: Choice, for_all: bool) {
        let mut v = self.p.v.lock().unwrap();
        // A second click must not answer a question not yet seen
        if v.conflict.is_some() && v.answer.is_none() {
            v.answer = Some((option, for_all));
            self.p.bell.notify_all();
        }
    }
    pub fn cancel(&self) {
        self.p.cancel();
    }
    pub fn result(&self) -> Outcome {
        let v = self.p.v.lock().unwrap();
        Outcome {
            faults: v.errors.iter().map(|c| Fault { kind: c.kind, path: bytes(&c.path), description: c.description.clone() }).collect(),
            created_items: v.created_items.iter().map(|c| PathBar { b: bytes(c) }).collect(), count: v.count,
        }
    }
}

pub struct Core {
    trash_cans: Arc<TrashCans>,
    history: Arc<Mutex<History>>,
}
pub fn new_core() -> Box<Core> {
    Box::new(Core::with_trash(TrashCans::from_environment()))
}
fn paths(z: &[PathBar]) -> Vec<PathBuf> {
    z.iter().map(|c| path(&c.b)).collect()
}

impl Core {
    pub fn with_trash(k: TrashCans) -> Self {
        Core { trash_cans: Arc::new(k), history: Arc::default() }
    }
    pub fn trash_cans(&self) -> &TrashCans {
        &self.trash_cans
    }

    /// Run in its own thread; what got done stays undoable even after cancel or crash
    fn launch(&self, work: Work, destination: Destination, p: Progress, co: impl FnOnce(&mut Workshop) -> Resolved<u64> + Send + 'static) -> Box<Job> {
        let p = Arc::new(p);
        let (q, trash_cans, history) = (p.clone(), self.trash_cans.clone(), self.history.clone());
        std::thread::spawn(move || {
            let mut d = Workshop::fresh_one(&q, &trash_cans);
            let v = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| co(&mut d)));
            let count = match v {
                Ok(Ok(n)) => n,
                Ok(Err(Stop::Cancelled)) => 0,
                Ok(Err(Stop::Failure(c))) => { d.error(c); 0 }
                Err(_) => { d.error(Failure { kind: Kind::Others, path: PathBuf::new(), description: "panic".into() }); 0 }
            };
            let steps = std::mem::take(&mut d.record);
            let created_items = steps.iter().filter_map(|z| match z {
                Record::Created { path } | Record::Relocated { destination: path, .. } => Some(path.clone()),
                _ => None,
            }).collect();
            if !steps.is_empty() && work != Work::Opening {
                let count = if count > 0 { count } else { steps.len() as u64 };
                history.lock().unwrap().add(destination, Write { work, count, steps });
            }
            let mut v = q.v.lock().unwrap();
            v.created_items = created_items;
            v.count = count;
            v.done = true;
        });
        Box::new(Job { p, work, back: destination != Destination::FreshOne })
    }

    fn transfer(&self, sources: &[PathBar], goal: &[u8], mode: ModeKind, p: Progress) -> Box<Job> {
        let (sources, goal) = (paths(sources), path(goal));
        self.launch(if mode == ModeKind::Duplicate { Work::Copying } else { Work::Relocate }, Destination::FreshOne, p, move |d| {
            let other_disk = |z: &PathBuf| z.symlink_metadata().ok().zip(goal.metadata().ok()).is_none_or(|(a, b)| a.dev() != b.dev());
            let pres: Vec<_> = sources.iter().filter(|z| other_disk(z)).cloned().collect();
            // A move on the same disk is a rename, no space check or counting
            if mode == ModeKind::Duplicate { d.compute(&sources, Some(&goal))? } else if !pres.is_empty() { d.compute(&pres, Some(&goal))? } else { d.p.total(0, sources.len() as u64) }
            let mut n = 0;
            for z in &sources {
                let Some(j) = z.file_name() else { d.error(Failure::fresh_one(Kind::Unsupported, z)); continue };
                // Dragging out of trash restores elsewhere: original name, trash record removed
                let v = match if mode == ModeKind::Relocate { d.trash_cans.find_stashed(z) } else { None } {
                    Some(o) => d.restore(&o.kde, &goal.join(o.original.as_deref().and_then(Path::file_name).unwrap_or(j))),
                    None => d.transfer(z, &goal.join(j), mode),
                };
                n += d.tolerate(v)? as u64;
            }
            if mode == ModeKind::Duplicate && !pres.is_empty() {
                d.flush(&goal);
            }
            Ok(n)
        })
    }
    pub fn copy(&self, sources: &Vec<PathBar>, goal: &[u8]) -> Box<Job> {
        self.transfer(sources, goal, ModeKind::Duplicate, Progress::default())
    }
    pub fn relocate(&self, sources: &Vec<PathBar>, goal: &[u8]) -> Box<Job> {
        self.transfer(sources, goal, ModeKind::Relocate, Progress::default())
    }
    #[cfg(test)]
    pub fn transfer_and_cancel(&self, sources: &[PathBar], goal: &[u8], mode: ModeKind, po: u64) -> Box<Job> {
        self.transfer(sources, goal, mode, Progress { cancel_after: po.into(), ..Default::default() })
    }

    fn for_each(&self, work: Work, co: Vec<PathBuf>, should_compute: bool, run_job: impl Fn(&mut Workshop, &Path) -> Resolved<bool> + Send + 'static) -> Box<Job> {
        self.launch(work, Destination::FreshOne, Progress::default(), move |d| {
            if should_compute { d.compute(&co, None)? } else { d.p.total(0, co.len() as u64) }
            let mut n = 0;
            for c in &co {
                let v = run_job(d, c);
                n += d.tolerate(v)? as u64;
            }
            Ok(n)
        })
    }
    pub fn to_trash(&self, sources: &Vec<PathBar>) -> Box<Job> {
        self.for_each(Work::Trash, paths(sources), false, |d, c| d.to_trash(c))
    }
    pub fn erase(&self, sources: &Vec<PathBar>) -> Box<Job> {
        self.for_each(Work::Erasing, paths(sources), true, |d, c| d.erase(c))
    }
    pub fn empty_out(&self) -> Box<Job> {
        let everything = self.trash_cans.contents().into_iter().map(|o| o.kde.file).collect();
        self.for_each(Work::Emptying, everything, true, |d, c| d.erase(c))
    }
    pub fn restore(&self, from_trash: &Vec<PathBar>) -> Box<Job> {
        self.for_each(Work::Restoring, paths(from_trash), false, |d, c| {
            let o = d.trash_cans.find_stashed(c).ok_or_else(|| Failure::fresh_one(Kind::Missing, c))?;
            let destination = o.original.ok_or_else(|| Failure::fresh_one(Kind::UnknownOrigin, c))?;
            d.restore(&o.kde, &destination)
        })
    }
    pub fn rename(&self, c: &[u8], name: &[u8]) -> Box<Job> {
        let (c, j) = (path(c), OsStr::from_bytes(name).to_owned());
        self.for_each(Work::Renaming, vec![c], false, move |d, c| d.rename(c, &j))
    }
    pub fn new_folder(&self, kde: &[u8], name: &[u8]) -> Box<Job> {
        let c = path(kde).join(OsStr::from_bytes(name));
        self.for_each(Work::NewFolder, vec![c], false, |d, c| {
            titles::over(c.file_name().unwrap_or_default()).map_err(|e| Failure::fresh_one(e, c))?;
            if c.symlink_metadata().is_ok() { d.new_folder(&titles::vacant(c, true)) } else { d.new_folder(c) }
        })
    }

    pub fn expand(&self, archives: &Vec<PathBar>, secret: &str) -> Box<Job> {
        self.extract_with(archives, secret, Progress::default())
    }
    pub fn extract_with(&self, archives: &[PathBar], secret: &str, p: Progress) -> Box<Job> {
        let (co, secret) = (paths(archives), secret.to_owned());
        self.launch(Work::Extracting, Destination::FreshOne, p, move |d| {
            d.compute(&co, None)?;
            let mut n = 0;
            for c in &co {
                let v = d.expand(c, &secret);
                n += d.tolerate(v)? as u64;
                d.p.add_up(0, 1);
            }
            Ok(n)
        })
    }
    pub fn extract_selection(&self, archive: &[u8], co: &Vec<PathBar>, destination: &[u8], secret: &str, for_opening: bool) -> Box<Job> {
        let (z, co, destination, secret) = (path(archive), paths(co), path(destination), secret.to_owned());
        self.launch(if for_opening { Work::Opening } else { Work::Extracting }, Destination::FreshOne, Progress::default(), move |d| {
            d.compute(std::slice::from_ref(&z), None)?;
            d.extract_selection(&z, &secret, &co, &destination)?;
            Ok(1)
        })
    }
    pub fn pack(&self, sources: &Vec<PathBar>, goal: &[u8]) -> Box<Job> {
        self.pack_with(sources, goal, Progress::default())
    }
    pub fn pack_with(&self, sources: &[PathBar], goal: &[u8], p: Progress) -> Box<Job> {
        let (co, goal) = (paths(sources), path(goal));
        self.launch(Work::Packing, Destination::FreshOne, p, move |d| {
            d.compute(&co, None)?;
            Ok(d.pack(&co, &goal)? as u64)
        })
    }

    fn read_back(&self, destination: Destination) -> Box<Job> {
        let mut h = self.history.lock().unwrap();
        let z = if destination == Destination::Again { h.back.pop() } else { h.again.pop() };
        drop(h);
        let Some(z) = z else { return self.launch(Work::Copying, destination, Progress::default(), |_| Ok(0)) };
        let history = self.history.clone();
        let (work, count) = (z.work, z.count);
        self.launch(work, destination, Progress::default(), move |d| {
            let mut steps = z.steps;
            d.p.total(0, steps.len() as u64);
            let mut done = 0;
            while let Some(k) = steps.last() {
                let v = d.undo(k);
                match d.tolerate(v) {
                    Ok(v) => done += v as u64,
                    Err(e) => {
                        // Interrupted undo: the rest stays in history and can be finished
                        history.lock().unwrap().add(if destination == Destination::Again { Destination::Back } else { Destination::Again }, Write { work, count, steps });
                        return Err(e);
                    }
                }
                steps.pop();
            }
            Ok(if done > 0 { count } else { 0 })
        })
    }
    pub fn undo(&self) -> Box<Job> {
        self.read_back(Destination::Again)
    }
    pub fn again(&self) -> Box<Job> {
        self.read_back(Destination::Back)
    }
    pub fn can_undo(&self) -> Step {
        latest(&self.history.lock().unwrap().back)
    }
    pub fn can_redo(&self) -> Step {
        latest(&self.history.lock().unwrap().again)
    }
}
