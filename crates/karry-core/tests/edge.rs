use karry_core::apply;
use karry_core::kconfig::KConfig;
use karry_core::store::{self, Store};
use karry_core::sync::{self, FolderBackend, SyncOptions};
use karry_core::{sha256, Ctx, RecordingRunner, Roots};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::{Arc, Mutex};

// ---- kconfig

fn check(text: &str) {
    if let Ok(k) = KConfig::parse(text) {
        let t = k.to_text();
        let k2 = KConfig::parse(&t).expect("to_text output must parse again");
        assert_eq!(k.flat(), k2.flat(), "flat differs after round trip of {text:.80?}");
        assert_eq!(t, text, "unedited file must come back byte for byte");
    }
}

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
}

#[test]
fn kconfig_round_trips_weird_files() {
    let cases = [
        "",
        "\n",
        "\n\n\n",
        "[A]",
        "[A]\nk=v",
        "[A]\nk=v\n",
        "[A]\r\nk=v\r\nj=w\r\n",
        "[A]\r\nk=v\nj=w\r\n",
        "# only a comment\n",
        "# c\n[A]\n# c2\nk=v\n\n\n[B]\nx=y\n",
        "[A]\nk=v\n[A]\nk=w\nj=1\n[A]\nj=2\n",
        "[A][B][C]\nk=v\n",
        "[A][$i]\nk=v\n",
        "[$i]\n[A]\nk=v\n",
        "[A]\nk[$i]=v\nk[$e]=$HOME/x\nk[de][$i]=wert\n",
        "[A]\nk=a=b=c\nj==\nm= leading\nn=trail  \n",
        "[Gruppe \u{e4}\u{f6}\u{fc}]\nschl\u{fc}ssel=wert \u{1F600} \u{4e2d}\u{6587}\n\u{43a}\u{43b}\u{44e}\u{447}=\u{437}\u{43d}\u{430}\u{447}\u{435}\u{43d}\u{438}\u{435}\n",
        "[A]\nk=\\n\\t\\\\\\s\n",
        "[A]\n k = v \n",
        "[a b]\n[a/b]\n[a\\b]\nk=v\n",
        "[]\nk=v\n",
        "[A\nk=v\n",
        "A]\nk=v\n",
        "no equals here\n",
        "=novalue\n",
        "\u{feff}[A]\nk=v\n",
        "[A]\nk=v\0\n",
    ];
    for c in cases {
        check(c);
    }
    // the ones that are valid must keep their meaning
    let k = KConfig::parse("[A]\nk=v\n[A]\nk=w\n").unwrap();
    assert_eq!(k.get("[A]", "k").as_deref(), Some("w"), "later duplicate wins");
    let k = KConfig::parse("[A]\r\nk=v\r\n").unwrap();
    assert_eq!(k.get("[A]", "k").as_deref(), Some("v"));
    let k = KConfig::parse("[A]\nk=a=b\n").unwrap();
    assert_eq!(k.get("[A]", "k").as_deref(), Some("a=b"));
    let k = KConfig::parse("[G\u{e4}]\n\u{43a}=\u{1F600}\n").unwrap();
    assert_eq!(k.get("[G\u{e4}]", "\u{43a}").as_deref(), Some("\u{1F600}"));
    // edits keep the rest of the file
    let mut k = KConfig::parse("# top\n[A]\nk=v\n[B]\nx=y").unwrap();
    k.set("[A]", "new", "1");
    k.delete("[B]", "x");
    let t = k.to_text();
    assert!(t.starts_with("# top\n") && t.contains("new=1"), "{t}");
    assert_eq!(KConfig::parse(&t).unwrap().flat(), k.flat());
}

#[test]
fn kconfig_huge_file() {
    let mut s = String::with_capacity(6_000_000);
    let mut i = 0;
    while s.len() < 5_000_000 {
        s += &format!("[Group{}]\n", i / 50);
        for j in 0..50 {
            s += &format!("key{j}=value-{i}-\u{e9}\n");
        }
        i += 50;
    }
    s.pop(); // no trailing newline
    let t = std::time::Instant::now();
    let k = KConfig::parse(&s).unwrap();
    assert_eq!(k.to_text(), s);
    let flat = k.flat();
    assert!(flat.len() > 100_000);
    assert_eq!(KConfig::parse(&k.to_text()).unwrap().flat(), flat);
    assert!(t.elapsed().as_secs() < 20, "5 MB took {:?}", t.elapsed());
}

