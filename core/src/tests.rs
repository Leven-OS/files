// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
use crate::trash::TrashCans;
use crate::most::{PathBar, Kind, BasedOn, Entry, Choice};
use crate::operations::ModeKind;
use crate::job::{Core, Job};
use crate::*;
use std::fs;
use std::os::unix::fs::{symlink, MetadataExt, PermissionsExt};
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::{Duration, Instant};

struct Attempt {
    dir: PathBuf,
    differs: PathBuf,
    j: Core,
}
impl Drop for Attempt {
    fn drop(&mut self) {
        for d in [&self.dir, &self.differs] {
            let _ = std::process::Command::new("chmod").args(["-R", "u+rwx"]).arg(d).status();
            let _ = fs::remove_dir_all(d);
        }
    }
}
static N: AtomicU32 = AtomicU32::new(0);
fn attempt() -> Attempt {
    let n = format!("soubory-zkouska-{}-{}", std::process::id(), N.fetch_add(1, Ordering::Relaxed));
    let beside = std::env::current_exe().unwrap().parent().unwrap().canonicalize().unwrap();
    let (dir, differs) = (beside.join(&n), Path::new("/dev/shm").join(&n));
    for d in [&dir, &differs] {
        fs::create_dir(d).unwrap();
    }
    assert_ne!(dir.metadata().unwrap().dev(), differs.metadata().unwrap().dev(), "the test needs two different disks");
    let j = Core::with_trash(TrashCans::test(dir.join("kos"), vec![differs.clone()]));
    Attempt { dir, differs, j }
}
impl Attempt {
    fn c(&self, s: &str) -> PathBuf {
        let c = self.dir.join(s);
        fs::create_dir_all(c.parent().unwrap()).unwrap();
        c
    }
    fn write_out(&self, s: &str, t: &str) -> PathBuf {
        let c = self.c(s);
        fs::write(&c, t).unwrap();
        c
    }
    fn folder(&self, s: &str) -> PathBuf {
        let c = self.c(s);
        fs::create_dir_all(&c).unwrap();
        c
    }
}
fn v(c: &[&Path]) -> Vec<PathBar> {
    c.iter().map(|c| PathBar { b: bytes(c) }).collect()
}
fn cti(c: impl AsRef<Path>) -> String {
    fs::read_to_string(c.as_ref()).unwrap_or_else(|e| format!("<{e}>"))
}
fn complete(u: Box<Job>, option: Option<Choice>, everything: bool) -> (Vec<Kind>, usize) {
    let (beginning, mut question_count) = (Instant::now(), 0);
    loop {
        let s = u.status();
        if s.done {
            return (u.result().faults.iter().map(|z| z.kind).collect(), question_count);
        }
        if s.waiting {
            u.respond(option.expect("unexpected question"), everything);
            question_count += 1;
        }
        assert!(beginning.elapsed() < Duration::from_secs(60), "job did not finish");
        std::thread::sleep(Duration::from_micros(200));
    }
}
fn ok(u: Box<Job>) {
    assert_eq!(complete(u, None, false), (vec![], 0));
}
fn names(c: &Path) -> Vec<String> {
    let mut v: Vec<_> = fs::read_dir(c).unwrap().map(|z| z.unwrap().file_name().to_string_lossy().into_owned()).collect();
    v.sort();
    v
}

#[test]
fn sorting_czech_and_natural() {
    let p = |j: &str, folder| Entry { name: j.into(), view_display: j.into(), folder, link: false, is_broken: false, concealed: false, extent: 0, changed: 0, original: vec![] };
    let wanted = ["Zebra", "auto", "cesta", "číslo", "dům", "soubor 2", "soubor 010", "soubor 10b", "háj", "chata", "Chyba", "ibis", "rak", "řeka", "sova", "šíp", "zima", "žába"];
    let mut pairs: Vec<_> = wanted.iter().map(|j| p(j, *j == "Zebra")).collect();
    pairs.reverse();
    let mut wanted: Vec<_> = wanted.to_vec();
    wanted[1..].sort_by_key(|j| sorting::key(j));
    let v: Vec<_> = sorting::sort(pairs, BasedOn::Label, false).into_iter().map(|p| p.view_display).collect();
    assert_eq!(v, ["Zebra", "auto", "cesta", "číslo", "dům", "háj", "chata", "Chyba", "ibis", "rak", "řeka", "soubor 2", "soubor 010", "soubor 10b", "sova", "šíp", "zima", "žába"]);
    assert_eq!(search_key("Příliš ŽLUŤOUČKÝ"), "prilis zlutoucky");
}

#[test]
fn vacant_names() {
    let d = |j: &str, s, n| titles::following(j.as_ref(), s, n).into_string().unwrap();
    assert_eq!(d("zpráva.pdf", false, 2), "zpráva (2).pdf");
    assert_eq!(d("zpráva (2).pdf", false, 3), "zpráva (3).pdf");
    assert_eq!(d("a.tar.gz", false, 2), "a (2).tar.gz");
    assert_eq!(d("verze 1.2", true, 2), "verze 1.2 (2)");
    assert_eq!(d(".bashrc", false, 2), ".bashrc (2)");
    let long_ones = d(&("ž".repeat(125) + ".txt"), false, 2);
    assert!(long_ones.len() <= 255 && long_ones.ends_with("ž (2).txt"));
    for (j, error) in [("", Kind::BadTitle), ("..", Kind::BadTitle), ("a/b", Kind::BadTitle), (&"ž".repeat(128), Kind::LongTitle)] {
        assert_eq!(titles::over(j.as_ref()), Err(error));
    }
    assert_eq!(titles::display("a\u{202e}gpj.exe\n".as_ref()), "a\u{fffd}gpj.exe\u{fffd}");
}

