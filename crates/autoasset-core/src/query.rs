//! Reading the catalog: overview, packs, assets, search. Shared by the CLI, MCP server and HTTP API.

use crate::ids;
use anyhow::{Result, bail};
use rusqlite::{Connection, OptionalExtension, ToSql, params, params_from_iter};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};

const STOPWORDS: &[&str] = &[
    "a",
    "an",
    "and",
    "are",
    "as",
    "at",
    "be",
    "but",
    "by",
    "can",
    "do",
    "does",
    "for",
    "from",
    "game",
    "get",
    "got",
    "have",
    "how",
    "i",
    "if",
    "in",
    "into",
    "is",
    "it",
    "its",
    "like",
    "looking",
    "me",
    "my",
    "need",
    "of",
    "on",
    "or",
    "please",
    "show",
    "some",
    "something",
    "that",
    "the",
    "their",
    "there",
    "these",
    "this",
    "to",
    "under",
    "want",
    "what",
    "which",
    "who",
    "with",
    "you",
    "your",
    "any",
    "all",
    "find",
    "assets",
    "asset",
    "stuff",
    "things",
];

/// Turn free text into an FTS5 query: words OR-ed, ranked by bm25, prefix-matched.
pub fn fts_query(text: &str) -> Option<String> {
    fts_terms(text).map(|t| t.join(" OR "))
}

/// The search terms of `text`: stopwords dropped, words of 3+ letters also match as prefixes.
fn fts_terms(text: &str) -> Option<Vec<String>> {
    let mut terms = Vec::new();
    for w in text.split(|c: char| !c.is_alphanumeric()) {
        let w = w.to_lowercase();
        if w.is_empty() || STOPWORDS.contains(&w.as_str()) {
            continue;
        }
        let t = if w.len() >= 3 {
            format!("\"{w}\"*")
        } else {
            format!("\"{w}\"")
        };
        if !terms.contains(&t) {
            terms.push(t);
        }
    }
    (!terms.is_empty()).then_some(terms)
}

#[derive(Debug, Default, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct AssetQuery {
    /// Free text: names, paths, pack, tags, descriptions.
    pub q: Option<String>,
    pub kind: Option<String>,
    pub pack: Option<String>,
    /// License name, or `free` for CC0 and public domain.
    pub license: Option<String>,
    pub format: Option<String>,
    pub min_triangles: Option<i64>,
    pub max_triangles: Option<i64>,
    pub min_width: Option<i64>,
    pub max_width: Option<i64>,
    pub min_duration: Option<f64>,
    pub max_duration: Option<f64>,
    /// `description` or `tags`: only assets without one (for AI organizing).
    pub missing: Option<String>,
    /// `name` (default), `relevance`, `added`, `random`, `size`, `triangles`, `duration`.
    pub sort: Option<String>,
    pub offset: Option<i64>,
    pub limit: Option<i64>,
}

#[derive(Debug, Default, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct PackQuery {
    pub q: Option<String>,
    /// Only packs that contain this kind of asset.
    pub kind: Option<String>,
    pub license: Option<String>,
    pub missing: Option<String>,
    /// `name` (default), `relevance`, `added`, `size`, `assets`, `random`.
    pub sort: Option<String>,
    pub offset: Option<i64>,
    pub limit: Option<i64>,
}

fn license_clause(l: &str, col: &str, args: &mut Vec<Box<dyn ToSql>>) -> String {
    if l.eq_ignore_ascii_case("free") || l.eq_ignore_ascii_case("cc0") {
        return format!("({col} IN ('CC0-1.0', 'Public domain'))");
    }
    if l.eq_ignore_ascii_case("unknown") {
        return format!("({col} IS NULL)");
    }
    args.push(Box::new(format!("%{l}%")));
    format!("({col} LIKE ?{})", args.len())
}

const ASSET_COLS: &str = "a.id, a.name, a.kind, a.pack_id, p.name, a.formats, a.variants, a.file_count, a.copies, a.bytes,
    a.width, a.height, a.duration, a.triangles, a.materials, a.thumb_hash, coalesce(p.license_note, p.license), a.rel_path, a.added_at";

