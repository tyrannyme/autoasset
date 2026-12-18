//! `autoasset`: the command line, MCP server and HTTP API for the Autoasset catalog.

mod ai;
mod http;
mod mcp;
mod out;

use anyhow::{Context, Result, bail};
use autoasset_core::{classify::Kind, db, index, materialize, notes, query, thumbs};
use clap::{Args, Parser, Subcommand};
use serde_json::{Value, json};
use std::io::IsTerminal;
use std::path::PathBuf;
use std::sync::Arc;
use std::sync::atomic::AtomicBool;

#[derive(Parser)]
#[command(
    name = "autoasset",
    version,
    about = "A fast, local, license-aware catalog of the game assets you own."
)]
struct Cli {
    /// Where the catalog lives (default: $AUTOASSET_HOME, else ~/.local/share/autoasset or %LOCALAPPDATA%\autoasset).
    #[arg(long, global = true)]
    home: Option<PathBuf>,
    /// Print JSON (the default when output is not a terminal).
    #[arg(long, global = true)]
    json: bool,
    /// Print text for people even when output is not a terminal.
    #[arg(long, global = true, conflicts_with = "json")]
    text: bool,
    #[command(subcommand)]
    cmd: Cmd,
}

#[derive(Subcommand)]
enum Cmd {
    /// Add a folder of assets to the library.
    Add {
        path: PathBuf,
        /// A folder or file inside it to leave out (relative path). Repeatable.
        #[arg(long)]
        exclude: Vec<String>,
    },
    /// List library folders.
    Sources,
    /// Index library folders: new and changed files only. Then make missing thumbnails.
    Scan {
        /// Worker threads (default: up to 8).
        #[arg(long, short = 'j')]
        threads: Option<usize>,
        /// Skip thumbnails.
        #[arg(long)]
        no_thumbs: bool,
    },
    /// Make missing thumbnails (images, then models, then audio).
    Thumbs {
        #[arg(long, short = 'j')]
        threads: Option<usize>,
        /// Only this kind: image, model or audio. Repeatable.
        #[arg(long)]
        kind: Vec<String>,
    },
    /// The library at a glance.
    Overview,
    /// Browse or search packs.
    Packs(PackArgs),
    /// Search assets.
    Search(SearchArgs),
    /// Show one asset or pack.
    Show { id: String },
    /// Write an asset's or pack's thumbnail to a PNG file.
    Thumb { id: String, out: PathBuf },
    /// Copy an asset and its dependencies (textures, .mtl, .bin) into a folder.
    Materialize {
        id: String,
        dest: PathBuf,
        /// Format(s) to copy, e.g. glb or png. Default: the asset's main format.
        #[arg(long)]
        format: Vec<String>,
        /// Copy every file of the asset.
        #[arg(long)]
        all: bool,
        #[arg(long)]
        overwrite: bool,
        /// Also copy the pack's license file.
        #[arg(long)]
        license: bool,
    },
    /// Write a description, tags or license call for an asset or pack.
    Annotate {
        id: String,
        #[arg(long)]
        description: Option<String>,
        /// Comma-separated or a JSON array.
        #[arg(long)]
        tags: Option<String>,
        #[arg(long)]
        license: Option<String>,
        /// `user` (default) or `ai`.
        #[arg(long, default_value = "user")]
        origin: String,
        #[arg(long)]
        author: Option<String>,
    },
    /// Revert a note by its number, or every AI note on an asset or pack with --ai.
    Revert {
        target: String,
        #[arg(long)]
        ai: bool,
        #[arg(long)]
        field: Option<String>,
    },
    /// Show the annotation history of an asset or pack.
    Notes { id: String },
    /// Run the HTTP API (and keep the catalog up to date in the background).
    Serve {
        #[arg(long, default_value = "127.0.0.1:7878")]
        addr: String,
        /// Rescan library folders every N minutes (0: only at start).
        #[arg(long, default_value_t = 30)]
        rescan_minutes: u64,
        /// Don't index or make thumbnails; only serve.
        #[arg(long)]
        no_index: bool,
        #[arg(long, short = 'j')]
        threads: Option<usize>,
    },
    /// Run the MCP server on stdin/stdout.
    Mcp,
    /// Describe packs and assets with an AI model, using your own API key.
    Ai(ai::AiArgs),
    /// Measure query latency against the catalog (see bench/).
    #[command(hide = true)]
    BenchQueries {
        /// One query per line.
        #[arg(long, default_value = "bench/queries.txt")]
        queries: PathBuf,
        #[arg(long, default_value_t = 10)]
        runs: usize,
    },
}