#[test]
fn tree_copy_keeps_everything() {
    for elsewhere in [false, true] {
        let p = attempt();
        let z = p.folder("zdroj");
        p.write_out("zdroj/a.sh", "#!/bin/sh");
        p.write_out("zdroj/pod/b.txt", "obsah");
        fs::set_permissions(z.join("a.sh"), PermissionsExt::from_mode(0o750)).unwrap();
        std::process::Command::new("touch").args(["-d", "2001-02-03 04:05:06"]).arg(z.join("a.sh")).status().unwrap();
        symlink("pod/b.txt", z.join("odkaz")).unwrap();
        symlink("/neexistuje", z.join("rozbity")).unwrap();
        symlink("..", z.join("smycka")).unwrap();
        fs::set_permissions(z.join("pod"), PermissionsExt::from_mode(0o555)).unwrap();
        let goal = if elsewhere { p.differs.clone() } else { p.folder("cil") };
        ok(p.j.copy(&v(&[&z]), goal.as_os_str().as_bytes()));
        let k = goal.join("zdroj");
        assert_eq!(cti(k.join("pod/b.txt")), "obsah");
        let (a, b) = (z.join("a.sh").metadata().unwrap(), k.join("a.sh").metadata().unwrap());
        assert_eq!((a.mode(), a.mtime(), a.mtime_nsec()), (b.mode(), b.mtime(), b.mtime_nsec()));
        assert_eq!(k.join("pod").metadata().unwrap().mode() & 0o777, 0o555);
        assert_eq!(fs::read_link(k.join("smycka")).unwrap(), Path::new(".."));
        assert_eq!(fs::read_link(k.join("rozbity")).unwrap(), Path::new("/neexistuje"));
        assert_eq!(names(&goal), ["zdroj"], "no partial file left");
        // Pasting into the same folder makes a second copy without asking
        ok(p.j.copy(&v(&[&k]), goal.as_os_str().as_bytes()));
        assert_eq!(names(&goal), ["zdroj", "zdroj (2)"]);
    }
}

#[test]
fn sparse_file_stays_sparse() {
    let p = attempt();
    let z = p.c("obraz.img");
    let f = fs::File::create(&z).unwrap();
    f.set_len(3 << 30).unwrap();
    std::os::unix::fs::FileExt::write_all_at(&f, b"uprostred", 1 << 30).unwrap();
    drop(f);
    ok(p.j.copy(&v(&[&z]), p.differs.as_os_str().as_bytes()));
    let k = p.differs.join("obraz.img");
    let m = k.metadata().unwrap();
    assert_eq!(m.len(), 3 << 30);
    assert!(m.blocks() * 512 < 1 << 20, "copy takes up {} B", m.blocks() * 512);
    let mut b = [0; 9];
    std::os::unix::fs::FileExt::read_exact_at(&fs::File::open(&k).unwrap(), &mut b, 1 << 30).unwrap();
    assert_eq!(&b, b"uprostred");
}

#[test]
fn file_conflict() {
    for elsewhere in [false, true] {
        for mode in [ModeKind::Duplicate, ModeKind::Relocate] {
            for option in [Choice::Skip, Choice::KeepBoth, Choice::Replace] {
                let p = attempt();
                let z = p.write_out("z/a.txt", "nový");
                let goal = if elsewhere { p.differs.clone() } else { p.folder("cil") };
                fs::write(goal.join("a.txt"), "starý").unwrap();
                let (sources, destination) = (v(&[&z]), goal.as_os_str().as_bytes());
                let u = if mode == ModeKind::Duplicate { p.j.copy(&sources, destination) } else { p.j.relocate(&sources, destination) };
                assert_eq!(complete(u, Some(option), false), (vec![], 1));
                let vanished = mode == ModeKind::Relocate && option != Choice::Skip;
                assert_eq!(z.exists(), !vanished);
                assert_eq!(cti(goal.join("a.txt")), if option == Choice::Replace { "nový" } else { "starý" });
                assert_eq!(goal.join("a (2).txt").exists(), option == Choice::KeepBoth);
                if option == Choice::Skip {
                    assert!(!p.j.can_undo().je);
                    continue;
                }
                if option == Choice::Replace {
                    assert_eq!(p.j.trash_cans().contents().len(), 1, "replaced file is in trash");
                }
                ok(p.j.undo());
                assert_eq!(cti(goal.join("a.txt")), "starý");
                assert_eq!(cti(&z), "nový");
                assert!(!goal.join("a (2).txt").exists());
                ok(p.j.again());
                assert_eq!(cti(goal.join(if option == Choice::Replace { "a.txt" } else { "a (2).txt" })), "nový");
                assert_eq!(z.exists(), !vanished);
            }
        }
    }
}