fn asset_row(r: &rusqlite::Row<'_>) -> rusqlite::Result<Value> {
    let thumb: Option<Vec<u8>> = r.get(15)?;
    let mut v = json!({
        "id": r.get::<_, String>(0)?,
        "name": r.get::<_, String>(1)?,
        "kind": r.get::<_, String>(2)?,
        "pack": { "id": r.get::<_, String>(3)?, "name": r.get::<_, Option<String>>(4)? },
        "formats": r.get::<_, String>(5)?.split(',').collect::<Vec<_>>(),
        "variants": r.get::<_, i64>(6)?,
        "files": r.get::<_, i64>(7)?,
        "copies": r.get::<_, i64>(8)?,
        "bytes": r.get::<_, i64>(9)?,
        "license": r.get::<_, Option<String>>(16)?,
        "path": r.get::<_, String>(17)?,
        "added_at": r.get::<_, i64>(18)?,
        "thumb": thumb.map(|h| ids::hex(&h)),
    });
    let o = v.as_object_mut().unwrap();
    if let Some(w) = r.get::<_, Option<i64>>(10)? {
        o.insert("width".into(), w.into());
        o.insert("height".into(), r.get::<_, Option<i64>>(11)?.into());
    }
    if let Some(d) = r.get::<_, Option<f64>>(12)? {
        o.insert("duration".into(), ((d * 100.0).round() / 100.0).into());
    }
    if let Some(t) = r.get::<_, Option<i64>>(13)? {
        o.insert("triangles".into(), t.into());
        o.insert("materials".into(), r.get::<_, Option<i64>>(14)?.into());
    }
    Ok(v)
}

pub fn assets(c: &Connection, q: &AssetQuery) -> Result<Value> {
    // Assets with all the words come first; when they don't fill the page, any word will do.
    // Ranking every asset that has any one common word ("ui", "pixel") is what makes broad
    // searches slow, and the all-words matches would rank first anyway.
    let terms = q.q.as_deref().and_then(fts_terms);
    if let Some(t) = terms.as_ref().filter(|t| t.len() > 1) {
        let r = assets_matching(c, q, Some(t.join(" AND ")))?;
        let enough = q.offset.unwrap_or(0).max(0) + q.limit.unwrap_or(50).clamp(1, 5000);
        if r.1 >= enough as usize {
            return Ok(r.0);
        }
    }
    Ok(assets_matching(c, q, terms.map(|t| t.join(" OR ")))?.0)
}

