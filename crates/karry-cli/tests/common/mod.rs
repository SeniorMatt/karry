#![allow(dead_code)]
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::Mutex;

/// Seeded template machines (built once per test process, copied per test).
fn template(name: &str) -> PathBuf {
    static T: Mutex<Option<HashMap<String, PathBuf>>> = Mutex::new(None);
    let mut g = T.lock().unwrap();
    let m = g.get_or_insert_with(HashMap::new);
    m.entry(name.to_string())
        .or_insert_with(|| {
            let d = PathBuf::from(env!("CARGO_TARGET_TMPDIR")).join(format!("seed-{}-{name}", std::process::id()));
            let _ = std::fs::remove_dir_all(&d);
            let s = Command::new("bash").arg(concat!(env!("CARGO_MANIFEST_DIR"), "/../../tests/seed-home.sh")).arg(&d).arg(name).status().unwrap();
            assert!(s.success());
            d
        })
        .clone()
}

fn which(p: &str) -> PathBuf {
    std::env::split_paths(&std::env::var_os("PATH").unwrap()).map(|d| d.join(p)).find(|f| f.exists()).unwrap_or_else(|| panic!("{p} not found"))
}

/// One fake computer: HOME=base/home, KARRY_SYSROOT=base/sys, TMPDIR=base/tmp.
pub struct Mach {
    pub base: PathBuf,
    pub home: PathBuf,
    pub tmp: PathBuf,
    _t: tempfile::TempDir,
}
pub struct Raw {
    pub code: i32,
    pub out: String,
    pub err: String,
}

impl Mach {
    /// `full`: keep the 150 plugins (about 7000 files); otherwise they are removed for speed.
    pub fn new(name: &str, full: bool) -> Mach {
        let t = tempfile::tempdir().unwrap();
        let base = t.path().to_path_buf();
        let s = Command::new("cp").arg("-a").arg(format!("{}/.", template(name).display())).arg(&base).status().unwrap();
        assert!(s.success());
        let home = base.join("home");
        if !full {
            let _ = std::fs::remove_dir_all(home.join(".local/share/plasma/plasmoids"));
        }
        std::fs::create_dir_all(base.join("tmp")).unwrap();
        std::fs::create_dir_all(base.join("tools")).unwrap();
        for p in ["git", "sh"] {
            let _ = std::os::unix::fs::symlink(which(p), base.join("tools").join(p));
        }
        Mach { tmp: base.join("tmp"), home, base, _t: t }
    }
    pub fn cfg(&self, f: &str) -> PathBuf {
        self.home.join(".config").join(f)
    }
    pub fn read(&self, f: &str) -> String {
        std::fs::read_to_string(self.cfg(f)).unwrap()
    }
    pub fn write(&self, f: &str, c: &str) {
        std::fs::write(self.cfg(f), c).unwrap()
    }
    pub fn raw(&self, args: &[&str]) -> Raw {
        let path = std::env::join_paths([self.base.join("sys/usr/bin"), self.base.join("tools")]).unwrap();
        let o = Command::new(env!("CARGO_BIN_EXE_karry-cli"))
            .args(args)
            .env_clear()
            .env("HOME", &self.home)
            .env("KARRY_SYSROOT", self.base.join("sys"))
            .env("TMPDIR", &self.tmp)
            .env("PATH", path)
            .output()
            .unwrap();
        Raw { code: o.status.code().expect("killed by signal"), out: String::from_utf8_lossy(&o.stdout).into(), err: String::from_utf8_lossy(&o.stderr).into() }
    }
    /// Runs with --json; returns (exit code, parsed stdout).
    pub fn run(&self, args: &[&str]) -> (i32, serde_json::Value) {
        let mut a = vec!["--json"];
        a.extend(args);
        let r = self.raw(&a);
        let v = serde_json::from_str(&r.out).unwrap_or_else(|_| panic!("not json for {args:?}: {} / {}", r.out, r.err));
        (r.code, v)
    }
    /// Runs and expects exit 0.
    pub fn ok(&self, args: &[&str]) -> serde_json::Value {
        let (c, v) = self.run(args);
        assert_eq!(c, 0, "{args:?} failed: {v}");
        v
    }
    /// Runs and expects exit 1 with {"error": "..."}; returns the message.
    pub fn fails(&self, args: &[&str]) -> String {
        let (c, v) = self.run(args);
        assert_eq!(c, 1, "{args:?} should fail, got {v}");
        v["error"].as_str().unwrap_or_else(|| panic!("no error string: {v}")).to_string()
    }
    pub fn leftovers(&self) -> Vec<String> {
        std::fs::read_dir(&self.tmp).unwrap().flatten().map(|e| e.file_name().to_string_lossy().to_string()).collect()
    }
}

pub fn files_under(root: &Path) -> Vec<(String, Vec<u8>)> {
    let mut v = vec![];
    fn go(d: &Path, root: &Path, v: &mut Vec<(String, Vec<u8>)>) {
        for e in std::fs::read_dir(d).into_iter().flatten().flatten() {
            let p = e.path();
            let t = e.file_type().unwrap();
            if t.is_dir() {
                go(&p, root, v)
            } else if t.is_file() {
                v.push((p.strip_prefix(root).unwrap().display().to_string(), std::fs::read(&p).unwrap()));
            }
        }
    }
    go(root, root, &mut v);
    v.sort();
    v
}
