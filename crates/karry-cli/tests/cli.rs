mod common;
use common::*;
use std::process::Command;

fn run(home: &std::path::Path, args: &[&str]) -> (i32, serde_json::Value) {
    let o = Command::new(env!("CARGO_BIN_EXE_karry-cli")).arg("--json").args(args).env("HOME", home).env_remove("XDG_CONFIG_HOME").env_remove("XDG_DATA_HOME").env_remove("XDG_STATE_HOME").output().unwrap();
    (o.status.code().unwrap(), serde_json::from_slice(&o.stdout).unwrap_or_else(|_| panic!("not json: {}", String::from_utf8_lossy(&o.stdout))))
}

#[test]
fn json_commands_local_export_restore_uninstall() {
    let t = tempfile::tempdir().unwrap();
    let h = t.path();
    std::fs::create_dir_all(h.join(".config")).unwrap();
    std::fs::write(h.join(".config/kwinrc"), "[Windows]\nBorderSnapZone=10\n").unwrap();
    assert_eq!(run(h, &["init", "--local"]).1["path"], h.join("Karry").to_str().unwrap());
    assert_eq!(run(h, &["info"]).1["config"]["kind"], "folder");
    let st = run(h, &["status"]).1;
    let look = st["categories"].as_array().unwrap().iter().find(|c| c["id"] == "windows").unwrap().clone();
    assert_eq!(look["files"][0]["label"], "~/.config/kwinrc");
    assert_eq!(run(h, &["config", "--exclude", "[\"config/kwinrc\"]"]).1["exclude"][0], "config/kwinrc");
    assert_eq!(run(h, &["backup"]).1["shared"], 0);
    assert_eq!(run(h, &["config", "--exclude", "[]", "--sync", "on"]).1["sync"], true);
    assert!(run(h, &["backup"]).1["shared"].as_u64().unwrap() >= 1);
    let f = h.join("a.karry");
    assert_eq!(run(h, &["export", f.to_str().unwrap()]).0, 0);
    assert!(run(h, &["restore", f.to_str().unwrap(), "--dry-run"]).1["plan"]["changes"].is_array());
    assert!(run(h, &["sync", "--dry-run", "--remote-wins", "[]"]).1["conflicts"].is_array());
    let (code, e) = run(h, &["fix", "nope", "nope"]);
    assert_eq!((code, e["error"].is_string()), (1, true));
    assert_eq!(run(h, &["uninstall", "--yes"]).0, 0);
    assert!(!h.join(".config/karry").exists() && h.join(".config/kwinrc").exists() && h.join("Karry").exists());
}

fn obj_keys(v: &serde_json::Value) -> Vec<String> {
    let mut k: Vec<String> = v.as_object().unwrap().keys().cloned().collect();
    k.sort();
    k
}

#[test]
fn read_only_commands_and_shapes() {
    let m = Mach::new("alpha", false);
    let st = m.ok(&["status"]);
    assert_eq!(obj_keys(&st["machine"]), ["distro", "family", "frameworks", "hostname", "id", "plasma"]);
    assert_eq!(st["machine"]["hostname"], "host-alpha");
    assert_eq!(st["backup_found"], false);
    assert_eq!(st["plasma_running"], false);
    let cats = st["categories"].as_array().unwrap();
    assert!(cats.len() >= 5);
    for c in cats {
        for k in ["id", "name", "items", "changed", "issues", "machine_only", "files"] {
            assert!(c.get(k).is_some(), "category lacks {k}: {c}");
        }
    }
    assert!(cats.iter().any(|c| c["id"] == "look" && c["items"].as_u64().unwrap() > 40));
    let d = m.ok(&["doctor"]);
    assert!(d.is_array());
    assert!(d.as_array().unwrap().iter().any(|i| i["kind"] == "Duplicate"));
    for i in d.as_array().unwrap() {
        assert!(i["id"].is_string() && i["message"].is_string() && i["fixes"].is_array());
    }
    assert_eq!(m.ok(&["snapshots"]), serde_json::json!([]));
    let i = m.ok(&["info"]);
    assert_eq!(obj_keys(&i), ["config", "config_error", "machine", "source"]);
    assert!(i["config"].is_null() && i["config_error"].is_null() && i["source"].is_null());
    // text mode works too
    let r = m.raw(&["status"]);
    assert_eq!(r.code, 0);
    assert!(r.out.contains("host-alpha") && r.out.contains("Look"), "{}", r.out);
}