#[test]
fn folder_merge_and_option_for_all() {
    let p = attempt();
    for i in 0..5 {
        p.write_out(&format!("z/album/{i}"), "nový");
        if i < 3 { p.write_out(&format!("cil/album/{i}"), "starý"); }
    }
    p.write_out("cil/album/jen tady", "zůstane");
    let (z, goal) = (p.c("z/album"), p.c("cil"));
    let u = p.j.relocate(&v(&[&z]), goal.as_os_str().as_bytes());
    // One question for folders, one for files
    assert_eq!(complete(u, Some(Choice::Replace), true), (vec![], 2));
    assert!(!z.exists());
    assert_eq!(names(&goal.join("album")).len(), 6);
    assert_eq!(cti(goal.join("album/2")), "nový");
    ok(p.j.undo());
    assert_eq!(names(&z).len(), 5);
    assert_eq!(names(&goal.join("album")), ["0", "1", "2", "jen tady"]);
    assert_eq!(cti(goal.join("album/2")), "starý");
}

#[test]
fn file_never_replaces_folder() {
    let p = attempt();
    let z = p.write_out("z/x", "soubor");
    p.write_out("cil/x/dulezite", "data");
    let u = p.j.copy(&v(&[&z]), p.c("cil").as_os_str().as_bytes());
    assert_eq!(complete(u, Some(Choice::Replace), true), (vec![], 1));
    assert_eq!(cti(p.c("cil/x/dulezite")), "data");
}

#[test]
fn folder_into_itself() {
    let p = attempt();
    p.write_out("a/b/c.txt", "x");
    symlink(p.c("a/b"), p.c("zkratka")).unwrap();
    for goal in ["a", "a/b", "zkratka"] {
        for relocate in [false, true] {
            let (z, destination) = (v(&[&p.c("a")]), bytes(&p.dir.join(goal)));
            let u = if relocate { p.j.relocate(&z, &destination) } else { p.j.copy(&z, &destination) };
            assert_eq!(complete(u, None, false).0, [Kind::IntoItself], "{goal}");
        }
    }
    assert_eq!(names(&p.c("a")), ["b"]);
    assert_eq!(names(&p.c("a/b")), ["c.txt"]);
    ok(p.j.relocate(&v(&[&p.c("a")]), p.dir.as_os_str().as_bytes()));
    assert_eq!(cti(p.c("a/b/c.txt")), "x");
}

#[test]
fn cancel_midway() {
    for mode in [ModeKind::Duplicate, ModeKind::Relocate] {
        let p = attempt();
        let small_calendar = p.write_out("z/0 maly", "x");
        let data: Vec<u8> = (0..40u32 << 20).map(|i| (i % 251) as u8).collect();
        let big = p.c("z/dir/velky");
        fs::create_dir_all(big.parent().unwrap()).unwrap();
        fs::write(&big, &data).unwrap();
        let u = p.j.transfer_and_cancel(&v(&[&small_calendar, &p.c("z/dir")]), p.differs.as_os_str().as_bytes(), mode, 3);
        assert!(complete(u, None, false).0.is_empty());
        assert_eq!(names(&p.differs), ["0 maly"], "nothing left of the interrupted folder");
        assert!(fs::read(&big).unwrap() == data, "the source is untouched");
        assert_eq!(small_calendar.exists(), mode == ModeKind::Duplicate);
        ok(p.j.undo());
        assert!(small_calendar.exists() && !p.differs.join("0 maly").exists());
    }
}

#[test]
fn cancel_during_question() {
    let p = attempt();
    let z = p.write_out("z/a", "nový");
    p.write_out("cil/a", "starý");
    let u = p.j.relocate(&v(&[&z]), p.c("cil").as_os_str().as_bytes());
    while !u.status().waiting { std::thread::yield_now() }
    u.cancel();
    complete(u, None, false);
    assert_eq!((cti(&z), cti(p.c("cil/a"))), ("nový".into(), "starý".into()));
}

#[test]
fn relocate_to_other_disk_and_back() {
    let p = attempt();
    p.write_out("z/a/b.txt", "obsah");
    symlink("a", p.c("z/odkaz")).unwrap();
    let z = p.c("z");
    ok(p.j.relocate(&v(&[&z]), p.differs.as_os_str().as_bytes()));
    assert!(!z.exists());
    assert_eq!(cti(p.differs.join("z/odkaz/b.txt")), "obsah");
    ok(p.j.undo());
    assert_eq!(cti(z.join("a/b.txt")), "obsah");
    assert!(names(&p.differs).is_empty());
}

#[test]
fn relocate_with_unreadable_file_loses_nothing() {
    if rustix::process::geteuid().is_root() { return }
    let p = attempt();
    p.write_out("z/a", "1");
    let confidential = p.write_out("z/tajny", "2");
    fs::set_permissions(&confidential, PermissionsExt::from_mode(0)).unwrap();
    let u = p.j.relocate(&v(&[&p.c("z")]), p.differs.as_os_str().as_bytes());
    assert_eq!(complete(u, None, false).0, [Kind::Access]);
    assert_eq!(names(&p.c("z")), ["a", "tajny"]);
    assert!(names(&p.differs).is_empty(), "no half copy left");
    // The copy is made without it and reports the error
    let u = p.j.copy(&v(&[&p.c("z")]), p.differs.as_os_str().as_bytes());
    assert_eq!(complete(u, None, false).0, [Kind::Access]);
    assert_eq!(names(&p.differs.join("z")), ["a"]);
}

