// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::most::Disk;
use std::os::unix::ffi::OsStringExt;
use std::path::PathBuf;

pub struct Attachment {
    pub destination: PathBuf,
    pub typ: String,
    pub sourceRef: String,
}

/// The kernel writes spaces and other special characters in octal (\040)
fn spell_out(s: &str) -> Vec<u8> {
    let (b, mut v, mut i) = (s.as_bytes(), Vec::new(), 0);
    while i < b.len() {
        match b.get(i + 1..i + 4).and_then(|c| std::str::from_utf8(c).ok()).and_then(|c| u8::from_str_radix(c, 8).ok()) {
            Some(z) if b[i] == b'\\' => { v.push(z); i += 4 }
            _ => { v.push(b[i]); i += 1 }
        }
    }
    v
}

pub fn parse(mountinfo: &str) -> Vec<Attachment> {
    mountinfo.lines().filter_map(|r| {
        let (a, b) = r.split_once(" - ")?;
        let mut b = b.split(' ');
        Some(Attachment { destination: PathBuf::from(std::ffi::OsString::from_vec(spell_out(a.split(' ').nth(4)?))), typ: b.next()?.into(), sourceRef: String::from_utf8_lossy(&spell_out(b.next()?)).into_owned() })
    }).collect()
}

pub fn attachment() -> Vec<Attachment> {
    std::fs::read("/proc/self/mountinfo").map(|b| parse(&String::from_utf8_lossy(&b))).unwrap_or_default()
}

pub fn for_person(p: &Attachment) -> bool {
    const INTERNAL: [&str; 16] = ["tmpfs", "devtmpfs", "overlay", "squashfs", "proc", "sysfs", "cgroup2", "cgroup", "devpts", "rootfs", "autofs", "mqueue", "debugfs", "fuse.portal", "fuse.gvfsd-fuse", "hugetlbfs"];
    if INTERNAL.contains(&p.typ.as_str()) {
        return false;
    }
    // Folders WSL itself puts into /mnt
    if p.destination.starts_with("/mnt/wslg") || p.destination.starts_with("/mnt/wsl") {
        return false;
    }
    let v = |k: &str| p.destination.starts_with(k) && p.destination != PathBuf::from(k);
    v("/media") || v("/run/media") || v("/mnt")
        || p.sourceRef.starts_with("/dev/") && !p.sourceRef.starts_with("/dev/loop") && !["/", "/boot", "/efi", "/usr", "/var", "/snap", "/home", "/tmp", "/etc", "/run", "/opt", "/nix"].iter().any(|k| if *k == "/" { p.destination == PathBuf::from("/") } else { p.destination.starts_with(k) })
}

fn volume_label(sourceRef: &str) -> Option<String> {
    let goal = std::fs::canonicalize(sourceRef).ok()?;
    std::fs::read_dir("/dev/disk/by-label").ok()?.flatten().find(|z| std::fs::canonicalize(z.path()).is_ok_and(|c| c == goal)).map(|z| {
        // udev writes special characters as \x20
        let s = z.file_name().to_string_lossy().into_owned();
        let mut parts = s.split("\\x");
        let mut v = parts.next().unwrap_or("").as_bytes().to_vec();
        for c in parts {
            match c.get(..2).and_then(|h| u8::from_str_radix(h, 16).ok()) {
                Some(z) => { v.push(z); v.extend(&c.as_bytes()[2..]) }
                None => v.extend(c.as_bytes()),
            }
        }
        String::from_utf8_lossy(&v).into_owned()
    })
}

pub fn drives() -> Vec<Disk> {
    let system = Attachment { destination: "/".into(), typ: String::new(), sourceRef: String::new() };
    let mut seen = std::collections::HashSet::new();
    std::iter::once((system, true)).chain(attachment().into_iter().filter(for_person).map(|p| (p, false))).filter(|(p, _)| seen.insert(p.destination.clone())).map(|(p, system)| {
        let (is_vacant, total) = rustix::fs::statvfs(&p.destination).map(|s| (s.f_bavail * s.f_frsize, s.f_blocks * s.f_frsize)).unwrap_or_default();
        let label = volume_label(&p.sourceRef).unwrap_or_else(|| p.destination.file_name().map(crate::titles::display).unwrap_or_default());
        Disk { path: crate::bytes(&p.destination), label, system, is_vacant, total }
    }).collect()
}
