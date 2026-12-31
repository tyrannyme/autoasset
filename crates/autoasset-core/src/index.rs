//! The indexer: list a source, diff it against the catalog, read what is new, group it into
//! assets and packs. Every pack is committed as soon as its files are read, so the catalog fills
//! in while a first scan runs and a stopped scan picks up where it left off.

use crate::classify::{self, Kind, Role};
use crate::db;
use crate::group;
use crate::ids::{self, Hash};
use crate::license;
use crate::meta::{self, Meta};
use crate::packs::{self, PackDraft, Tree};
use crate::read::{self, PackFiles, PackResolver};
use crate::walk::{self, Entry, WalkStats};
use anyhow::{Context, Result};
use crossbeam_channel as chan;
use parking_lot::Mutex;
use rayon::prelude::*;
use rusqlite::{Connection, OptionalExtension, params};
use serde::Serialize;
use std::collections::{BTreeMap, HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering::Relaxed};
use std::time::{Duration, Instant};

/// Live progress, readable from other threads (the HTTP API shows it).
#[derive(Default, Debug)]
pub struct Progress {
    pub phase: Mutex<String>,
    pub files_total: AtomicU64,
    pub files_done: AtomicU64,
    pub bytes_total: AtomicU64,
    pub bytes_done: AtomicU64,
    pub packs_total: AtomicU64,
    pub packs_done: AtomicU64,
    pub errors: AtomicU64,
}

impl Progress {
    pub fn set_phase(&self, p: &str) {
        *self.phase.lock() = p.to_string();
    }
    pub fn snapshot(&self) -> serde_json::Value {
        serde_json::json!({
            "phase": *self.phase.lock(),
            "files_total": self.files_total.load(Relaxed),
            "files_done": self.files_done.load(Relaxed),
            "bytes_total": self.bytes_total.load(Relaxed),
            "bytes_done": self.bytes_done.load(Relaxed),
            "packs_total": self.packs_total.load(Relaxed),
            "packs_done": self.packs_done.load(Relaxed),
            "errors": self.errors.load(Relaxed),
        })
    }
}

/// Bump when pack discovery, pack naming or asset grouping changes. A source last scanned with
/// an older version re-indexes every pack on its next scan (from the stored file list; nothing is
/// read again), so existing catalogs pick up the change.
/// 2: format-named folders (`FBX format`) group as variants; readable pack names.
pub const GROUPING_VERSION: i64 = 2;

fn grouping_key(src: i64) -> String {
    format!("grouping_version/{src}")
}

#[derive(Clone)]
pub struct ScanOptions {
    pub threads: usize,
    pub progress: Arc<Progress>,
    pub stop: Arc<AtomicBool>,
}

impl Default for ScanOptions {
    fn default() -> Self {
        let n = std::thread::available_parallelism()
            .map(|n| n.get())
            .unwrap_or(4);
        ScanOptions {
            threads: n.clamp(1, 8),
            progress: Default::default(),
            stop: Default::default(),
        }
    }
}

#[derive(Debug, Default, Serialize)]
pub struct ScanReport {
    pub source: String,
    pub walk: WalkStats,
    pub zips_listed: u64,
    pub zips_reused: u64,
    pub zip_errors: u64,
    pub entries: u64,
    pub new_files: u64,
    pub changed_files: u64,
    pub deleted_files: u64,
    pub packs: u64,
    pub packs_indexed: u64,
    pub files_read: u64,
    pub bytes_read: u64,
    pub read_errors: u64,
    pub assets_total: u64,
    pub stopped: bool,
    pub seconds: BTreeMap<String, f64>,
}

pub struct Source {
    pub id: i64,
    pub path: PathBuf,
    pub exclude: Vec<String>,
}

pub fn add_source(c: &Connection, path: &Path, exclude: &[String]) -> Result<i64> {
    let path = path
        .canonicalize()
        .with_context(|| format!("no such folder: {}", path.display()))?;
    let p = path.to_str().context("source path must be UTF-8")?;
    c.execute(
        "INSERT INTO sources(path, exclude, added_at) VALUES(?1, ?2, ?3)
         ON CONFLICT(path) DO UPDATE SET exclude = excluded.exclude",
        params![p, serde_json::to_string(exclude)?, db::now()],
    )?;
    Ok(c.query_row("SELECT id FROM sources WHERE path = ?1", [p], |r| r.get(0))?)
}

pub fn sources(c: &Connection) -> Result<Vec<Source>> {
    let mut st = c.prepare("SELECT id, path, exclude FROM sources ORDER BY id")?;
    let rows = st.query_map([], |r| {
        let ex: String = r.get(2)?;
        Ok(Source {
            id: r.get(0)?,
            path: PathBuf::from(r.get::<_, String>(1)?),
            exclude: serde_json::from_str(&ex).unwrap_or_default(),
        })
    })?;
    Ok(rows.collect::<Result<_, _>>()?)
}

struct DbRow {
    id: i64,
    size: u64,
    mtime: i64,
    hashed: bool,
    role: String,
    pack_id: Option<String>,
}

#[derive(Clone, Copy, PartialEq)]
enum Change {
    Same,
    New,
    Changed,
}

/// Decide each file's role inside its pack.
fn role_of(e: &Entry, rel: &str, pack_has_models: bool) -> Role {
    let name = e.name();
    let ext = classify::ext_of(name);
    let kind = classify::kind_of_ext(&ext);
    match kind {
        Kind::Doc => {
            if classify::is_origin_name(name) {
                Role::Origin
            } else if classify::is_license_name(name) {
                Role::License
            } else {
                Role::Doc
            }
        }
        Kind::Archive => {
            if walk::is_zip(&e.path) {
                Role::Archive
            } else {
                Role::Other
            }
        }
        Kind::Image => {
            let depth = rel.matches('/').count();
            let dirs: Vec<&str> = packs::parent_of(rel).split('/').collect();
            let in_preview_dir = dirs.iter().any(|d| {
                matches!(
                    d.to_ascii_lowercase().as_str(),
                    "preview" | "previews" | "screenshots" | "screenshot" | "renders" | "promo"
                )
            });
            if (classify::preview_score(name) > 0 && depth <= 1) || in_preview_dir {
                Role::Preview
            } else if pack_has_models && dirs.iter().any(|d| classify::is_texture_dir(d)) {
                Role::Dependency
            } else {
                Role::Asset
            }
        }
        k if k.is_asset() => Role::Asset,
        _ => Role::Other,
    }
}

fn needs_read(role: &str) -> bool {
    matches!(role, "asset" | "preview" | "dependency")
}

enum Msg {
    File {
        file_id: i64,
        hash: Option<Hash>,
        blob: Option<Box<(Hash, u64, Kind, String, Meta)>>,
        error: Option<String>,
    },
    PackDone(usize),
}