/// One page of assets for a search expression (or none), and how many rows the page query found
/// before its offset was applied.
fn assets_matching(c: &Connection, q: &AssetQuery, fts: Option<String>) -> Result<(Value, usize)> {
    // Two steps, so a deep page or a broad search stays fast: find the page's row numbers from
    // the indexes and the search table alone, then load those rows in full.
    let mut args: Vec<Box<dyn ToSql>> = Vec::new();
    let mut wh: Vec<String> = Vec::new();
    let mut needs_assets = fts.is_none();
    if let Some(f) = &fts {
        args.push(Box::new(f.clone()));
        wh.push(format!("assets_fts MATCH ?{}", args.len()));
    }
    if let Some(k) = &q.kind {
        let k = crate::classify::Kind::parse(k)
            .map(|k| k.as_str().to_string())
            .unwrap_or(k.clone());
        args.push(Box::new(k));
        wh.push(format!("a.kind = ?{}", args.len()));
        needs_assets = true;
    }
    if let Some(p) = &q.pack {
        args.push(Box::new(p.clone()));
        wh.push(format!("a.pack_id = ?{}", args.len()));
        needs_assets = true;
    }
    if let Some(l) = &q.license {
        let clause = license_clause(l, "coalesce(license_note, license)", &mut args);
        wh.push(format!(
            "a.pack_id IN (SELECT id FROM packs WHERE {clause})"
        ));
        needs_assets = true;
    }
    if let Some(f) = &q.format {
        args.push(Box::new(format!("%{}%", f.to_lowercase())));
        wh.push(format!("(',' || a.formats || ',') LIKE ?{}", args.len()));
        needs_assets = true;
    }
    for (v, col, op) in [
        (q.min_triangles.map(|x| x as f64), "a.triangles", ">="),
        (q.max_triangles.map(|x| x as f64), "a.triangles", "<="),
        (q.min_width.map(|x| x as f64), "a.width", ">="),
        (q.max_width.map(|x| x as f64), "a.width", "<="),
        (q.min_duration, "a.duration", ">="),
        (q.max_duration, "a.duration", "<="),
    ] {
        if let Some(v) = v {
            args.push(Box::new(v));
            wh.push(format!("{col} {op} ?{}", args.len()));
            needs_assets = true;
        }
    }
    if let Some(m) = &q.missing {
        args.push(Box::new(m.clone()));
        wh.push(format!(
            "NOT EXISTS (SELECT 1 FROM notes n WHERE n.target = 'a:' || a.id AND n.field = ?{} AND n.reverted_at IS NULL)",
            args.len()
        ));
        needs_assets = true;
    }
    let sort = q
        .sort
        .as_deref()
        .unwrap_or(if fts.is_some() { "relevance" } else { "name" });
    let order = match sort {
        "relevance" if fts.is_some() => "bm25(assets_fts, 10.0, 2.0, 6.0, 4.0)",
        "added" => "a.added_at DESC, a.n DESC",
        "random" => "random()",
        "size" => "a.bytes DESC",
        "triangles" => "a.triangles DESC",
        "duration" => "a.duration DESC",
        _ => "a.sort",
    };
    if order.starts_with("a.") {
        needs_assets = true;
    }
    let (from, n_col) = match (&fts, needs_assets) {
        (Some(_), true) => ("assets_fts JOIN assets a ON a.n = assets_fts.rowid", "a.n"),
        (Some(_), false) => ("assets_fts", "assets_fts.rowid"),
        (None, _) => ("assets a", "a.n"),
    };
    let wh = if wh.is_empty() {
        String::new()
    } else {
        format!("WHERE {}", wh.join(" AND "))
    };
    let limit = q.limit.unwrap_or(50).clamp(1, 5000);
    let offset = q.offset.unwrap_or(0).max(0);
    let ns: Vec<i64> = c
        .prepare_cached(&format!(
            "SELECT {n_col} FROM {from} {wh} ORDER BY {order} LIMIT {limit} OFFSET {offset}"
        ))?
        .query_map(params_from_iter(args.iter().map(|b| b.as_ref())), |r| {
            r.get(0)
        })?
        .collect::<Result<_, _>>()?;
    let mut one = c.prepare_cached(&format!(
        "SELECT {ASSET_COLS} FROM assets a JOIN packs p ON p.id = a.pack_id WHERE a.n = ?1"
    ))?;
    let mut items = Vec::with_capacity(ns.len());
    for n in ns {
        if let Some(v) = one.query_row([n], asset_row).optional()? {
            items.push(v);
        }
    }
    // Counting every match costs as much as a page, so it comes with the first page only.
    let total: Option<i64> = if offset == 0 {
        Some(
            c.prepare_cached(&format!("SELECT count(*) FROM {from} {wh}"))?
                .query_row(params_from_iter(args.iter().map(|b| b.as_ref())), |r| {
                    r.get(0)
                })?,
        )
    } else {
        None
    };
    let reached = offset as usize + items.len();
    Ok((
        json!({ "total": total, "offset": offset, "items": items }),
        reached,
    ))
}

fn pack_row(r: &rusqlite::Row<'_>) -> rusqlite::Result<Value> {
    let preview: Option<Vec<u8>> = r.get(12)?;
    let sample: Option<String> = r.get(13)?;
    Ok(json!({
        "id": r.get::<_, String>(0)?,
        "name": r.get::<_, String>(1)?,
        "state": r.get::<_, String>(2)?,
        "files": r.get::<_, i64>(3)?,
        "bytes": r.get::<_, i64>(4)?,
        "assets": r.get::<_, i64>(5)?,
        "counts": { "model": r.get::<_, i64>(6)?, "image": r.get::<_, i64>(7)?, "audio": r.get::<_, i64>(8)?,
                    "font": r.get::<_, i64>(9)?, "video": r.get::<_, i64>(10)? },
        "license": r.get::<_, Option<String>>(11)?,
        "preview": preview.map(|h| ids::hex(&h)),
        "sample_assets": sample.and_then(|s| serde_json::from_str::<Value>(&s).ok()).unwrap_or(json!([])),
        "added_at": r.get::<_, i64>(14)?,
        "origin_url": r.get::<_, Option<String>>(15)?,
    }))
}

const PACK_COLS: &str = "p.id, p.name, p.state, p.file_count, p.bytes, p.asset_count, p.models, p.images, p.audio, p.fonts,
    p.videos, coalesce(p.license_note, p.license), p.preview_hash, p.sample_assets, p.added_at, p.origin_url";