#[test]
fn low_space_detected_beforehand() {
    let p = attempt();
    let z = p.c("velky");
    let s = rustix::fs::statvfs(&p.differs).unwrap();
    fs::File::create(&z).unwrap().set_len(s.f_bavail * s.f_frsize + (1 << 30)).unwrap();
    ok(p.j.copy(&v(&[&z]), p.differs.as_os_str().as_bytes()));
    // This one really needs the space: rejected before anything is written
    let filled = p.c("plny");
    let f = fs::File::create(&filled).unwrap();
    rustix::fs::fallocate(&f, rustix::fs::FallocateFlags::empty(), 0, s.f_bavail * s.f_frsize + (1 << 30)).unwrap();
    for relocate in [false, true] {
        let (z, destination) = (v(&[&filled]), bytes(&p.differs));
        let u = if relocate { p.j.relocate(&z, &destination) } else { p.j.copy(&z, &destination) };
        assert_eq!(complete(u, None, false).0, [Kind::Spot]);
    }
    assert!(filled.exists());
    assert_eq!(names(&p.differs), ["velky"]);
}

#[test]
fn foreign_chars_in_titles() {
    let p = attempt();
    let kde = p.folder("divne");
    let titles: Vec<Vec<u8>> = vec![b"\xff\xfe spatne".to_vec(), "řádek\nnový".into(), "100% #1?&=+.txt".into(), " mezery ".into(), "-rf".into(), "日本語 🙂".into(), "\"'\\".into(), b"\x80".to_vec(), "ž".repeat(127).into()];
    for n in &titles {
        fs::write(kde.join(path(n)), n).unwrap();
    }
    let all_same = |k: &Path| titles.iter().all(|n| fs::read(k.join(path(n))).is_ok_and(|b| b == *n));
    assert_eq!(listing(kde.as_os_str().as_bytes(), true, BasedOn::Label, false).entries.len(), titles.len());
    ok(p.j.relocate(&v(&[&kde]), p.differs.as_os_str().as_bytes()));
    assert!(all_same(&p.differs.join("divne")));
    ok(p.j.undo());
    let everything: Vec<_> = titles.iter().map(|n| kde.join(path(n))).collect();
    let everything: Vec<PathBar> = everything.iter().map(|c| PathBar { b: bytes(c) }).collect();
    ok(p.j.to_trash(&everything));
    assert!(names(&kde).is_empty());
    let trash = trash_listing(&p.j, BasedOn::Label, false);
    assert!(trash.entries.iter().all(|k| everything.iter().any(|c| c.b == k.original)));
    ok(p.j.restore(&trash.entries.iter().map(|k| PathBar { b: k.name.clone() }).collect()));
    assert!(all_same(&kde));
    assert!(p.j.trash_cans().contents().is_empty() && names(&p.c("kos/info")).is_empty());
}

#[test]
fn trash_by_specification() {
    let p = attempt();
    let a = p.write_out("dům/a b.txt", "1");
    ok(p.j.to_trash(&v(&[&a])));
    let info = cti(p.c("kos/info/a b.txt.trashinfo"));
    let lines: Vec<_> = info.lines().collect();
    assert_eq!(lines[0], "[Trash Info]");
    assert_eq!(lines[1], format!("Path={}/d%C5%AFm/a%20b.txt", p.dir.display()));
    assert!(lines[2].starts_with("DeletionDate=20") && lines[2].len() == 32, "{}", lines[2]);
    let k = trash_listing(&p.j, BasedOn::Label, false).entries;
    let ted = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs() as i64;
    assert!((ted - k[0].changed).abs() < 5);
    p.write_out("dům/a b.txt", "2");
    ok(p.j.to_trash(&v(&[&a])));
    assert_eq!(names(&p.c("kos/files")), ["a b.txt", "a b.txt.2"]);
    // On another disk the trash has its own folder and paths from the disk root
    let b = p.differs.join("b");
    fs::write(&b, "3").unwrap();
    ok(p.j.to_trash(&v(&[&b])));
    let trash = p.differs.join(format!(".Trash-{}", rustix::process::geteuid().as_raw()));
    assert_eq!(trash.metadata().unwrap().mode() & 0o777, 0o700);
    assert!(cti(trash.join("info/b.trashinfo")).contains("\nPath=b\n"));
    assert_eq!(p.j.trash_cans().contents().len(), 3);
    ok(p.j.undo());
    assert_eq!(cti(&b), "3");
}

#[test]
fn restore_to_taken_spot_and_erased_folder() {
    let p = attempt();
    let a = p.write_out("d/a", "1");
    ok(p.j.to_trash(&v(&[&a])));
    p.write_out("d/a", "2");
    let k = || p.j.trash_cans().contents().iter().map(|o| PathBar { b: bytes(&o.kde.file) }).collect::<Vec<_>>();
    assert_eq!(complete(p.j.restore(&k()), Some(Choice::Skip), false).1, 1);
    assert_eq!(k().len(), 1, "the skipped one stays in the trash");
    assert_eq!(complete(p.j.restore(&k()), Some(Choice::KeepBoth), false).1, 1);
    assert_eq!((cti(&a), cti(p.c("d/a (2)"))), ("2".into(), "1".into()));
    ok(p.j.to_trash(&v(&[&a])));
    fs::remove_dir_all(p.c("d")).unwrap();
    ok(p.j.restore(&k()));
    assert_eq!(cti(&a), "2");
}