#[test]
fn kconfig_random_garbage_never_panics() {
    let mut r = Rng(0x1234_5678_9abc_def1);
    let alphabet: Vec<char> = "[]=$#\n\r\t \\aAbB01_-./eiéж😀\0".chars().collect();
    for round in 0..3000 {
        let n = (r.next() % 200) as usize;
        let s: String = if round % 3 == 0 {
            let bytes: Vec<u8> = (0..n).map(|_| r.next() as u8).collect();
            String::from_utf8_lossy(&bytes).into_owned()
        } else {
            (0..n).map(|_| alphabet[(r.next() % alphabet.len() as u64) as usize]).collect()
        };
        check(&s);
        if let Ok(mut k) = KConfig::parse(&s) {
            k.set("[G]", "k", "v");
            k.set("[x][y]", "k2", "v2\nline");
            let _ = k.groups();
            k.delete("[G]", "k");
            k.remove_group("[G]");
            let _ = KConfig::parse(&k.to_text());
        }
    }
}

// ---- fixtures from the seed script

fn seeded(name: &str) -> PathBuf {
    static T: Mutex<Option<HashMap<String, PathBuf>>> = Mutex::new(None);
    let mut g = T.lock().unwrap();
    g.get_or_insert_with(HashMap::new)
        .entry(name.into())
        .or_insert_with(|| {
            let d = std::env::temp_dir().join(format!("karry-edge-seed-{}-{name}", std::process::id()));
            let _ = std::fs::remove_dir_all(&d);
            let s = Command::new("bash").arg(concat!(env!("CARGO_MANIFEST_DIR"), "/../../tests/seed-home.sh")).arg(&d).arg(name).status().unwrap();
            assert!(s.success());
            let _ = std::fs::remove_dir_all(d.join("home/.local/share/plasma/plasmoids")); // keep it quick
            d
        })
        .clone()
}

struct Mach {
    ctx: Ctx,
    base: PathBuf,
    _t: tempfile::TempDir,
}
impl Mach {
    fn new(name: &str) -> Mach {
        let t = tempfile::tempdir().unwrap();
        assert!(Command::new("cp").arg("-a").arg(format!("{}/.", seeded(name).display())).arg(t.path()).status().unwrap().success());
        let ctx = Ctx::new(Roots::under(t.path())).unwrap().with_runner(Arc::new(RecordingRunner::new()), Some(false));
        Mach { ctx, base: t.path().to_path_buf(), _t: t }
    }
    fn cfg(&self, f: &str) -> PathBuf {
        self.ctx.roots.config.join(f)
    }
}

fn walk(root: &Path) -> Vec<(String, Vec<u8>)> {
    let mut v: Vec<_> = walkdir::WalkDir::new(root).into_iter().flatten().filter(|e| e.file_type().is_file()).map(|e| (e.path().strip_prefix(root).unwrap().display().to_string(), std::fs::read(e.path()).unwrap())).collect();
    v.sort();
    v
}
fn archive_files(f: &Path) -> Vec<(String, Vec<u8>)> {
    use std::io::Read;
    let mut ar = tar::Archive::new(flate2::read::GzDecoder::new(std::fs::File::open(f).unwrap()));
    let mut v = vec![];
    for e in ar.entries().unwrap() {
        let mut e = e.unwrap();
        let p = e.path().unwrap().display().to_string();
        let mut b = vec![];
        e.read_to_end(&mut b).unwrap();
        v.push((p, b));
    }
    v
}
fn assert_clean(files: &[(String, Vec<u8>)], what: &str) {
    assert!(files.len() > 40, "{what}: suspiciously few files ({})", files.len());
    for (p, c) in files {
        for bad in ["kwallet", "kaccounts", "libaccounts", "kdeconnect", "kioslaverc", ".pem", ".kwl"] {
            assert!(!p.to_lowercase().contains(bad), "{what}: secret path {p}");
        }
        assert!(!String::from_utf8_lossy(c).contains("SECRET"), "{what}: secret content in {p}");
    }
}