pub fn packs(c: &Connection, q: &PackQuery) -> Result<Value> {
    let mut args: Vec<Box<dyn ToSql>> = Vec::new();
    let mut wh: Vec<String> = vec!["p.asset_count > 0 OR p.state != 'ready'".into()];
    let fts = q.q.as_deref().and_then(fts_query);
    let mut from = "packs p".to_string();
    if let Some(f) = &fts {
        args.push(Box::new(f.clone()));
        from = "packs_fts JOIN packs p ON p.id = packs_fts.pack_id".into();
        wh.push(format!("packs_fts MATCH ?{}", args.len()));
    }
    if let Some(k) = &q.kind {
        let col = match crate::classify::Kind::parse(k) {
            Some(crate::classify::Kind::Model) => "p.models",
            Some(crate::classify::Kind::Image) => "p.images",
            Some(crate::classify::Kind::Audio) => "p.audio",
            Some(crate::classify::Kind::Font) => "p.fonts",
            Some(crate::classify::Kind::Video) => "p.videos",
            _ => bail!("unknown kind {k}"),
        };
        wh.push(format!("{col} > 0"));
    }
    if let Some(l) = &q.license {
        wh.push(license_clause(
            l,
            "coalesce(p.license_note, p.license)",
            &mut args,
        ));
    }
    if let Some(m) = &q.missing {
        args.push(Box::new(m.clone()));
        wh.push(format!(
            "NOT EXISTS (SELECT 1 FROM notes n WHERE n.target = 'p:' || p.id AND n.field = ?{} AND n.reverted_at IS NULL)",
            args.len()
        ));
    }
    let wh = format!("WHERE ({})", wh.join(") AND ("));
    let sort = q
        .sort
        .as_deref()
        .unwrap_or(if fts.is_some() { "relevance" } else { "name" });
    let order = match sort {
        "relevance" if fts.is_some() => "bm25(packs_fts, 0.0, 10.0, 2.0, 6.0, 5.0)",
        "added" => "p.added_at DESC",
        "size" => "p.bytes DESC",
        "assets" => "p.asset_count DESC",
        "random" => "random()",
        _ => "lower(p.name)",
    };
    let limit = q.limit.unwrap_or(50).clamp(1, 5000);
    let offset = q.offset.unwrap_or(0).max(0);
    let sql = format!(
        "SELECT {PACK_COLS} FROM {from} {wh} ORDER BY {order} LIMIT {limit} OFFSET {offset}"
    );
    let mut st = c.prepare_cached(&sql)?;
    let mut items: Vec<Value> = st
        .query_map(params_from_iter(args.iter().map(|b| b.as_ref())), pack_row)?
        .collect::<Result<_, _>>()?;
    for it in &mut items {
        let id = it["id"].as_str().unwrap_or_default().to_string();
        let (tags, desc) = notes_for(c, &format!("p:{id}"))?;
        if let Some(d) = desc {
            it["description"] = d;
        }
        if let Some(t) = tags {
            it["tags"] = t;
        }
    }
    let total: i64 = c
        .prepare_cached(&format!("SELECT count(*) FROM {from} {wh}"))?
        .query_row(params_from_iter(args.iter().map(|b| b.as_ref())), |r| {
            r.get(0)
        })?;
    Ok(json!({ "total": total, "offset": offset, "items": items }))
}

/// Current description and tags, each with who wrote it.
fn notes_for(c: &Connection, target: &str) -> Result<(Option<Value>, Option<Value>)> {
    let mut st = c.prepare_cached(
        "SELECT field, value, origin, author, id FROM notes WHERE id IN
           (SELECT max(id) FROM notes WHERE target = ?1 AND reverted_at IS NULL GROUP BY field)",
    )?;
    let mut tags = None;
    let mut desc = None;
    for r in st.query_map([target], |r| {
        Ok((
            r.get::<_, String>(0)?,
            r.get::<_, String>(1)?,
            r.get::<_, String>(2)?,
            r.get::<_, Option<String>>(3)?,
            r.get::<_, i64>(4)?,
        ))
    })? {
        let (f, v, o, a, id) = r?;
        match f.as_str() {
            "tags" => {
                tags = Some(
                    json!({ "value": serde_json::from_str::<Value>(&v).unwrap_or(json!([])), "origin": o, "author": a, "note": id }),
                )
            }
            "description" => {
                desc = Some(json!({ "value": v, "origin": o, "author": a, "note": id }))
            }
            _ => {}
        }
    }
    Ok((tags, desc))
}