#[test]
fn extract_from_trash_elsewhere() {
    let p = attempt();
    for t in ["1", "2"] { ok(p.j.to_trash(&v(&[&p.write_out("d/a", t)]))) }
    let goal = p.differs.join("cil");
    fs::create_dir(&goal).unwrap();
    ok(p.j.relocate(&v(&[&p.c("kos/files/a.2")]), &bytes(&goal)));
    assert_eq!(cti(goal.join("a")), "2");
    assert_eq!(names(&p.c("kos/info")), ["a.trashinfo"]);
}

#[test]
fn planted_trash_record_stays_inside() {
    let p = attempt();
    let b = p.differs.join("b");
    fs::write(&b, "3").unwrap();
    ok(p.j.to_trash(&v(&[&b])));
    let trash = p.differs.join(format!(".Trash-{}", rustix::process::geteuid().as_raw()));
    fs::write(trash.join("info/b.trashinfo"), "[Trash Info]\nPath=../../etc/x\nDeletionDate=2026-01-01T00:00:00\n").unwrap();
    let k = PathBar { b: bytes(&trash.join("files/b")) };
    assert_eq!(complete(p.j.restore(&vec![k]), None, false).0, [Kind::UnknownOrigin]);
    assert!(trash.join("files/b").exists());
}

#[test]
fn emptying_and_erasing_skip_links() {
    let p = attempt();
    p.write_out("venku/dulezite", "data");
    p.write_out("d/x/y", "1");
    symlink(p.c("venku"), p.c("d/x/odkaz")).unwrap();
    symlink(p.c("venku"), p.c("odkaz")).unwrap();
    fs::set_permissions(p.c("d/x"), PermissionsExt::from_mode(0o555)).unwrap();
    ok(p.j.to_trash(&v(&[&p.c("d"), &p.c("odkaz")])));
    ok(p.j.empty_out());
    assert!(names(&p.c("kos/files")).is_empty() && names(&p.c("kos/info")).is_empty());
    assert_eq!(cti(p.c("venku/dulezite")), "data");
    // Emptied items cannot be restored, but nothing breaks
    assert_eq!(complete(p.j.undo(), None, false).0, [Kind::Missing, Kind::Missing]);
    let s = p.write_out("s/1/2", "x");
    ok(p.j.erase(&v(&[s.parent().unwrap()])));
    assert!(names(&p.c("s")).is_empty());
}

#[test]
fn trash_cannot_erase_into_itself() {
    let p = attempt();
    p.write_out("a", "1");
    ok(p.j.to_trash(&v(&[&p.c("a")])));
    assert_eq!(complete(p.j.to_trash(&v(&[&p.dir])), None, false).0, [Kind::IntoItself]);
}

#[test]
fn rename_new_folder_and_undo() {
    let p = attempt();
    let a = p.write_out("d/a.txt", "a");
    p.write_out("d/b.txt", "b");
    let d = p.c("d");
    assert_eq!(complete(p.j.rename(&bytes(&a), b"b.txt"), None, false).0, [Kind::Exists]);
    assert_eq!(complete(p.j.rename(&bytes(&a), b"../x"), None, false).0, [Kind::BadTitle]);
    ok(p.j.rename(&bytes(&a), "č.txt".as_bytes()));
    ok(p.j.new_folder(&bytes(&d), "Nová".as_bytes()));
    ok(p.j.new_folder(&bytes(&d), "Nová".as_bytes()));
    assert_eq!(names(&d), ["Nová", "Nová (2)", "b.txt", "č.txt"]);
    // Something was added to the new folder: undo trashes it instead of deleting
    p.write_out("d/Nová (2)/x", "x");
    for _ in 0..3 { ok(p.j.undo()) }
    assert_eq!(names(&d), ["a.txt", "b.txt"]);
    assert_eq!(p.j.trash_cans().contents().len(), 1);
    for _ in 0..3 { ok(p.j.again()) }
    assert_eq!(cti(p.c("d/Nová (2)/x")), "x");
    assert_eq!(cti(p.c("d/č.txt")), "a");
}

#[test]
fn undo_after_further_change_overwrites_nothing() {
    let p = attempt();
    let a = p.write_out("d/a", "1");
    let goal = p.folder("cil");
    ok(p.j.relocate(&v(&[&a]), &bytes(&goal)));
    p.write_out("d/a", "mezitím nový");
    assert_eq!(complete(p.j.undo(), Some(Choice::KeepBoth), false), (vec![], 1));
    assert_eq!((cti(&a), cti(p.c("d/a (2)"))), ("mezitím nový".into(), "1".into()));
}

#[test]
fn folder_tracking() {
    let p = attempt();
    let d = p.folder("d");
    let h = watch(&bytes(&d));
    assert!(h.descriptor() >= 0 && !h.changed());
    fs::write(titles::temporary(&d), "").unwrap();
    assert!(!h.changed(), "partial files are not reported");
    p.write_out("d/a", "");
    assert!(h.changed());
    assert_eq!(watch(b"/neexistuje").descriptor(), -1);
}

#[test]
fn deep_search() {
    let p = attempt();
    p.write_out("d/x/Účet.pdf", "");
    p.write_out("d/ucty/a", "");
    p.write_out("d/.skryta/ucet", "");
    symlink(p.c("d"), p.c("d/x/smycka")).unwrap();
    let h = search(&bytes(&p.c("d")), "UČ", false);
    while !h.done() { std::thread::yield_now() }
    let v: Vec<_> = h.results(BasedOn::Label, false).into_iter().map(|p| String::from_utf8(p.name).unwrap()).collect();
    assert_eq!(v, ["ucty", "x/Účet.pdf"]);
}

