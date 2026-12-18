//! The MCP server: JSON-RPC 2.0 over stdin/stdout, five tools.
//!
//! `library` answers "what do I have?" with packs, `search` finds assets, `get` shows one asset
//! or pack (with its thumbnail), `annotate` writes descriptions and tags (marked as AI), and
//! `materialize` copies an asset and its dependencies into a project.

use anyhow::{Result, anyhow};
use autoasset_core::{db, materialize, notes, query};
use base64::Engine;
use serde_json::{Value, json};
use std::io::{BufRead, Write};
use std::path::PathBuf;

const PROTOCOL: &str = "2025-06-18";

const INSTRUCTIONS: &str = "Autoasset is a catalog of the game assets this user owns: bought and downloaded packs \
(Kenney, Quaternius, store and bundle packs) and their own work. Start with `library` to see which packs fit a \
need (it returns packs, not files), then `search` for assets, optionally inside one pack. `get` an id for its files, \
license, metadata and thumbnail. Check the license before using an asset in a project. `materialize` copies an \
asset and the files it needs into a folder. To help organize the library, use `library` or `search` with \
missing=description, look at each item with `get`, and write what you see with `annotate`; pack descriptions \
come first.";

fn tools() -> Value {
    json!([
        {
            "name": "library",
            "description": "Browse the packs in the library. Use this first to answer 'what do I have for X': it returns a short list of packs with what they contain (counts of 3D, 2D, audio, fonts), license, origin and description. With no query and offset 0 it also returns a library overview.",
            "inputSchema": { "type": "object", "properties": {
                "query": { "type": "string", "description": "Free text, e.g. 'cozy farming', 'sci-fi ui', 'medieval castle'." },
                "kind": { "type": "string", "enum": ["model", "image", "audio", "font", "video"], "description": "Only packs that contain this kind of asset." },
                "license": { "type": "string", "description": "License name, 'free' for CC0/public domain, or 'unknown'." },
                "missing": { "type": "string", "enum": ["description", "tags", "license"], "description": "Only packs without this annotation." },
                "sort": { "type": "string", "enum": ["relevance", "name", "added", "size", "assets", "random"] },
                "limit": { "type": "integer", "default": 12, "maximum": 100 },
                "offset": { "type": "integer", "default": 0 }
            } }
        },
        {
            "name": "search",
            "description": "Search individual assets (models, images, sounds, fonts) by text and metadata. Each result has an id, name, kind, formats, pack, license and measured facts (triangles, size in pixels, duration).",
            "inputSchema": { "type": "object", "properties": {
                "query": { "type": "string", "description": "Free text over names, paths, pack, tags and descriptions, e.g. 'mossy stone wall'." },
                "kind": { "type": "string", "enum": ["model", "image", "audio", "font", "video"] },
                "pack": { "type": "string", "description": "A pack id from `library`." },
                "license": { "type": "string" },
                "format": { "type": "string", "description": "File format, e.g. glb, fbx, png, wav." },
                "min_triangles": { "type": "integer" }, "max_triangles": { "type": "integer" },
                "min_width": { "type": "integer" }, "max_width": { "type": "integer" },
                "min_duration": { "type": "number" }, "max_duration": { "type": "number" },
                "missing": { "type": "string", "enum": ["description", "tags"] },
                "sort": { "type": "string", "enum": ["relevance", "name", "added", "random", "size", "triangles", "duration"] },
                "limit": { "type": "integer", "default": 20, "maximum": 200 },
                "offset": { "type": "integer", "default": 0 }
            } }
        },
        {
            "name": "get",
            "description": "Show one asset or pack by id: every file and location, formats, measured metadata, license evidence, readme, descriptions and tags. Includes the thumbnail image unless thumbnail is false.",
            "inputSchema": { "type": "object", "required": ["id"], "properties": {
                "id": { "type": "string" },
                "thumbnail": { "type": "boolean", "default": true }
            } }
        },
        {
            "name": "annotate",
            "description": "Write a description, tags or a license call for an asset or pack. Stored as an AI note the user can edit or revert; the newest note wins. Describe what is visible and what it suits, in plain words.",
            "inputSchema": { "type": "object", "required": ["id"], "properties": {
                "id": { "type": "string" },
                "description": { "type": "string" },
                "tags": { "type": "array", "items": { "type": "string" } },
                "license": { "type": "string", "description": "Your reading of the license, e.g. 'CC0-1.0' or 'Royalty-free, no redistribution'. Only when the evidence supports it." },
                "author": { "type": "string", "description": "Who is writing, e.g. your model name." }
            } }
        },
        {
            "name": "materialize",
            "description": "Copy an asset into a folder, with the files it needs (textures, .mtl, .bin), keeping relative paths so references still work. Never overwrites unless asked. Returns the copied paths and the license.",
            "inputSchema": { "type": "object", "required": ["id", "dest"], "properties": {
                "id": { "type": "string" },
                "dest": { "type": "string", "description": "Absolute folder path in the project." },
                "formats": { "type": "array", "items": { "type": "string" }, "description": "e.g. ['glb']. Default: the asset's main format." },
                "all": { "type": "boolean", "description": "Copy every file of the asset in every format." },
                "license": { "type": "boolean", "description": "Also copy the pack's license file." },
                "overwrite": { "type": "boolean" }
            } }
        }
    ])
}