pub fn all_notes(c: &Connection, target: &str) -> Result<Value> {
    let mut st = c.prepare_cached(
        "SELECT id, field, value, origin, author, created_at, reverted_at FROM notes WHERE target = ?1 ORDER BY id DESC LIMIT 50",
    )?;
    let rows: Vec<Value> = st
        .query_map([target], |r| {
            Ok(json!({ "note": r.get::<_, i64>(0)?, "field": r.get::<_, String>(1)?, "value": r.get::<_, String>(2)?,
                "origin": r.get::<_, String>(3)?, "author": r.get::<_, Option<String>>(4)?, "created_at": r.get::<_, i64>(5)?,
                "reverted_at": r.get::<_, Option<i64>>(6)? }))
        })?
        .collect::<Result<_, _>>()?;
    Ok(Value::Array(rows))
}

pub fn asset(c: &Connection, id: &str) -> Result<Option<Value>> {
    let sql = format!(
        "SELECT {ASSET_COLS} FROM assets a JOIN packs p ON p.id = a.pack_id WHERE a.id = ?1"
    );
    let Some(mut v) = c
        .prepare_cached(&sql)?
        .query_row([id], asset_row)
        .optional()?
    else {
        return Ok(None);
    };
    let mut st = c.prepare_cached(
        "SELECT f.id, s.path, f.path, f.ext, f.size, f.hash, f.pack_id, pk.name, b.width, b.height, b.duration, b.triangles,
                b.materials, b.info, f.hash = a.primary_hash
         FROM asset_files af JOIN files f ON f.id = af.file_id JOIN sources s ON s.id = f.source_id
         JOIN assets a ON a.id = af.asset_id
         LEFT JOIN packs pk ON pk.id = f.pack_id LEFT JOIN blobs b ON b.hash = f.hash
         WHERE af.asset_id = ?1 ORDER BY f.hash = a.primary_hash DESC, f.ext, f.path",
    )?;
    let files: Vec<Value> = st
        .query_map([id], |r| {
            let h: Option<Vec<u8>> = r.get(5)?;
            let info: Option<String> = r.get(13)?;
            Ok(json!({
                "file": r.get::<_, i64>(0)?,
                "location": format!("{}/{}", r.get::<_, String>(1)?, r.get::<_, String>(2)?),
                "format": r.get::<_, String>(3)?,
                "bytes": r.get::<_, i64>(4)?,
                "hash": h.map(|h| ids::hex(&h)),
                "pack": { "id": r.get::<_, Option<String>>(6)?, "name": r.get::<_, Option<String>>(7)? },
                "width": r.get::<_, Option<i64>>(8)?, "height": r.get::<_, Option<i64>>(9)?,
                "duration": r.get::<_, Option<f64>>(10)?, "triangles": r.get::<_, Option<i64>>(11)?,
                "materials": r.get::<_, Option<i64>>(12)?,
                "references": info.and_then(|s| serde_json::from_str::<Value>(&s).ok()),
                "primary": r.get::<_, bool>(14)?,
            }))
        })?
        .collect::<Result<_, _>>()?;
    v["files_detail"] = Value::Array(files);
    let (tags, desc) = notes_for(c, &format!("a:{id}"))?;
    v["description"] = desc.unwrap_or(Value::Null);
    v["tags"] = tags.unwrap_or(Value::Null);
    Ok(Some(v))
}