#[test]
fn disk_list() {
    let t = "36 1 8:1 / / rw - ext4 /dev/sda1 rw\n40 36 8:17 / /run/media/jana/M\\303\\241\\040disk rw shared:5 - vfat /dev/sdb1 rw\n41 36 0:5 / /proc rw - proc proc rw\n42 36 7:1 / /snap/x/1 ro - squashfs /dev/loop1 ro\n43 36 8:2 / /boot/efi rw - vfat /dev/sda2 rw";
    let v: Vec<_> = drives::parse(t).into_iter().filter(drives::for_person).map(|p| p.destination).collect();
    assert_eq!(v, [Path::new("/run/media/jana/Má disk")]);
    assert!(drives()[0].system);
}


/// Build an archive from (name, mode and type, content or link target) bytes via Python
fn make(kde: &Path, python: &str) {
    let v = std::process::Command::new("python3").arg("-c").arg(python).arg(kde).output().unwrap();
    assert!(v.status.success(), "{}", String::from_utf8_lossy(&v.stderr));
}
fn contents(kde: &Path) -> Vec<String> {
    let mut v: Vec<_> = fs::read_dir(kde).unwrap().map(|d| d.unwrap().file_name().to_string_lossy().into_owned()).collect();
    v.sort();
    v
}

#[test]
fn archive_is_recognized() {
    for a in ["a.zip", "Fotky.ZIP", "x.tar.gz", "x.7z", "x.rar"] {
        assert!(is_archive(a.as_bytes()), "{a}");
    }
    for n in [".zip", "zip", "a.odt", "a.gz", "a.zip.txt"] {
        assert!(!is_archive(n.as_bytes()), "{n}");
    }
}

#[test]
fn pack_and_extract() {
    let p = attempt();
    p.write_out("d/Účtenky/žluťoučký kůň.txt", "ahoj");
    p.write_out("d/Účtenky/uvnitř/dál.sh", "#!/bin/sh");
    fs::set_permissions(p.c("d/Účtenky/uvnitř/dál.sh"), fs::Permissions::from_mode(0o755)).unwrap();
    p.folder("d/Účtenky/prázdná");
    symlink("žluťoučký kůň.txt", p.c("d/Účtenky/odkaz")).unwrap();
    let goal = p.c("d/Účtenky.zip");
    let u = p.j.pack(&v(&[&p.c("d/Účtenky")]), &bytes(&goal));
    assert_eq!(complete(u, None, false).0, vec![]);
    // Names must be flagged as UTF-8 or Windows garbles them
    make(&goal, "import sys,zipfile\nz=zipfile.ZipFile(sys.argv[1])\nassert z.testzip() is None\nassert 'Účtenky/žluťoučký kůň.txt' in z.namelist(), z.namelist()");
    complete(p.j.pack(&v(&[&p.c("d/Účtenky")]), &bytes(&goal)), None, false);
    assert!(p.c("d/Účtenky (2).zip").exists());
    assert_eq!(complete(p.j.expand(&v(&[&goal]), ""), None, false).0, vec![]);
    let destination = p.c("d/Účtenky (2)");
    assert_eq!(cti(destination.join("žluťoučký kůň.txt")), "ahoj");
    assert_eq!(cti(destination.join("odkaz")), "ahoj");
    assert_eq!(destination.join("uvnitř/dál.sh").metadata().unwrap().mode() & 0o777, 0o755);
    assert!(destination.join("prázdná").is_dir());
    complete(p.j.undo(), None, false);
    assert!(!destination.exists() && goal.exists());
}

#[test]
fn extract_more_entries_to_folder() {
    let p = attempt();
    let z = p.c("d/faktury 2026.tar.gz");
    make(&z, "import sys,tarfile,io\nt=tarfile.open(sys.argv[1],'w:gz')\nfor n in ('./a.txt','./b/c.txt'):\n i=tarfile.TarInfo(n); i.size=2; t.addfile(i,io.BytesIO(b'ok'))\nt.close()");
    assert_eq!(complete(p.j.expand(&v(&[&z]), ""), None, false).0, vec![]);
    assert_eq!(contents(&p.c("d")), ["faktury 2026", "faktury 2026.tar.gz"]);
    assert_eq!(cti(p.c("d/faktury 2026/b/c.txt")), "ok");
}

#[test]
fn extract_titles_from_czech_windows() {
    let p = attempt();
    let z = p.c("d/stary.zip");
    // Python would flag the name UTF-8, so CP852 bytes are patched into the finished file
    make(&z, "import sys,zipfile\nn='Příliš žluťoučký kůň.txt'.encode('cp852')\nz=zipfile.ZipFile(sys.argv[1],'w'); z.writestr('X'*len(n),'ok'); z.close()\nb=open(sys.argv[1],'rb').read().replace(b'X'*len(n),n); open(sys.argv[1],'wb').write(b)");
    assert_eq!(complete(p.j.expand(&v(&[&z]), ""), None, false).0, vec![]);
    assert_eq!(cti(p.c("d/Příliš žluťoučký kůň.txt")), "ok");
}