#[test]
fn commands_needing_a_folder_fail_cleanly_when_not_set_up() {
    let m = Mach::new("alpha", false);
    for args in [&["backup"][..], &["sync"], &["sync", "--dry-run"], &["restore"], &["restore", "--dry-run"]] {
        let e = m.fails(args);
        assert!(e.contains("not set up"), "{args:?}: {e}");
    }
    // after `init --none` (kind none) it is still "not set up"
    m.ok(&["init", "--none"]);
    assert!(m.fails(&["backup"]).contains("not set up"));
    assert!(m.fails(&["sync"]).contains("not set up"));
    assert!(m.fails(&["restore"]).contains("not set up"));
    assert!(!m.home.join("Karry").exists());
    // text mode: message on stderr, exit 1, nothing on stdout
    let r = m.raw(&["backup"]);
    assert_eq!((r.code, r.out.as_str()), (1, ""));
    assert!(r.err.contains("not set up"));
}

#[test]
fn usage_and_bad_arguments() {
    let m = Mach::new("alpha", false);
    let r = m.raw(&[]);
    assert_eq!(r.code, 0);
    assert!(r.out.contains("usage: karry-cli"));
    let r = m.raw(&["frobnicate"]);
    assert_eq!(r.code, 0, "unknown command prints usage");
    assert!(r.out.contains("usage: karry-cli"));
    // missing args are errors with the usage text in the JSON
    for args in [&["export"][..], &["fix"], &["fix", "only-one"], &["init"], &["init", "--folder"]] {
        let e = m.fails(args);
        assert!(e.contains("usage"), "{args:?}: {e}");
    }
    assert!(m.fails(&["restore", "/nonexistent/dir"]).len() > 3);
    assert!(m.fails(&["restore", "/nonexistent/x.karry"]).len() > 3);
    assert!(m.fails(&["undo", "no-such-id"]).contains("no such snapshot"));
    let (c, _) = m.run(&["fix", "nope", "nope"]);
    assert_eq!(c, 1);
}

#[test]
fn init_variants_and_config() {
    let m = Mach::new("alpha", false);
    // config before setup creates kind none and nothing in ~/Karry
    let c = m.ok(&["config", "--sync", "on"]);
    assert_eq!((c["kind"].as_str(), c["sync"].as_bool()), (Some("none"), Some(true)));
    assert!(!m.home.join("Karry").exists());
    assert_eq!(m.ok(&["info"])["config"]["kind"], "none");
    // malformed --exclude: error JSON, exit 1, config unchanged
    let e = m.fails(&["config", "--exclude", "{not json"]);
    assert!(!e.is_empty());
    assert_eq!(m.ok(&["config", "--exclude", "[\"look\",\"config/kwinrc\"]"])["exclude"], serde_json::json!(["look", "config/kwinrc"]));
    m.fails(&["config", "--exclude", "\"a string\""]);
    assert_eq!(m.ok(&["info"])["config"]["exclude"], serde_json::json!(["look", "config/kwinrc"]));
    // init --local keeps excludes, creates ~/Karry
    let c = m.ok(&["init", "--local"]);
    assert_eq!((c["kind"].as_str(), c["sync"].as_bool()), (Some("folder"), Some(true)));
    assert_eq!(c["exclude"], serde_json::json!(["look", "config/kwinrc"]));
    assert!(m.home.join("Karry/karry.json").exists());
    // init --folder
    let f = m.base.join("shared-folder");
    let c = m.ok(&["init", "--folder", f.to_str().unwrap()]);
    assert_eq!((c["kind"].as_str(), c["path"].as_str()), (Some("folder"), f.to_str()));
    assert!(f.join("karry.json").exists());
    // config --sync off
    assert_eq!(m.ok(&["config", "--sync", "off"])["sync"], false);
    // init --none goes back, keeping the exclude list
    let c = m.ok(&["init", "--none"]);
    assert_eq!(c["kind"], "none");
    assert_eq!(c["exclude"], serde_json::json!(["look", "config/kwinrc"]));
    // init --git with a local bare repo
    let bare = m.base.join("remote.git");
    assert!(std::process::Command::new("git").args(["init", "-q", "--bare"]).arg(&bare).status().unwrap().success());
    let c = m.ok(&["init", "--git", bare.to_str().unwrap()]);
    assert_eq!((c["kind"].as_str(), c["url"].as_str()), (Some("git"), bare.to_str()));
    assert!(std::path::Path::new(c["path"].as_str().unwrap()).join("karry.json").exists());
    assert_eq!(m.ok(&["info"])["config"]["kind"], "git");
}