#[test]
fn secrets_never_copied_by_backup_export_or_sync() {
    let a = Mach::new("alpha");
    let b = Mach::new("beta");
    let out = tempfile::tempdir().unwrap();
    // backup
    let s = Store::create(&out.path().join("bk")).unwrap();
    store::backup(&a.ctx, &s, None, false).unwrap();
    assert_clean(&walk(&s.root), "backup");
    // export
    let f = out.path().join("e.karry");
    store::export(&a.ctx, &f).unwrap();
    assert_clean(&archive_files(&f), "export");
    // sync, both machines, shared folder
    let root = out.path().join("shared");
    let st = Store::create(&root).unwrap();
    let be = FolderBackend { root: root.clone() };
    sync::sync(&a.ctx, &st, &be, &SyncOptions::default()).unwrap();
    sync::sync(&b.ctx, &st, &be, &SyncOptions::default()).unwrap();
    assert_clean(&walk(&root), "sync");
    // and nothing secret arrived in B's home beyond its own seeded secrets
    assert!(!walk(&b.base.join("home")).iter().any(|(p, c)| p.contains("karry") && String::from_utf8_lossy(c).contains("SECRET")));
}

#[test]
fn machine_files_never_shared_or_synced() {
    let a = Mach::new("alpha");
    let b = Mach::new("beta");
    std::fs::write(a.cfg("kwinoutputconfig.json"), "{\"outputs\":[\"ALPHA-DISPLAY\"]}").unwrap();
    std::fs::write(b.cfg("kwinoutputconfig.json"), "{\"outputs\":[\"BETA-DISPLAY\"]}").unwrap();
    let out = tempfile::tempdir().unwrap();
    let root = out.path().join("shared");
    let st = Store::create(&root).unwrap();
    let be = FolderBackend { root: root.clone() };
    sync::sync(&a.ctx, &st, &be, &SyncOptions::default()).unwrap();
    sync::sync(&b.ctx, &st, &be, &SyncOptions::default()).unwrap();
    sync::sync(&a.ctx, &st, &be, &SyncOptions::default()).unwrap();
    for (p, c) in walk(&root.join("shared")) {
        let t = String::from_utf8_lossy(&c);
        assert!(!p.contains("kwinoutputconfig") && !p.contains("kscreen") && !t.contains("DISPLAY"), "machine file in shared/: {p}");
    }
    assert_eq!(std::fs::read_to_string(b.cfg("kwinoutputconfig.json")).unwrap(), "{\"outputs\":[\"BETA-DISPLAY\"]}");
    assert_eq!(std::fs::read_to_string(a.cfg("kwinoutputconfig.json")).unwrap(), "{\"outputs\":[\"ALPHA-DISPLAY\"]}");
    // machine files do exist, under machines/<id>/ only
    let m: Vec<_> = walk(&root.join("machines")).into_iter().filter(|(p, _)| p.contains("kwinoutputconfig")).collect();
    assert_eq!(m.len(), 2);
    // a plain backup of A: [KScreen] group of kdeglobals is machine-only
    let s = Store::create(&out.path().join("bk")).unwrap();
    store::backup(&a.ctx, &s, None, false).unwrap();
    for (p, c) in walk(&s.root.join("shared")) {
        assert!(!String::from_utf8_lossy(&c).contains("ScreenScaleFactors"), "{p}");
    }
}

// ---- undo is byte identical

fn home_tree(m: &Mach) -> Vec<(String, String)> {
    walk(&m.base.join("home")).into_iter().filter(|(p, _)| !p.contains(".local/state/karry")).map(|(p, c)| (p, sha256(&c))).collect()
}