pub fn scan(home: &Path, src: &Source, opts: &ScanOptions) -> Result<ScanReport> {
    let mut rep = ScanReport {
        source: src.path.display().to_string(),
        ..Default::default()
    };
    let prog = &opts.progress;
    let mut c = db::open_catalog(home, 64 * 1024)?;
    let root = src.path.clone();

    // 1. List the folder.
    let t = Instant::now();
    prog.set_phase("listing");
    let (disk, ws) = walk::walk(&root, &src.exclude, opts.threads)?;
    rep.walk = ws;
    rep.seconds.insert("walk".into(), t.elapsed().as_secs_f64());

    // 2. What the catalog already knows about this source.
    let t = Instant::now();
    let mut repair_paths = false;
    let mut known: BTreeMap<String, DbRow> = BTreeMap::new();
    {
        let mut st = c.prepare("SELECT id, path, size, mtime, hash IS NOT NULL, role, pack_id FROM files WHERE source_id = ?1")?;
        let rows = st.query_map([src.id], |r| {
            Ok((
                r.get::<_, String>(1)?,
                DbRow {
                    id: r.get(0)?,
                    size: r.get::<_, i64>(2)? as u64,
                    mtime: r.get(3)?,
                    hashed: r.get(4)?,
                    role: r.get(5)?,
                    pack_id: r.get(6)?,
                },
            ))
        })?;
        for row in rows {
            let (p, r) = row?;
            // 0.1.0 used native separators. Match the same files before diffing so
            // their IDs, hashes and asset links survive the repair.
            let p = if cfg!(windows) && p.contains('\\') {
                repair_paths = true;
                walk::catalog_path(&p)
            } else {
                p
            };
            known.insert(p, r);
        }
    }
    rep.seconds
        .insert("load_catalog".into(), t.elapsed().as_secs_f64());

    // 3. ZIP members: reuse the catalog's list when the ZIP is unchanged.
    let t = Instant::now();
    prog.set_phase("listing archives");
    let mut entries = disk;
    let mut to_list = Vec::new();
    let mut members = Vec::new();
    for e in entries.iter().filter(|e| walk::is_zip(&e.path)) {
        match known.get(&e.path) {
            Some(k) if k.size == e.size && k.mtime == e.mtime => {
                rep.zips_reused += 1;
                let prefix = format!("{}{}", e.path, walk::ARCHIVE_SEP);
                for (p, k) in known.range(prefix.clone()..) {
                    if !p.starts_with(&prefix) {
                        break;
                    }
                    members.push(Entry {
                        path: p.clone(),
                        size: k.size,
                        mtime: k.mtime,
                    });
                }
            }
            _ => to_list.push(e.clone()),
        }
    }
    let pool = rayon::ThreadPoolBuilder::new()
        .num_threads(opts.threads)
        .build()?;
    let listed: Vec<Result<(Vec<Entry>, u64)>> = pool.install(|| {
        to_list
            .par_iter()
            .map(|z| walk::list_zip(&root, z))
            .collect()
    });
    for r in listed {
        match r {
            Ok((m, h)) => {
                rep.zips_listed += 1;
                rep.walk.hidden_files += h;
                members.extend(m);
            }
            Err(_) => rep.zip_errors += 1,
        }
    }
    entries.extend(members);
    entries.sort_unstable_by(|a, b| a.path.cmp(&b.path));
    entries.dedup_by(|a, b| a.path == b.path);
    rep.entries = entries.len() as u64;
    rep.seconds
        .insert("list_archives".into(), t.elapsed().as_secs_f64());

    // 4. Diff.
    let t = Instant::now();
    let mut change = Vec::with_capacity(entries.len());
    let mut seen: HashSet<&str> = HashSet::with_capacity(entries.len());
    for e in &entries {
        seen.insert(e.path.as_str());
        change.push(match known.get(&e.path) {
            None => Change::New,
            Some(k) if k.size != e.size || k.mtime != e.mtime => Change::Changed,
            _ => Change::Same,
        });
    }
    rep.new_files = change.iter().filter(|c| **c == Change::New).count() as u64;
    rep.changed_files = change.iter().filter(|c| **c == Change::Changed).count() as u64;
    let deleted: Vec<i64> = known
        .iter()
        .filter(|(p, _)| !seen.contains(p.as_str()))
        .map(|(_, k)| k.id)
        .collect();
    drop(seen);
    rep.deleted_files = deleted.len() as u64;
    let pending_packs: i64 = c.query_row(
        "SELECT count(*) FROM packs WHERE state != 'ready' AND id IN (SELECT pack_id FROM pack_roots WHERE source_id = ?1)",
        [src.id],
        |r| r.get(0),
    )?;
    let grouped_with: i64 = c
        .query_row(
            "SELECT value FROM meta WHERE key = ?1",
            [grouping_key(src.id)],
            |r| r.get::<_, String>(0),
        )
        .optional()?
        .and_then(|v| v.parse().ok())
        .unwrap_or(0);
    let regroup = repair_paths || (grouped_with < GROUPING_VERSION && !known.is_empty());
    rep.seconds.insert("diff".into(), t.elapsed().as_secs_f64());
    if !regroup
        && rep.new_files == 0
        && rep.changed_files == 0
        && rep.deleted_files == 0
        && pending_packs == 0
        && !known.is_empty()
    {
        c.execute(
            "UPDATE sources SET scanned_at = ?1 WHERE id = ?2",
            params![db::now(), src.id],
        )?;
        rep.packs = c.query_row(
            "SELECT count(*) FROM pack_roots WHERE source_id = ?1",
            [src.id],
            |r| r.get::<_, i64>(0),
        )? as u64;
        rep.assets_total =
            c.query_row("SELECT count(*) FROM assets", [], |r| r.get::<_, i64>(0))? as u64;
        prog.set_phase("idle");
        return Ok(rep);
    }

    // 5. Packs and roles.
    let t = Instant::now();
    prog.set_phase("finding packs");
    let mut tree = Tree::build(&entries);
    tree.root_name = root
        .file_name()
        .map(|n| n.to_string_lossy().into_owned())
        .unwrap_or_default();
    let drafts = packs::discover(&tree, &entries);
    drop(tree);
    rep.packs = drafts.len() as u64;
    let mut file_pack: Vec<Option<usize>> = vec![None; entries.len()];
    let mut roles: Vec<Role> = entries
        .iter()
        .map(|e| {
            if walk::is_zip(&e.path) {
                Role::Archive
            } else {
                Role::Other
            }
        })
        .collect();
    for (pi, p) in drafts.iter().enumerate() {
        let has_models = p
            .files
            .iter()
            .any(|&f| classify::kind_of_ext(&classify::ext_of(entries[f].name())) == Kind::Model);
        for &f in &p.files {
            file_pack[f] = Some(pi);
            roles[f] = role_of(
                &entries[f],
                packs::rel_in_pack(&p.base, &entries[f].path),
                has_models,
            );
        }
    }
    rep.seconds
        .insert("find_packs".into(), t.elapsed().as_secs_f64());

    // 6. Write the file list and pack rows.
    let t = Instant::now();
    prog.set_phase("writing file list");
    let now = db::now();
    let mut file_ids = vec![0i64; entries.len()];
    let mut dirty_files: Vec<bool> = vec![false; entries.len()];
    let ready: HashMap<String, String> = {
        let mut st = c.prepare("SELECT id, name FROM packs WHERE state = 'ready'")?;
        st.query_map([], |r| Ok((r.get::<_, String>(0)?, r.get::<_, String>(1)?)))?
            .collect::<Result<_, _>>()?
    };
    let old_roots: HashMap<String, String> = {
        let mut st = c.prepare("SELECT root, pack_id FROM pack_roots WHERE source_id = ?1")?;
        st.query_map([src.id], |r| Ok((r.get(0)?, r.get(1)?)))?
            .collect::<Result<_, _>>()?
    };
    {
        let tx = c.transaction()?;
        {
            if repair_paths {
                tx.execute(
                    "UPDATE files SET path=replace(path, char(92), '/') WHERE source_id=?1 AND instr(path,char(92))>0",
                    [src.id],
                )?;
                // Model metadata and thumbnails depend on sidecars. Even an
                // unchanged OBJ may have been inspected without its material.
                tx.execute(
                    "DELETE FROM blobs WHERE hash IN
                     (SELECT hash FROM files WHERE source_id=?1 AND kind='model')",
                    [src.id],
                )?;
                tx.execute(
                    "UPDATE files SET hash=NULL WHERE source_id=?1 AND kind='model'",
                    [src.id],
                )?;
                repair_pack_notes(&tx, &drafts, &entries, &known)?;
            }
            let mut del_af = tx.prepare_cached("DELETE FROM asset_files WHERE file_id = ?1")?;
            let mut del_f = tx.prepare_cached("DELETE FROM files WHERE id = ?1")?;
            for id in &deleted {
                del_af.execute([id])?;
                del_f.execute([id])?;
            }
            let mut ins = tx.prepare_cached(
                "INSERT INTO files(source_id, path, size, mtime, kind, ext, role, pack_id) VALUES(?1,?2,?3,?4,?5,?6,?7,?8)",
            )?;
            let mut upd = tx.prepare_cached(
                "UPDATE files SET size=?2, mtime=?3, hash=NULL, error=NULL, role=?4, pack_id=?5 WHERE id=?1",
            )?;
            let mut upd_role =
                tx.prepare_cached("UPDATE files SET role=?2, pack_id=?3 WHERE id=?1")?;
            for (i, e) in entries.iter().enumerate() {
                let role = roles[i].as_str();
                let pack_id = file_pack[i].map(|p| drafts[p].id.as_str());
                match change[i] {
                    Change::New => {
                        let ext = classify::ext_of(e.name());
                        let kind = classify::kind_of_ext(&ext);
                        ins.execute(params![
                            src.id,
                            e.path,
                            e.size as i64,
                            e.mtime,
                            kind.as_str(),
                            ext,
                            role,
                            pack_id
                        ])?;
                        file_ids[i] = tx.last_insert_rowid();
                        dirty_files[i] = true;
                    }
                    Change::Changed => {
                        let k = &known[&e.path];
                        upd.execute(params![k.id, e.size as i64, e.mtime, role, pack_id])?;
                        // Its pack's regrouping replaces its asset links and sees which
                        // asset it belonged to; only unlink it here if it left every pack.
                        if pack_id.is_none() {
                            del_af.execute([k.id])?;
                        }
                        file_ids[i] = k.id;
                        dirty_files[i] = true;
                    }
                    Change::Same => {
                        let k = &known[&e.path];
                        file_ids[i] = k.id;
                        if k.role != role || k.pack_id.as_deref() != pack_id {
                            upd_role.execute(params![k.id, role, pack_id])?;
                            if pack_id.is_none() {
                                del_af.execute([k.id])?;
                            }
                            dirty_files[i] = true;
                        }
                        if !k.hashed && needs_read(role) {
                            dirty_files[i] = true;
                        }
                    }
                }
            }
            tx.execute("DELETE FROM pack_roots WHERE source_id = ?1", [src.id])?;
            let mut ins_root = tx.prepare_cached("INSERT OR REPLACE INTO pack_roots(pack_id, source_id, root, loose) VALUES(?1,?2,?3,?4)")?;
            let mut ins_pack = tx.prepare_cached(
                "INSERT INTO packs(id, name, state, added_at, updated_at) VALUES(?1, ?2, 'pending', ?3, ?4)
                 ON CONFLICT(id) DO NOTHING",
            )?;
            let mut move_notes = tx.prepare_cached(
                "UPDATE notes SET target = ?2 WHERE target = ?1 AND NOT EXISTS (SELECT 1 FROM notes WHERE target = ?2)",
            )?;
            // A source's first scan finds packs that were added long ago: date them by when their
            // files landed on disk (a ZIP's members carry the ZIP's time). Later scans date new
            // packs by the scan, so a download shows as new even if it kept old file times.
            let first_scan = old_roots.is_empty();
            for p in &drafts {
                ins_root.execute(params![p.id, src.id, p.root, p.loose])?;
                let added = if first_scan {
                    p.files
                        .iter()
                        .map(|&f| entries[f].mtime / 1_000_000_000)
                        .max()
                        .filter(|&t| t > 0)
                        .map_or(now, |t| t.min(now))
                } else {
                    now
                };
                ins_pack.execute(params![p.id, p.name, added, now])?;
                // Same folder, new contents: carry the pack's descriptions and tags over.
                if !repair_paths
                    && let Some(old) = old_roots.get(&p.root)
                    && *old != p.id
                {
                    move_notes.execute(params![format!("p:{old}"), format!("p:{}", p.id)])?;
                }
            }
        }
        tx.commit()?;
    }
    rep.seconds
        .insert("write_files".into(), t.elapsed().as_secs_f64());

    // Packs to (re)index: new, unfinished, renamed (a better display name), or holding a changed file.
    // A pack found in several places (a ZIP and its extracted folder) is indexed once, over the
    // files of all its roots, under its first draft.
    let mut pack_files: HashMap<&str, (usize, Vec<usize>, bool)> = HashMap::new();
    for (pi, d) in drafts.iter().enumerate() {
        let e = pack_files
            .entry(d.id.as_str())
            .or_insert_with(|| (pi, Vec::new(), regroup || ready.get(&d.id) != Some(&d.name)));
        e.1.extend_from_slice(&d.files);
        e.2 |= d.files.iter().any(|&f| dirty_files[f]);
    }
    let mut todo: Vec<(usize, Vec<usize>)> = pack_files
        .into_values()
        .filter(|(_, _, needed)| *needed)
        .map(|(pi, files, _)| (pi, files))
        .collect();
    // Small packs first: the most packs become browsable soonest.
    todo.sort_by_key(|(pi, files)| (files.len(), *pi));
    {
        let mut st = c.prepare("UPDATE packs SET state = 'pending' WHERE id = ?1")?;
        for (pi, _) in &todo {
            st.execute([&drafts[*pi].id])?;
        }
    }
    rep.packs_indexed = todo.len() as u64;

    // Files to read: in packs being indexed, not yet hashed.
    let hashed: HashSet<i64> = {
        let mut st = c.prepare("SELECT id FROM files WHERE source_id = ?1 AND hash IS NOT NULL")?;
        st.query_map([src.id], |r| r.get(0))?
            .collect::<Result<_, _>>()?
    };
    let mut work: Vec<(usize, Vec<usize>)> = Vec::with_capacity(todo.len());
    let (mut total_files, mut total_bytes) = (0u64, 0u64);
    for (pi, files) in &todo {
        let pi = *pi;
        let fs: Vec<usize> = files
            .iter()
            .copied()
            .filter(|&f| needs_read(roles[f].as_str()) && !hashed.contains(&file_ids[f]))
            .collect();
        total_files += fs.len() as u64;
        total_bytes += fs.iter().map(|&f| entries[f].size).sum::<u64>();
        work.push((pi, fs));
    }
    drop(hashed);
    prog.files_total.store(total_files, Relaxed);
    prog.bytes_total.store(total_bytes, Relaxed);
    prog.files_done.store(0, Relaxed);
    prog.bytes_done.store(0, Relaxed);
    prog.packs_total.store(todo.len() as u64, Relaxed);
    prog.packs_done.store(0, Relaxed);

    // 7. Read, hash and inspect in parallel; one writer thread owns the database.
    let t = Instant::now();
    prog.set_phase("reading files");
    let known_blobs: Arc<Mutex<HashSet<Hash>>> = Arc::new(Mutex::new({
        let mut st = c.prepare("SELECT hash FROM blobs")?;
        st.query_map([], |r| r.get::<_, [u8; 32]>(0))?
            .collect::<Result<_, _>>()?
    }));
    let (tx, rx) = chan::bounded::<Msg>(4096);
    let entries = Arc::new(entries);
    let drafts = Arc::new(drafts);
    let file_ids = Arc::new(file_ids);

    let writer = {
        let entries = entries.clone();
        let drafts = drafts.clone();
        let root = root.clone();
        let prog = prog.clone();
        let src_id = src.id;
        std::thread::Builder::new().name("autoasset-writer".into()).spawn(move || -> Result<(u64, u64)> {
            let mut pending: Vec<Msg> = Vec::new();
            let mut last = Instant::now();
            let (mut read_ok, mut read_err) = (0u64, 0u64);
            let flush = |c: &mut Connection, pending: &mut Vec<Msg>, ok: &mut u64, err: &mut u64| -> Result<()> {
                if pending.is_empty() {
                    return Ok(());
                }
                let tx = c.transaction()?;
                {
                    let mut set_hash = tx.prepare_cached("UPDATE files SET hash = ?2, error = NULL WHERE id = ?1")?;
                    let mut set_err = tx.prepare_cached("UPDATE files SET error = ?2 WHERE id = ?1")?;
                    let mut ins_blob = tx.prepare_cached(
                        "INSERT OR IGNORE INTO blobs(hash, size, kind, ext, width, height, duration, sample_rate, channels,
                           triangles, vertices, materials, meshes, animations, bones, info, thumb)
                         VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17)",
                    )?;
                    for m in pending.drain(..) {
                        if let Msg::File { file_id, hash, blob, error } = m {
                            if let Some(h) = hash {
                                set_hash.execute(params![file_id, &h[..]])?;
                                *ok += 1;
                            } else {
                                set_err.execute(params![file_id, error])?;
                                *err += 1;
                            }
                            if let Some((h, size, kind, ext, meta)) = blob.map(|b| *b) {
                                let md = meta.model.as_ref();
                                let mut info = serde_json::Map::new();
                                if let Some(md) = md {
                                    if !md.textures.is_empty() {
                                        info.insert("textures".into(), serde_json::json!(md.textures));
                                    }
                                    if !md.external_files.is_empty() {
                                        info.insert("external_files".into(), serde_json::json!(md.external_files));
                                    }
                                }
                                if let Some(serde_json::Value::Object(x)) = &meta.extra {
                                    info.extend(x.clone());
                                }
                                let thumb = if crate::thumbs::can_thumbnail(kind, &ext) { 0 } else { 3 };
                                ins_blob.execute(params![
                                    &h[..], size as i64, kind.as_str(), ext, meta.width, meta.height, meta.duration,
                                    meta.sample_rate, meta.channels,
                                    md.map(|m| m.triangles as i64), md.map(|m| m.vertices as i64), md.map(|m| m.materials),
                                    md.map(|m| m.meshes), md.map(|m| m.animations), md.map(|m| m.bones),
                                    if info.is_empty() { None } else { Some(serde_json::Value::Object(info).to_string()) },
                                    thumb
                                ])?;
                            }
                        }
                    }
                }
                tx.commit()?;
                Ok(())
            };
            for m in rx {
                match m {
                    Msg::PackDone(pi) => {
                        flush(&mut c, &mut pending, &mut read_ok, &mut read_err)?;
                        let d = &drafts[pi];
                        let roots: Vec<(&str, &str)> = drafts
                            .iter()
                            .filter(|x| x.id == d.id)
                            .map(|x| (x.root.as_str(), x.base.as_str()))
                            .collect();
                        let was_ready = ready.contains_key(&d.id);
                        if let Err(e) = finalize_pack(&mut c, &root, src_id, d, &roots, &entries, was_ready) {
                            eprintln!("autoasset: pack {} failed: {e:#}", d.root);
                            prog.errors.fetch_add(1, Relaxed);
                        }
                        prog.packs_done.fetch_add(1, Relaxed);
                        last = Instant::now();
                    }
                    m => {
                        pending.push(m);
                        if pending.len() >= 2000 || last.elapsed() > Duration::from_millis(500) {
                            flush(&mut c, &mut pending, &mut read_ok, &mut read_err)?;
                            last = Instant::now();
                        }
                    }
                }
            }
            flush(&mut c, &mut pending, &mut read_ok, &mut read_err)?;
            Ok((read_ok, read_err))
        })?
    };

    let stop = opts.stop.clone();
    pool.install(|| {
        work.par_iter().for_each(|(pi, fs)| {
            if stop.load(Relaxed) {
                return;
            }
            let d = &drafts[*pi];
            let pf = PackFiles::new(d.files.iter().map(|&f| entries[f].path.as_str()));
            // Units: one per file on disk, one per run of up to 128 members of the same ZIP.
            let mut units: Vec<Vec<usize>> = Vec::new();
            let mut cur_zip: Option<&str> = None;
            for &f in fs {
                let z = entries[f].archive_path();
                match (z, units.last_mut()) {
                    (Some(z), Some(u)) if cur_zip == Some(z) && u.len() < 128 => u.push(f),
                    _ => units.push(vec![f]),
                }
                cur_zip = z;
            }
            units.par_iter().for_each(|u| {
                for &f in u {
                    if stop.load(Relaxed) {
                        return;
                    }
                    let msg = read_one(&root, &entries[f], file_ids[f], &pf, &known_blobs, prog);
                    let _ = tx.send(msg);
                }
            });
            if !stop.load(Relaxed) {
                let _ = tx.send(Msg::PackDone(*pi));
            }
        });
    });
    drop(tx);
    let (ok, err) = writer
        .join()
        .map_err(|_| anyhow::anyhow!("writer thread panicked"))??;
    rep.files_read = ok;
    rep.read_errors = err;
    rep.bytes_read = prog.bytes_done.load(Relaxed);
    rep.stopped = opts.stop.load(Relaxed);
    rep.seconds
        .insert("read_and_index".into(), t.elapsed().as_secs_f64());

    // 8. Tidy up.
    let t = Instant::now();
    prog.set_phase("tidying");
    let mut c = db::open_catalog(home, 16 * 1024)?;
    if !rep.stopped {
        cleanup(&mut c, src.id)?;
        c.execute(
            "UPDATE sources SET scanned_at = ?1 WHERE id = ?2",
            params![db::now(), src.id],
        )?;
        c.execute(
            "INSERT OR REPLACE INTO meta(key, value) VALUES(?1, ?2)",
            params![grouping_key(src.id), GROUPING_VERSION.to_string()],
        )?;
    }
    rep.assets_total =
        c.query_row("SELECT count(*) FROM assets", [], |r| r.get::<_, i64>(0))? as u64;
    rep.seconds.insert("tidy".into(), t.elapsed().as_secs_f64());
    prog.set_phase("idle");
    Ok(rep)
}