#[derive(Args, Clone)]
struct PackArgs {
    query: Vec<String>,
    #[arg(long)]
    kind: Option<String>,
    #[arg(long)]
    license: Option<String>,
    #[arg(long)]
    sort: Option<String>,
    #[arg(long)]
    missing: Option<String>,
    #[arg(long, default_value_t = 30)]
    limit: i64,
    #[arg(long, default_value_t = 0)]
    offset: i64,
}

#[derive(Args, Clone)]
struct SearchArgs {
    query: Vec<String>,
    #[arg(long)]
    kind: Option<String>,
    #[arg(long)]
    pack: Option<String>,
    #[arg(long)]
    license: Option<String>,
    #[arg(long)]
    format: Option<String>,
    #[arg(long)]
    min_triangles: Option<i64>,
    #[arg(long)]
    max_triangles: Option<i64>,
    #[arg(long)]
    min_width: Option<i64>,
    #[arg(long)]
    max_width: Option<i64>,
    #[arg(long)]
    min_duration: Option<f64>,
    #[arg(long)]
    max_duration: Option<f64>,
    #[arg(long)]
    missing: Option<String>,
    #[arg(long)]
    sort: Option<String>,
    #[arg(long, default_value_t = 30)]
    limit: i64,
    #[arg(long, default_value_t = 0)]
    offset: i64,
}

fn threads(t: Option<usize>) -> usize {
    t.unwrap_or_else(|| {
        std::thread::available_parallelism()
            .map(|n| n.get())
            .unwrap_or(4)
            .clamp(1, 8)
    })
}

fn main() {
    // Decoders for damaged files sometimes panic; the indexer catches that and marks the file.
    // Say so in one line instead of a backtrace hint per file.
    std::panic::set_hook(Box::new(|info| {
        let msg = info
            .payload()
            .downcast_ref::<&str>()
            .map(|s| s.to_string())
            .or_else(|| info.payload().downcast_ref::<String>().cloned())
            .unwrap_or_default();
        let at = info
            .location()
            .map(|l| {
                format!(
                    " ({}:{})",
                    l.file().rsplit('/').next().unwrap_or(""),
                    l.line()
                )
            })
            .unwrap_or_default();
        eprintln!("autoasset: panic: {msg}{at}");
    }));
    let cli = Cli::parse();
    let json_out = cli.json || (!cli.text && !std::io::stdout().is_terminal());
    if let Err(e) = run(cli, json_out) {
        if json_out {
            println!("{}", json!({ "error": format!("{e:#}") }));
        } else {
            eprintln!("autoasset: {e:#}");
        }
        std::process::exit(1);
    }
}

fn emit(json_out: bool, v: &Value, human: impl FnOnce(&Value)) {
    if json_out {
        println!("{}", serde_json::to_string_pretty(v).unwrap());
    } else {
        human(v);
    }
}

