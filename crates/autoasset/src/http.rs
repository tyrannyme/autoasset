//! The HTTP API. Everything a UI needs to browse the catalog, by asset and pack ID, plus file
//! bytes and thumbnails, so a UI never touches the library folders itself. Binds to localhost.
//!
//! Thumbnails are addressed by content hash and never change, so they are served with
//! `Cache-Control: immutable`; `POST /v1/thumbs` returns many in one response for grids.

use anyhow::Result;
use autoasset_core::{db, ids, index, materialize, notes, query, read, thumbs};
use axum::body::Body;
use axum::extract::{Path, Query, State};
use axum::http::{HeaderMap, HeaderValue, StatusCode, header};
use axum::response::{IntoResponse, Response};
use axum::routing::{get, post};
use axum::{Json, Router};
use parking_lot::Mutex;
use rusqlite::Connection;
use serde::Deserialize;
use serde_json::{Value, json};
use std::path::PathBuf;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};

struct App {
    home: PathBuf,
    catalog: Mutex<Vec<Connection>>,
    thumbs: Mutex<Vec<Connection>>,
    progress: Arc<index::Progress>,
    busy: AtomicBool,
    rescan: tokio::sync::Notify,
}

impl App {
    fn with_catalog<T>(&self, f: impl FnOnce(&mut Connection) -> Result<T>) -> Result<T> {
        let mut c = match self.catalog.lock().pop() {
            Some(c) => c,
            None => db::open_catalog(&self.home, 4096)?,
        };
        let r = f(&mut c);
        let mut pool = self.catalog.lock();
        if pool.len() < 4 {
            pool.push(c);
        }
        r
    }
    fn with_thumbs<T>(&self, f: impl FnOnce(&Connection) -> Result<T>) -> Result<T> {
        let c = match self.thumbs.lock().pop() {
            Some(c) => c,
            None => db::open_thumbs(&self.home, 4096)?,
        };
        let r = f(&c);
        let mut pool = self.thumbs.lock();
        if pool.len() < 4 {
            pool.push(c);
        }
        r
    }
}

type St = State<Arc<App>>;

struct ApiError(StatusCode, String);

impl IntoResponse for ApiError {
    fn into_response(self) -> Response {
        (self.0, Json(json!({ "error": self.1 }))).into_response()
    }
}

impl From<anyhow::Error> for ApiError {
    fn from(e: anyhow::Error) -> Self {
        ApiError(StatusCode::BAD_REQUEST, format!("{e:#}"))
    }
}

type R<T> = std::result::Result<T, ApiError>;