fn read_one(
    root: &Path,
    e: &Entry,
    file_id: i64,
    pf: &PackFiles,
    known: &Mutex<HashSet<Hash>>,
    prog: &Progress,
) -> Msg {
    let ext = classify::ext_of(e.name());
    let kind = classify::kind_of_ext(&ext);
    let res = (|| -> Result<(Hash, Option<(Hash, u64, Kind, String, Meta)>)> {
        if e.size > read::MAX_IN_MEMORY {
            let mut h = blake3::Hasher::new();
            read::stream(root, &e.path, |b| {
                h.update(b);
            })?;
            let hash = *h.finalize().as_bytes();
            let fresh = known.lock().insert(hash);
            return Ok((
                hash,
                fresh.then(|| (hash, e.size, kind, ext.clone(), Meta::default())),
            ));
        }
        let bytes = read::read(root, &e.path)?;
        let hash = *blake3::hash(&bytes).as_bytes();
        let fresh = known.lock().insert(hash);
        if !fresh {
            return Ok((hash, None));
        }
        let resolver = PackResolver {
            root,
            from: &e.path,
            files: pf,
        };
        let meta = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
            meta::extract(kind, &ext, &bytes, &resolver)
        }))
        .ok()
        .and_then(|r| r.ok())
        .unwrap_or_default();
        Ok((
            hash,
            Some((hash, bytes.len() as u64, kind, ext.clone(), meta)),
        ))
    })();
    prog.files_done.fetch_add(1, Relaxed);
    prog.bytes_done.fetch_add(e.size, Relaxed);
    match res {
        Ok((h, blob)) => Msg::File {
            file_id,
            hash: Some(h),
            blob: blob.map(Box::new),
            error: None,
        },
        Err(err) => {
            prog.errors.fetch_add(1, Relaxed);
            Msg::File {
                file_id,
                hash: None,
                blob: None,
                error: Some(format!("{err:#}")),
            }
        }
    }
}