pub fn run(home: PathBuf) -> Result<()> {
    let stdin = std::io::stdin();
    let mut stdout = std::io::stdout();
    for line in stdin.lock().lines() {
        let line = line?;
        if line.trim().is_empty() {
            continue;
        }
        let msg: Value = match serde_json::from_str(&line) {
            Ok(v) => v,
            Err(e) => {
                writeln!(
                    stdout,
                    "{}",
                    json!({ "jsonrpc": "2.0", "id": null, "error": { "code": -32700, "message": e.to_string() } })
                )?;
                stdout.flush()?;
                continue;
            }
        };
        let Some(id) = msg.get("id").cloned() else {
            continue;
        }; // a notification
        let method = msg["method"].as_str().unwrap_or("");
        let reply = match method {
            "initialize" => {
                let v = msg["params"]["protocolVersion"]
                    .as_str()
                    .unwrap_or(PROTOCOL)
                    .to_string();
                Ok(json!({
                    "protocolVersion": v,
                    "capabilities": { "tools": {} },
                    "serverInfo": { "name": "autoasset", "version": env!("CARGO_PKG_VERSION") },
                    "instructions": INSTRUCTIONS
                }))
            }
            "ping" => Ok(json!({})),
            "tools/list" => Ok(json!({ "tools": tools() })),
            "tools/call" => {
                let name = msg["params"]["name"].as_str().unwrap_or("").to_string();
                let args = msg["params"]["arguments"].clone();
                Ok(match call(&home, &name, &args) {
                    Ok(content) => json!({ "content": content }),
                    Err(e) => {
                        json!({ "content": [{ "type": "text", "text": format!("{e:#}") }], "isError": true })
                    }
                })
            }
            _ => Err((-32601, format!("method not found: {method}"))),
        };
        let out = match reply {
            Ok(r) => json!({ "jsonrpc": "2.0", "id": id, "result": r }),
            Err((code, m)) => {
                json!({ "jsonrpc": "2.0", "id": id, "error": { "code": code, "message": m } })
            }
        };
        writeln!(stdout, "{out}")?;
        stdout.flush()?;
    }
    Ok(())
}

fn text(v: &Value) -> Value {
    json!({ "type": "text", "text": serde_json::to_string(v).unwrap_or_default() })
}

fn s(a: &Value, k: &str) -> Option<String> {
    a.get(k).and_then(|v| v.as_str()).map(String::from)
}
fn i(a: &Value, k: &str) -> Option<i64> {
    a.get(k).and_then(|v| v.as_i64())
}
fn f(a: &Value, k: &str) -> Option<f64> {
    a.get(k).and_then(|v| v.as_f64())
}

/// Keep pack rows short: agents read many of them.
fn compact_pack(p: &Value) -> Value {
    let mut out = json!({
        "id": p["id"], "name": p["name"], "assets": p["assets"], "counts": p["counts"],
        "license": p["license"], "bytes": p["bytes"],
    });
    if !p["origin_url"].is_null() {
        out["origin"] = p["origin_url"].clone();
    }
    if let Some(d) = p["description"]["value"].as_str() {
        out["description"] = d.into();
    }
    if let Some(t) = p["tags"]["value"].as_array() {
        out["tags"] = Value::Array(t.clone());
    }
    out
}