#[test]
fn corrupt_config_is_tolerated_and_repaired_by_init() {
    let m = Mach::new("alpha", false);
    std::fs::create_dir_all(m.cfg("karry")).unwrap();
    std::fs::write(m.cfg("karry/karry.toml"), "kind = [[[ garbage\n\u{0}\u{1}").unwrap();
    let i = m.ok(&["info"]);
    assert!(i["config"].is_null());
    assert!(i["config_error"].as_str().unwrap().contains("karry.toml"), "{i}");
    assert!(m.ok(&["status"])["categories"].is_array());
    assert!(m.fails(&["backup"]).len() > 3);
    let c = m.ok(&["init", "--local"]);
    assert_eq!(c["kind"], "folder");
    let i = m.ok(&["info"]);
    assert!(i["config_error"].is_null());
    assert_eq!(i["config"]["kind"], "folder");
    // same with a toml that parses but has the wrong shape, repaired by --none
    m.write("karry/karry.toml", "kind = 5\n");
    assert!(m.ok(&["info"])["config_error"].is_string());
    assert_eq!(m.ok(&["init", "--none"])["kind"], "none");
    assert!(m.ok(&["info"])["config_error"].is_null());
}

#[test]
fn backup_variants() {
    let m = Mach::new("alpha", false);
    let dir = m.base.join("bk");
    let r = m.ok(&["backup", dir.to_str().unwrap()]);
    assert_eq!(obj_keys(&r), ["machine", "plugins", "shared", "skipped"]);
    assert!(r["shared"].as_u64().unwrap() > 40 && r["machine"].as_u64().unwrap() >= 1);
    assert!(r["skipped"].as_array().unwrap().iter().all(|s| s["path"].is_string() && s["reason"].is_string()));
    assert!(r["skipped"].as_array().unwrap().iter().any(|s| s["path"].as_str().unwrap().contains("kwalletd")));
    assert!(dir.join("karry.json").exists() && dir.join("shared").is_dir());
    // second backup of unchanged state is identical
    assert_eq!(m.ok(&["backup", dir.to_str().unwrap()])["shared"], r["shared"]);
    // --only
    let only = m.ok(&["backup", dir.to_str().unwrap(), "--only", "look,windows"]);
    assert!(only["shared"].as_u64().unwrap() < r["shared"].as_u64().unwrap());
    assert!(only["shared"].as_u64().unwrap() > 0);
    let none = m.ok(&["backup", dir.to_str().unwrap(), "--only", "nonexistent-category"]);
    assert_eq!(none["shared"], 0);
    // no dir arg with a folder configured
    let f = m.base.join("cfgfolder");
    m.ok(&["init", "--folder", f.to_str().unwrap()]);
    assert_eq!(m.ok(&["backup"])["shared"], r["shared"]);
    assert!(f.join("shared").is_dir());
    m.ok(&["backup", "--force"]);
    // changed file shows up in the store
    m.write("kwinrc", "[Windows]\nBorderSnapZone=77\n");
    m.ok(&["backup"]);
    let stored: String = files_under(&f.join("shared")).into_iter().filter(|(p, _)| p.ends_with("kwinrc")).map(|(_, b)| String::from_utf8(b).unwrap()).collect();
    assert!(stored.contains("BorderSnapZone=77"), "{stored}");
    // a file removed locally disappears from the store
    std::fs::remove_file(m.cfg("dolphinrc")).unwrap();
    m.ok(&["backup"]);
    assert!(!files_under(&f.join("shared")).iter().any(|(p, _)| p.ends_with("dolphinrc")));
    // another machine's setup is refused without --force
    let b = Mach::new("beta", false);
    let e = b.fails(&["backup", f.to_str().unwrap()]);
    assert!(e.contains("belongs to host-alpha"), "{e}");
    b.ok(&["backup", f.to_str().unwrap(), "--force"]);
    assert!(m.fails(&["backup", f.to_str().unwrap()]).contains("belongs to host-beta"));
}