struct FileRow {
    id: i64,
    path: String,
    kind: Kind,
    ext: String,
    role: String,
    hash: Option<Hash>,
    size: u64,
}

/// Group a pack's files into assets and write the pack's facts. Runs on the writer thread.
fn finalize_pack(
    c: &mut Connection,
    root: &Path,
    src_id: i64,
    d: &PackDraft,
    roots: &[(&str, &str)],
    entries: &[Entry],
    was_ready: bool,
) -> Result<()> {
    let tx = c.transaction()?;
    let rows: Vec<FileRow> = {
        let mut st = tx.prepare_cached("SELECT id, path, kind, ext, role, hash, size FROM files WHERE source_id = ?1 AND pack_id = ?2")?;
        st.query_map(params![src_id, d.id], |r| {
            Ok(FileRow {
                id: r.get(0)?,
                path: r.get(1)?,
                kind: Kind::parse(&r.get::<_, String>(2)?).unwrap_or(Kind::Other),
                ext: r.get(3)?,
                role: r.get(4)?,
                hash: r.get(5)?,
                size: r.get::<_, i64>(6)? as u64,
            })
        })?
        .collect::<Result<_, _>>()?
    };

    // License and origin.
    let mut lic: Option<(&'static str, String, String, bool)> = None;
    let mut readme: Option<String> = None;
    let mut origin: Option<String> = None;
    let mut docs: Vec<&FileRow> = rows
        .iter()
        .filter(|r| matches!(r.role.as_str(), "license" | "doc" | "origin"))
        .collect();
    docs.sort_by_key(|r| {
        (
            r.role != "license",
            r.path.matches('/').count(),
            r.path.len(),
        )
    });
    for r in &docs {
        if r.size > 256 * 1024 {
            continue;
        }
        if r.role == "origin" {
            if origin.is_none()
                && let Ok(b) = read::read(root, &r.path)
            {
                let s = String::from_utf8_lossy(&b);
                origin = s
                    .lines()
                    .find_map(|l| l.trim().strip_prefix("URL=").map(|u| u.trim().to_string()));
                if origin.is_none() {
                    // .webloc plist
                    origin = s
                        .split("<string>")
                        .nth(1)
                        .and_then(|x| x.split("</string>").next())
                        .map(|u| u.trim().to_string());
                }
            }
            continue;
        }
        if r.role == "doc"
            && readme.is_none()
            && classify::is_readme_name(r.path.rsplit('/').next().unwrap_or(""))
        {
            readme = Some(r.path.clone());
        }
        if lic.is_some() || r.ext == "pdf" {
            continue;
        }
        if let Ok(b) = read::read(root, &r.path) {
            let text = license::plain_text(&b, &r.ext);
            let name_says = r.role == "license";
            if let Some(id) = license::identify(&text)
                && (name_says || id != "Custom")
            {
                lic = Some((id, r.path.clone(), license::excerpt(&text, 400), false));
            }
        }
    }
    if lic.is_none() {
        for &f in &d.inherited_docs {
            let e = &entries[f];
            let ext = classify::ext_of(e.name());
            if e.size > 256 * 1024 || ext == "pdf" {
                continue;
            }
            if let Ok(b) = read::read(root, &e.path) {
                let text = license::plain_text(&b, &ext);
                if let Some(id) = license::identify(&text)
                    && (classify::is_license_name(e.name()) || id != "Custom")
                {
                    lic = Some((id, e.path.clone(), license::excerpt(&text, 400), true));
                    break;
                }
            }
        }
    }

    // Preview image: the best-named shallow image.
    let preview = rows
        .iter()
        .filter(|r| {
            r.role == "preview" && r.hash.is_some() && crate::thumbs::can_thumbnail(r.kind, &r.ext)
        })
        .max_by_key(|r| {
            let name = r.path.rsplit('/').next().unwrap_or("");
            (
                classify::preview_score(name),
                -(r.path.matches('/').count() as i32),
                std::cmp::Reverse(r.path.clone()),
            )
        })
        .and_then(|r| r.hash);

    // Assets.
    let assets_in: Vec<&FileRow> = rows
        .iter()
        .filter(|r| r.role == "asset" && r.hash.is_some())
        .collect();
    let rels: Vec<&str> = assets_in
        .iter()
        .map(|r| packs::rel_in_roots(roots, &r.path))
        .collect();
    let members: Vec<group::Member<'_>> = assets_in
        .iter()
        .zip(&rels)
        .map(|(r, rel)| group::Member {
            rel,
            kind: r.kind,
            ext: &r.ext,
            hash: r.hash.unwrap(),
        })
        .collect();
    let groups = group::group(&members);

    // Old assets touching this pack's files.
    let old_ids: HashSet<String> = {
        let mut st = tx.prepare_cached(
            "SELECT DISTINCT af.asset_id FROM asset_files af JOIN files f ON f.id = af.file_id WHERE f.source_id = ?1 AND f.pack_id = ?2",
        )?;
        st.query_map(params![src_id, d.id], |r| r.get(0))?
            .collect::<Result<_, _>>()?
    };
    tx.execute(
        "DELETE FROM asset_files WHERE file_id IN (SELECT id FROM files WHERE source_id = ?1 AND pack_id = ?2)",
        params![src_id, d.id],
    )?;

    let now = db::now();
    // Assets of a pack seen for the first time share its date; later additions get the scan's.
    let added: i64 = if was_ready {
        now
    } else {
        tx.query_row("SELECT added_at FROM packs WHERE id = ?1", [&d.id], |r| {
            r.get(0)
        })?
    };
    let mut counts: HashMap<Kind, i64> = HashMap::new();
    let mut new_ids = Vec::with_capacity(groups.len());
    let mut sample: Vec<(Kind, String)> = Vec::new();
    let mut by_name: HashMap<(Kind, String), String> = HashMap::new();
    {
        let mut blob_q = tx.prepare_cached(
            "SELECT width, height, duration, triangles, materials FROM blobs WHERE hash = ?1",
        )?;
        let mut upsert = tx.prepare_cached(
            "INSERT INTO assets(id, name, kind, pack_id, primary_hash, thumb_hash, formats, variants, file_count, bytes,
                 width, height, duration, triangles, materials, rel_path, added_at, sort)
             VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18)
             ON CONFLICT(id) DO UPDATE SET
                 name=excluded.name, kind=excluded.kind, pack_id=excluded.pack_id, thumb_hash=excluded.thumb_hash,
                 formats=excluded.formats, variants=excluded.variants, file_count=excluded.file_count, bytes=excluded.bytes,
                 width=excluded.width, height=excluded.height, duration=excluded.duration, triangles=excluded.triangles,
                 materials=excluded.materials, rel_path=excluded.rel_path, sort=excluded.sort
             WHERE assets.pack_id = excluded.pack_id OR assets.pack_id NOT IN (SELECT pack_id FROM pack_roots)
                   OR (SELECT name LIKE '% %' FROM packs WHERE id = excluded.pack_id)
                      > (SELECT name LIKE '% %' FROM packs WHERE id = assets.pack_id)
                   OR ((SELECT name LIKE '% %' FROM packs WHERE id = excluded.pack_id)
                      = (SELECT name LIKE '% %' FROM packs WHERE id = assets.pack_id)
                      AND assets.pack_id > excluded.pack_id)",
        )?;
        let mut ins_af = tx.prepare_cached(
            "INSERT OR IGNORE INTO asset_files(asset_id, file_id) VALUES(?1, ?2)",
        )?;
        for g in &groups {
            let prim = &assets_in[g.members[0]];
            let ph = prim.hash.unwrap();
            let id = ids::asset_id(&ph);
            let mut formats: Vec<&str> = g
                .members
                .iter()
                .map(|&m| assets_in[m].ext.as_str())
                .collect();
            formats.sort_by_key(|e| classify::format_rank(e));
            formats.dedup();
            let thumb_src = g
                .members
                .iter()
                .map(|&m| assets_in[m])
                .find(|r| crate::thumbs::can_thumbnail(r.kind, &r.ext))
                .and_then(|r| r.hash);
            // Facts from the first member that has them (a .blend primary has no triangle count).
            let mut facts: (
                Option<u32>,
                Option<u32>,
                Option<f64>,
                Option<i64>,
                Option<i64>,
            ) = (None, None, None, None, None);
            for &m in &g.members {
                let h = assets_in[m].hash.unwrap();
                let f = blob_q
                    .query_row([&h[..]], |r| {
                        Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?, r.get(4)?))
                    })
                    .optional()?;
                if let Some(f) = f {
                    if facts.0.is_none() && facts.2.is_none() && facts.3.is_none() {
                        facts = f;
                    }
                    if facts.0.is_some() || facts.2.is_some() || facts.3.is_some() {
                        break;
                    }
                }
            }
            let bytes: u64 = g.members.iter().map(|&m| assets_in[m].size).sum();
            let variants = g
                .members
                .iter()
                .filter(|&&m| assets_in[m].ext == prim.ext)
                .count() as i64;
            let sort = format!("{}\u{1}{}", d.name.to_lowercase(), g.name.to_lowercase());
            let rel = packs::rel_in_roots(roots, &prim.path);
            upsert.execute(params![
                id,
                g.name,
                g.kind.as_str(),
                d.id,
                &ph[..],
                thumb_src.map(|h| h.to_vec()),
                formats.join(","),
                variants,
                g.members.len() as i64,
                bytes as i64,
                facts.0,
                facts.1,
                facts.2,
                facts.3,
                facts.4,
                rel,
                added,
                sort
            ])?;
            for &m in &g.members {
                ins_af.execute(params![id, assets_in[m].id])?;
            }
            *counts.entry(g.kind).or_default() += 1;
            sample.push((g.kind, id.clone()));
            by_name
                .entry((g.kind, g.name.clone()))
                .or_insert_with(|| id.clone());
            new_ids.push(id);
        }
    }

    // Search rows for this pack's assets, and tidy assets that lost their files.
    {
        let mut gone = tx.prepare_cached(
            "SELECT n, kind, name FROM assets WHERE id = ?1 AND NOT EXISTS (SELECT 1 FROM asset_files WHERE asset_id = ?1)",
        )?;
        // An edited main file gives a new asset id: its notes follow it when the name stays.
        let mut move_notes = tx.prepare_cached(
            "UPDATE notes SET target = ?2 WHERE target = ?1 AND NOT EXISTS (SELECT 1 FROM notes WHERE target = ?2)",
        )?;
        let mut del_fts_n = tx.prepare_cached("DELETE FROM assets_fts WHERE rowid = ?1")?;
        let mut del_asset = tx.prepare_cached("DELETE FROM assets WHERE n = ?1")?;
        let new_set: HashSet<&String> = new_ids.iter().collect();
        for id in old_ids.iter().filter(|i| !new_set.contains(i)) {
            let row = gone
                .query_row([id], |r| {
                    Ok((
                        r.get::<_, i64>(0)?,
                        r.get::<_, String>(1)?,
                        r.get::<_, String>(2)?,
                    ))
                })
                .optional()?;
            if let Some((n, kind, name)) = row {
                if let Some(to) = Kind::parse(&kind).and_then(|k| by_name.get(&(k, name)))
                    && !old_ids.contains(to)
                {
                    move_notes.execute(params![format!("a:{id}"), format!("a:{to}")])?;
                }
                del_fts_n.execute([n])?;
                del_asset.execute([n])?;
            } else {
                // Still lives in another pack: show it there.
                tx.execute(
                    "UPDATE assets SET pack_id = (SELECT f.pack_id FROM asset_files af JOIN files f ON f.id = af.file_id
                       JOIN packs p ON p.id = f.pack_id
                       WHERE af.asset_id = ?1 ORDER BY p.name LIKE '% %' DESC, f.pack_id LIMIT 1) WHERE id = ?1",
                    [id],
                )?;
            }
        }
        let mut copies = tx.prepare_cached(
            "UPDATE assets SET copies = max(1, (SELECT count(*) FROM asset_files af JOIN files f ON f.id = af.file_id
               WHERE af.asset_id = ?1 AND f.hash = assets.primary_hash)) WHERE id = ?1",
        )?;
        for id in old_ids.iter().chain(new_ids.iter()) {
            copies.execute([id])?;
        }
    }

    // A contact sheet: up to 8 assets, spread across kinds and the pack.
    let mut picks: Vec<String> = Vec::new();
    let kinds_present: Vec<Kind> = {
        let mut k: Vec<Kind> = sample.iter().map(|s| s.0).collect();
        k.sort();
        k.dedup();
        k
    };
    if !sample.is_empty() {
        let per = (8 / kinds_present.len().max(1)).max(1);
        for k in &kinds_present {
            let of: Vec<&String> = sample.iter().filter(|s| s.0 == *k).map(|s| &s.1).collect();
            let step = (of.len() as f64 / per as f64).max(1.0);
            let mut x = 0.0;
            while (x as usize) < of.len() && picks.len() < 8 {
                picks.push(of[x as usize].clone());
                x += step;
            }
        }
    }

    let bytes: u64 = rows.iter().map(|r| r.size).sum();
    tx.execute(
        "UPDATE packs SET name=?2, state='ready', file_count=?3, bytes=?4, asset_count=?5, models=?6, images=?7, audio=?8,
           fonts=?9, videos=?10, license=?11, license_file=?12, license_excerpt=?13, license_inherited=?14,
           readme_file=?15, origin_url=?16, preview_hash=?17, sample_assets=?18, updated_at=?19,
           license_note=(SELECT value FROM notes WHERE target='p:' || ?1 AND field='license'
                         AND reverted_at IS NULL ORDER BY id DESC LIMIT 1)
         WHERE id=?1",
        params![
            d.id,
            d.name,
            rows.len() as i64,
            bytes as i64,
            groups.len() as i64,
            counts.get(&Kind::Model).copied().unwrap_or(0),
            counts.get(&Kind::Image).copied().unwrap_or(0),
            counts.get(&Kind::Audio).copied().unwrap_or(0),
            counts.get(&Kind::Font).copied().unwrap_or(0),
            counts.get(&Kind::Video).copied().unwrap_or(0),
            lic.as_ref().map(|l| l.0),
            lic.as_ref().map(|l| l.1.clone()),
            lic.as_ref().map(|l| l.2.clone()),
            lic.as_ref().map(|l| l.3).unwrap_or(false),
            readme,
            origin,
            preview.map(|h| h.to_vec()),
            serde_json::to_string(&picks)?,
            now
        ],
    )?;
    for id in &new_ids {
        write_asset_fts(&tx, id, Some(&d.id))?;
    }
    write_pack_fts(&tx, &d.id)?;
    tx.commit()?;
    Ok(())
}