fn run(cli: Cli, json_out: bool) -> Result<()> {
    let home = cli.home.clone().unwrap_or_else(db::default_home);
    match cli.cmd {
        Cmd::Add { path, exclude } => {
            let c = db::open_catalog(&home, 2048)?;
            let id = index::add_source(&c, &path, &exclude)?;
            emit(
                json_out,
                &json!({ "source": id, "path": path.canonicalize()?.display().to_string(), "exclude": exclude }),
                |v| {
                    println!(
                        "Added {} (source {}). Run `autoasset scan` to index it.",
                        v["path"].as_str().unwrap_or(""),
                        id
                    )
                },
            );
        }
        Cmd::Sources => {
            let c = db::open_catalog(&home, 2048)?;
            let v: Vec<Value> = index::sources(&c)?
                .into_iter()
                .map(|s| json!({ "id": s.id, "path": s.path.display().to_string(), "exclude": s.exclude }))
                .collect();
            emit(json_out, &Value::Array(v), |v| {
                for s in v.as_array().unwrap() {
                    println!("{}  {}", s["id"], s["path"].as_str().unwrap_or(""));
                }
            });
        }
        Cmd::Scan {
            threads: t,
            no_thumbs,
        } => {
            let c = db::open_catalog(&home, 2048)?;
            let srcs = index::sources(&c)?;
            drop(c);
            if srcs.is_empty() {
                bail!("no library folders yet; add one with `autoasset add <folder>`");
            }
            let opts = index::ScanOptions {
                threads: threads(t),
                ..Default::default()
            };
            let ticker = (!json_out).then(|| out::progress_ticker(opts.progress.clone()));
            let mut reports = Vec::new();
            for s in &srcs {
                let r = index::scan(&home, s, &opts)?;
                reports.push(serde_json::to_value(&r)?);
            }
            let mut result = json!({ "scans": reports });
            if !no_thumbs {
                let r = thumbs::generate(
                    &home,
                    threads(t),
                    &[],
                    opts.stop.clone(),
                    Some(opts.progress.clone()),
                )?;
                result["thumbnails"] = serde_json::to_value(&r)?;
            }
            if let Some(t) = ticker {
                t.stop();
            }
            emit(json_out, &result, out::scan_summary);
        }
        Cmd::Thumbs { threads: t, kind } => {
            let kinds: Vec<Kind> = kind.iter().filter_map(|k| Kind::parse(k)).collect();
            let prog = Arc::new(index::Progress::default());
            let ticker = (!json_out).then(|| out::progress_ticker(prog.clone()));
            let r = thumbs::generate(
                &home,
                threads(t),
                &kinds,
                Arc::new(AtomicBool::new(false)),
                Some(prog),
            )?;
            if let Some(t) = ticker {
                t.stop();
            }
            emit(json_out, &serde_json::to_value(&r)?, |v| {
                println!("{}", serde_json::to_string_pretty(v).unwrap())
            });
        }
        Cmd::Overview => {
            let c = db::open_catalog(&home, 8192)?;
            emit(json_out, &query::overview(&c)?, out::overview);
        }
        Cmd::Packs(a) => {
            let c = db::open_catalog(&home, 8192)?;
            let q = query::PackQuery {
                q: (!a.query.is_empty()).then(|| a.query.join(" ")),
                kind: a.kind,
                license: a.license,
                missing: a.missing,
                sort: a.sort,
                offset: Some(a.offset),
                limit: Some(a.limit),
            };
            emit(json_out, &query::packs(&c, &q)?, out::packs);
        }
        Cmd::Search(a) => {
            let c = db::open_catalog(&home, 8192)?;
            let q = query::AssetQuery {
                q: (!a.query.is_empty()).then(|| a.query.join(" ")),
                kind: a.kind,
                pack: a.pack,
                license: a.license,
                format: a.format,
                min_triangles: a.min_triangles,
                max_triangles: a.max_triangles,
                min_width: a.min_width,
                max_width: a.max_width,
                min_duration: a.min_duration,
                max_duration: a.max_duration,
                missing: a.missing,
                sort: a.sort,
                offset: Some(a.offset),
                limit: Some(a.limit),
            };
            emit(json_out, &query::assets(&c, &q)?, out::assets);
        }
        Cmd::Show { id } => {
            let c = db::open_catalog(&home, 4096)?;
            let v = match query::resolve_id(&c, &id)? {
                Some("asset") => query::asset(&c, &id)?,
                Some("pack") => query::pack(&c, &id)?,
                _ => None,
            }
            .with_context(|| format!("no asset or pack with id {id}"))?;
            emit(json_out, &v, |v| {
                println!("{}", serde_json::to_string_pretty(v).unwrap())
            });
        }
        Cmd::Thumb { id, out } => {
            let c = db::open_catalog(&home, 2048)?;
            let th = db::open_thumbs(&home, 2048)?;
            let png = thumb_png(&c, &th, &id)?.context("no thumbnail yet")?;
            std::fs::write(&out, png)?;
            emit(
                json_out,
                &json!({ "written": out.display().to_string() }),
                |v| println!("{}", v["written"].as_str().unwrap()),
            );
        }
        Cmd::Materialize {
            id,
            dest,
            format,
            all,
            overwrite,
            license,
        } => {
            let c = db::open_catalog(&home, 2048)?;
            let r = materialize::materialize(
                &c,
                &id,
                &dest,
                &materialize::Options {
                    formats: format,
                    all,
                    overwrite,
                    license,
                },
            )?;
            emit(json_out, &serde_json::to_value(&r)?, |v| {
                for f in v["copied"].as_array().unwrap() {
                    println!(
                        "{} {}",
                        if f["dependency"].as_bool() == Some(true) {
                            "  +"
                        } else {
                            "  ●"
                        },
                        f["to"].as_str().unwrap_or("")
                    );
                }
                for m in v["missing_references"].as_array().unwrap() {
                    println!("  ! missing reference: {}", m.as_str().unwrap_or(""));
                }
                println!("License: {}", v["license"].as_str().unwrap_or("unknown"));
            });
        }
        Cmd::Annotate {
            id,
            description,
            tags,
            license,
            origin,
            author,
        } => {
            let mut c = db::open_catalog(&home, 2048)?;
            let mut written = Vec::new();
            for (field, val) in [
                ("description", description),
                ("tags", tags),
                ("license", license),
            ] {
                if let Some(v) = val {
                    let n = notes::annotate(&mut c, &id, field, &v, &origin, author.as_deref())?;
                    written.push(json!({ "field": field, "note": n }));
                }
            }
            if written.is_empty() {
                bail!("give --description, --tags or --license");
            }
            emit(json_out, &json!({ "id": id, "written": written }), |v| {
                println!("{}", serde_json::to_string_pretty(v).unwrap())
            });
        }
        Cmd::Revert { target, ai, field } => {
            let mut c = db::open_catalog(&home, 2048)?;
            let v = if ai {
                json!({ "reverted": notes::revert_ai(&mut c, &target, field.as_deref())? })
            } else {
                let n: i64 = target
                    .parse()
                    .context("give a note number, or an id with --ai")?;
                json!({ "reverted_note": n, "target": notes::revert(&mut c, n)? })
            };
            emit(json_out, &v, |v| println!("{v}"));
        }
        Cmd::Notes { id } => {
            let c = db::open_catalog(&home, 2048)?;
            let t = notes::target_for(&c, &id)?;
            emit(json_out, &query::all_notes(&c, &t)?, |v| {
                println!("{}", serde_json::to_string_pretty(v).unwrap())
            });
        }
        Cmd::Serve {
            addr,
            rescan_minutes,
            no_index,
            threads: t,
        } => {
            http::serve(home, &addr, rescan_minutes, !no_index, threads(t))?;
        }
        Cmd::Mcp => mcp::run(home)?,
        Cmd::Ai(a) => ai::run(home, a, json_out)?,
        Cmd::BenchQueries { queries, runs } => {
            let v = bench_queries(&home, &queries, runs)?;
            emit(json_out, &v, |v| {
                println!("{}", serde_json::to_string_pretty(v).unwrap())
            });
        }
    }
    Ok(())
}