#[test]
fn export_restore_undo_roundtrip() {
    let a = Mach::new("alpha", false);
    let b = Mach::new("beta", false);
    a.write("kwinrc", "[Windows]\nBorderSnapZone=42\nFocusPolicy=ClickToFocus\n");
    let k = a.base.join("a.karry");
    let r = a.ok(&["export", k.to_str().unwrap()]);
    assert_eq!(r["file"], k.to_str().unwrap());
    assert!(k.metadata().unwrap().len() > 200);
    assert!(a.leftovers().is_empty(), "export left {:?}", a.leftovers());
    // machine B differs
    b.write("kwinrc", "[Windows]\nBorderSnapZone=1\n");
    let before = b.read("kwinrc");
    let d = b.ok(&["restore", k.to_str().unwrap(), "--dry-run"]);
    assert_eq!(obj_keys(&d), ["plan", "snapshot", "warnings"]);
    assert!(d["snapshot"].is_null());
    let changes = d["plan"]["changes"].as_array().unwrap();
    assert!(!changes.is_empty());
    assert_eq!(b.read("kwinrc"), before, "dry run must not write");
    assert!(b.ok(&["snapshots"]).as_array().unwrap().is_empty());
    assert!(b.leftovers().is_empty(), "{:?}", b.leftovers());
    // --only a category that does not contain kwinrc leaves it alone
    let o = b.ok(&["restore", k.to_str().unwrap(), "--only", "look"]);
    assert!(o["plan"]["changes"].is_array());
    assert_eq!(b.read("kwinrc"), before);
    // real restore
    let snap_before = std::fs::read(b.cfg("kdeglobals")).unwrap();
    let r = b.ok(&["restore", k.to_str().unwrap()]);
    assert!(r["snapshot"]["id"].is_string(), "{r}");
    assert!(b.read("kwinrc").contains("BorderSnapZone=42"));
    assert!(b.leftovers().is_empty(), "restore left {:?}", b.leftovers());
    let id = r["snapshot"]["id"].as_str().unwrap().to_string();
    let snaps = b.ok(&["snapshots"]);
    assert!(snaps.as_array().unwrap().iter().any(|s| s["id"] == id.as_str()));
    // restoring the same thing again changes nothing
    let again = b.ok(&["restore", k.to_str().unwrap(), "--dry-run"]);
    assert!(again["plan"]["changes"].as_array().unwrap().len() < changes.len());
    // undo by id, then undo without id and with unknown id
    assert!(b.fails(&["undo", "zzz"]).contains("no such snapshot"));
    let u = b.ok(&["undo", &id]);
    assert_eq!(u["id"], id.as_str());
    assert_eq!(u["needs_logout"], false);
    assert!(b.read("kwinrc").contains("BorderSnapZone=1") && !b.read("kwinrc").contains("42"));
    assert_eq!(std::fs::read(b.cfg("kdeglobals")).unwrap(), snap_before);
    let u2 = b.ok(&["undo"]);
    assert!(u2["id"].is_string());
    // restore from a folder store
    let dir = a.base.join("store");
    a.ok(&["backup", dir.to_str().unwrap()]);
    let r = b.ok(&["restore", dir.to_str().unwrap()]);
    assert!(r["snapshot"].is_object());
    assert!(b.read("kwinrc").contains("BorderSnapZone=42"));
    // restore with a configured folder and no argument
    let c = Mach::new("gamma", false);
    c.ok(&["init", "--folder", dir.to_str().unwrap()]);
    assert!(c.ok(&["restore", "--dry-run"])["plan"]["changes"].is_array());
    // text mode of dry-run
    let t = c.raw(&["restore", "--dry-run"]);
    assert_eq!(t.code, 0);
    assert!(!t.out.is_empty());
}