/// Rewrite an asset's search row. With `only_pack`, skip assets shown under another pack.
pub fn write_asset_fts(c: &Connection, id: &str, only_pack: Option<&str>) -> Result<()> {
    let row: Option<(i64, String, String, String, String, String, Option<String>)> = c
        .prepare_cached(
            "SELECT a.n, a.kind, a.formats, a.rel_path, a.pack_id, p.name, coalesce(p.license_note, p.license)
             FROM assets a JOIN packs p ON p.id = a.pack_id WHERE a.id = ?1",
        )?
        .query_row([id], |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?, r.get(4)?, r.get(5)?, r.get(6)?)))
        .optional()?;
    let Some((n, kind, formats, rel, pid, pname, lic)) = row else {
        return Ok(());
    };
    if only_pack.is_some_and(|p| p != pid) {
        return Ok(());
    }
    let (tags, desc) = current_notes(c, &format!("a:{id}"))?;
    let words = format!(
        "{} {} {} {} {}",
        group::words(&pname),
        group::words(&rel),
        formats.replace(',', " "),
        kind,
        license_words(lic.as_deref().unwrap_or(""))
    );
    c.prepare_cached("DELETE FROM assets_fts WHERE rowid = ?1")?
        .execute([n])?;
    c.prepare_cached("INSERT INTO assets_fts(rowid, name, words, tags, description) SELECT n, name, ?2, ?3, ?4 FROM assets WHERE n = ?1")?
        .execute(params![n, words, tags, desc])?;
    Ok(())
}