fn percentiles(mut v: Vec<f64>) -> Value {
    v.sort_by(|a, b| a.partial_cmp(b).unwrap());
    let p = |q: f64| v[((v.len() as f64 - 1.0) * q).round() as usize];
    json!({ "n": v.len(), "p50_ms": p(0.5), "p95_ms": p(0.95), "p99_ms": p(0.99), "max_ms": p(1.0) })
}

/// Time the queries a UI and an agent make: text search, filtered search, pack search, grid pages.
fn bench_queries(home: &std::path::Path, file: &std::path::Path, runs: usize) -> Result<Value> {
    use std::time::Instant;
    let c = db::open_catalog(home, 8192)?;
    let qs: Vec<String> = std::fs::read_to_string(file)?
        .lines()
        .map(|l| l.trim().to_string())
        .filter(|l| !l.is_empty())
        .collect();
    let total: i64 = c.query_row("SELECT count(*) FROM assets", [], |r| r.get(0))?;
    let (mut text, mut filtered, mut packs, mut grid, mut detail) =
        (vec![], vec![], vec![], vec![], vec![]);
    let ms = |t: Instant| t.elapsed().as_secs_f64() * 1000.0;
    let mut seed = 0x2545F4914F6CDD1Du64;
    let mut rnd = move || {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        seed
    };
    for run in 0..runs {
        for q in &qs {
            let t = Instant::now();
            let r = query::assets(
                &c,
                &query::AssetQuery {
                    q: Some(q.clone()),
                    limit: Some(50),
                    ..Default::default()
                },
            )?;
            text.push(ms(t));
            let t = Instant::now();
            query::assets(
                &c,
                &query::AssetQuery {
                    q: Some(q.clone()),
                    kind: Some(["model", "image", "audio"][run % 3].into()),
                    license: (run % 2 == 0).then(|| "free".into()),
                    limit: Some(50),
                    ..Default::default()
                },
            )?;
            filtered.push(ms(t));
            let t = Instant::now();
            query::packs(
                &c,
                &query::PackQuery {
                    q: Some(q.clone()),
                    limit: Some(12),
                    ..Default::default()
                },
            )?;
            packs.push(ms(t));
            if let Some(id) = r["items"][0]["id"].as_str() {
                let t = Instant::now();
                query::asset(&c, id)?;
                detail.push(ms(t));
            }
        }
        // A grid scrolled to random places: 200 rows at a time, all assets or one kind.
        for i in 0..40 {
            let off = (rnd() % (total.max(1) as u64)) as i64;
            let t = Instant::now();
            query::assets(
                &c,
                &query::AssetQuery {
                    offset: Some(off),
                    limit: Some(200),
                    kind: (i % 2 == 1).then(|| "image".into()),
                    ..Default::default()
                },
            )?;
            grid.push(ms(t));
        }
    }
    Ok(json!({
        "assets": total,
        "text_search": percentiles(text),
        "filtered_search": percentiles(filtered),
        "pack_search": percentiles(packs),
        "asset_detail": percentiles(detail),
        "grid_page_200": percentiles(grid),
    }))
}

/// A thumbnail as PNG, for an asset id, pack id or content hash.
pub fn thumb_png(
    c: &rusqlite::Connection,
    th: &rusqlite::Connection,
    id: &str,
) -> Result<Option<Vec<u8>>> {
    use rusqlite::OptionalExtension;
    let hash: Option<Vec<u8>> = if let Some(h) = autoasset_core::ids::from_hex(id) {
        Some(h.to_vec())
    } else {
        c.query_row("SELECT thumb_hash FROM assets WHERE id = ?1", [id], |r| {
            r.get(0)
        })
        .optional()?
        .flatten()
        .or(c
            .query_row("SELECT preview_hash FROM packs WHERE id = ?1", [id], |r| {
                r.get(0)
            })
            .optional()?
            .flatten())
    };
    let Some(h) = hash else { return Ok(None) };
    let Some(webp) = thumbs::get(th, &h)? else {
        return Ok(None);
    };
    let img = image::load_from_memory_with_format(&webp, image::ImageFormat::WebP)?;
    let mut png = Vec::new();
    img.write_to(&mut std::io::Cursor::new(&mut png), image::ImageFormat::Png)?;
    Ok(Some(png))
}