#[test]
fn bad_karry_files_fail_cleanly_without_leftovers() {
    let a = Mach::new("alpha", false);
    let good = a.base.join("good.karry");
    a.ok(&["export", good.to_str().unwrap()]);
    let good_bytes = std::fs::read(&good).unwrap();
    let mut rng = 0x9e3779b97f4a7c15u64;
    let mut rand_bytes = |n: usize| -> Vec<u8> {
        (0..n)
            .map(|_| {
                rng ^= rng << 13;
                rng ^= rng >> 7;
                rng ^= rng << 17;
                rng as u8
            })
            .collect()
    };
    let cases: Vec<(&str, Vec<u8>)> = vec![
        ("empty", vec![]),
        ("garbage", b"this is not an archive at all".to_vec()),
        ("random", rand_bytes(5000)),
        ("gzip-magic-only", vec![0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3]),
        ("truncated-half", good_bytes[..good_bytes.len() / 2].to_vec()),
        ("truncated-tiny", good_bytes[..40].to_vec()),
        ("flipped-middle", {
            let mut v = good_bytes.clone();
            let n = v.len() / 2;
            for b in &mut v[n..n + 64] {
                *b ^= 0xff;
            }
            v
        }),
    ];
    for (name, bytes) in cases {
        let f = a.base.join(format!("{name}.karry"));
        std::fs::write(&f, &bytes).unwrap();
        for args in [vec!["restore", f.to_str().unwrap()], vec!["restore", f.to_str().unwrap(), "--dry-run"]] {
            let r = a.raw(&[&["--json"][..], &args[..]].concat());
            assert_eq!(r.code, 1, "{name}: {} / {}", r.out, r.err);
            assert!(!r.err.contains("panicked"), "{name}: panic {}", r.err);
            let v: serde_json::Value = serde_json::from_str(&r.out).unwrap_or_else(|_| panic!("{name}: not json {}", r.out));
            assert!(v["error"].is_string(), "{name}");
        }
        assert!(a.leftovers().is_empty(), "{name} left {:?}", a.leftovers());
    }
    // the untouched file still works and leaves nothing behind
    let b = Mach::new("beta", false);
    b.ok(&["restore", good.to_str().unwrap()]);
    assert!(b.leftovers().is_empty(), "{:?}", b.leftovers());
    // a missing file
    assert_eq!(a.raw(&["--json", "restore", "/no/such/file.karry"]).code, 1);
    assert!(a.leftovers().is_empty());
}