pub fn pack(c: &Connection, id: &str) -> Result<Option<Value>> {
    let sql = format!("SELECT {PACK_COLS} FROM packs p WHERE p.id = ?1");
    let Some(mut v) = c
        .prepare_cached(&sql)?
        .query_row([id], pack_row)
        .optional()?
    else {
        return Ok(None);
    };
    let (lic_file, excerpt, inherited, detected, note, readme): (Option<String>, Option<String>, bool, Option<String>, Option<String>, Option<String>) = c.query_row(
        "SELECT license_file, license_excerpt, license_inherited, license, license_note, readme_file FROM packs WHERE id = ?1",
        [id],
        |r| Ok((r.get(0)?, r.get(1)?, r.get(2)?, r.get(3)?, r.get(4)?, r.get(5)?)),
    )?;
    v["license_detail"] = json!({ "detected": detected, "file": lic_file, "excerpt": excerpt, "inherited_from_collection": inherited, "annotated": note });
    let mut st = c.prepare_cached("SELECT s.path, r.root, r.loose FROM pack_roots r JOIN sources s ON s.id = r.source_id WHERE r.pack_id = ?1")?;
    let roots: Vec<Value> = st
        .query_map([id], |r| Ok(json!({ "location": format!("{}/{}", r.get::<_, String>(0)?, r.get::<_, String>(1)?), "folder": r.get::<_, String>(1)?, "loose_files_only": r.get::<_, bool>(2)? })))?
        .collect::<Result<_, _>>()?;
    v["locations"] = Value::Array(roots);
    let mut st = c.prepare_cached("SELECT path, role FROM files WHERE pack_id = ?1 AND role IN ('license', 'doc', 'origin') ORDER BY role, path LIMIT 40")?;
    let docs: Vec<Value> = st
        .query_map([id], |r| {
            Ok(json!({ "path": r.get::<_, String>(0)?, "role": r.get::<_, String>(1)? }))
        })?
        .collect::<Result<_, _>>()?;
    v["documents"] = Value::Array(docs);
    v["readme"] = readme.into();
    let (tags, desc) = notes_for(c, &format!("p:{id}"))?;
    v["description"] = desc.unwrap_or(Value::Null);
    v["tags"] = tags.unwrap_or(Value::Null);
    let samples: Vec<String> =
        serde_json::from_value(v["sample_assets"].clone()).unwrap_or_default();
    let mut sample_rows = Vec::new();
    for s in samples {
        if let Some(a) = c
            .prepare_cached("SELECT id, name, kind, thumb_hash FROM assets WHERE id = ?1")?
            .query_row([&s], |r| {
                let th: Option<Vec<u8>> = r.get(3)?;
                Ok(json!({ "id": r.get::<_, String>(0)?, "name": r.get::<_, String>(1)?, "kind": r.get::<_, String>(2)?, "thumb": th.map(|h| ids::hex(&h)) }))
            })
            .optional()?
        {
            sample_rows.push(a);
        }
    }
    v["sample_assets"] = Value::Array(sample_rows);
    Ok(Some(v))
}

/// The library at a glance: what kinds of things, how many packs, which licenses, what's new.
pub fn overview(c: &Connection) -> Result<Value> {
    let mut kinds = serde_json::Map::new();
    let mut st = c.prepare_cached(
        "SELECT kind, count(*), sum(bytes) FROM assets GROUP BY kind ORDER BY count(*) DESC",
    )?;
    for r in st.query_map([], |r| {
        Ok((
            r.get::<_, String>(0)?,
            r.get::<_, i64>(1)?,
            r.get::<_, Option<i64>>(2)?,
        ))
    })? {
        let (k, n, b) = r?;
        kinds.insert(k, json!({ "assets": n, "bytes": b }));
    }
    let mut lic = serde_json::Map::new();
    let mut st = c.prepare_cached(
        "SELECT l, sum(np), sum(na) FROM (
           SELECT coalesce(license_note, license, 'Unknown') AS l, 1 AS np, 0 AS na FROM packs WHERE asset_count > 0
           UNION ALL
           SELECT coalesce(p.license_note, p.license, 'Unknown'), 0, 1 FROM assets a JOIN packs p ON p.id = a.pack_id
         ) GROUP BY l ORDER BY 3 DESC",
    )?;
    for r in st.query_map([], |r| {
        Ok((
            r.get::<_, String>(0)?,
            r.get::<_, i64>(1)?,
            r.get::<_, i64>(2)?,
        ))
    })? {
        let (l, n, a) = r?;
        lic.insert(l, json!({ "packs": n, "assets": a }));
    }
    let (packs, pending, files, bytes): (i64, i64, i64, i64) = c.query_row(
        "SELECT count(*), sum(state != 'ready'), sum(file_count), sum(bytes) FROM packs",
        [],
        |r| {
            Ok((
                r.get(0)?,
                r.get::<_, Option<i64>>(1)?.unwrap_or(0),
                r.get::<_, Option<i64>>(2)?.unwrap_or(0),
                r.get::<_, Option<i64>>(3)?.unwrap_or(0),
            ))
        },
    )?;
    let (assets, dup): (i64, i64) = c.query_row(
        "SELECT count(*), coalesce(sum(copies > 1), 0) FROM assets",
        [],
        |r| Ok((r.get(0)?, r.get(1)?)),
    )?;
    let (pack_desc, asset_desc): (i64, i64) = c.query_row(
        "SELECT count(DISTINCT CASE WHEN target LIKE 'p:%' THEN target END), count(DISTINCT CASE WHEN target LIKE 'a:%' THEN target END)
         FROM notes WHERE field = 'description' AND reverted_at IS NULL",
        [],
        |r| Ok((r.get(0)?, r.get(1)?)),
    )?;
    let (thumbs_done, thumbs_todo): (i64, i64) = c.query_row(
        "SELECT coalesce(sum(b.thumb = 1), 0), coalesce(sum(b.thumb = 0), 0) FROM blobs b WHERE b.hash IN (SELECT thumb_hash FROM assets)",
        [],
        |r| Ok((r.get(0)?, r.get(1)?)),
    )?;
    let mut st = c.prepare_cached("SELECT id, path, scanned_at FROM sources ORDER BY id")?;
    let sources: Vec<Value> = st
        .query_map([], |r| Ok(json!({ "id": r.get::<_, i64>(0)?, "path": r.get::<_, String>(1)?, "scanned_at": r.get::<_, Option<i64>>(2)? })))?
        .collect::<Result<_, _>>()?;
    let biggest = packs_list(c, "ORDER BY asset_count DESC LIMIT 10")?;
    let recent = packs_list(c, "ORDER BY added_at DESC, lower(name) LIMIT 10")?;
    Ok(json!({
        "sources": sources,
        "packs": packs,
        "packs_indexing": pending,
        "assets": assets,
        "assets_with_copies": dup,
        "files": files,
        "bytes": bytes,
        "by_kind": kinds,
        "by_license": lic,
        "described": { "packs": pack_desc, "assets": asset_desc },
        "thumbnails": { "done": thumbs_done, "to_do": thumbs_todo },
        "largest_packs": biggest,
        "recent_packs": recent,
    }))
}