#[test]
fn extract_never_escapes() {
    let p = attempt();
    let z = p.c("d/zly.tar");
    make(&z, "import sys,tarfile,io\nt=tarfile.open(sys.argv[1],'w')\ndef s(n,o=b'zle'):\n i=tarfile.TarInfo(n); i.size=len(o); t.addfile(i,io.BytesIO(o))\ndef l(n,c,typ=tarfile.SYMTYPE):\n i=tarfile.TarInfo(n); i.type=typ; i.linkname=c; t.addfile(i)\ns('dobry.txt',b'ok'); s('../venku.txt'); s('a/../../venku2.txt')\nl('ven','..'); s('ven/venku3.txt'); l('koren','/etc'); l('tvrdy','../../obet',tarfile.LNKTYPE)\nt.close()");
    let victim = p.write_out("obet", "moje");
    let (errors, _) = complete(p.j.expand(&v(&[&z]), ""), None, false);
    assert!(errors.len() >= 5, "{errors:?}");
    // Nothing appeared outside; "ven" is an ordinary folder
    assert_eq!(contents(&p.c("d")), ["zly", "zly.tar"]);
    assert!(!p.dir.join("venku.txt").exists() && !p.dir.join("venku2.txt").exists() && !p.c("d/venku3.txt").exists());
    assert_eq!(cti(p.c("d/zly/dobry.txt")), "ok");
    assert!(p.c("d/zly/koren").symlink_metadata().is_err());
    assert_eq!(cti(victim), "moje");
}

#[test]
fn extract_broken_and_locked() {
    let p = attempt();
    let broken = p.write_out("d/vadny.zip", "tohle neni zip");
    assert_eq!(complete(p.j.expand(&v(&[&broken]), ""), None, false).0, vec![Kind::Damaged]);
    // A truncated download
    let half = p.c("d/pul.zip");
    make(&half, "import sys,zipfile,os\nz=zipfile.ZipFile(sys.argv[1],'w'); z.writestr('a',os.urandom(90000)); z.writestr('b',os.urandom(90000)); z.close()\nb=open(sys.argv[1],'rb').read(); open(sys.argv[1],'wb').write(b[:120000])");
    let (errors, _) = complete(p.j.expand(&v(&[&half]), ""), None, false);
    assert!(errors.contains(&Kind::Damaged), "{errors:?}");
    // Encryption flag in both headers
    let locked = p.c("d/zamceny.zip");
    make(&locked, "import sys,zipfile\nz=zipfile.ZipFile(sys.argv[1],'w'); z.writestr('a','x'*40); z.close()\nb=bytearray(open(sys.argv[1],'rb').read()); b[6]|=1; i=b.find(b'PK\\x01\\x02'); b[i+8]|=1; open(sys.argv[1],'wb').write(b)");
    assert_eq!(complete(p.j.expand(&v(&[&locked]), ""), None, false).0, vec![Kind::Secret]);
    assert!(contents(&p.c("d")).iter().all(|j| !j.starts_with('.')), "{:?}", contents(&p.c("d")));
}

/// ZIP with a non-ASCII password, two files, chosen cipher
fn lock(goal: &Path, cipher: &str) {
    make(goal, &format!("import sys,ctypes as c\nl=c.CDLL('libarchive.so.13'); p=c.c_void_p\nfor f in ('archive_write_new','archive_entry_new'): getattr(l,f).restype=p\na=p(l.archive_write_new()); l.archive_write_set_format_zip(a)\nassert l.archive_write_set_options(a,b'zip:encryption={cipher}')==0\nassert l.archive_write_set_passphrase(a,'žluť 1'.encode())==0\nassert l.archive_write_open_filename(a,sys.argv[1].encode())==0\nfor n in (b'a.txt',b'b.txt'):\n e=p(l.archive_entry_new()); l.archive_entry_set_pathname(e,n); l.archive_entry_set_filetype(e,0o100000); l.archive_entry_set_perm(e,0o644); l.archive_entry_set_size(e,c.c_int64(2000)); assert l.archive_write_header(a,e)==0; assert l.archive_write_data(a,n[:1]*2000,c.c_size_t(2000))==2000\nassert l.archive_write_close(a)==0"));
}

#[test]
fn extract_with_password() {
    for cipher in ["zipcrypt", "aes128", "aes256"] {
        let p = attempt();
        let z = p.c("d/tajne.zip");
        lock(&z, cipher);
        // Several attempts: the old cipher detects a wrong password only most of the time
        assert_eq!(complete(p.j.expand(&v(&[&z]), ""), None, false).0, vec![Kind::Secret], "{cipher}");
        for i in 0..300 {
            assert_eq!(complete(p.j.expand(&v(&[&z]), &format!("spatne{i}")), None, false).0, vec![Kind::Secret], "{cipher} {i}");
            if cipher != "zipcrypt" && i > 3 { break; }
        }
        assert_eq!(contents(&p.c("d")), ["tajne.zip"], "{cipher}");
        assert_eq!(complete(p.j.expand(&v(&[&z]), "žluť 1"), None, false).0, vec![], "{cipher}");
        assert_eq!(cti(p.c("d/tajne/b.txt")), "b".repeat(2000), "{cipher}");
    }
}