fn sync_pair() -> (Mach, Mach, String) {
    let (a, b) = (Mach::new("alpha", false), Mach::new("beta", false));
    let shared = a.base.join("SHARED");
    let s = shared.to_str().unwrap().to_string();
    a.ok(&["init", "--folder", &s]);
    b.ok(&["init", "--folder", &s]);
    (a, b, s)
}

#[test]
fn sync_between_two_machines() {
    let (a, b, s) = sync_pair();
    a.write("kwinrc", &a.read("kwinrc").replace("BorderSnapZone=10", "BorderSnapZone=10\nExtraKey=7"));
    a.write("kwinoutputconfig.json", "{\"outputs\":[\"ALPHA-ONLY\"]}");
    b.write("kwinoutputconfig.json", "{\"outputs\":[\"BETA-ONLY\"]}");
    // A joins first: publishes, nothing incoming
    let ra = a.ok(&["sync"]);
    assert_eq!(obj_keys(&ra), ["conflicts", "dry_run", "folder_conflicts", "incoming", "plan", "published", "pushed", "snapshot", "warnings"]);
    assert!(ra["published"].as_array().unwrap().len() > 10);
    assert!(ra["incoming"].as_array().unwrap().is_empty() && ra["conflicts"].as_array().unwrap().is_empty());
    assert_eq!(ra["pushed"], false);
    assert!(a.ok(&["snapshots"]).as_array().unwrap().is_empty());
    // B dry run: sees incoming, changes nothing, publishes nothing
    let before = b.read("kwinrc");
    let shared_before = files_under(std::path::Path::new(&s));
    let d = b.ok(&["sync", "--dry-run"]);
    assert_eq!(d["dry_run"], true);
    let inc = d["incoming"].as_array().unwrap();
    assert!(!inc.is_empty());
    for i in inc {
        assert_eq!(obj_keys(i), ["keys", "machine", "store_path", "summary"]);
    }
    assert!(inc.iter().any(|i| i["store_path"] == "config/kwinrc" && i["machine"] == "host-alpha" && i["summary"].as_str().unwrap().contains("kwinrc")), "{inc:?}");
    assert!(d["plan"]["changes"].as_array().unwrap().len() >= 1);
    assert_eq!(b.read("kwinrc"), before);
    assert_eq!(files_under(std::path::Path::new(&s)), shared_before, "dry run wrote to the folder");
    // real sync applies, with a snapshot
    let r = b.ok(&["sync"]);
    assert!(r["snapshot"]["id"].is_string());
    assert!(b.read("kwinrc").contains("ExtraKey=7") && b.read("kwinrc").contains("FocusPolicy"));
    // machine files never cross
    assert_eq!(std::fs::read_to_string(b.cfg("kwinoutputconfig.json")).unwrap(), "{\"outputs\":[\"BETA-ONLY\"]}");
    for (p, c) in files_under(std::path::Path::new(&s)) {
        if p.starts_with("shared") {
            assert!(!p.contains("kwinoutputconfig") && !String::from_utf8_lossy(&c).contains("ONLY"), "{p}");
        }
    }
    // idempotent: another sync has nothing incoming or conflicting
    let r = b.ok(&["sync"]);
    assert!(r["incoming"].as_array().unwrap().is_empty() && r["conflicts"].as_array().unwrap().is_empty());
    // a one-sided change on A flows to B
    a.write("kwinrc", &a.read("kwinrc").replace("ExtraKey=7", "ExtraKey=8"));
    assert!(a.ok(&["sync"])["published"].as_array().unwrap().iter().any(|p| p == "config/kwinrc"));
    let r = b.ok(&["sync"]);
    assert!(r["incoming"].as_array().unwrap().iter().any(|i| i["store_path"] == "config/kwinrc"));
    assert!(b.read("kwinrc").contains("ExtraKey=8"));
    // undo on B restores the pre-sync bytes
    b.ok(&["undo"]);
    assert!(b.read("kwinrc").contains("ExtraKey=7"));
}

