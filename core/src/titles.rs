// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::most::Kind;
use std::ffi::{OsStr, OsString};
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

pub const MAX_LENGTH: usize = 255;

/// Display name: control and text direction characters become visible marks
pub fn display(name: &OsStr) -> String {
    name.to_string_lossy().chars().map(|z| if z.is_control() || matches!(z, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200e}' | '\u{200f}') { '\u{fffd}' } else { z }).collect()
}

pub fn over(name: &OsStr) -> Result<(), Kind> {
    let b = name.as_bytes();
    if b.is_empty() || b == b"." || b == b".." || b.contains(&b'/') || b.contains(&0) {
        return Err(Kind::BadTitle);
    }
    if b.len() > MAX_LENGTH { Err(Kind::LongTitle) } else { Ok(()) }
}

/// Split into name and suffix with dot; keeps double archive suffixes, none for folders
fn split(b: &[u8], folder: bool) -> (&[u8], &[u8]) {
    if folder {
        return (b, b"");
    }
    let Some(mut t) = b.iter().rposition(|z| *z == b'.').filter(|t| *t > 0) else { return (b, b"") };
    if b[..t].ends_with(b".tar") && t > 4 {
        t -= 4;
    }
    if b.len() - t > 16 || b[t..].contains(&b' ') { (b, b"") } else { b.split_at(t) }
}

pub fn without_extension(name: &OsStr) -> OsString {
    OsString::from_vec(split(name.as_bytes(), false).0.to_vec())
}

fn shorten(b: &[u8], most: usize) -> &[u8] {
    if b.len() <= most {
        return b;
    }
    let mut k = most;
    while k > 0 && b[k] & 0xc0 == 0x80 {
        k -= 1;
    }
    &b[..k]
}

pub fn following(name: &OsStr, folder: bool, n: u32) -> OsString {
    let (base, suffix) = split(name.as_bytes(), folder);
    let mut z = base;
    if base.ends_with(b")") {
        if let Some(o) = base.windows(2).rposition(|d| d == b" (") {
            let c = &base[o + 2..base.len() - 1];
            if o > 0 && !c.is_empty() && c.len() < 6 && c.iter().all(u8::is_ascii_digit) {
                z = &base[..o];
            }
        }
    }
    let end = [format!(" ({n})").as_bytes(), suffix].concat();
    let mut v = shorten(z, MAX_LENGTH.saturating_sub(end.len())).to_vec();
    v.extend(end);
    OsString::from_vec(v)
}

pub fn vacant(path: &Path, folder: bool) -> PathBuf {
    let name = path.file_name().unwrap_or_default();
    (2..).map(|n| path.with_file_name(following(name, folder, n))).find(|c| c.symlink_metadata().is_err()).unwrap()
}

pub const TEMPORARY: &str = ".files-";
static ORDER: AtomicU64 = AtomicU64::new(0);

/// Name of a partial file: hidden, unique and short
pub fn temporary(folder: &Path) -> PathBuf {
    folder.join(format!("{TEMPORARY}{}-{}.part", std::process::id(), ORDER.fetch_add(1, Ordering::Relaxed)))
}
/// Trash name short enough to still fit the .trashinfo suffix
pub fn for_trash(name: &OsStr, n: u32) -> OsString {
    let end = if n < 2 { String::new() } else { format!(".{n}") };
    let mut v = shorten(name.as_bytes(), MAX_LENGTH - 10 - end.len()).to_vec();
    v.extend(end.as_bytes());
    OsString::from_vec(v)
}