#[test]
fn undo_restores_identical_bytes_including_files_that_did_not_exist() {
    let a = Mach::new("alpha");
    let b = Mach::new("beta");
    let out = tempfile::tempdir().unwrap();
    let s = Store::create(out.path()).unwrap();
    store::backup(&a.ctx, &s, None, false).unwrap();
    // B differs: kconfig files with odd formatting, a plain file with binary bytes, files missing entirely
    std::fs::write(b.cfg("kdeglobals"), "# mine\r\n[General]\r\nColorScheme=Other\r\nExtra=1\r\n[KScreen]\r\nx=y").unwrap();
    std::fs::write(b.cfg("kwinrc"), "[Windows]\nBorderSnapZone=99\n[Windows]\nBorderSnapZone=98\n").unwrap();
    std::fs::write(b.cfg("gtk-3.0/settings.ini"), [0u8, 255, 1, 2, 13, 10, 200]).unwrap();
    std::fs::remove_file(b.cfg("Kvantum/kvantum.kvconfig")).unwrap();
    std::fs::remove_file(b.cfg("plasmarc")).unwrap();
    std::fs::remove_file(b.cfg("dolphinrc")).unwrap();
    let before = home_tree(&b);
    let inc = store::load(&b.ctx, &s, None).unwrap();
    let rep = apply::apply(&b.ctx, &inc, "restore", false, false).unwrap();
    let id = rep.snapshot.expect("snapshot").id;
    assert_ne!(home_tree(&b), before, "restore changed nothing");
    assert!(b.cfg("plasmarc").exists() && b.cfg("Kvantum/kvantum.kvconfig").exists(), "missing files are created");
    store::undo(&b.ctx, Some(&id)).unwrap();
    let after = home_tree(&b);
    let diff: Vec<_> = before.iter().filter(|x| !after.contains(x)).chain(after.iter().filter(|x| !before.contains(x))).collect();
    assert!(diff.is_empty(), "undo not identical: {diff:?}");
    // doing it twice in a row still undoes to the original
    let rep = apply::apply(&b.ctx, &inc, "again", false, false).unwrap();
    store::undo(&b.ctx, Some(&rep.snapshot.unwrap().id)).unwrap();
    assert_eq!(home_tree(&b), before);
}

// ---- import hardening

fn evil(dir: &Path, name: &str, kind: tar::EntryType, link: Option<&str>) -> PathBuf {
    let bad = dir.join(format!("{}.karry", name.replace('/', "_")));
    let mut tb = tar::Builder::new(flate2::write::GzEncoder::new(std::fs::File::create(&bad).unwrap(), flate2::Compression::default()));
    // a valid-looking store first, then the bad entry
    let ok = b"{\"format\":1}\n";
    let mut h = tar::Header::new_gnu();
    h.set_size(ok.len() as u64);
    h.set_path("karry.json").unwrap();
    h.set_cksum();
    tb.append(&h, &ok[..]).unwrap();
    let mut h = tar::Header::new_gnu();
    h.set_entry_type(kind);
    h.set_size(if kind == tar::EntryType::Regular { 3 } else { 0 });
    h.as_gnu_mut().unwrap().name[..name.len()].copy_from_slice(name.as_bytes());
    if let Some(l) = link {
        h.set_link_name(l).unwrap();
    }
    h.set_cksum();
    tb.append(&h, if kind == tar::EntryType::Regular { &b"bad"[..] } else { &b""[..] }).unwrap();
    tb.into_inner().unwrap().finish().unwrap();
    bad
}

#[test]
fn import_rejects_traversal_absolute_symlink_hardlink() {
    let t = tempfile::tempdir().unwrap();
    let victim = t.path().join("victim");
    let cases: Vec<(&str, tar::EntryType, Option<&str>)> = vec![
        ("../x", tar::EntryType::Regular, None),
        ("a/../../x", tar::EntryType::Regular, None),
        ("shared/../../../x", tar::EntryType::Regular, None),
        ("/abs/path", tar::EntryType::Regular, None),
        ("/etc/passwd", tar::EntryType::Regular, None),
        ("sym", tar::EntryType::Symlink, Some("/etc")),
        ("sym2", tar::EntryType::Symlink, Some("../..")),
        ("hard", tar::EntryType::Link, Some("karry.json")),
        ("hard2", tar::EntryType::Link, Some("/etc/passwd")),
        ("fifo", tar::EntryType::Fifo, None),
        ("chr", tar::EntryType::Char, None),
    ];
    for (name, kind, link) in cases {
        let f = evil(t.path(), name, kind, link);
        let e = store::import(&f);
        assert!(e.is_err(), "{name} ({kind:?}) accepted");
        assert!(!victim.exists());
    }
    // nothing escaped next to the temp dir either
    assert!(!std::env::temp_dir().join("x").exists() || std::env::temp_dir().join("x").metadata().map(|m| m.len() != 3).unwrap_or(true));
}