fn conflict_scenario(remote_wins: bool) {
    let (a, b, _s) = sync_pair();
    a.ok(&["sync"]);
    b.ok(&["sync"]);
    a.ok(&["sync"]);
    a.write("kwinrc", "[Windows]\nBorderSnapZone=20\nFocusPolicy=ClickToFocus\n");
    b.write("kwinrc", "[Windows]\nBorderSnapZone=30\nFocusPolicy=ClickToFocus\n");
    a.ok(&["sync"]);
    let d = b.ok(&["sync", "--dry-run"]);
    let c = d["conflicts"].as_array().unwrap();
    assert_eq!(c.len(), 1, "{c:?}");
    assert_eq!(obj_keys(&c[0]), ["base", "group", "key", "local", "remote", "store_path"]);
    assert_eq!((c[0]["store_path"].as_str(), c[0]["key"].as_str(), c[0]["local"].as_str(), c[0]["remote"].as_str()), (Some("config/kwinrc"), Some("BorderSnapZone"), Some("30"), Some("20")));
    let group = c[0]["group"].as_str().unwrap().to_string();
    assert!(group.contains("Windows"));
    assert!(b.read("kwinrc").contains("=30"), "dry run keeps local");
    let rw = serde_json::json!([format!("config/kwinrc|{group}|BorderSnapZone")]).to_string();
    let args: Vec<&str> = if remote_wins { vec!["sync", "--remote-wins", &rw] } else { vec!["sync"] };
    let r = b.ok(&args);
    if remote_wins {
        assert!(b.read("kwinrc").contains("BorderSnapZone=20"), "{r}");
        // and it is stable afterwards, on both sides
        assert!(b.ok(&["sync"])["conflicts"].as_array().unwrap().is_empty());
        a.ok(&["sync"]);
        assert!(a.read("kwinrc").contains("BorderSnapZone=20"));
    } else {
        assert_eq!(r["conflicts"].as_array().unwrap().len(), 1);
        assert!(b.read("kwinrc").contains("BorderSnapZone=30"));
        // keep-mine is published: A receives 30
        a.ok(&["sync"]);
        assert!(a.read("kwinrc").contains("BorderSnapZone=30"), "{}", a.read("kwinrc"));
    }
    // a whole-file conflict on a non-kconfig file: both change the same ini
    let (a, b, _s) = sync_pair();
    a.ok(&["sync"]);
    b.ok(&["sync"]);
    a.ok(&["sync"]);
    a.write("gtk-3.0/settings.ini", "[Settings]\ngtk-theme-name=FromA\n");
    b.write("gtk-3.0/settings.ini", "[Settings]\ngtk-theme-name=FromB\n");
    a.ok(&["sync"]);
    let d = b.ok(&["sync", "--dry-run"]);
    let n = d["conflicts"].as_array().unwrap().len() + d["incoming"].as_array().unwrap().len();
    assert!(n >= 1, "{d}");
}

#[test]
fn sync_conflict_keep_mine() {
    conflict_scenario(false)
}
#[test]
fn sync_conflict_remote_wins() {
    conflict_scenario(true)
}

#[test]
fn sync_bad_remote_wins_json_is_an_error() {
    let (a, _b, _s) = sync_pair();
    assert!(a.fails(&["sync", "--remote-wins", "not json"]).len() > 3);
    assert!(a.fails(&["sync", "--remote-wins", "{\"a\":1}"]).len() > 3);
}