fn license_words(l: &str) -> String {
    match l {
        "" => String::new(),
        "CC0-1.0" => "cc0 public domain free license".into(),
        "Public domain" => "cc0 public domain free license".into(),
        other => format!("{} license", other.to_lowercase().replace('-', " ")),
    }
}

/// The current tags and description for a target, as search text.
pub fn current_notes(c: &Connection, target: &str) -> Result<(String, String)> {
    let mut st = c.prepare_cached(
        "SELECT field, value FROM notes WHERE target = ?1 AND reverted_at IS NULL AND id IN
           (SELECT max(id) FROM notes WHERE target = ?1 AND reverted_at IS NULL GROUP BY field)",
    )?;
    let mut tags = String::new();
    let mut desc = String::new();
    let rows = st.query_map([target], |r| {
        Ok((r.get::<_, String>(0)?, r.get::<_, String>(1)?))
    })?;
    for row in rows {
        let (f, v) = row?;
        match f.as_str() {
            "tags" => {
                let list: Vec<String> = serde_json::from_str(&v).unwrap_or_default();
                tags = list.join(" ");
            }
            "description" => desc = v,
            "license" => {
                desc.push(' ');
                desc.push_str(&v);
            }
            _ => {}
        }
    }
    Ok((tags, desc))
}

