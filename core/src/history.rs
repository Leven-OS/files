// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::trash::InTrash;
use crate::most::{Step, Work};
use std::path::PathBuf;

#[derive(Debug, Clone)]
pub enum Record {
    Created { path: PathBuf },
    Relocated { origin: PathBuf, destination: PathBuf },
    ToTrash { original: PathBuf, v: InTrash },
    FolderVanished { path: PathBuf, permissions: u32 },
}
pub struct Write {
    pub work: Work,
    pub count: u64,
    pub steps: Vec<Record>,
}
#[derive(Default)]
pub struct History {
    pub back: Vec<Write>,
    pub again: Vec<Write>,
}
const MOST: usize = 100;

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Destination {
    FreshOne,
    Back,
    Again,
}
impl History {
    pub fn add(&mut self, destination: Destination, z: Write) {
        if z.steps.is_empty() {
            return;
        }
        if destination == Destination::FreshOne {
            self.again.clear();
        }
        let s = if destination == Destination::Again { &mut self.again } else { &mut self.back };
        s.push(z);
        if s.len() > MOST {
            s.remove(0);
        }
    }
}
pub fn latest(s: &[Write]) -> Step {
    s.last().map_or(Step { je: false, work: Work::Copying, count: 0 }, |z| Step { je: true, work: z.work, count: z.count })
}