#[test]
fn uninstall_list_keep_snapshots_and_yes() {
    let a = Mach::new("alpha", false);
    let b = Mach::new("beta", false);
    let k = a.base.join("a.karry");
    a.ok(&["export", k.to_str().unwrap()]);
    b.ok(&["restore", k.to_str().unwrap()]); // makes a snapshot
    b.ok(&["init", "--local"]);
    let all = b.ok(&["uninstall"]);
    let names: Vec<String> = all.as_array().unwrap().iter().map(|p| p.as_str().unwrap().to_string()).collect();
    assert!(names.iter().any(|p| p.ends_with(".config/karry")), "{names:?}");
    assert!(names.iter().any(|p| p.contains("snapshots")), "{names:?}");
    assert!(std::path::Path::new(&names[0]).exists(), "listing must not remove");
    let keep = b.ok(&["uninstall", "--keep-snapshots"]);
    assert!(keep.as_array().unwrap().iter().all(|p| !p.as_str().unwrap().contains("snapshots")));
    assert!(keep.as_array().unwrap().len() < names.len());
    let snaps_dir = b.home.join(".local/state/karry/snapshots");
    b.ok(&["uninstall", "--keep-snapshots", "--yes"]);
    assert!(!b.cfg("karry").exists() && snaps_dir.exists());
    assert!(b.home.join("Karry").exists() && b.cfg("kwinrc").exists());
    b.ok(&["uninstall", "--yes"]);
    assert!(!snaps_dir.exists());
    assert_eq!(b.ok(&["uninstall"]), serde_json::json!([]));
    // text mode
    let t = b.raw(&["uninstall"]);
    assert_eq!(t.code, 0);
    assert!(t.out.contains("Nothing removed"));
}

#[test]
fn fix_command_applies_a_doctor_fix() {
    let m = Mach::new("alpha", false);
    let d = m.ok(&["doctor"]);
    let issue = d.as_array().unwrap().iter().find(|i| i["kind"] == "Duplicate").unwrap();
    let (id, fix) = (issue["id"].as_str().unwrap(), issue["fixes"][0]["id"].as_str().unwrap());
    let before = m.read("kglobalshortcutsrc");
    let r = m.ok(&["fix", id, fix]);
    assert!(r["plan"].is_object(), "{r}");
    assert_ne!(m.read("kglobalshortcutsrc"), before);
    assert!(m.fails(&["fix", "dup:Nope", "x"]).len() > 3);
    assert!(m.fails(&["fix", id, "no-such-fix"]).len() > 3);
}

#[test]
fn a_folder_of_files_is_one_row_and_one_exclusion_covers_it() {
    let m = Mach::new("alpha", false);
    let rows = |m: &Mach| {
        let st = m.ok(&["status"]);
        st["categories"].as_array().unwrap().iter().find(|c| c["id"] == "look").unwrap()["files"].as_array().unwrap().clone()
    };
    let walls = rows(&m).into_iter().find(|f| f["path"] == "data/wallpapers").expect("one row for the wallpapers folder");
    assert_eq!((walls["count"].as_u64(), walls["label"].as_str()), (Some(40), Some("~/.local/share/wallpapers")));
    assert!(rows(&m).iter().all(|f| !f["path"].as_str().unwrap().starts_with("data/wallpapers/")));
    let st = m.ok(&["status"]);
    assert!(st["categories"].as_array().unwrap().iter().flat_map(|c| c["files"].as_array().unwrap()).any(|f| f["path"] == "config/kwinrc" && f["count"] == 1));
    let f = m.base.join("a.karry");
    let names = |m: &Mach| {
        let o = std::process::Command::new("tar").arg("tzf").arg(&f).output().unwrap();
        String::from_utf8_lossy(&o.stdout).to_string()
    };
    m.ok(&["export", f.to_str().unwrap()]);
    assert!(names(&m).contains("wall1.jpg"));
    m.ok(&["config", "--exclude", "[\"data/wallpapers\"]"]);
    m.ok(&["export", f.to_str().unwrap()]);
    let t = names(&m);
    assert!(!t.contains("wall1.jpg") && !t.contains("wall40.jpg") && t.contains("kwinrc"));
    m.ok(&["config", "--exclude", "[]"]);
    m.ok(&["export", f.to_str().unwrap()]);
    assert!(names(&m).contains("wall40.jpg"));
}