#[test]
fn archive_browsing() {
    let p = attempt();
    let z = p.c("d/ruzne.zip");
    // Folders not listed, the same name in two of them, one name escapes
    make(&z, "import sys,zipfile\nz=zipfile.ZipFile(sys.argv[1],'w')\nfor n in ('a/x.txt','b/x.txt','b/hluboko/žába.txt','.tajne','../ven.txt','kořen.txt'): z.writestr(n,n)\nz.close()");
    let a = archives::archive(&bytes(&z));
    let jm = |v: &[Entry]| v.iter().map(|p| String::from_utf8_lossy(&p.name).into_owned()).collect::<Vec<_>>();
    let s = |kde: &str, dismissed| { let v = a.listing(kde.as_bytes(), dismissed, BasedOn::Label, false); (jm(&v.entries), v.error) };
    assert_eq!(s("", false), (vec!["a".into(), "b".into(), "kořen.txt".into()], Kind::NoneX));
    assert_eq!(s("", true).0.len(), 4);
    assert_eq!(s("b", false).0, ["hluboko", "x.txt"]);
    assert_eq!(s("neni", false).1, Kind::Missing);
    assert_eq!((a.count(b"b", false), a.count(b"neni", false)), (2, -1));
    let v = a.listing(b"b/hluboko", false, BasedOn::Label, false).entries;
    assert_eq!((v[0].extent, v[0].folder), ("b/hluboko/žába.txt".len() as u64, false));
    assert_eq!(jm(&a.find(b"", "zaba", false, BasedOn::Label, false)), ["b/hluboko/žába.txt"]);
    assert_eq!(jm(&a.find(b"b", "X.", false, BasedOn::Label, false)), ["x.txt"]);
    // Nothing appeared on disk meanwhile
    assert_eq!(contents(&p.c("d")), ["ruzne.zip"]);
    let broken = p.write_out("d/vadny.zip", "tohle neni zip");
    assert_eq!(archives::archive(&bytes(&broken)).listing(b"", false, BasedOn::Label, false).error, Kind::Damaged);
}

#[test]
fn archive_take_only_chosen() {
    let p = attempt();
    let z = p.c("d/ruzne.zip");
    make(&z, "import sys,zipfile\nz=zipfile.ZipFile(sys.argv[1],'w')\nfor n in ('a/x.txt','b/x.txt','b/hluboko/dal.txt','ba.txt'): z.writestr(n,n)\nz.close()");
    let destination = p.folder("kam");
    let take_out = |co: &[&str], secret: &str, open_button| {
        let co: Vec<_> = co.iter().map(|c| Path::new(*c)).collect();
        complete(p.j.extract_selection(&bytes(&z), &v(&co), &bytes(&destination), secret, open_button), None, false).0
    };
    // The folder comes whole, "ba.txt" does not belong in it
    assert_eq!(take_out(&["b"], "", false), vec![]);
    assert_eq!(contents(&destination), ["b"]);
    assert_eq!(cti(destination.join("b/hluboko/dal.txt")), "b/hluboko/dal.txt");
    // Same names from different folders must not overwrite each other or existing files
    fs::write(destination.join("x.txt"), "moje").unwrap();
    assert_eq!(take_out(&["a/x.txt", "b/x.txt"], "", false), vec![]);
    assert_eq!(cti(destination.join("x.txt")), "moje");
    let mut texts: Vec<_> = contents(&destination).iter().filter(|j| j.starts_with("x (")).map(|j| cti(destination.join(j))).collect();
    texts.sort();
    assert_eq!(texts, ["a/x.txt", "b/x.txt"]);
    assert_eq!(take_out(&["neni.txt"], "", false), vec![Kind::Missing]);
    // A preview is not in history; Undo reverts the previous real job
    assert_eq!(take_out(&["ba.txt"], "", true), vec![]);
    complete(p.j.undo(), None, false);
    assert!(destination.join("ba.txt").exists() && !contents(&destination).iter().any(|j| j.starts_with("x (")));
    lock(&z, "aes256");
    assert_eq!(take_out(&["b.txt"], "", false), vec![Kind::Secret]);
    assert_eq!(take_out(&["b.txt"], "spatne", false), vec![Kind::Secret]);
    assert_eq!(take_out(&["b.txt"], "žluť 1", false), vec![]);
    assert_eq!(cti(destination.join("b.txt")), "b".repeat(2000));
    assert!(contents(&destination).iter().all(|j| !j.starts_with('.')));
}

#[test]
fn archive_cancel_cleans_up() {
    let p = attempt();
    let big = p.c("d/velky.bin");
    fs::write(&big, vec![7u8; 6 << 20]).unwrap();
    let po = crate::job::Progress::test;
    let goal = p.c("d/velky.zip");
    complete(p.j.pack_with(&v(&[&big]), &bytes(&goal), po(3)), None, false);
    assert_eq!(contents(&p.c("d")), ["velky.bin"]);
    complete(p.j.pack(&v(&[&big]), &bytes(&goal)), None, false);
    assert!(goal.exists());
    complete(p.j.extract_with(&v(&[&goal]), "", po(3)), None, false);
    assert_eq!(contents(&p.c("d")), ["velky.bin", "velky.zip"]);
}

#[test]
fn packing_unreadable_reports() {
    let p = attempt();
    p.write_out("d/s/ok.txt", "ok");
    let confidential = p.write_out("d/s/tajny.txt", "x");
    fs::set_permissions(&confidential, fs::Permissions::from_mode(0)).unwrap();
    let goal = p.c("d/s.zip");
    assert_eq!(complete(p.j.pack(&v(&[&p.c("d/s")]), &bytes(&goal)), None, false).0, vec![Kind::Access]);
    make(&goal, "import sys,zipfile\nassert zipfile.ZipFile(sys.argv[1]).namelist()==['s/','s/ok.txt']");
}