async fn blocking<T: Send + 'static>(f: impl FnOnce() -> Result<T> + Send + 'static) -> R<T> {
    tokio::task::spawn_blocking(f)
        .await
        .map_err(|e| ApiError(StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?
        .map_err(ApiError::from)
}

fn not_found(what: &str) -> ApiError {
    ApiError(StatusCode::NOT_FOUND, format!("{what} not found"))
}

pub fn serve(
    home: PathBuf,
    addr: &str,
    rescan_minutes: u64,
    index_enabled: bool,
    threads: usize,
) -> Result<()> {
    db::open_catalog(&home, 1024)?;
    db::open_thumbs(&home, 1024)?;
    let app = Arc::new(App {
        home: home.clone(),
        catalog: Mutex::new(Vec::new()),
        thumbs: Mutex::new(Vec::new()),
        progress: Arc::new(index::Progress::default()),
        busy: AtomicBool::new(false),
        rescan: tokio::sync::Notify::new(),
    });
    // Small runtime: the API is I/O-light and queries run on blocking threads.
    let rt = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(2)
        .max_blocking_threads(16)
        .enable_all()
        .build()?;
    rt.block_on(async move {
        if index_enabled {
            let a = app.clone();
            tokio::spawn(async move { indexer_loop(a, rescan_minutes, threads).await });
        }
        let router = Router::new()
            .route("/", get(root))
            .route("/v1/status", get(status))
            .route("/v1/overview", get(overview))
            .route("/v1/packs", get(packs))
            .route("/v1/packs/{id}", get(pack))
            .route("/v1/assets", get(assets))
            .route("/v1/assets/{id}", get(asset))
            .route("/v1/assets/{id}/materialize", post(materialize_h))
            .route("/v1/thumbs/{hash}", get(thumb))
            .route("/v1/thumbs", post(thumbs_batch))
            .route("/v1/files/{id}", get(file))
            .route("/v1/notes", post(add_note))
            .route("/v1/notes/{note}/revert", post(revert_note))
            .route("/v1/notes/for/{id}", get(list_notes))
            .route("/v1/scan", post(scan_now))
            .with_state(app);
        let listener = tokio::net::TcpListener::bind(addr).await?;
        eprintln!("autoasset: serving http://{}", listener.local_addr()?);
        axum::serve(listener, router)
            .with_graceful_shutdown(async {
                let _ = tokio::signal::ctrl_c().await;
            })
            .await?;
        anyhow::Ok(())
    })?;
    Ok(())
}

async fn indexer_loop(app: Arc<App>, minutes: u64, threads: usize) {
    loop {
        let a = app.clone();
        let _ = tokio::task::spawn_blocking(move || {
            if a.busy.swap(true, Relaxed) {
                return;
            }
            let res = (|| -> Result<()> {
                let c = db::open_catalog(&a.home, 1024)?;
                let srcs = index::sources(&c)?;
                drop(c);
                let opts = index::ScanOptions {
                    threads,
                    progress: a.progress.clone(),
                    stop: Arc::new(AtomicBool::new(false)),
                };
                for s in &srcs {
                    index::scan(&a.home, s, &opts)?;
                }
                thumbs::generate(
                    &a.home,
                    threads,
                    &[],
                    opts.stop.clone(),
                    Some(a.progress.clone()),
                )?;
                a.progress.set_phase("idle");
                Ok(())
            })();
            if let Err(e) = res {
                eprintln!("autoasset: indexing failed: {e:#}");
            }
            release_memory();
            a.busy.store(false, Relaxed);
        })
        .await;
        let wait = if minutes == 0 {
            std::time::Duration::from_secs(u64::MAX / 4)
        } else {
            std::time::Duration::from_secs(minutes * 60)
        };
        tokio::select! {
            _ = tokio::time::sleep(wait) => {}
            _ = app.rescan.notified() => {}
        }
    }
}

/// Hands memory freed by a scan back to the system, so an idle server stays small. glibc's
/// allocator otherwise keeps it for reuse.
fn release_memory() {
    #[cfg(all(target_os = "linux", target_env = "gnu"))]
    {
        unsafe extern "C" {
            fn malloc_trim(pad: usize) -> i32;
        }
        // SAFETY: malloc_trim only returns free heap pages to the kernel.
        unsafe {
            malloc_trim(0);
        }
    }
}

async fn root() -> Json<Value> {
    Json(json!({
        "name": "autoasset",
        "version": env!("CARGO_PKG_VERSION"),
        "endpoints": [
            "GET /v1/status", "GET /v1/overview", "GET /v1/packs", "GET /v1/packs/{id}", "GET /v1/assets",
            "GET /v1/assets/{id}", "POST /v1/assets/{id}/materialize", "GET /v1/thumbs/{hash}", "POST /v1/thumbs",
            "GET /v1/files/{id}", "POST /v1/notes", "POST /v1/notes/{note}/revert", "GET /v1/notes/for/{id}", "POST /v1/scan"
        ]
    }))
}

async fn status(State(app): St) -> R<Json<Value>> {
    let a = app.clone();
    let counts = blocking(move || {
        a.with_catalog(|c| {
            Ok(c.query_row(
                "SELECT (SELECT count(*) FROM assets), (SELECT count(*) FROM packs), (SELECT count(*) FROM packs WHERE state != 'ready')",
                [],
                |r| Ok(json!({ "assets": r.get::<_, i64>(0)?, "packs": r.get::<_, i64>(1)?, "packs_indexing": r.get::<_, i64>(2)? })),
            )?)
        })
    })
    .await?;
    Ok(Json(
        json!({ "indexer": app.progress.snapshot(), "busy": app.busy.load(Relaxed), "catalog": counts }),
    ))
}

async fn overview(State(app): St) -> R<Json<Value>> {
    Ok(Json(
        blocking(move || app.with_catalog(|c| query::overview(c))).await?,
    ))
}

async fn packs(State(app): St, Query(q): Query<query::PackQuery>) -> R<Json<Value>> {
    Ok(Json(
        blocking(move || app.with_catalog(|c| query::packs(c, &q))).await?,
    ))
}

async fn pack(State(app): St, Path(id): Path<String>) -> R<Json<Value>> {
    blocking(move || app.with_catalog(|c| query::pack(c, &id)))
        .await?
        .map(Json)
        .ok_or_else(|| not_found("pack"))
}

async fn assets(State(app): St, Query(q): Query<query::AssetQuery>) -> R<Json<Value>> {
    Ok(Json(
        blocking(move || app.with_catalog(|c| query::assets(c, &q))).await?,
    ))
}

async fn asset(State(app): St, Path(id): Path<String>) -> R<Json<Value>> {
    blocking(move || app.with_catalog(|c| query::asset(c, &id)))
        .await?
        .map(Json)
        .ok_or_else(|| not_found("asset"))
}

fn immutable(mut h: HeaderMap, ctype: &'static str) -> HeaderMap {
    h.insert(header::CONTENT_TYPE, HeaderValue::from_static(ctype));
    h.insert(
        header::CACHE_CONTROL,
        HeaderValue::from_static("public, max-age=31536000, immutable"),
    );
    h
}

async fn thumb(State(app): St, Path(hash): Path<String>) -> R<Response> {
    let h = ids::from_hex(hash.trim_end_matches(".webp")).ok_or_else(|| not_found("thumbnail"))?;
    let data = blocking(move || app.with_thumbs(|t| thumbs::get(t, &h)))
        .await?
        .ok_or_else(|| not_found("thumbnail"))?;
    Ok((immutable(HeaderMap::new(), "image/webp"), data).into_response())
}

/// Many thumbnails in one response: for each requested hash that exists, 32 bytes of hash, a
/// little-endian u32 length, then that many bytes of WebP.
async fn thumbs_batch(State(app): St, Json(hashes): Json<Vec<String>>) -> R<Response> {
    if hashes.len() > 2000 {
        return Err(ApiError(
            StatusCode::BAD_REQUEST,
            "at most 2000 thumbnails per request".into(),
        ));
    }
    let body = blocking(move || {
        app.with_thumbs(|t| {
            let mut out = Vec::with_capacity(hashes.len() * 8192);
            for h in hashes.iter().filter_map(|h| ids::from_hex(h)) {
                if let Some(d) = thumbs::get(t, &h)? {
                    out.extend_from_slice(&h);
                    out.extend_from_slice(&(d.len() as u32).to_le_bytes());
                    out.extend_from_slice(&d);
                }
            }
            Ok(out)
        })
    })
    .await?;
    let mut h = HeaderMap::new();
    h.insert(
        header::CONTENT_TYPE,
        HeaderValue::from_static("application/x-autoasset-thumbs"),
    );
    Ok((h, body).into_response())
}

fn mime(ext: &str) -> &'static str {
    match ext {
        "png" => "image/png",
        "jpg" | "jpeg" => "image/jpeg",
        "gif" => "image/gif",
        "webp" => "image/webp",
        "svg" => "image/svg+xml",
        "bmp" => "image/bmp",
        "wav" => "audio/wav",
        "ogg" => "audio/ogg",
        "mp3" => "audio/mpeg",
        "flac" => "audio/flac",
        "glb" => "model/gltf-binary",
        "gltf" => "model/gltf+json",
        "obj" => "model/obj",
        "ttf" => "font/ttf",
        "otf" => "font/otf",
        "woff2" => "font/woff2",
        "txt" | "md" => "text/plain; charset=utf-8",
        "html" | "htm" => "text/plain; charset=utf-8",
        "mp4" => "video/mp4",
        "webm" => "video/webm",
        _ => "application/octet-stream",
    }
}

/// A file's bytes, read from disk or from inside its ZIP. For previews and players in a UI.
/// A file's bytes, by file number (from an asset's `files_detail`) or by asset id (its main file).
async fn file(State(app): St, Path(id): Path<String>) -> R<Response> {
    let a = app.clone();
    let (root, path, ext) = blocking(move || {
        a.with_catalog(|c| {
            let file_id = match id.parse::<i64>() {
                Ok(n) => Some(n),
                Err(_) => query::primary_file(c, &id)?,
            };
            match file_id {
                Some(n) => query::file_location(c, n),
                None => Ok(None),
            }
        })
    })
    .await?
    .ok_or_else(|| not_found("file"))?;
    let bytes = blocking(move || read::read(&root, &path)).await?;
    let mut h = HeaderMap::new();
    h.insert(header::CONTENT_TYPE, HeaderValue::from_static(mime(&ext)));
    h.insert(
        header::CACHE_CONTROL,
        HeaderValue::from_static("private, max-age=300"),
    );
    Ok((h, Body::from(bytes)).into_response())
}

#[derive(Deserialize)]
struct MatBody {
    dest: PathBuf,
    #[serde(default)]
    formats: Vec<String>,
    #[serde(default)]
    all: bool,
    #[serde(default)]
    overwrite: bool,
    #[serde(default)]
    license: bool,
}

async fn materialize_h(
    State(app): St,
    Path(id): Path<String>,
    Json(b): Json<MatBody>,
) -> R<Json<Value>> {
    let r = blocking(move || {
        app.with_catalog(|c| {
            materialize::materialize(
                c,
                &id,
                &b.dest,
                &materialize::Options {
                    formats: b.formats,
                    all: b.all,
                    overwrite: b.overwrite,
                    license: b.license,
                },
            )
        })
    })
    .await?;
    Ok(Json(serde_json::to_value(r).map_err(|e| {
        ApiError(StatusCode::INTERNAL_SERVER_ERROR, e.to_string())
    })?))
}

#[derive(Deserialize)]
struct NoteBody {
    id: String,
    field: String,
    value: Value,
    #[serde(default = "user")]
    origin: String,
    author: Option<String>,
}
fn user() -> String {
    "user".into()
}

async fn add_note(State(app): St, Json(b): Json<NoteBody>) -> R<Json<Value>> {
    let value = match &b.value {
        Value::String(s) => s.clone(),
        other => other.to_string(),
    };
    let n = blocking(move || {
        app.with_catalog(|c| {
            notes::annotate(c, &b.id, &b.field, &value, &b.origin, b.author.as_deref())
        })
    })
    .await?;
    Ok(Json(json!({ "note": n })))
}

async fn revert_note(State(app): St, Path(note): Path<i64>) -> R<Json<Value>> {
    let t = blocking(move || app.with_catalog(|c| notes::revert(c, note))).await?;
    Ok(Json(json!({ "reverted": note, "target": t })))
}

async fn list_notes(State(app): St, Path(id): Path<String>) -> R<Json<Value>> {
    Ok(Json(
        blocking(move || app.with_catalog(|c| query::all_notes(c, &notes::target_for(c, &id)?)))
            .await?,
    ))
}

async fn scan_now(State(app): St) -> Json<Value> {
    app.rescan.notify_one();
    Json(json!({ "started": !app.busy.load(Relaxed) }))
}
