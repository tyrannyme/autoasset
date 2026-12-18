//! Human-readable output.

use autoasset_core::index::Progress;
use serde_json::Value;
use std::io::Write;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};

pub struct Ticker {
    stop: Arc<AtomicBool>,
    handle: Option<std::thread::JoinHandle<()>>,
}

impl Ticker {
    pub fn stop(mut self) {
        self.stop.store(true, Relaxed);
        if let Some(h) = self.handle.take() {
            let _ = h.join();
        }
        eprint!("\r\x1b[2K");
    }
}

pub fn progress_ticker(p: Arc<Progress>) -> Ticker {
    let stop = Arc::new(AtomicBool::new(false));
    let s = stop.clone();
    let handle = std::thread::spawn(move || {
        while !s.load(Relaxed) {
            let v = p.snapshot();
            let gb = |k: &str| v[k].as_u64().unwrap_or(0) as f64 / 1e9;
            eprint!(
                "\r\x1b[2K{}: {}/{} files, {:.1}/{:.1} GB, {}/{} packs",
                v["phase"].as_str().unwrap_or(""),
                v["files_done"],
                v["files_total"],
                gb("bytes_done"),
                gb("bytes_total"),
                v["packs_done"],
                v["packs_total"]
            );
            let _ = std::io::stderr().flush();
            std::thread::sleep(std::time::Duration::from_millis(500));
        }
    });
    Ticker {
        stop,
        handle: Some(handle),
    }
}

fn n(v: &Value) -> i64 {
    v.as_i64().unwrap_or(0)
}

pub fn scan_summary(v: &Value) {
    for s in v["scans"].as_array().into_iter().flatten() {
        println!(
            "{}: {} files listed, {} new, {} changed, {} gone; {} packs ({} indexed); {} files read; {} assets in catalog",
            s["source"].as_str().unwrap_or(""),
            n(&s["entries"]),
            n(&s["new_files"]),
            n(&s["changed_files"]),
            n(&s["deleted_files"]),
            n(&s["packs"]),
            n(&s["packs_indexed"]),
            n(&s["files_read"]),
            n(&s["assets_total"])
        );
        let total: f64 = s["seconds"]
            .as_object()
            .map(|o| o.values().filter_map(|x| x.as_f64()).sum())
            .unwrap_or(0.0);
        println!("  took {total:.1} s");
    }
    if let Some(t) = v.get("thumbnails") {
        println!(
            "Thumbnails: {} made, {} failed in {:.1} s",
            n(&t["made"]),
            n(&t["failed"]),
            t["seconds"].as_f64().unwrap_or(0.0)
        );
    }
}

fn counts(c: &Value) -> String {
    let mut parts = Vec::new();
    for (k, label) in [
        ("model", "3D"),
        ("image", "2D"),
        ("audio", "audio"),
        ("font", "fonts"),
        ("video", "video"),
    ] {
        let x = n(&c[k]);
        if x > 0 {
            parts.push(format!("{x} {label}"));
        }
    }
    parts.join(", ")
}

pub fn overview(v: &Value) {
    println!(
        "{} assets in {} packs ({} files, {:.1} GB)",
        n(&v["assets"]),
        n(&v["packs"]),
        n(&v["files"]),
        n(&v["bytes"]) as f64 / 1e9
    );
    if n(&v["packs_indexing"]) > 0 {
        println!("{} packs still indexing", n(&v["packs_indexing"]));
    }
    println!("\nBy kind:");
    for (k, x) in v["by_kind"].as_object().into_iter().flatten() {
        println!("  {k:<8} {:>8}", n(&x["assets"]));
    }
    println!("\nBy license:");
    for (k, x) in v["by_license"].as_object().into_iter().flatten() {
        println!(
            "  {k:<34} {:>5} packs {:>8} assets",
            n(&x["packs"]),
            n(&x["assets"])
        );
    }
    println!("\nLargest packs:");
    for p in v["largest_packs"].as_array().into_iter().flatten() {
        println!(
            "  {}  {}  ({})",
            p["id"].as_str().unwrap_or(""),
            p["name"].as_str().unwrap_or(""),
            counts(&p["counts"])
        );
    }
}

pub fn packs(v: &Value) {
    for p in v["items"].as_array().into_iter().flatten() {
        println!(
            "{}  {}  [{}]  {}",
            p["id"].as_str().unwrap_or(""),
            p["name"].as_str().unwrap_or(""),
            p["license"].as_str().unwrap_or("license unknown"),
            counts(&p["counts"])
        );
        if let Some(d) = p["description"]["value"].as_str() {
            println!("    {d}");
        }
    }
    println!(
        "({} of {})",
        v["items"].as_array().map(|a| a.len()).unwrap_or(0),
        n(&v["total"])
    );
}

pub fn assets(v: &Value) {
    for a in v["items"].as_array().into_iter().flatten() {
        let mut facts = Vec::new();
        if let Some(t) = a["triangles"].as_i64() {
            facts.push(format!("{t} tris"));
        }
        if let (Some(w), Some(h)) = (a["width"].as_i64(), a["height"].as_i64()) {
            facts.push(format!("{w}×{h}"));
        }
        if let Some(d) = a["duration"].as_f64() {
            facts.push(format!("{d:.1}s"));
        }
        let fmts: Vec<&str> = a["formats"]
            .as_array()
            .into_iter()
            .flatten()
            .filter_map(|f| f.as_str())
            .collect();
        println!(
            "{}  {:<6} {}  ({})  {}  — {}",
            a["id"].as_str().unwrap_or(""),
            a["kind"].as_str().unwrap_or(""),
            a["name"].as_str().unwrap_or(""),
            fmts.join("/"),
            facts.join(", "),
            a["pack"]["name"].as_str().unwrap_or("")
        );
    }
    println!(
        "({} of {})",
        v["items"].as_array().map(|a| a.len()).unwrap_or(0),
        n(&v["total"])
    );
}
