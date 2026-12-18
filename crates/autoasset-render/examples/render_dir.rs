//! Renders every model under a folder into an output folder and prints per-file timing and totals.
//!
//! cargo run --release -p autoasset-render --example render_dir -- <input dir> <output dir> [size] [limit]
//!
//! Set REPEAT=n to render each model n times and report the fastest run, NO_CACHE=1 to decode textures
//! for every model instead of sharing a texture cache.

use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::time::Instant;

use autoasset_render::{ModelFormat, Resolver, TextureCache, render_cached};

/// Resolves references next to the model, then by file name anywhere under the input folder.
struct DirResolver<'a> {
    model_dir: &'a Path,
    by_name: &'a HashMap<String, PathBuf>,
}

impl Resolver for DirResolver<'_> {
    fn read(&self, rel: &str) -> Option<Vec<u8>> {
        let rel = rel.replace('\\', "/");
        let direct = self.model_dir.join(rel.trim_start_matches('/'));
        if let Ok(bytes) = std::fs::read(&direct) {
            return Some(bytes);
        }
        let name = rel.rsplit('/').next()?.to_lowercase();
        std::fs::read(self.by_name.get(&name)?).ok()
    }
}

fn walk(dir: &Path, files: &mut Vec<PathBuf>) {
    let Ok(entries) = std::fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            walk(&path, files);
        } else {
            files.push(path);
        }
    }
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("usage: render_dir <input dir> <output dir> [size=256] [limit]");
        std::process::exit(2);
    }
    let input = Path::new(&args[1]);
    let output = Path::new(&args[2]);
    let size: u32 = args.get(3).and_then(|s| s.parse().ok()).unwrap_or(256);
    let limit: usize = args
        .get(4)
        .and_then(|s| s.parse().ok())
        .unwrap_or(usize::MAX);
    std::fs::create_dir_all(output).expect("create output dir");

    let mut files = Vec::new();
    walk(input, &mut files);
    files.sort();
    let by_name: HashMap<String, PathBuf> = files
        .iter()
        .filter_map(|p| Some((p.file_name()?.to_string_lossy().to_lowercase(), p.clone())))
        .collect();
    let models: Vec<(PathBuf, ModelFormat)> = files
        .iter()
        .filter_map(|p| Some((p.clone(), ModelFormat::from_ext(p.extension()?.to_str()?)?)))
        .take(limit)
        .collect();

    let repeat: usize = std::env::var("REPEAT")
        .ok()
        .and_then(|s| s.parse().ok())
        .unwrap_or(1)
        .max(1);
    // Models in a pack share texture files; NO_CACHE=1 decodes them for every model instead.
    let cache = std::env::var_os("NO_CACHE")
        .is_none()
        .then(|| TextureCache::new(64));
    let mut stats: HashMap<String, (usize, usize, f64)> = HashMap::new();
    let mut times = Vec::new();
    let started = Instant::now();
    for (path, format) in &models {
        let bytes = match std::fs::read(path) {
            Ok(b) => b,
            Err(e) => {
                println!("ERR  {:>8}  {}  read: {e}", "-", path.display());
                continue;
            }
        };
        let resolver = DirResolver {
            model_dir: path.parent().unwrap_or(Path::new(".")),
            by_name: &by_name,
        };
        // With REPEAT=n each model renders n times and the fastest run counts (steadier on a busy machine).
        let mut ms = f64::MAX;
        let mut result = None;
        for _ in 0..repeat {
            let t = Instant::now();
            result = Some(render_cached(
                *format,
                &bytes,
                &resolver,
                size,
                cache.as_ref(),
            ));
            ms = ms.min(t.elapsed().as_secs_f64() * 1000.0);
        }
        let Some(result) = result else { continue };
        let entry = stats.entry(format!("{format:?}")).or_default();
        let rel = path.strip_prefix(input).unwrap_or(path);
        match result {
            Ok((info, img)) => {
                entry.0 += 1;
                entry.2 += ms;
                times.push(ms);
                let name = rel.to_string_lossy().replace(['/', '\\'], "__") + ".png";
                img.save(output.join(name)).expect("write png");
                println!(
                    "ok   {ms:>8.1}ms {:>8} tris {:>3} anims  {}",
                    info.triangles,
                    info.animations,
                    rel.display()
                );
            }
            Err(e) => {
                entry.1 += 1;
                println!("ERR  {ms:>8.1}ms  {}  {e:#}", rel.display());
            }
        }
    }

    times.sort_by(f64::total_cmp);
    let pct = |p: f64| {
        times
            .get(((times.len() as f64 - 1.0) * p).round() as usize)
            .copied()
            .unwrap_or(0.0)
    };
    println!(
        "\n{} models in {:.1}s",
        models.len(),
        started.elapsed().as_secs_f64()
    );
    let mut keys: Vec<_> = stats.keys().cloned().collect();
    keys.sort();
    for k in keys {
        let (ok, err, total) = stats[&k];
        println!(
            "  {k:<5} ok {ok:>5}  failed {err:>4}  mean {:.1}ms",
            total / ok.max(1) as f64
        );
    }
    println!(
        "  render time: median {:.1}ms  p95 {:.1}ms  max {:.1}ms",
        pct(0.5),
        pct(0.95),
        pct(1.0)
    );
}
