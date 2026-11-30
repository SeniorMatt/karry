//! Timing budgets on a realistic seeded home (~6800 files, 150 plugins).
//! Run with `cargo test --release -p karry-cli --test perf -- --nocapture`;
//! KARRY_PERF_BUDGET_SCALE (default 1.0 in release, 8.0 in debug builds) multiplies every budget (use it for debug builds).
mod common;
use common::*;
use std::time::Instant;

fn scale() -> f64 {
    std::env::var("KARRY_PERF_BUDGET_SCALE").ok().and_then(|s| s.parse().ok()).unwrap_or(if cfg!(debug_assertions) { 8.0 } else { 1.0 })
}
fn timed<T>(name: &str, budget_s: f64, f: impl FnOnce() -> T) -> T {
    let t = Instant::now();
    let r = f();
    let (el, b) = (t.elapsed().as_secs_f64(), budget_s * scale());
    eprintln!("perf {name}: {el:.2}s (budget {b:.2}s)");
    assert!(el < b, "{name} took {el:.2}s, budget {b:.2}s");
    r
}

#[test]
fn budgets_on_a_realistic_home() {
    let m = Mach::new("alpha", true);
    let dir = m.base.join("store");
    let d = dir.to_str().unwrap();
    m.ok(&["init", "--folder", d]);
    let r = timed("first backup", 5.0, || m.ok(&["backup"]));
    let (shared, plugins) = (r["shared"].as_u64().unwrap(), r["plugins"].as_u64().unwrap());
    assert!(shared > 6000, "shared {shared}");
    assert!((140..=170).contains(&plugins), "plugins {plugins}");
    let r2 = timed("second backup (no change)", 2.0, || m.ok(&["backup"]));
    assert_eq!((r2["shared"].as_u64(), r2["plugins"].as_u64()), (Some(shared), Some(plugins)));
    let st = timed("status", 1.0, || m.ok(&["status"]));
    assert!(st["categories"].as_array().unwrap().iter().map(|c| c["items"].as_u64().unwrap()).sum::<u64>() > 6000);
    let k = m.base.join("p.karry");
    timed("export", 6.0, || m.ok(&["export", k.to_str().unwrap()]));
    assert!(k.metadata().unwrap().len() > 10_000);
    assert!(m.leftovers().is_empty(), "{:?}", m.leftovers());
    let i = timed("info", 1.0, || m.ok(&["info"]));
    assert_eq!(i["config"]["kind"], "folder");
}