fn packs_list(c: &Connection, tail: &str) -> Result<Vec<Value>> {
    let mut st = c.prepare_cached(&format!(
        "SELECT id, name, asset_count, models, images, audio, fonts, coalesce(license_note, license) FROM packs WHERE asset_count > 0 {tail}"
    ))?;
    let v = st
        .query_map([], |r| {
            Ok(json!({ "id": r.get::<_, String>(0)?, "name": r.get::<_, String>(1)?, "assets": r.get::<_, i64>(2)?,
                "counts": { "model": r.get::<_, i64>(3)?, "image": r.get::<_, i64>(4)?, "audio": r.get::<_, i64>(5)?, "font": r.get::<_, i64>(6)? },
                "license": r.get::<_, Option<String>>(7)? }))
        })?
        .collect::<Result<_, _>>()?;
    Ok(v)
}

/// Is this an asset ID, a pack ID, or neither?
pub fn resolve_id(c: &Connection, id: &str) -> Result<Option<&'static str>> {
    if c.prepare_cached("SELECT 1 FROM assets WHERE id = ?1")?
        .exists([id])?
    {
        return Ok(Some("asset"));
    }
    if c.prepare_cached("SELECT 1 FROM packs WHERE id = ?1")?
        .exists([id])?
    {
        return Ok(Some("pack"));
    }
    Ok(None)
}

/// The file number of an asset's main file (its first location).
pub fn primary_file(c: &Connection, asset_id: &str) -> Result<Option<i64>> {
    Ok(c.query_row(
        "SELECT f.id FROM assets a JOIN asset_files af ON af.asset_id = a.id JOIN files f ON f.id = af.file_id
         WHERE a.id = ?1 AND f.hash = a.primary_hash ORDER BY f.id LIMIT 1",
        [asset_id],
        |r| r.get(0),
    )
    .optional()?)
}

pub fn file_location(
    c: &Connection,
    file_id: i64,
) -> Result<Option<(std::path::PathBuf, String, String)>> {
    Ok(c.prepare_cached("SELECT s.path, f.path, f.ext FROM files f JOIN sources s ON s.id = f.source_id WHERE f.id = ?1")?
        .query_row(params![file_id], |r| Ok((std::path::PathBuf::from(r.get::<_, String>(0)?), r.get(1)?, r.get(2)?)))
        .optional()?)
}