/// Rewrite a pack's search row: its name, folder words, asset names, tags and description.
pub fn write_pack_fts(c: &Connection, pack_id: &str) -> Result<()> {
    let (name, license): (String, Option<String>) = c.query_row(
        "SELECT name, license FROM packs WHERE id = ?1",
        [pack_id],
        |r| Ok((r.get(0)?, r.get(1)?)),
    )?;
    let mut words: Vec<String> = Vec::new();
    {
        let mut st = c.prepare_cached("SELECT root FROM pack_roots WHERE pack_id = ?1")?;
        for r in st.query_map([pack_id], |r| r.get::<_, String>(0))? {
            words.push(group::words(&r?));
        }
        let mut st = c.prepare_cached(
            "SELECT DISTINCT name, kind FROM assets WHERE pack_id = ?1 LIMIT 2000",
        )?;
        let mut seen = HashSet::new();
        for r in st.query_map([pack_id], |r| {
            Ok((r.get::<_, String>(0)?, r.get::<_, String>(1)?))
        })? {
            let (n, k) = r?;
            for w in group::words(&n).split(' ') {
                if w.len() > 2
                    && !w.chars().all(|c| c.is_ascii_digit())
                    && seen.insert(w.to_string())
                {
                    words.push(w.to_string());
                }
            }
            if seen.insert(k.clone()) {
                words.push(k);
            }
        }
    }
    words.push(license_words(license.as_deref().unwrap_or("")));
    let (tags, desc) = current_notes(c, &format!("p:{pack_id}"))?;
    c.execute("DELETE FROM packs_fts WHERE pack_id = ?1", [pack_id])?;
    c.execute(
        "INSERT INTO packs_fts(pack_id, name, words, tags, description) VALUES(?1, ?2, ?3, ?4, ?5)",
        params![pack_id, name, words.join(" "), tags, desc],
    )?;
    Ok(())
}