fn call(home: &std::path::Path, name: &str, a: &Value) -> Result<Vec<Value>> {
    let mut c = db::open_catalog(home, 8192)?;
    match name {
        "library" => {
            let q = query::PackQuery {
                q: s(a, "query"),
                kind: s(a, "kind"),
                license: s(a, "license"),
                missing: s(a, "missing"),
                // Browsing without a query: the biggest packs first.
                sort: s(a, "sort").or_else(|| s(a, "query").is_none().then(|| "assets".into())),
                offset: i(a, "offset"),
                limit: Some(i(a, "limit").unwrap_or(12).clamp(1, 100)),
            };
            let r = query::packs(&c, &q)?;
            let items: Vec<Value> = r["items"]
                .as_array()
                .into_iter()
                .flatten()
                .map(compact_pack)
                .collect();
            let mut out = json!({ "total": r["total"], "offset": r["offset"], "packs": items });
            if q.q.is_none() && q.offset.unwrap_or(0) == 0 && q.missing.is_none() {
                let o = query::overview(&c)?;
                out["library"] = json!({ "assets": o["assets"], "packs": o["packs"], "by_kind": o["by_kind"], "by_license": o["by_license"], "described": o["described"] });
            }
            Ok(vec![text(&out)])
        }
        "search" => {
            let q = query::AssetQuery {
                q: s(a, "query"),
                kind: s(a, "kind"),
                pack: s(a, "pack"),
                license: s(a, "license"),
                format: s(a, "format"),
                min_triangles: i(a, "min_triangles"),
                max_triangles: i(a, "max_triangles"),
                min_width: i(a, "min_width"),
                max_width: i(a, "max_width"),
                min_duration: f(a, "min_duration"),
                max_duration: f(a, "max_duration"),
                missing: s(a, "missing"),
                sort: s(a, "sort"),
                offset: i(a, "offset"),
                limit: Some(i(a, "limit").unwrap_or(20).clamp(1, 200)),
            };
            let mut r = query::assets(&c, &q)?;
            for it in r["items"].as_array_mut().into_iter().flatten() {
                if let Some(o) = it.as_object_mut() {
                    o.remove("added_at");
                    o.remove("thumb");
                }
            }
            Ok(vec![text(&r)])
        }
        "get" => {
            let id = s(a, "id").ok_or_else(|| anyhow!("id is required"))?;
            let v = match query::resolve_id(&c, &id)? {
                Some("asset") => query::asset(&c, &id)?,
                Some("pack") => query::pack(&c, &id)?,
                _ => None,
            }
            .ok_or_else(|| anyhow!("no asset or pack with id {id}"))?;
            let mut content = vec![text(&v)];
            if a.get("thumbnail").and_then(|t| t.as_bool()).unwrap_or(true) {
                let th = db::open_thumbs(home, 1024)?;
                if let Some(png) = crate::thumb_png(&c, &th, &id)? {
                    content.push(json!({ "type": "image", "mimeType": "image/png", "data": base64::engine::general_purpose::STANDARD.encode(png) }));
                }
            }
            Ok(content)
        }
        "annotate" => {
            let id = s(a, "id").ok_or_else(|| anyhow!("id is required"))?;
            let author = s(a, "author").unwrap_or_else(|| "mcp agent".into());
            let mut written = Vec::new();
            if let Some(d) = s(a, "description") {
                written.push(json!({ "field": "description", "note": notes::annotate(&mut c, &id, "description", &d, "ai", Some(&author))? }));
            }
            if let Some(t) = a.get("tags").filter(|t| !t.is_null()) {
                let v = if t.is_string() {
                    t.as_str().unwrap().to_string()
                } else {
                    t.to_string()
                };
                written.push(json!({ "field": "tags", "note": notes::annotate(&mut c, &id, "tags", &v, "ai", Some(&author))? }));
            }
            if let Some(l) = s(a, "license") {
                written.push(json!({ "field": "license", "note": notes::annotate(&mut c, &id, "license", &l, "ai", Some(&author))? }));
            }
            if written.is_empty() {
                return Err(anyhow!("give description, tags or license"));
            }
            Ok(vec![text(&json!({ "id": id, "written": written }))])
        }
        "materialize" => {
            let id = s(a, "id").ok_or_else(|| anyhow!("id is required"))?;
            let dest = s(a, "dest").ok_or_else(|| anyhow!("dest is required"))?;
            let formats: Vec<String> = a
                .get("formats")
                .and_then(|v| v.as_array())
                .map(|v| {
                    v.iter()
                        .filter_map(|x| x.as_str().map(String::from))
                        .collect()
                })
                .unwrap_or_default();
            let b = |k: &str| a.get(k).and_then(|v| v.as_bool()).unwrap_or(false);
            let r = materialize::materialize(
                &c,
                &id,
                std::path::Path::new(&dest),
                &materialize::Options {
                    formats,
                    all: b("all"),
                    overwrite: b("overwrite"),
                    license: b("license"),
                },
            )?;
            Ok(vec![text(&serde_json::to_value(r)?)])
        }
        other => Err(anyhow!("unknown tool {other}")),
    }
}