/// A single Windows pack could contain several unrelated folders. Match by
/// surviving files, since even a root that kept its name may now be smaller.
fn repair_pack_notes(
    c: &Connection,
    drafts: &[PackDraft],
    entries: &[Entry],
    known: &BTreeMap<String, DbRow>,
) -> Result<()> {
    let mut successors = BTreeMap::<&str, std::collections::BTreeSet<&str>>::new();
    for pack in drafts {
        for &i in &pack.files {
            if let Some(old) = known
                .get(&entries[i].path)
                .and_then(|r| r.pack_id.as_deref())
            {
                successors.entry(old).or_default().insert(&pack.id);
            }
        }
    }
    for (old, ids) in successors {
        if ids.len() == 1 && ids.contains(old) {
            continue;
        }
        // The desktop app may have saved a whole pack in a shortlist.
        c.execute(
            "INSERT OR REPLACE INTO meta(key,value) VALUES(?1,?2)",
            params![format!("windows_pack/{old}"), serde_json::to_string(&ids)?],
        )?;
        for &id in &ids {
            if old == id {
                continue;
            }
            // Keep ambiguous license calls as history only. Never let one
            // merged pack override the license of every folder in it.
            c.execute(
                "INSERT INTO notes(target,field,value,origin,author,created_at,reverted_at)
                 SELECT ?2,field,value,origin,author,created_at,
                    CASE WHEN field='license' AND ?3 THEN coalesce(reverted_at,?4) ELSE reverted_at END
                 FROM notes n WHERE target=?1 AND NOT EXISTS
                    (SELECT 1 FROM notes WHERE target=?2 AND field=n.field) ORDER BY id",
                params![format!("p:{old}"), format!("p:{id}"), ids.len()>1, db::now()],
            )?;
        }
    }
    Ok(())
}

/// Remove packs and assets that no longer have any files.
fn cleanup(c: &mut Connection, _src: i64) -> Result<()> {
    let tx = c.transaction()?;
    tx.execute_batch(
        "DELETE FROM assets_fts WHERE rowid IN (SELECT n FROM assets WHERE NOT EXISTS (SELECT 1 FROM asset_files af WHERE af.asset_id = assets.id));
         DELETE FROM assets WHERE NOT EXISTS (SELECT 1 FROM asset_files af WHERE af.asset_id = assets.id);
         DELETE FROM packs_fts WHERE pack_id NOT IN (SELECT pack_id FROM pack_roots);
         DELETE FROM packs WHERE id NOT IN (SELECT pack_id FROM pack_roots);
         DELETE FROM asset_files WHERE file_id NOT IN (SELECT id FROM files);",
    )?;
    tx.commit()?;
    c.execute_batch("PRAGMA optimize;")?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{Duration, UNIX_EPOCH};

    /// A throwaway library in a temp folder: one pack whose files are from 2020.
    #[test]
    fn first_scan_dates_packs_by_their_files() {
        let base = std::env::temp_dir().join(format!("autoasset-added-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&base);
        let (lib, home) = (base.join("lib"), base.join("home"));
        let pack = lib.join("Old Pack");
        std::fs::create_dir_all(&pack).unwrap();
        std::fs::create_dir_all(&home).unwrap();
        let when = UNIX_EPOCH + Duration::from_secs(1_600_000_000);
        for (name, body) in [("LICENSE.txt", &b"CC0"[..]), ("notes.txt", &b"hello"[..])] {
            std::fs::write(pack.join(name), body).unwrap();
        }
        image::RgbaImage::new(4, 4)
            .save(pack.join("tile.png"))
            .unwrap();
        for name in ["LICENSE.txt", "notes.txt", "tile.png"] {
            let f = std::fs::File::options()
                .write(true)
                .open(pack.join(name))
                .unwrap();
            f.set_modified(when).unwrap();
        }

        let c = db::open_catalog(&home, 1024).unwrap();
        add_source(&c, &lib, &[]).unwrap();
        let src = sources(&c).unwrap().remove(0);
        drop(c);
        scan(&home, &src, &ScanOptions::default()).unwrap();
        let c = db::open_catalog(&home, 1024).unwrap();
        let (pack_added, asset_added): (i64, i64) = c
            .query_row(
                "SELECT p.added_at, a.added_at FROM packs p JOIN assets a ON a.pack_id = p.id",
                [],
                |r| Ok((r.get(0)?, r.get(1)?)),
            )
            .unwrap();
        assert_eq!(pack_added, 1_600_000_000);
        assert_eq!(asset_added, 1_600_000_000);
        std::fs::remove_dir_all(&base).unwrap();
    }
}
